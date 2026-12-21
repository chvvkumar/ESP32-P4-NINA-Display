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

static int64_t refresh_ms(void)
{
    return (int64_t)app_config_get()->astro_refresh_h * 3600 * 1000;
}

/* Time until the next fetch is due; zero or less means now. */
static int64_t due_in_ms(void)
{
    if (!s_settled || s_settled_gen != s_config_gen) {
        return 0;
    }
    return s_settled_ms + refresh_ms() - esp_timer_get_time() / 1000;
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

    if (config_gen != s_config_gen) {
        return true;
    }
    const uint32_t now = (uint32_t)time(NULL);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (credits >= 0) {
        s_status.credits_left = credits;
        s_status.credits_utc  = now;
    }
    if (cost > 0) {
        s_status.credits_spent += cost;
    }
    xSemaphoreGive(s_mutex);

    if (result != ASTRO_PARSE_OK) {
        ESP_LOGW(TAG, "No usable forecast (result %d, %s, cost %d)", (int)result,
                 full ? "full" : "small", cost);
        publish_state(result == ASTRO_PARSE_NO_COVERAGE ? ASTRO_STATE_NO_COVERAGE
                                                        : ASTRO_STATE_ERROR);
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

    astro_saved_t *saved = heap_caps_malloc(sizeof(*saved), MALLOC_CAP_SPIRAM);
    if (saved) {
        saved->place       = place_id(lat, lon);
        saved->fetched_utc = now;
        saved->models_utc  = s_models_utc;
        saved->credits_left = credits;
        saved->forecast    = *s_scratch;
        astro_store_save(saved);
        heap_caps_free(saved);
    }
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
    if (cfg->astro_api_key[0] != '\0' && astro_store_load(saved) &&
        saved->place == place_id(lat, lon) && saved->fetched_utc <= now &&
        config_gen == s_config_gen) {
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
        s_status.credits_left = saved->credits_left;
        s_status.credits_utc  = saved->fetched_utc;
        s_status.lat         = lat;
        s_status.lon         = lon;
        s_status.generation++;
        xSemaphoreGive(s_mutex);
    }
    heap_caps_free(saved);
}

static bool astro_poll_once(void *arg)
{
    (void)arg;
    const time_t now = time(NULL);
    if (now < CLOCK_VALID_UTC) {
        return true;                    /* the saved forecast's age is unknown */
    }
    if (!s_restored) {
        s_restored = true;
        restore_forecast();
    }
    const bool manual = atomic_exchange(&s_manual, false);
    if (!manual && due_in_ms() > 0) {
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

static uint32_t astro_interval_ms(void *arg)
{
    (void)arg;
    const int64_t wait = due_in_ms();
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
        return true;        /* not started yet: reads as LOADING */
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

void astro_client_note_config_change(void)
{
    s_config_gen++;
    if (!s_task) {
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_status.state = ASTRO_STATE_LOADING;
    s_status.have_data = false;
    s_status.generation++;
    xSemaphoreGive(s_mutex);
    xTaskNotifyGive(s_task);
}

void astro_client_refresh(void)
{
    if (!s_task) {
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
