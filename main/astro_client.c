/* astro_client.c - see astro_client.h. */

#include "astro_client.h"

#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_store.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_fetch.h"
#include "poll_task.h"
#include "tasks.h"

static const char *TAG = "astro";

#define ASTRO_URL            "https://v2-api-public.astrospheric.com/api/GetForecastData"
#define ASTRO_TIMEOUT_MS     20000
#define ASTRO_MAX_RESPONSE   (192 * 1024)   /* a live response is about 60 KB */
#define ASTRO_TASK_STACK     12288
#define ASTRO_RETRY_MIN_MS   (2 * 60 * 1000)
#define ASTRO_RETRY_MAX_MS   (60 * 60 * 1000)
#define CLOCK_VALID_UTC      1704067200     /* 2024-01-01; earlier means not set */

/* The canned forecast for demo mode, embedded by main/CMakeLists.txt. */
extern const char astro_demo_json_start[] asm("_binary_astro_demo_json_start");

#define DEMO_LAT   39.03f           /* the site the canned forecast is for */
#define DEMO_LON   (-110.32f)
#define WAKE_MAX_MS (30u * 60u * 1000u)     /* never sleep longer than this in one go */

_Atomic bool astro_page_active = false;

static SemaphoreHandle_t s_mutex;
static TaskHandle_t      s_task;
static astro_status_t    s_status;
static astro_forecast_t *s_forecast;   /* PSRAM, guarded by s_mutex */
static astro_forecast_t *s_scratch;    /* PSRAM, poll task only */
static _Atomic uint32_t  s_config_gen;

/* When the last attempt that needs no quick retry ended, and the config it was
 * for. Poll task only. Keeps an early wake-up from spending credits. */
static bool     s_settled;
static uint32_t s_settled_gen;
static int64_t  s_settled_ms;

/* Last full download and the config it was for. Poll task only. */
static uint32_t s_models_utc;
static uint32_t s_models_gen;
static bool     s_small_refused;    /* the service did not accept a small one */
static bool     s_restored;

static _Atomic bool s_manual;       /* the user asked for a refresh */

/* UTC month that credits_spent_month counts. Guarded by s_mutex. */
static uint32_t s_spent_month_id;
/* Days since the epoch the demo forecast was last shifted to; 0 = not published.
 * Written by the poll task, and zeroed by note_config_change() to force a rebuild. */
static uint32_t s_demo_day;
static bool     s_was_demo;

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Moon and Sun samples for the 20 hour axis. The page asks for a start and a
 * place; the poll task computes them, because the Moon position is slow. */
static tonight_axis_t *s_axis;          /* PSRAM, guarded by s_mutex; lanes unused */
static tonight_axis_t *s_axis_scratch;  /* PSRAM, poll task only */
/* The latest wish, guarded by s_mutex. s_axis answers it once it is not open. */
static uint32_t s_axis_start;           /* 0 = nothing asked for yet */
static float    s_axis_lat, s_axis_lon;
static bool     s_axis_open;

/* Compute the samples the page asked for. Poll task, s_mutex not held. */
static void serve_axis_wish(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool open = s_axis_open;
    const uint32_t start = s_axis_start;
    const float lat = s_axis_lat, lon = s_axis_lon;
    xSemaphoreGive(s_mutex);
    if (!open) {
        return;
    }
    tonight_axis_sky(start, lat, lon, s_axis_scratch);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    /* A newer wish stays open: its notify is pending and brings the next poll. */
    if (s_axis_start == start && s_axis_lat == lat && s_axis_lon == lon) {
        memcpy(s_axis, s_axis_scratch, sizeof(*s_axis));
        s_axis_open = false;
        s_status.generation++;
    }
    xSemaphoreGive(s_mutex);
}
#endif

/* What the balance does to automatic downloads, from the last balance we know. */
static astro_guard_t guard_now(uint32_t now_utc)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const int left = s_status.credits_left;
    const uint32_t at = s_status.credits_utc;
    xSemaphoreGive(s_mutex);
    const app_config_t *cfg = app_config_get();
    return astro_guard_eval(left, at, now_utc, cfg->astro_slow_below, cfg->astro_stop_below);
}

/* Start a new month's count when the UTC month changed. s_mutex held. */
static void roll_month_locked(uint32_t now_utc)
{
    const uint32_t id = astro_month_id(now_utc);
    if (s_spent_month_id != id) {
        s_spent_month_id = id;
        s_status.credits_spent_month = 0;
    }
}

/* Time until the next automatic fetch is due; zero or less means now. While the
 * balance is too low for automatic downloads it is the time until the monthly
 * refill, when the old balance stops counting. */
static int64_t due_in_ms(void)
{
    const uint32_t now_utc = (uint32_t)time(NULL);
    const uint32_t hours = astro_guard_refresh_h(guard_now(now_utc),
                                                 app_config_get()->astro_refresh_h);
    if (hours == 0) {
        const uint32_t refill = astro_next_refill_utc(now_utc);
        return refill > now_utc ? (int64_t)(refill - now_utc) * 1000 : 0;
    }
    if (!s_settled || s_settled_gen != s_config_gen) {
        return 0;
    }
    return s_settled_ms + (int64_t)hours * 3600 * 1000 - esp_timer_get_time() / 1000;
}

/* Publish when the next automatic download is, and the guard state. Poll task. */
static void update_schedule(void)
{
    const uint32_t now_utc = (uint32_t)time(NULL);
    if (now_utc < CLOCK_VALID_UTC) {
        return;
    }
    const astro_guard_t guard = guard_now(now_utc);
    uint32_t next = 0;
    bool full = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const astro_state_t state = s_status.state;
    xSemaphoreGive(s_mutex);
    if (!app_config_get()->demo_mode && guard != ASTRO_GUARD_STOPPED &&
        state != ASTRO_STATE_NO_KEY && state != ASTRO_STATE_NO_LOCATION) {
        const int64_t wait = due_in_ms();
        next = now_utc + (wait > 0 ? (uint32_t)(wait / 1000) : 0u);
        full = s_small_refused || s_models_gen != s_config_gen ||
               astro_full_due(s_models_utc, next);
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    roll_month_locked(now_utc);
    if (s_status.guard != guard || s_status.next_due_utc != next || s_status.next_full != full) {
        s_status.guard = guard;
        s_status.next_due_utc = next;
        s_status.next_full = full;
        s_status.generation++;
    }
    xSemaphoreGive(s_mutex);
}

static void publish_busy(bool busy)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_status.busy = busy;
    s_status.generation++;
    xSemaphoreGive(s_mutex);
}

/* Identifies a location without storing it in flash in the clear. */
static uint32_t place_id(float lat, float lon)
{
    const float v[2] = { lat, lon };
    uint8_t b[sizeof(v)];
    memcpy(b, v, sizeof(v));
    uint32_t h = 2166136261u;           /* FNV-1a */
    for (size_t i = 0; i < sizeof(b); i++) {
        h = (h ^ b[i]) * 16777619u;
    }
    return h;
}

static void publish_state(astro_state_t state)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_status.state = state;
    s_status.generation++;
    xSemaphoreGive(s_mutex);
}

/* Returns a cJSON-allocated request body, or NULL. Built with cJSON so the key
 * is escaped. */
static char *build_request(const char *key, float lat, float lon, bool full)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        return NULL;
    }
    cJSON_AddStringToObject(root, "APIKey", key);
    cJSON_AddNumberToObject(root, "Latitude", (double)lat);
    cJSON_AddNumberToObject(root, "Longitude", (double)lon);
    /* The other cloud models are only known to come with the full forecast,
     * which is what leaving out "Variables" asks for. */
    if (!full) {
        static const char *const names[] = { "Cloud", "Transparency", "Seeing",
                                             "Temperature", "DewPoint", "Wind" };
        cJSON_AddItemToObject(root, "Variables",
                              cJSON_CreateStringArray(names, sizeof(names) / sizeof(names[0])));
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
}

/* Write the forecast we hold, with the credit bookkeeping, to flash. With no
 * forecast in memory the stored one is kept as it is (its own place and times)
 * and only the bookkeeping changes. Poll task only. */
static void save_state(void)
{
    astro_saved_t *saved = heap_caps_malloc(sizeof(*saved), MALLOC_CAP_SPIRAM);
    if (!saved) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool have_data = s_status.have_data;
    xSemaphoreGive(s_mutex);
    if (have_data || !astro_store_load(saved)) {
        const app_config_t *cfg = app_config_get();
        memset(saved, 0, sizeof(*saved));
        saved->place      = place_id(cfg->weather_lat, cfg->weather_lon);
        saved->models_utc = s_models_utc;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_status.have_data) {
        saved->fetched_utc = s_status.fetched_utc;
    }
    saved->credits_left   = s_status.credits_left;
    saved->credits_utc    = s_status.credits_utc;
    saved->spent_month_id = s_spent_month_id;
    saved->spent_month    = s_status.credits_spent_month;
    if (s_status.have_data) {
        memcpy(&saved->forecast, s_forecast, sizeof(saved->forecast));
    }
    xSemaphoreGive(s_mutex);
    astro_store_save(saved);
    heap_caps_free(saved);
}

/* One fetch. Returns false when it is worth retrying soon. */
static bool fetch_forecast(bool full)
{
    const app_config_t *cfg = app_config_get();
    const uint32_t config_gen = s_config_gen;
    const float lat = cfg->weather_lat, lon = cfg->weather_lon;

    /* Configuration problems are not failures to retry: saving a change wakes
     * this task. */
    if (cfg->astro_api_key[0] == '\0') {
        publish_state(ASTRO_STATE_NO_KEY);
        return true;
    }
    if (lat == 0.0f && lon == 0.0f) {
        publish_state(ASTRO_STATE_NO_LOCATION);
        return true;
    }

    char *request = build_request(cfg->astro_api_key, lat, lon, full);
    if (!request) {
        publish_state(ASTRO_STATE_ERROR);
        return false;
    }
    int status = 0;
    http_fetch_opts_t opts = {
        .timeout_ms         = ASTRO_TIMEOUT_MS,
        .use_tls_bundle     = true,
        .max_attempts       = 1,
        .max_response_bytes = ASTRO_MAX_RESPONSE,
        .post_body          = request,
        .status_out         = &status,
    };
    char *body = NULL;
    size_t len = 0;
    const esp_err_t err = http_fetch_text(ASTRO_URL, &opts, &body, &len);
    cJSON_free(request);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Fetch failed: %s, HTTP %d", esp_err_to_name(err), status);
        if (config_gen != s_config_gen) {
            return true;    /* settings changed meanwhile; a new poll is queued */
        }
        if (!full && status == 400) {
            s_small_refused = true;     /* the retry asks for everything */
        }
        if (status == 403) {
            publish_state(ASTRO_STATE_REFUSED);
            return true;    /* retrying cannot fix a bad key */
        }
        publish_state(ASTRO_STATE_ERROR);
        return false;
    }

    cJSON *root = cJSON_ParseWithLength(body, len);
    heap_caps_free(body);
    const astro_parse_result_t result = astro_forecast_parse(root, s_scratch);
    const cJSON *left = cJSON_GetObjectItemCaseSensitive(root, "APICreditsRemaining");
    const int credits = cJSON_IsNumber(left) ? left->valueint : -1;
    const cJSON *spent = cJSON_GetObjectItemCaseSensitive(root, "APICreditCostOfCall");
    const int cost = cJSON_IsNumber(spent) ? spent->valueint : -1;
    cJSON_Delete(root);

    /* The account was charged whatever happened to the settings meanwhile. */
    const uint32_t now = (uint32_t)time(NULL);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    roll_month_locked(now);
    if (credits >= 0) {
        s_status.credits_left = credits;
        s_status.credits_utc  = now;
    }
    if (cost > 0) {
        s_status.credits_spent += cost;
        s_status.credits_spent_month += cost;
    }
    s_status.generation++;
    xSemaphoreGive(s_mutex);

    if (config_gen != s_config_gen) {
        save_state();       /* keeps the new balance beside the stored forecast */
        return true;
    }

    if (result != ASTRO_PARSE_OK) {
        ESP_LOGW(TAG, "No usable forecast (result %d, %s, cost %d)", (int)result,
                 full ? "full" : "small", cost);
        publish_state(result == ASTRO_PARSE_NO_COVERAGE ? ASTRO_STATE_NO_COVERAGE
                                                        : ASTRO_STATE_ERROR);
        if (cost > 0 || credits >= 0) {
            save_state();   /* the call may have been charged; do not lose that */
        }
        if (!full) {
            s_small_refused = true;
            return false;
        }
        /* The call may have been charged. With a forecast to show, wait for the
         * next regular download instead of repeating it. */
        return result == ASTRO_PARSE_NO_COVERAGE || s_status.have_data;
    }

    ESP_LOGI(TAG, "%s forecast: %d hours, cost %d, %d credits left", full ? "Full" : "Small",
             s_scratch->count, cost, credits);
    if (full) {
        s_models_utc = now;
        s_models_gen = config_gen;
    } else {
        astro_reuse_models(s_scratch, s_forecast);      /* only this task writes it */
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memcpy(s_forecast, s_scratch, sizeof(*s_forecast));
    s_status.state       = ASTRO_STATE_OK;
    s_status.have_data   = true;
    s_status.fetched_utc = now;
    s_status.lat         = lat;
    s_status.lon         = lon;
    s_status.generation++;
    xSemaphoreGive(s_mutex);

    save_state();
    return true;
}

/* Take over the forecast saved before the restart, if it is for this place. */
static void restore_forecast(void)
{
    astro_saved_t *saved = heap_caps_malloc(sizeof(*saved), MALLOC_CAP_SPIRAM);
    if (!saved) {
        return;
    }
    const app_config_t *cfg = app_config_get();
    const uint32_t config_gen = s_config_gen;
    const float lat = cfg->weather_lat, lon = cfg->weather_lon;
    const uint32_t now = (uint32_t)time(NULL);
    const bool loaded = cfg->astro_api_key[0] != '\0' && astro_store_load(saved) &&
                        config_gen == s_config_gen;
    if (loaded) {
        /* The balance and this month's spend belong to the account, not the place. */
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (saved->credits_left >= 0 && saved->credits_utc <= now) {
            s_status.credits_left = saved->credits_left;
            s_status.credits_utc  = saved->credits_utc;
        }
        s_spent_month_id = astro_month_id(now);
        s_status.credits_spent_month =
            saved->spent_month_id == s_spent_month_id ? saved->spent_month : 0;
        s_status.generation++;
        xSemaphoreGive(s_mutex);
    }
    if (loaded && saved->forecast.count > 0 &&
        saved->place == place_id(lat, lon) && saved->fetched_utc <= now &&
        saved->fetched_utc != 0 && config_gen == s_config_gen) {
        const uint32_t age_s = now - saved->fetched_utc;
        ESP_LOGI(TAG, "Restored a forecast that is %u min old", (unsigned)(age_s / 60u));
        s_models_utc  = saved->models_utc;
        s_models_gen  = config_gen;
        s_settled     = true;
        s_settled_gen = config_gen;
        s_settled_ms  = esp_timer_get_time() / 1000 - (int64_t)age_s * 1000;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        *s_forecast          = saved->forecast;
        s_status.state       = ASTRO_STATE_OK;
        s_status.have_data   = true;
        s_status.fetched_utc = saved->fetched_utc;
        s_status.lat         = lat;
        s_status.lon         = lon;
        s_status.generation++;
        xSemaphoreGive(s_mutex);
    }
    heap_caps_free(saved);
}

/* Demo mode: parse the canned forecast and move it so its first hour falls on
 * today's UTC date, at the same hour of the day. Once a day. No fetch, no file. */
static void demo_publish(uint32_t now_utc)
{
    const uint32_t today = now_utc / 86400u;
    if (s_demo_day == today) {
        return;
    }
    cJSON *root = cJSON_Parse(astro_demo_json_start);
    const astro_parse_result_t result = astro_forecast_parse(root, s_scratch);
    cJSON_Delete(root);
    if (result != ASTRO_PARSE_OK) {
        ESP_LOGE(TAG, "The demo forecast does not parse (%d)", (int)result);
        publish_state(ASTRO_STATE_ERROR);
        return;
    }
    const int32_t shift_days = (int32_t)today - (int32_t)(s_scratch->hours[0].utc / 86400u);
    for (int i = 0; i < s_scratch->count; i++) {
        s_scratch->hours[i].utc = (uint32_t)((int32_t)s_scratch->hours[i].utc + shift_days * 86400);
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memcpy(s_forecast, s_scratch, sizeof(*s_forecast));
    s_status.state        = ASTRO_STATE_OK;
    s_status.have_data    = true;
    s_status.demo         = true;
    s_status.fetched_utc  = now_utc;
    s_status.credits_left = -1;
    s_status.credits_utc  = 0;
    s_status.lat          = DEMO_LAT;
    s_status.lon          = DEMO_LON;
    s_status.generation++;
    xSemaphoreGive(s_mutex);
    s_demo_day = today;
    s_was_demo = true;
    ESP_LOGI(TAG, "Demo forecast shifted by %d days", (int)shift_days);
}

static bool poll_body(void)
{
    const time_t now = time(NULL);
    if (now < CLOCK_VALID_UTC) {
        return true;                    /* the saved forecast's age is unknown */
    }
    if (app_config_get()->demo_mode) {
        demo_publish((uint32_t)now);
        return true;
    }
    if (s_was_demo) {
        /* Back to the real path: forget the canned forecast and read the saved
         * one again. The on-device Demo tile changes the setting without
         * note_config_change(), so the status is cleared here too. */
        s_was_demo    = false;
        s_demo_day    = 0;
        s_settled     = false;
        s_restored    = false;
        s_models_utc  = 0;              /* nothing to reuse from the canned forecast */
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_status.state     = ASTRO_STATE_LOADING;
        s_status.have_data = false;
        s_status.demo      = false;
        s_status.generation++;
        xSemaphoreGive(s_mutex);
    }
    if (!s_restored) {
        s_restored = true;
        restore_forecast();
    }
    const bool manual = atomic_exchange(&s_manual, false);
    /* A missing key or location is reported at once, whatever the schedule or
     * the guard says: fetch_forecast() publishes it without using the network. */
    const app_config_t *cfg = app_config_get();
    const bool unconfigured = cfg->astro_api_key[0] == '\0' ||
                              (cfg->weather_lat == 0.0f && cfg->weather_lon == 0.0f);
    if (!manual && !unconfigured && due_in_ms() > 0) {
        return true;
    }
    const uint32_t config_gen = s_config_gen;
    const bool full = manual || s_small_refused || s_models_gen != config_gen ||
                      astro_full_due(s_models_utc, (uint32_t)now);
    publish_busy(true);
    const bool ok = fetch_forecast(full);
    publish_busy(false);
    if (!ok) {
        if (manual) {
            s_manual = true;            /* still wanted at the retry */
        }
        return false;
    }
    s_settled     = true;
    s_settled_gen = config_gen;
    s_settled_ms  = esp_timer_get_time() / 1000;
    return true;
}

static bool astro_poll_once(void *arg)
{
    (void)arg;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    serve_axis_wish();                  /* first: a download can take 20 s */
#endif
    const bool ok = poll_body();
    update_schedule();
    return ok;
}

static uint32_t astro_interval_ms(void *arg)
{
    (void)arg;
    if (app_config_get()->demo_mode) {
        return WAKE_MAX_MS;             /* the date check runs on each wake */
    }
    const int64_t wait = due_in_ms();
    if (wait > (int64_t)WAKE_MAX_MS) {
        return WAKE_MAX_MS;
    }
    return wait > 1000 ? (uint32_t)wait : 1000u;
}

static void astro_task(void *arg)
{
    (void)arg;
    const poll_loop_spec_t spec = {
        .name               = "astro",
        .wifi_group         = s_wifi_event_group,
        .wifi_bits          = WIFI_CONNECTED_BIT,
        .page_active        = &astro_page_active,
        .poll_once          = astro_poll_once,
        .interval_ms        = astro_interval_ms,
        .backoff_initial_ms = ASTRO_RETRY_MIN_MS,
        .backoff_max_ms     = ASTRO_RETRY_MAX_MS,
    };
    poll_loop_run(&spec, NULL);
}

void astro_client_ensure_running(void)
{
    if (s_task || !app_config_get()->astro_enabled) {
        return;
    }
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
        s_status.credits_left = -1;
    }
    if (!s_forecast) {
        s_forecast = heap_caps_calloc(1, sizeof(*s_forecast), MALLOC_CAP_SPIRAM);
    }
    if (!s_scratch) {
        s_scratch = heap_caps_calloc(1, sizeof(*s_scratch), MALLOC_CAP_SPIRAM);
    }
    if (!s_mutex || !s_forecast || !s_scratch) {
        ESP_LOGE(TAG, "Out of memory");
        return;
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    if (!s_axis) {
        s_axis = heap_caps_calloc(1, sizeof(*s_axis), MALLOC_CAP_SPIRAM);
    }
    if (!s_axis_scratch) {
        s_axis_scratch = heap_caps_calloc(1, sizeof(*s_axis_scratch), MALLOC_CAP_SPIRAM);
    }
    if (!s_axis || !s_axis_scratch) {
        ESP_LOGE(TAG, "Out of memory");
        return;
    }
#endif
    StackType_t *stack = heap_caps_calloc(1, ASTRO_TASK_STACK, MALLOC_CAP_SPIRAM);
    StaticTask_t *tcb = heap_caps_calloc(1, sizeof(StaticTask_t), MALLOC_CAP_INTERNAL);
    if (stack && tcb) {
        s_task = xTaskCreateStaticPinnedToCore(astro_task, "astro_poll", ASTRO_TASK_STACK,
                                               NULL, 4, stack, tcb, 0);
    }
    if (!s_task) {
        ESP_LOGE(TAG, "Could not start the forecast task");
        heap_caps_free(stack);
        heap_caps_free(tcb);
    }
}

bool astro_client_get(astro_status_t *st, astro_forecast_t *fc)
{
    memset(st, 0, sizeof(*st));
    if (!s_task) {
        st->credits_left = -1;
        return true;        /* not started yet: reads as LOADING, balance unknown */
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(20)) != pdTRUE) {
        return false;
    }
    *st = s_status;
    if (fc) {
        memcpy(fc, s_forecast, sizeof(*fc));
    }
    xSemaphoreGive(s_mutex);
    return true;
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
bool astro_client_axis_sky(uint32_t start_utc, float lat, float lon, tonight_axis_t *out)
{
    if (!s_task || start_utc == 0) {
        return false;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(20)) != pdTRUE) {
        return false;
    }
    const bool asked = s_axis_start == start_utc && s_axis_lat == lat && s_axis_lon == lon;
    const bool ready = asked && !s_axis_open;
    if (ready) {
        out->start_utc = s_axis->start_utc;
        memcpy(out->moon_alt, s_axis->moon_alt, sizeof(out->moon_alt));
        memcpy(out->sun_alt, s_axis->sun_alt, sizeof(out->sun_alt));
    } else if (!asked) {
        s_axis_start = start_utc;
        s_axis_lat   = lat;
        s_axis_lon   = lon;
        s_axis_open  = true;
    }
    xSemaphoreGive(s_mutex);
    if (!asked) {
        xTaskNotifyGive(s_task);        /* once per new wish */
    }
    return ready;
}
#endif

void astro_client_note_config_change(void)
{
    s_config_gen++;
    if (!s_task) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_status.state = ASTRO_STATE_LOADING;
    s_status.have_data = false;
    s_status.demo = false;
    s_status.generation++;
    s_demo_day = 0;                     /* a demo forecast is rebuilt on the next poll */
    xSemaphoreGive(s_mutex);
    xTaskNotifyGive(s_task);
}

void astro_client_refresh(void)
{
    if (!s_task || app_config_get()->demo_mode) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const bool busy = s_status.busy;
    xSemaphoreGive(s_mutex);
    if (!busy) {
        s_manual = true;
        xTaskNotifyGive(s_task);
    }
}

void astro_client_reschedule(void)
{
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}
