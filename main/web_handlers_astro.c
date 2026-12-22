#include "web_server_internal.h"
#include "app_config.h"
#include "astro_client.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* Published Astrospheric prices for one call. */
#define ASTRO_COST_FULL  465
#define ASTRO_COST_SMALL 110

static const char *astro_state_str(astro_state_t s)
{
    switch (s) {
    case ASTRO_STATE_NO_KEY:      return "no_key";
    case ASTRO_STATE_NO_LOCATION: return "no_location";
    case ASTRO_STATE_NO_COVERAGE: return "no_coverage";
    case ASTRO_STATE_REFUSED:     return "refused";
    case ASTRO_STATE_ERROR:       return "error";
    case ASTRO_STATE_OK:          return "ok";
    case ASTRO_STATE_LOADING:
    default:                      return "loading";
    }
}

static const char *astro_guard_str(astro_guard_t g)
{
    switch (g) {
    case ASTRO_GUARD_SLOWED:  return "slowed";
    case ASTRO_GUARD_STOPPED: return "stopped";
    case ASTRO_GUARD_NORMAL:
    default:                  return "normal";
    }
}

/* GET /api/astro-status: credit balance, download schedule and guard state for
 * the Astrospheric settings tab. Read only; never triggers a download. */
esp_err_t astro_status_get_handler(httpd_req_t *req)
{
    REQUIRE_AUTH(req);

    astro_status_t st;
    if (!astro_client_get(&st, NULL)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
        return ESP_FAIL;
    }
    const uint32_t now = (uint32_t)time(NULL);

    cJSON *o = cJSON_CreateObject();
    if (!o) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    cJSON_AddBoolToObject(o, "enabled", app_config_get()->astro_enabled);
    cJSON_AddBoolToObject(o, "demo", st.demo);
    cJSON_AddStringToObject(o, "state", astro_state_str(st.state));
    cJSON_AddBoolToObject(o, "have_data", st.have_data);
    cJSON_AddBoolToObject(o, "busy", st.busy);
    cJSON_AddNumberToObject(o, "fetched_utc", (double)st.fetched_utc);
    cJSON_AddNumberToObject(o, "credits_left", (double)st.credits_left);
    cJSON_AddNumberToObject(o, "credits_utc", (double)st.credits_utc);
    cJSON_AddNumberToObject(o, "credits_monthly", (double)ASTRO_MONTHLY_CREDITS);
    cJSON_AddNumberToObject(o, "refill_utc", (double)astro_next_refill_utc(now));
    cJSON_AddNumberToObject(o, "spent_month", (double)st.credits_spent_month);
    cJSON_AddNumberToObject(o, "spent_boot", (double)st.credits_spent);
    cJSON_AddStringToObject(o, "guard", astro_guard_str(st.guard));
    cJSON_AddNumberToObject(o, "next_due_utc", (double)st.next_due_utc);
    cJSON_AddStringToObject(o, "next_kind", st.next_full ? "full" : "small");
    cJSON_AddNumberToObject(o, "next_cost", st.next_full ? ASTRO_COST_FULL : ASTRO_COST_SMALL);
    cJSON_AddBoolToObject(o, "page_visible", atomic_load(&astro_page_active));
    cJSON_AddNumberToObject(o, "now_utc", (double)now);

    return send_json_response(req, o);
}
