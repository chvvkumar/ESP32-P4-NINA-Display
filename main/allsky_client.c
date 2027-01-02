/**
 * @file allsky_client.c
 * @brief AllSky API HTTP client — polls /all endpoint and extracts configured field values.
 *
 * Uses http_fetch's shared fetcher with a module-static keep-alive slot
 * (s_conn). Only allsky_poll_task ever calls allsky_client_poll, but the slot
 * is also DESTROYED from data_update_task when the page is left (a
 * drained-parked slot holds an OPEN socket, and the page-gated poll loop stops
 * running), so conn use is guarded by s_conn_mux -- mirrors octoprint_client.
 */

#include "allsky_client.h"
#include "demo_data.h"          /* demo_data_owns_allsky */
#include "http_fetch.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>

static const char *TAG = "allsky_client";

/* Maximum response size for /all endpoint (16 KB should be plenty) */
#define ALLSKY_RESPONSE_BUF_SIZE  16384

/* HTTP timeout for AllSky requests */
#define ALLSKY_HTTP_TIMEOUT_MS    10000

/* Cached parsed field_config_json — avoids re-parsing on every poll cycle */
static cJSON *s_cached_field_config = NULL;
static char  *s_cached_field_config_str = NULL;

/* Persistent keep-alive slot; lazily created on first poll, destroyed when the
 * AllSky page is left (see conn_teardown_if_page_left) so the parked OPEN
 * socket does not sit against the ~9-connection ceiling while hidden. */
static http_fetch_conn_t *s_conn = NULL;

/* Serialises conn-slot destruction against a poll in flight (mirrors
 * octoprint_client). allsky_poll_task holds this around the fetch;
 * allsky_client_set_page_active() (data_update_task) try-takes it with zero
 * wait to destroy the slot when the page is left while the poll task is asleep
 * -- the page-gated loop never runs again, so nobody else would close the
 * socket. Created in allsky_data_init(). */
static SemaphoreHandle_t s_conn_mux = NULL;

/* Page gate for the teardown; written by data_update_task, read here. */
static _Atomic bool s_page_active = false;

/* Forward declaration (prototype-before-use under -Werror). */
static void conn_teardown_if_page_left(void);

// =============================================================================
// Mutex Helpers
// =============================================================================

void allsky_data_init(allsky_data_t *data) {
    memset(data, 0, sizeof(allsky_data_t));
    data->connected = false;
    data->moon_illumination = -1.0f;
    data->last_poll_ms = 0;
    data->mutex = xSemaphoreCreateMutex();
    s_conn_mux = xSemaphoreCreateMutex();
}

/**
 * Destroy the keep-alive slot once the page has been left. Caller MUST hold
 * s_conn_mux. Two callers cover the two leave windows: the poll's post-fetch
 * check (page left mid-poll) and set_page_active(false) via try-take (poll
 * task asleep, will not run again). No-op while the page is active.
 */
static void conn_teardown_if_page_left(void) {
    if (atomic_load(&s_page_active)) {
        return;
    }
    if (s_conn) {
        http_fetch_conn_destroy(s_conn);
        s_conn = NULL;
    }
}

void allsky_client_set_page_active(bool active) {
    atomic_store(&s_page_active, active);
    if (active) {
        return;
    }
    /* Zero-wait try-take: if a poll is mid-fetch it owns the slot, and its
     * post-fetch teardown (which re-reads the flag cleared above) destroys it
     * instead. Never destroy without this mutex -- a fetch may be mid-flight
     * on the handle. */
    if (s_conn_mux && xSemaphoreTake(s_conn_mux, 0) == pdTRUE) {
        conn_teardown_if_page_left();
        xSemaphoreGive(s_conn_mux);
    }
}

bool allsky_data_lock(allsky_data_t *data, int timeout_ms) {
    if (!data || !data->mutex) return false;
    return xSemaphoreTake(data->mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void allsky_data_unlock(allsky_data_t *data) {
    if (data && data->mutex) {
        xSemaphoreGive(data->mutex);
    }
}

// =============================================================================
// JSON Key Resolution — walks dot-notation paths into nested cJSON objects
// =============================================================================

/**
 * Resolve a dot-notation key path (e.g. "pistatus.AS_CPUTEMP") into
 * a cJSON tree and return the value as a string.
 *
 * Supports: cJSON_String, cJSON_Number, cJSON_True/False.
 * Returns NULL if the path does not exist or the root is NULL.
 *
 * Uses a function-local static buffer for number formatting — safe because
 * this is only called from a single task context (the AllSky poll task).
 */
static const char *resolve_json_key(cJSON *root, const char *dotpath) {
    static char num_buf[32];

    if (!root || !dotpath || dotpath[0] == '\0') return NULL;

    /* Work on a mutable copy of the dotpath so we can split on '.' */
    char path_copy[128];
    size_t len = strlen(dotpath);
    if (len >= sizeof(path_copy)) return NULL;
    memcpy(path_copy, dotpath, len + 1);

    cJSON *node = root;
    char *token = path_copy;
    char *dot;

    while ((dot = strchr(token, '.')) != NULL) {
        *dot = '\0';
        node = cJSON_GetObjectItem(node, token);
        if (!node) return NULL;
        token = dot + 1;
    }

    /* Final segment */
    node = cJSON_GetObjectItem(node, token);
    if (!node) return NULL;

    if (cJSON_IsString(node)) {
        return node->valuestring;
    }

    if (cJSON_IsNumber(node)) {
        double val = node->valuedouble;
        if (val == (double)(int)val) {
            snprintf(num_buf, sizeof(num_buf), "%d", (int)val);
        } else {
            snprintf(num_buf, sizeof(num_buf), "%.2f", val);
        }
        return num_buf;
    }

    if (cJSON_IsBool(node)) {
        return cJSON_IsTrue(node) ? "true" : "false";
    }

    return NULL;
}

// =============================================================================
// Field Extraction — maps quadrant config to field indices
// =============================================================================

/**
 * Quadrant-to-field-index mapping table.
 *
 * Each entry maps a quadrant name + sub-field name to an ALLSKY_F_* index.
 * The "key" JSON field within each sub-field provides the dot-notation path
 * to resolve against the AllSky API response.
 */
typedef struct {
    const char *quadrant;
    const char *field;
    int         index;
} field_map_entry_t;

static const field_map_entry_t s_field_map[] = {
    { "thermal", "main", ALLSKY_F_THERMAL_MAIN },
    { "thermal", "sub1", ALLSKY_F_THERMAL_SUB1 },
    { "thermal", "sub2", ALLSKY_F_THERMAL_SUB2 },
    { "sqm",     "main", ALLSKY_F_SQM_MAIN     },
    { "sqm",     "sub1", ALLSKY_F_SQM_SUB1     },
    { "sqm",     "sub2", ALLSKY_F_SQM_SUB2     },
    { "ambient", "main", ALLSKY_F_AMBIENT_MAIN  },
    { "ambient", "sub1", ALLSKY_F_AMBIENT_SUB1  },
    { "ambient", "sub2", ALLSKY_F_AMBIENT_SUB2  },
    { "ambient", "dot1", ALLSKY_F_AMBIENT_DOT1  },
    { "ambient", "dot2", ALLSKY_F_AMBIENT_DOT2  },
    { "sqm",     "dot1", ALLSKY_F_SQM_DOT1      },
    { "power",   "main", ALLSKY_F_POWER_MAIN    },
    { "power",   "sub1", ALLSKY_F_POWER_SUB1    },
    { "power",   "sub2", ALLSKY_F_POWER_SUB2    },
};

#define FIELD_MAP_COUNT  (sizeof(s_field_map) / sizeof(s_field_map[0]))

/**
 * Extract field values from the AllSky API response JSON using the
 * field_config_json mapping.
 *
 * field_config_json format:
 * {
 *   "thermal": { "main": {"key":"pistatus.AS_CPUTEMP"}, "sub1": {"key":"..."}, "sub2": {"key":"..."} },
 *   "sqm":     { "main": {"key":"..."}, ... },
 *   "ambient": { "main": {"key":"..."}, "sub1": {...}, "sub2": {...}, "dot1": {...}, "dot2": {...} },
 *   "power":   { "main": {"key":"..."}, ... }
 * }
 */
void allsky_invalidate_field_config_cache(void) {
    if (s_cached_field_config) {
        cJSON_Delete(s_cached_field_config);
        s_cached_field_config = NULL;
    }
    if (s_cached_field_config_str) {
        heap_caps_free(s_cached_field_config_str);
        s_cached_field_config_str = NULL;
    }
}

static cJSON *get_field_config(const char *field_config_json) {
    if (!field_config_json || field_config_json[0] == '\0') return NULL;

    /* Cache hit — config string unchanged */
    if (s_cached_field_config && s_cached_field_config_str &&
        strcmp(s_cached_field_config_str, field_config_json) == 0) {
        return s_cached_field_config;
    }

    /* Cache miss — invalidate and re-parse */
    allsky_invalidate_field_config_cache();

    s_cached_field_config = cJSON_Parse(field_config_json);
    if (!s_cached_field_config) {
        ESP_LOGW(TAG, "Failed to parse field_config_json");
        return NULL;
    }

    size_t len = strlen(field_config_json) + 1;
    s_cached_field_config_str = heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
    if (s_cached_field_config_str) {
        memcpy(s_cached_field_config_str, field_config_json, len);
    }
    if (!s_cached_field_config_str) {
        cJSON_Delete(s_cached_field_config);
        s_cached_field_config = NULL;
        return NULL;
    }

    ESP_LOGD(TAG, "Field config cache updated");
    return s_cached_field_config;
}

static void extract_fields(cJSON *api_data, const char *field_config_json, allsky_data_t *data) {
    if (!field_config_json || field_config_json[0] == '\0') {
        ESP_LOGD(TAG, "No field config JSON provided, skipping extraction");
        return;
    }

    cJSON *config = get_field_config(field_config_json);
    if (!config) {
        return;
    }

    for (size_t i = 0; i < FIELD_MAP_COUNT; i++) {
        int idx = s_field_map[i].index;

        /* Navigate: config[quadrant][field] */
        cJSON *quadrant_obj = cJSON_GetObjectItem(config, s_field_map[i].quadrant);
        if (!quadrant_obj) {
            data->field_values[idx][0] = '\0';
            continue;
        }

        cJSON *field_obj = cJSON_GetObjectItem(quadrant_obj, s_field_map[i].field);
        if (!field_obj) {
            data->field_values[idx][0] = '\0';
            continue;
        }

        /* Extract the "key" string — the dot-notation path into api_data */
        cJSON *key_item = cJSON_GetObjectItem(field_obj, "key");
        if (!key_item || !cJSON_IsString(key_item) || key_item->valuestring[0] == '\0') {
            data->field_values[idx][0] = '\0';
            continue;
        }

        const char *value = resolve_json_key(api_data, key_item->valuestring);
        if (value) {
            snprintf(data->field_values[idx], sizeof(data->field_values[idx]), "%s", value);
        } else {
            data->field_values[idx][0] = '\0';
            ESP_LOGD(TAG, "Key '%s' not found in API response", key_item->valuestring);
        }
    }

    /* config is owned by the cache — do not delete */
}

// =============================================================================
// Public API — Poll AllSky endpoint
// =============================================================================

/**
 * Record a failed poll: clear `connected` and bump the consecutive-failure
 * counter (saturating). field_values are deliberately left alone -- the page
 * keeps showing the last good reading while the state is only STALE.
 */
static void mark_poll_failed(allsky_data_t *data) {
    if (!allsky_data_lock(data, 100)) {
        return;
    }
    data->connected = false;
    if (data->fail_count < UINT16_MAX) {
        data->fail_count++;
    }
    allsky_data_unlock(data);
}

void allsky_client_poll(const char *hostname, const char *field_config_json, allsky_data_t *data) {
    if (!hostname || hostname[0] == '\0' || !data) {
        return;
    }
    if (demo_data_owns_allsky()) {
        return;
    }

    /* Construct URL: http://{hostname}/all */
    char url[256];
    snprintf(url, sizeof(url), "http://%s/all", hostname);

    ESP_LOGD(TAG, "Polling AllSky: %s", url);

    /* The conn slot is owned for the fetch: set_page_active() try-takes this
     * mutex to destroy it, and must never win mid-fetch. */
    if (s_conn_mux) {
        xSemaphoreTake(s_conn_mux, portMAX_DELAY);
    }

    /* Lazily create the keep-alive slot on first poll. If allocation fails,
     * fall through with conn == NULL -- http_fetch falls back to a one-shot
     * client for this attempt, so a transient PSRAM shortage degrades
     * gracefully instead of failing the poll outright. */
    if (!s_conn) {
        s_conn = http_fetch_conn_create();
        if (!s_conn) {
            ESP_LOGW(TAG, "Failed to allocate AllSky keep-alive connection slot");
        }
    }

    http_fetch_opts_t opts = {
        .timeout_ms = ALLSKY_HTTP_TIMEOUT_MS,
        .use_tls_bundle = false,
        .max_redirects = 0,
        .max_attempts = 1,
        .max_response_bytes = ALLSKY_RESPONSE_BUF_SIZE,
        .conn = s_conn,
    };

    char *buffer = NULL;
    size_t total_read = 0;
    esp_err_t err = http_fetch_text(url, &opts, &buffer, &total_read);

    /* Conn use ends here. If the page was left mid-poll (set_page_active's
     * try-take lost to us), destroy the parked slot on the way out. */
    conn_teardown_if_page_left();
    if (s_conn_mux) {
        xSemaphoreGive(s_conn_mux);
    }

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AllSky HTTP fetch failed for %s: %s", url, esp_err_to_name(err));
        mark_poll_failed(data);
        return;
    }

    if (total_read == 0) {
        ESP_LOGW(TAG, "AllSky: empty response body");
        heap_caps_free(buffer);
        mark_poll_failed(data);
        return;
    }

    /* Parse JSON response */
    cJSON *json = cJSON_Parse(buffer);
    heap_caps_free(buffer);

    if (!json) {
        ESP_LOGW(TAG, "AllSky: failed to parse JSON response");
        mark_poll_failed(data);
        return;
    }

    /* Extract field values into a local copy, then copy under mutex */
    allsky_data_t local_data;
    memset(&local_data, 0, sizeof(local_data));
    local_data.moon_illumination = -1.0f;
    extract_fields(json, field_config_json, &local_data);

    /* Always extract moon illumination directly, independent of field config.
     * The /all endpoint nests values under "env", so check env.AS_MOON_ILLUMINATION. */
    cJSON *env_obj = cJSON_GetObjectItem(json, "env");
    cJSON *moon_item = env_obj ? cJSON_GetObjectItem(env_obj, "AS_MOON_ILLUMINATION") : NULL;
    if (moon_item) {
        if (cJSON_IsNumber(moon_item)) {
            local_data.moon_illumination = (float)moon_item->valuedouble;
        } else if (cJSON_IsString(moon_item) && moon_item->valuestring[0] != '\0') {
            local_data.moon_illumination = strtof(moon_item->valuestring, NULL);
        }
    }

    cJSON_Delete(json);

    /* Update shared data under mutex */
    if (allsky_data_lock(data, 200)) {
        data->connected = true;
        data->ever_ok = true;
        data->fail_count = 0;
        data->last_poll_ms = esp_timer_get_time() / 1000;
        memcpy(data->field_values, local_data.field_values, sizeof(data->field_values));
        data->moon_illumination = local_data.moon_illumination;
        allsky_data_unlock(data);
        ESP_LOGD(TAG, "AllSky poll OK — %u bytes parsed", (unsigned)total_read);
    } else {
        ESP_LOGW(TAG, "AllSky: failed to acquire mutex for data update");
    }
}
