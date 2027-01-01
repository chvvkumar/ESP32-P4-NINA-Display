#include "freertos/FreeRTOS.h" // NINA Display
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_hosted.h"
#include "esp_hosted_host_fw_ver.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "lvgl.h"
#include "ui/nina_dashboard.h"
#include "ui/nina_toast.h"
#include "ui/nina_event_log.h"
#include "ui/nina_alerts.h"
#include "audio_alert.h"
#include "voice_store.h"
#include "ui/nina_safety.h"
#include "ui/nina_session_stats.h"
#include "app_config.h"
#include "axi_qos.h"
#include "log_capture.h"
#include "web_server.h"
#include "web_test_audio.h"
#include "mqtt_ha.h"
#include "tasks.h"
#include "esp_ota_ops.h"
#include "ota_github.h"
#include "driver/ppa.h"
#include "jpeg_utils.h"      /* jpeg_utils_ppa_init(), jpeg_decode_rgb565() */
#include "esp_lcd_mipi_dsi.h"   /* esp_lcd_dpi_panel_get_frame_buffer() */
#include "display/lv_display_private.h"
#include "display_defs.h"

#include <string.h>
#include <stdlib.h>
#include <stddef.h>          /* offsetof - disp_ctx_compat_t layout asserts */
#include <stdio.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "cJSON.h"
#include "perf_monitor.h"
#include "net_trace.h"
#include "nina_connection.h"
#include "power_mgmt.h"
#include "crash_log.h"
#include "telemetry.h"
#include "spotify_auth.h"
#include "spotify_client.h"
#include "weather_client.h"
#include "ui/nina_spotify.h"
#include "wifi_manager.h"
#include "wifi_join.h"
#include "ui/settings_hub.h"
#include "ui/nina_thumbnail.h"
#include "ui/nina_setup_screen.h"
#include "ui/nina_setup_internal.h"   /* SETUP_AP_PASSWORD */
#include "ui/nina_setup_hint.h"
#include "ui/nina_nav_arbiter.h"
#include "ui/nina_image_page.h"
#include "ui/themes.h"
#include "image_red_remap.h"
#include "board_profile.h"
#include "build_version.h"

/* Splash credit fonts (defined in ui/lv_font_overpass_*.c) */
extern const lv_font_t lv_font_overpass_27;
extern const lv_font_t lv_font_overpass_16;

/* Embedded splash logo (JPEG, hardware-decoded at boot) */
extern const uint8_t logo_jpg_start[] asm("_binary_logo_jpg_start");
extern const uint8_t logo_jpg_end[]   asm("_binary_logo_jpg_end");

static const char *TAG = "main";

/*
 * ── PPA hardware rotation for DPI avoid-tearing mode ───────────────
 *
 * The BSP disables sw_rotate when avoid_tearing is enabled, which also
 * disables the port's own rotation path.  We intercept the flush callback
 * instead and rotate with the PPA SRM engine.
 *
 * The DPI panel is created with three framebuffers but esp_lvgl_port only
 * ever claims two, so fb2 is allocated, cache-aligned and otherwise unused.
 * We use it as LVGL's render target while rotated:
 *
 *   rot 0        LVGL renders into fb0/fb1 (double buffered) → straight to
 *                the BSP flush.  Bit-identical to stock; zero PPA traffic.
 *   rot 90/180/270
 *                LVGL renders into fb2 (single buffered), PPA rotates
 *                fb2 → fb0/fb1 alternating, and the PPA destination is what
 *                gets handed to the BSP flush.
 *
 * Alternating the destination reproduces the ping-pong cadence the port
 * already runs, so the buffer being scanned out is never the buffer PPA is
 * writing.  Handing a registered DPI framebuffer to the panel also keeps the
 * driver on its zero-copy path (no DMA2D frame copy).
 */
static lv_display_flush_cb_t orig_flush; /* saved BSP flush callback        */
static ppa_client_handle_t   s_ppa_rot;  /* dedicated SRM client, flush path */
static void                 *s_fb[3];    /* the three DPI framebuffers      */
/* Invariant: s_rot_dst is always the fb the DPI is NOT currently scanning.
 * Owned by the flush path, which maintains it in both branches. Starts at 1
 * because the DPI driver's initial cur_fb_index is 0. */
static uint8_t               s_rot_dst = 1;

/* 720*720*2 = 1,036,800, 800*800*2 = 1,280,000 and 1024*600*2 = 1,228,800
 * (9600 lines): all a whole number of 128-byte cache lines, which is what the
 * PPA demands of an output buffer's SIZE as well as its address. */
#define ROT_FB_BYTES ((size_t)screen_w() * screen_h() * 2)

/* Mirror of the BSP's private lvgl_port_display_ctx_t — only the fields we
 * need for rotation.  Must match esp_lvgl_port 2.8.0 layout.
 * NOTE: BSP uses CONFIG_LVGL_PORT_ENABLE_PPA (not CONFIG_LV_USE_PPA) to
 * conditionally include ppa_handle. Using the wrong guard shifts the flags
 * field by 4 bytes, causing silent memory corruption. */
typedef struct {
    int   disp_type;
    void *io_handle, *panel_handle, *control_handle;
    struct { bool swap_xy, mirror_x, mirror_y; } rotation;
    lv_color_t *draw_buffs[3];
    uint8_t    *oled_buffer;
    void       *disp_drv;
    int         current_rotation;
    void       *trans_sem, *rounder_cb;
#if CONFIG_LVGL_PORT_ENABLE_PPA
    void       *ppa_handle;
#endif
    struct {
        unsigned int monochrome:  1;
        unsigned int swap_bytes:  1;
        unsigned int full_refresh:1;
        unsigned int direct_mode: 1;
        unsigned int sw_rotate:   1;
    } flags;
} disp_ctx_compat_t;

/* If CONFIG_LVGL_PORT_ENABLE_PPA is ever set, the port inserts a ppa_handle
 * pointer before flags and the sw_rotate write below lands inside a pointer the
 * port later frees. These two asserts turn that into a build failure instead of
 * silent memory corruption. Verified against esp_lvgl_port 2.8.0. */
_Static_assert(sizeof(disp_ctx_compat_t) == 56,
               "esp_lvgl_port display context layout changed: re-check disp_ctx_compat_t");
_Static_assert(offsetof(disp_ctx_compat_t, flags) == 52,
               "esp_lvgl_port flags offset changed: re-check disp_ctx_compat_t");

/* LVGL rotation enum → PPA SRM angle.  Both are counter-clockwise, so this is
 * a straight 1:1 map.  If the panel comes up rotated the wrong way, swap
 * entries 1 and 3 — that is the whole fix. */
static const ppa_srm_rotation_angle_t s_rot_map[4] = {
    PPA_SRM_ROTATION_ANGLE_0,   PPA_SRM_ROTATION_ANGLE_90,
    PPA_SRM_ROTATION_ANGLE_180, PPA_SRM_ROTATION_ANGLE_270,
};

static void rotated_flush_cb(lv_display_t *drv, const lv_area_t *area,
                              uint8_t *color_map)
{
    int rot = lv_display_get_rotation(drv);
    if (rot == LV_DISPLAY_ROTATION_0 || !s_ppa_rot) {
        /* Keep the invariant true while unrotated too: color_map is about to
         * become the scanned-out fb, so the next PPA destination is the other
         * one.  This is what makes the first flush after a switch into a
         * rotated mode safe.  Left alone if color_map is neither (PPA init
         * failed, so s_fb[] may be unset). */
        if ((void *)color_map == s_fb[0]) {
            s_rot_dst = 1;
        } else if ((void *)color_map == s_fb[1]) {
            s_rot_dst = 0;
        }
        orig_flush(drv, area, color_map);
        return;
    }

    /* color_map is fb2 (bound by display_rotation_apply); rotate it into
     * whichever of fb0/fb1 was not committed last flush.  The PPA driver does
     * its own cache maintenance on both windows, so no msync here. */
    uint8_t dst = s_rot_dst;
    /* Input and output share width and height: 90 and 270 degrees occur only
     * on square panels, so no swap is needed. */
    const uint32_t fb_w = (uint32_t)screen_w();
    const uint32_t fb_h = (uint32_t)screen_h();
    ppa_srm_oper_config_t srm = {
        .in  = { .buffer = color_map,
                 .pic_w = fb_w, .pic_h = fb_h,
                 .block_w = fb_w, .block_h = fb_h,
                 .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .out = { .buffer = s_fb[dst], .buffer_size = ROT_FB_BYTES,
                 .pic_w = fb_w, .pic_h = fb_h,
                 .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .rotation_angle = s_rot_map[rot & 3],
        .scale_x = 1.0f, .scale_y = 1.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };

    if (ppa_do_scale_rotate_mirror(s_ppa_rot, &srm) != ESP_OK) {
        /* Re-present the last good rotated frame rather than pushing an
         * unrotated one.  Rate-limited: this runs on the flush path, so a
         * persistent failure must not flood the log ring or stall the UI. */
        static int64_t last_warn_us;
        int64_t now_us = esp_timer_get_time();
        if (last_warn_us == 0 || now_us - last_warn_us > 5000000) {
            last_warn_us = now_us;
            ESP_LOGW(TAG, "PPA rotate failed, re-presenting previous frame");
        }
        orig_flush(drv, area, (uint8_t *)s_fb[dst ^ 1]);
        return;
    }
    s_rot_dst = dst ^ 1;

    /* BSP flush handles draw_bitmap + semaphore.  It checks
     * sw_rotate && current_rotation > 0, but draw_buffs[2] == NULL under
     * avoid-tearing so it skips its own rotation → straight to the DPI buffer
     * swap, zero-copy because s_fb[dst] is a registered framebuffer. */
    orig_flush(drv, area, (uint8_t *)s_fb[dst]);
}

/* Set the screen rotation and re-bind LVGL's draw buffers to match.
 * Declared in display_defs.h; the caller must already hold the display lock.
 * Safe to call repeatedly and in either direction (0 <-> non-0). */
void display_rotation_apply(int rot)
{
    lv_display_t *disp = lv_display_get_default();
    if (!disp) return;
    rot = screen_rotation_normalize(rot);

    lv_display_set_rotation(disp, (lv_display_rotation_t)rot);

    /* PPA/framebuffer init failed: leave LVGL on whatever the BSP bound and
     * let the flush callback short-circuit to the stock path. */
    if (!s_ppa_rot || !s_fb[2]) return;

    /* rot 0: fb0/fb1 double buffered, the stock layout.  rot != 0: fb2 single
     * buffered, which the flush path rotates into fb0/fb1.  s_rot_dst is
     * deliberately not reset here — the flush path keeps it pointing at the fb
     * the DPI is not scanning, including while unrotated.
     * lv_display_set_buffers() resumes rendering into its buf_1 argument, so
     * the upright arm starts on s_fb[s_rot_dst] to avoid drawing over the fb
     * being scanned out.  fb0 and fb1 are otherwise interchangeable as LVGL's
     * pair, so which one leads does not matter beyond that. */
    bool upright = (rot == LV_DISPLAY_ROTATION_0);
    lv_display_set_buffers(disp, upright ? s_fb[s_rot_dst] : s_fb[2],
                           upright ? s_fb[s_rot_dst ^ 1] : NULL,
                           ROT_FB_BYTES, LV_DISPLAY_RENDER_MODE_FULL);
    lv_obj_invalidate(lv_screen_active());
}

static void *cjson_psram_malloc(size_t sz) { return heap_caps_malloc(sz, MALLOC_CAP_SPIRAM); }

/* Splash screen animation helpers */
static void splash_fade_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static lv_image_dsc_t splash_dsc;

static void splash_fade_done(lv_anim_t *a)
{
    lv_obj_delete((lv_obj_t *)a->var);
    /* Free the hardware-decoded RGB565 buffer */
    if (splash_dsc.data) {
        free((void *)splash_dsc.data);
        splash_dsc.data = NULL;
    }
}

/* Shared globals — used by event_handler() and tasks.c */
EventGroupHandle_t s_wifi_event_group;
int instance_count = 1;

/* WiFi multi-network fallback */
static int current_network_index = 0;
static int wifi_attempt_count = 0;
static bool manual_switch_pending = false;
static int pending_switch_index = -1;
static int networks_tried = 0;
static esp_timer_handle_t wifi_reconnect_timer = NULL;
#define WIFI_RETRY_PER_NETWORK  2
#define WIFI_FULL_CYCLE_DELAY_MS 30000

static bool wifi_advance_to_next_network(void)
{
    const app_config_t *cfg = app_config_get();
    for (int i = 1; i <= 3; i++) {
        int idx = (current_network_index + i) % 3;
        if (cfg->wifi_networks[idx].ssid[0] != '\0') {
            current_network_index = idx;
            return true;
        }
    }
    return false;
}

void wifi_connect_to_slot(int index)
{
    const app_config_t *cfg = app_config_get();
    wifi_config_t sta_cfg = {0};

    sta_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    sta_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    sta_cfg.sta.threshold.rssi = -90;
    if (cfg->wifi_networks[index].password[0] != '\0') {
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    strlcpy((char *)sta_cfg.sta.ssid, cfg->wifi_networks[index].ssid,
            sizeof(sta_cfg.sta.ssid));
    strlcpy((char *)sta_cfg.sta.password, cfg->wifi_networks[index].password,
            sizeof(sta_cfg.sta.password));

    current_network_index = index;
    esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    esp_wifi_connect();
    ESP_LOGI(TAG, "WiFi: connecting to network %d (%s)", index + 1,
             cfg->wifi_networks[index].ssid);
}

void wifi_switch_to_network(int index)
{
    if (index < 0 || index > 2) return;
    const app_config_t *cfg = app_config_get();
    if (cfg->wifi_networks[index].ssid[0] == '\0') return;

    ESP_LOGI(TAG, "WiFi: manual switch to network %d (%s)", index + 1,
             cfg->wifi_networks[index].ssid);

    manual_switch_pending = true;
    wifi_attempt_count = 0;
    networks_tried = 0;

    pending_switch_index = index;
    esp_timer_stop(wifi_reconnect_timer);
    esp_wifi_disconnect();
    /* Connection happens in disconnect handler when it sees manual_switch_pending */
}

int wifi_get_current_network_index(void)
{
    return current_network_index;
}

/* ── wifi_join backend hooks (see wifi_manager.h) ── */

void wifi_suspend_auto_reconnect(void)
{
    esp_timer_stop(wifi_reconnect_timer);
}

void wifi_resume_auto_reconnect(void)
{
    esp_timer_stop(wifi_reconnect_timer);
    esp_timer_start_once(wifi_reconnect_timer, 1000000ULL);
}

void wifi_manager_adopt_slot(int index)
{
    if (index < 0 || index > 2) return;
    current_network_index = index;
    wifi_attempt_count = 0;
    networks_tried = 0;
}

void wifi_apply_tx_power(uint8_t dbm)
{
    /* Same whitelist validate_config() enforces, repeated here because this is
     * the choke point every path reaches: boot, /api/config (Save),
     * /api/config/apply (live preview, never validated), /api/config/revert,
     * and the screen-sleep wake re-apply. An off-list value means "no cap"
     * rather than an arbitrary number written to the radio. */
    switch (dbm) {
        case 0: case 8: case 11: case 14: case 17: case 20:
            break;
        default:
            ESP_LOGW(TAG, "WiFi TX power %u dBm is not a legal step, treating as uncapped",
                     (unsigned)dbm);
            dbm = 0;
            break;
    }

    /* There is no "remove the cap" API — uncapping means writing the chip's
     * own default back. Capture it on the very first call, which is the one in
     * wifi_init() right after esp_wifi_start(), i.e. before any cap exists.
     * 0 means the probe failed (never a real max-TX value), in which case
     * "no cap" degrades to a no-op instead of writing a bogus power. */
    static bool s_default_probed = false;
    static int8_t s_default_qdbm = 0;
    if (!s_default_probed) {
        s_default_probed = true;
        int8_t probed = 0;
        if (esp_wifi_get_max_tx_power(&probed) == ESP_OK && probed > 0) {
            s_default_qdbm = probed;
            ESP_LOGI(TAG, "WiFi TX power chip default is %d dBm", probed / 4);
        } else {
            ESP_LOGW(TAG, "WiFi TX power chip default unreadable; uncapping will be a no-op");
        }
    }

    /* esp_wifi_set_max_tx_power() takes quarter-dBm units. Goes over the
     * esp_wifi_remote RPC to the C6, same as every other esp_wifi_* call here. */
    int8_t target = (dbm == 0) ? s_default_qdbm : (int8_t)(dbm * 4);
    if (target == 0) {
        return;   /* uncap requested, nothing captured to restore */
    }
    esp_err_t err = esp_wifi_set_max_tx_power(target);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "WiFi TX power set to %d dBm failed: %s", target / 4, esp_err_to_name(err));
    } else if (dbm == 0) {
        ESP_LOGI(TAG, "WiFi TX power restored to chip default (%d dBm)", target / 4);
    } else {
        ESP_LOGI(TAG, "WiFi TX power capped at %u dBm", (unsigned)dbm);
    }
}

static void wifi_reconnect_cb(void *arg)
{
    if (manual_switch_pending) {
        return;
    }
    if (wifi_join_active()) {
        /* On-device join owns the radio: a callback already dispatched when
         * the join suspended the timer must not race its config swap (mirror
         * of the manual_switch_pending guard above). */
        return;
    }

    const app_config_t *cfg = app_config_get();

    if (wifi_attempt_count >= WIFI_RETRY_PER_NETWORK) {
        wifi_attempt_count = 0;
        networks_tried++;

        int configured_count = 0;
        for (int i = 0; i < 3; i++) {
            if (cfg->wifi_networks[i].ssid[0] != '\0') configured_count++;
        }

        if (networks_tried >= configured_count) {
            networks_tried = 0;
            current_network_index = 0;
            for (int i = 0; i < 3; i++) {
                if (cfg->wifi_networks[i].ssid[0] != '\0') {
                    current_network_index = i;
                    break;
                }
            }
            ESP_LOGW(TAG, "WiFi: all networks exhausted, retrying in %d s",
                     WIFI_FULL_CYCLE_DELAY_MS / 1000);
            esp_timer_start_once(wifi_reconnect_timer,
                                 (uint64_t)WIFI_FULL_CYCLE_DELAY_MS * 1000ULL);
            return;
        }

        if (!wifi_advance_to_next_network()) {
            networks_tried = 0;
            ESP_LOGW(TAG, "WiFi: no other networks configured, retrying in %d s",
                     WIFI_FULL_CYCLE_DELAY_MS / 1000);
            esp_timer_start_once(wifi_reconnect_timer,
                                 (uint64_t)WIFI_FULL_CYCLE_DELAY_MS * 1000ULL);
            return;
        }
    }

    wifi_attempt_count++;
    wifi_connect_to_slot(current_network_index);
}

/* Plain-text name for a WiFi disconnect reason code (wifi_err_reason_t),
 * plus a short hint at the likely root cause for the codes we actually
 * see in the field. Keeps the serial log self-explanatory. */
static const char *wifi_disconnect_reason_str(uint8_t reason)
{
    switch (reason) {
        case WIFI_REASON_UNSPECIFIED:              return "UNSPECIFIED";
        case WIFI_REASON_AUTH_EXPIRE:              return "AUTH_EXPIRE (AP aged us out / steering)";
        case WIFI_REASON_AUTH_LEAVE:               return "AUTH_LEAVE";
        case WIFI_REASON_ASSOC_EXPIRE:             return "ASSOC_EXPIRE";
        case WIFI_REASON_ASSOC_TOOMANY:            return "ASSOC_TOOMANY (AP client limit)";
        case WIFI_REASON_NOT_AUTHED:               return "NOT_AUTHED";
        case WIFI_REASON_NOT_ASSOCED:              return "NOT_ASSOCED";
        case WIFI_REASON_ASSOC_LEAVE:              return "ASSOC_LEAVE (AP deauthed us / band steering)";
        case WIFI_REASON_ASSOC_NOT_AUTHED:         return "ASSOC_NOT_AUTHED";
        case WIFI_REASON_DISASSOC_PWRCAP_BAD:      return "DISASSOC_PWRCAP_BAD";
        case WIFI_REASON_DISASSOC_SUPCHAN_BAD:     return "DISASSOC_SUPCHAN_BAD";
        case WIFI_REASON_IE_INVALID:               return "IE_INVALID";
        case WIFI_REASON_MIC_FAILURE:              return "MIC_FAILURE (wrong key / encryption)";
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:   return "4WAY_HANDSHAKE_TIMEOUT (wrong password or PMF mismatch)";
        case WIFI_REASON_GROUP_KEY_UPDATE_TIMEOUT: return "GROUP_KEY_UPDATE_TIMEOUT";
        case WIFI_REASON_IE_IN_4WAY_DIFFERS:       return "IE_IN_4WAY_DIFFERS (PMF/WPA3 negotiation)";
        case WIFI_REASON_GROUP_CIPHER_INVALID:     return "GROUP_CIPHER_INVALID (TKIP/AES mismatch)";
        case WIFI_REASON_PAIRWISE_CIPHER_INVALID:  return "PAIRWISE_CIPHER_INVALID (TKIP/AES mismatch)";
        case WIFI_REASON_AKMP_INVALID:             return "AKMP_INVALID (WPA2 vs WPA3 mismatch)";
        case WIFI_REASON_UNSUPP_RSN_IE_VERSION:    return "UNSUPP_RSN_IE_VERSION";
        case WIFI_REASON_INVALID_RSN_IE_CAP:       return "INVALID_RSN_IE_CAP";
        case WIFI_REASON_802_1X_AUTH_FAILED:       return "802_1X_AUTH_FAILED";
        case WIFI_REASON_CIPHER_SUITE_REJECTED:    return "CIPHER_SUITE_REJECTED";
        case WIFI_REASON_BEACON_TIMEOUT:           return "BEACON_TIMEOUT (signal lost / out of range)";
        case WIFI_REASON_NO_AP_FOUND:              return "NO_AP_FOUND (SSID not seen / weak signal)";
        case WIFI_REASON_AUTH_FAIL:                return "AUTH_FAIL (wrong password)";
        case WIFI_REASON_ASSOC_FAIL:               return "ASSOC_FAIL (AP rejected association)";
        case WIFI_REASON_HANDSHAKE_TIMEOUT:        return "HANDSHAKE_TIMEOUT (PMF / WPA3 / 802.11ax issue)";
        case WIFI_REASON_CONNECTION_FAIL:          return "CONNECTION_FAIL (AP rejected, often 802.11ax on 2.4 GHz)";
        case WIFI_REASON_AP_TSF_RESET:             return "AP_TSF_RESET";
        case WIFI_REASON_ROAMING:                  return "ROAMING";
        default:                                   return "(see esp_wifi_types.h)";
    }
}

static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disc =
            (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG,
                 "WiFi disconnected from '%s' [%02x:%02x:%02x:%02x:%02x:%02x] "
                 "reason=%d (%s) rssi=%d dBm",
                 disc->ssid,
                 disc->bssid[0], disc->bssid[1], disc->bssid[2],
                 disc->bssid[3], disc->bssid[4], disc->bssid[5],
                 disc->reason, wifi_disconnect_reason_str(disc->reason),
                 disc->rssi);
        perf_counter_increment(&g_perf.wifi_disconnect_count);
        esp_wifi_set_mode(WIFI_MODE_APSTA);

        /* On-device join in progress: the wifi_join worker owns recovery, so
         * skip both the manual-switch completion and the reconnect-timer arm.
         * The APSTA re-enable above already ran, keeping the config AP
         * reachable if the attempt strands the panel. */
        if (wifi_join_active()) {
            wifi_join_note_disconnect(disc->reason);
            /* A manual saved-network switch must still complete even while a
             * scan/join gates this handler, or manual_switch_pending strands
             * true and permanently disables the reconnect walk. Mirrors the
             * normal completion branch below. */
            if (manual_switch_pending) {
                manual_switch_pending = false;
                if (pending_switch_index >= 0) {
                    wifi_connect_to_slot(pending_switch_index);
                    pending_switch_index = -1;
                }
            }
            return;
        }

        if (manual_switch_pending) {
            manual_switch_pending = false;
            if (pending_switch_index >= 0) {
                wifi_connect_to_slot(pending_switch_index);
                pending_switch_index = -1;
            }
            return;
        }

        esp_timer_stop(wifi_reconnect_timer);
        esp_timer_start_once(wifi_reconnect_timer, 1000000ULL);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "got ip:" IPSTR, IP2STR(&event->ip_info.ip));
        wifi_attempt_count = 0;
        networks_tried = 0;
        ota_github_note_network_ready();  /* boot-health milestone for the rollback confirm guard */
        wifi_join_note_got_ip();

        /* Show green toast with connected network name and refresh settings UI.
         * Suppressed during an on-device join: the join flow shows its own
         * success screen, and current_network_index is not yet adopted so the
         * toast would name the wrong SSID. */
        {
            const app_config_t *cfg = app_config_get();
            const char *ssid = cfg->wifi_networks[current_network_index].ssid;
            if (ssid[0] != '\0' && !wifi_join_active()) {
                nina_toast_show_fmt(TOAST_SUCCESS, "Connected to %s", ssid);
            }
            if (bsp_display_lock(100)) {
                settings_hub_refresh();
                bsp_display_unlock();
            }
        }

        /* STA connected — disable the config AP to keep the air clean */
        wifi_mode_t mode;
        esp_wifi_get_mode(&mode);
        if (mode == WIFI_MODE_APSTA) {
            ESP_LOGI(TAG, "STA connected, disabling AP");
            esp_wifi_set_mode(WIFI_MODE_STA);
        }

        if (is_setup_mode()) {
            set_setup_mode(false);
            ESP_LOGI(TAG, "WiFi connected during setup — transitioning to dashboard");
            /* Create Spotify auth mutex before dashboard build so the Spotify page's
             * spotify_status_refresh() (spotify_auth_get_state) is safe. No display lock needed. */
            spotify_auth_init();
            if (bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
                nina_setup_screen_destroy();
                lv_obj_t *scr = lv_scr_act();
                create_nina_dashboard(scr, instance_count);
                nina_toast_init(scr);
                nina_alerts_init(scr);
                nina_safety_create(scr);
                bsp_display_unlock();
            }
            nina_dashboard_set_page_change_cb(on_page_changed);
            nina_client_init();
            /* Image fetch + thumbnail zoom buffers are allocated on first use. */
            /* spotify_auth_init() already ran before dashboard creation above. */
            spotify_client_init();

            /* bsp_display_started(), not board_display_present(): the RDDID can
             * validate and bsp_display_start_with_config() still fail, and these
             * two tasks take the LVGL lock and touch lv_scr_act(). */
            if (bsp_display_started()) {
                xTaskCreatePinnedToCore(input_task, "input_task", 6144, NULL, 5, NULL, 0);
                xTaskCreatePinnedToCore(data_update_task, "data_task", 12288, NULL, 4, &data_task_handle, 1);
            }
            if (app_config_get()->spotify_enabled) {
                spotify_ensure_task_running();
            }
            weather_client_start();
        }

        /* First-boot hint: show the web-config address on screen while the
         * device still looks factory-fresh. Covers both paths — the setup-mode
         * transition just above and a normal boot — and refreshes the address
         * (instead of rebuilding) if it is already on screen. Takes the display
         * lock itself, so it must not be called with the lock held. */
        nina_setup_hint_show_if_needed();

        /* Apply timezone before SNTP so localtime_r works as soon as time is set */
        const char *tz = app_config_get()->tz_string;
        if (tz[0] != '\0') {
            setenv("TZ", tz, 1);
            tzset();
            ESP_LOGI(TAG, "Timezone set to: %s", tz);
        }

        /* Guard against double-init on WiFi reconnect */
        if (!esp_sntp_enabled()) {
            ESP_LOGI(TAG, "Initializing SNTP");
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            const char *ntp = app_config_get()->ntp_server;
            esp_sntp_setservername(0, (ntp[0] != '\0') ? ntp : "pool.ntp.org");
            esp_sntp_init();
        }

        /* Enable WiFi modem sleep if configured — C6 radio sleeps between
         * DTIM beacons while maintaining AP association. Reduces radio power
         * from ~115 mA to ~20-40 mA average with zero reconnection cost. */
        if (app_config_get()->wifi_power_save) {
            esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
            ESP_LOGI(TAG, "WiFi modem sleep enabled");
        } else {
            esp_wifi_set_ps(WIFI_PS_NONE);
        }

        /* Apply the TX power cap (0 = uncapped). Must run after the link is up,
         * since esp_wifi_set_max_tx_power() only takes effect once WiFi started. */
        wifi_apply_tx_power(app_config_get()->wifi_max_tx_dbm);

        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init(void)
{
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    /* Set device hostname for DHCP client (used by routers for device identification) */
    const char *hostname = app_config_get()->hostname;
    if (hostname[0] != '\0') {
        esp_netif_set_hostname(sta_netif, hostname);
        ESP_LOGI(TAG, "Hostname set to: %s", hostname);
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    // Create WiFi reconnection timer (multi-network fallback)
    const esp_timer_create_args_t reconnect_timer_args = {
        .callback = wifi_reconnect_cb,
        .name = "wifi_reconnect",
    };
    ESP_ERROR_CHECK(esp_timer_create(&reconnect_timer_args, &wifi_reconnect_timer));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &event_handler,
                                                        NULL,
                                                        &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &event_handler,
                                                        NULL,
                                                        &instance_got_ip));

    /*
     * STA credentials are stored in app_config wifi_networks[] array
     * (up to 3 priority-ordered networks). The first non-empty slot is
     * used at boot; fallback rotates through configured networks.
     */

    wifi_config_t wifi_config_ap = {
        .ap = {
            .channel = 1,
            .password = SETUP_AP_PASSWORD,
            .max_connection = 4,
            .authmode = WIFI_AUTH_WPA_WPA2_PSK
        },
    };
    /* Use configured hostname as AP SSID so the device is identifiable */
    const char *ap_name = hostname[0] ? hostname : "NINA-DISPLAY";
    size_t ap_len = strlen(ap_name);
    if (ap_len > sizeof(wifi_config_ap.ap.ssid)) ap_len = sizeof(wifi_config_ap.ap.ssid);
    memcpy(wifi_config_ap.ap.ssid, ap_name, ap_len);
    wifi_config_ap.ap.ssid_len = ap_len;

    /* Load STA credentials from app_config wifi_networks[0] (highest priority).
     * Always call esp_wifi_set_config to override any credentials the C6
     * coprocessor may have stored in its own NVS. */
    {
        const app_config_t *cfg = app_config_get();
        wifi_config_t sta_cfg = {0};
        if (cfg->wifi_networks[0].ssid[0] != '\0') {
            sta_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
            sta_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
            sta_cfg.sta.threshold.rssi = -90;
            if (cfg->wifi_networks[0].password[0] != '\0') {
                sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
            } else {
                sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
            }
            strlcpy((char *)sta_cfg.sta.ssid, cfg->wifi_networks[0].ssid,
                    sizeof(sta_cfg.sta.ssid));
            strlcpy((char *)sta_cfg.sta.password, cfg->wifi_networks[0].password,
                    sizeof(sta_cfg.sta.password));
        }
        esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP,  &wifi_config_ap));
    ESP_ERROR_CHECK(esp_wifi_start());

    /* Cap TX power as soon as WiFi is started so AP-only sessions are capped
     * too; the STA got-IP path re-applies it after the link comes up. */
    wifi_apply_tx_power(app_config_get()->wifi_max_tx_dbm);

    ESP_LOGI(TAG, "wifi_init finished.");
}

void app_main(void)
{
    // Initialize NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Increment boot counter in NVS */
    {
        nvs_handle_t nvs;
        if (nvs_open("system", NVS_READWRITE, &nvs) == ESP_OK) {
            uint32_t boot_cnt = 0;
            nvs_get_u32(nvs, "boot_cnt", &boot_cnt);
            boot_cnt++;
            nvs_set_u32(nvs, "boot_cnt", boot_cnt);
            nvs_commit(nvs);
            nvs_close(nvs);
            ESP_LOGI(TAG, "Boot count: %lu", (unsigned long)boot_cnt);
        }
    }

    /* Route all cJSON allocations to PSRAM to reduce internal heap pressure */
    cJSON_Hooks psram_hooks = { .malloc_fn = cjson_psram_malloc, .free_fn = free };
    cJSON_InitHooks(&psram_hooks);

    /* Suppress verbose ESP-IDF HTTP/TLS transport errors — connection failures
     * are already reported cleanly by nina_client as "unreachable" messages. */
    esp_log_level_set("esp-tls", ESP_LOG_NONE);
    esp_log_level_set("esp-x509-crt-bundle", ESP_LOG_WARN);
    esp_log_level_set("transport_base", ESP_LOG_NONE);
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);

    /* Install the boot log capture hook early so subsequent init output is
     * recorded into the PSRAM ring (chains to the console vprintf). */
    log_capture_init();

    app_config_init();

    /* Board layer. Resolves the panel row from the compiled family plus the NVS
     * board/panel key, tells the BSP, then probes RDDID and validates the
     * controller. Must run before screenshot_encoder_init() and before any
     * geometry consumer, and it needs NVS, which is up. */
    board_profile_init();

    /* Image pages: instance identities + mutexes must exist before the web
     * server (httpd workers reach image_page_get()) and before
     * create_nina_dashboard() (which builds the four pages through the registry
     * ops). Pollers are spawned later by data_update_task (image_page_init(true)). */
    image_page_init(false);

    // Check if we woke from deep sleep (logs cause, clears intended flag).
    // The wake cause no longer drives navigation — the arbiter resolves the
    // page from current state on boot — so the result is intentionally unused.
    (void)power_mgmt_check_wake_cause();

    // Track crash resets (PANIC, WDT) in RTC memory
    power_mgmt_check_crash();

    // Persist a crash record if this boot followed an abnormal reset (mounts
    // SPIFFS, reads reset reason + RTC panic text, enforces ring + retention).
    crash_log_init();

    // Load or mint the anonymous telemetry device id. Before the web server
    // starts so the /api/telemetry/preview handler already has it.
    telemetry_init();

    /* Create the event-log mutex before any task or HTTP handler can reach it,
     * so the ring's add/clear/copy paths never race on lazy creation. */
    nina_event_log_init();

    nina_connection_init();

    perf_monitor_init(30);
    net_trace_init();
    net_trace_set_verbose(app_config_get()->debug_mode);  /* per-event log lines whenever debug is on */
    perf_monitor_set_enabled(app_config_get()->debug_mode);
    // Deterministic OOM catcher: fires on EVERY failed heap allocation,
    // including the sub-second transient SDIO RX DMA-SRAM exhaustion that the
    // 30s perf sampling misses. Lock-free / allocation-free hook. Registered
    // before tasks spawn so it is armed for all subsequent allocations.
    perf_monitor_register_alloc_fail_hook();

    instance_count = app_config_get_instance_count();
    if (app_config_get()->demo_mode) {
        instance_count = 3;  /* Demo mode always shows all 3 instance profiles */
        ESP_LOGI(TAG, "Demo mode: forcing instance_count = 3");
    }
    ESP_LOGI(TAG, "Configured instances: %d", instance_count);

    wifi_init();
    wifi_join_init();   /* on-device scan/join backend (Panel Mode WiFi screens) */

    /* Log esp-hosted host + C6 coprocessor firmware versions (diagnostic; readable
     * via /api/logs). A host/slave version mismatch is the top cause of SDIO
     * transport instability on the P4+C6. */
    ESP_LOGI(TAG, "esp-hosted host fw: %d.%d.%d",
             ESP_HOSTED_VERSION_MAJOR_1, ESP_HOSTED_VERSION_MINOR_1, ESP_HOSTED_VERSION_PATCH_1);
    {
        esp_hosted_coprocessor_fwver_t cpver = {0};
        if (esp_hosted_get_coprocessor_fwversion(&cpver) == ESP_OK) {
            ESP_LOGI(TAG, "esp-hosted C6 coprocessor fw: %u.%u.%u (rev %d)",
                     (unsigned)cpver.major1, (unsigned)cpver.minor1, (unsigned)cpver.patch1,
                     (int)cpver.revision);
        } else {
            ESP_LOGW(TAG, "esp-hosted: failed to read C6 coprocessor fw version");
        }
    }


    // Enable Dynamic Frequency Scaling: CPU scales from the configured maximum
    // (360 MHz, or 400 on 3.x silicon) when active to 40 MHz when idle
    power_mgmt_init();

    /* Arm the rollback confirm guard before the web server can serve OTA
     * requests: captures whether this is the first boot of a fresh OTA image
     * and, if so, spawns the task that marks it valid once boot is healthy
     * (display + network) or after an uptime fallback. */
    ota_github_boot_guard_init();

    start_web_server();
    web_test_audio_init();   /* standalone speaker test surface on port 8080 */

    /* Pre-allocate JPEG encoder DMA channel before display init claims DMA resources */
    screenshot_encoder_init();

    bool setup_mode = (app_config_get()->wifi_networks[0].ssid[0] == '\0');
    if (setup_mode) {
        set_setup_mode(true);
        ESP_LOGI(TAG, "No WiFi configured — entering setup mode");
    }

    if (!board_display_present()) {
        ESP_LOGE(TAG, "No usable panel: skipping display start, rotation and UI. "
                      "Web server, console and OTA remain available.");
    } else {
        bsp_display_cfg_t cfg = {
            .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
            .buffer_size = BSP_LCD_DRAW_BUFF_SIZE,
            .double_buffer = BSP_LCD_DRAW_BUFF_DOUBLE,
            .flags = {
                .buff_dma = true,
                .buff_spiram = true,
                .sw_rotate = false,
            }
        };
        cfg.lvgl_port_cfg.task_stack = 10240; /* Default 7168 is too tight for settings page */
        (void)bsp_display_start_with_config(&cfg);
        bsp_display_backlight_on();
        bsp_display_brightness_set(app_config_get()->brightness);
        /* bsp_display_started() rather than the return value: a GT911 failure
         * returns NULL with the panel and LVGL already running, and that is a
         * screen the rollback guard should count. */
        if (bsp_display_started()) {
            /* boot-health milestone for the rollback confirm guard */
            ota_github_note_display_ready();
        } else {
            ESP_LOGE(TAG, "display start failed; not raising the display-ready milestone");
        }

        /* Raise DW-GDMA (DSI scanout) PSRAM read priority above Cache/CPU so the
         * MIPI-DSI framebuffer fetch is not starved by LVGL/PPA traffic. Fixes the
         * brief blue-screen flashes (scanout FIFO underrun). Must run after the DPI
         * panel + its DW-GDMA channel exist. */
        board_boost_dsi_axi_qos();

        /* ── PPA hardware rotation setup ──
         * Grab all three DPI framebuffers and a dedicated SRM client.  A dedicated
         * client (not the shared one in jpeg_utils.c) keeps the flush path off the
         * shared client's pending queue (4 slots, used by the pollers, the LVGL
         * task and the fetch worker), so a burst of image fits can never fail the
         * rotation transaction. */
        {
            lv_display_t *disp = lv_display_get_default();
            if (disp) {
                disp_ctx_compat_t *ctx =
                    (disp_ctx_compat_t *)lv_display_get_driver_data(disp);
                esp_lcd_panel_handle_t panel =
                    ctx ? (esp_lcd_panel_handle_t)ctx->panel_handle : NULL;

                bool ppa_ok = false;
                if (panel && esp_lcd_dpi_panel_get_frame_buffer(
                                 panel, 3, &s_fb[0], &s_fb[1], &s_fb[2]) == ESP_OK) {
                    ppa_client_config_t pcfg = {
                        .oper_type = PPA_OPERATION_SRM,
                        .max_pending_trans_num = 1,
                    };
                    ppa_ok = (ppa_register_client(&pcfg, &s_ppa_rot) == ESP_OK);
                }

                if (ppa_ok) {
                    ESP_LOGI(TAG, "Screen rotation: PPA hardware");
                } else {
                    ESP_LOGW(TAG, "Screen rotation disabled (PPA init failed)");
                }

                /* Swap the flush callback and apply the saved rotation under the
                 * port lock — the LVGL task is already running and could otherwise
                 * be mid-flush.  The apply is unconditional: even at rot 0 it is
                 * what binds LVGL to fb0/fb1 for the PPA layout. */
                lvgl_port_lock(0);
                /* Enable sw_rotate in BSP context so LVGL handles coordinate
                 * transforms and the BSP rotation-update returns early. */
                if (ctx) ctx->flags.sw_rotate = 1;
                orig_flush = disp->flush_cb;
                lv_display_set_flush_cb(disp, rotated_flush_cb);
                display_rotation_apply(app_config_get()->screen_rotation);
                lvgl_port_unlock();
            }
        }
    } /* end if (board_display_present()) - display start and rotation */

    jpeg_utils_ppa_init();  /* shared PPA SRM client for the image scalers */

    /* Initialize session stats (PSRAM allocation, no LVGL) */
    nina_session_stats_init();

    /* ── Splash: hardware JPEG decode (no LVGL needed) ── */
    bool splash_ready = false;
    {
        const uint8_t *jpg_data = logo_jpg_start;
        size_t jpg_size = (size_t)(logo_jpg_end - logo_jpg_start);

        /* HW-first decode via the shared spine: tight w x h RGB565 in 128 B
         * aligned PSRAM (no MCU padding), stb fallback for anything the engine
         * refuses. */
        uint8_t *rgb_buf = NULL;
        uint32_t out_w = 0, out_h = 0;
        size_t out_size = 0;
        if (jpeg_decode_rgb565(jpg_data, jpg_size, &rgb_buf, &out_w, &out_h, &out_size)
            && rgb_buf) {
            /* Red Night gate: live theme pointer is not set yet at splash,
             * so resolve the SAVED theme directly from config (loaded before
             * the display in app_main) and remap the logo to red/black if so. */
            const theme_t *saved_theme = themes_get(app_config_get()->theme_index);
            if (theme_is_red_night(saved_theme)) {
                image_red_remap_rgb565_force((uint16_t *)rgb_buf,
                                             (size_t)out_w * (size_t)out_h);
            }
            splash_dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
            splash_dsc.header.w      = (int32_t)out_w;
            splash_dsc.header.h      = (int32_t)out_h;
            splash_dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
            splash_dsc.header.stride = out_w * 2;
            splash_dsc.data          = rgb_buf;
            splash_dsc.data_size     = (uint32_t)out_size;
            splash_ready = true;
            ESP_LOGI(TAG, "Splash decoded: %lux%lu", (unsigned long)out_w, (unsigned long)out_h);
        }
    }

    /* Weather client init — creates mutex before dashboard (clock page timer fires immediately) */
    weather_client_init();

    /* Spotify auth init — creates its mutex before dashboard so the Spotify page's
     * spotify_status_refresh() (calls spotify_auth_get_state) is safe during page build.
     * Only creates a mutex and loads NVS tokens; needs no display lock. */
    if (!setup_mode) {
        spotify_auth_init();
    }

    /* ── Build UI: dashboard behind splash, everything starts immediately ── */
    if (bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
        lv_obj_t *scr = lv_scr_act();
        lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);

        if (setup_mode) {
            nina_setup_screen_create(scr);
        } else {
            create_nina_dashboard(scr, instance_count);

            /* Create splash ON TOP of dashboard — last child draws on top */
        if (splash_ready) {
            lv_obj_t *splash_cont = lv_obj_create(scr);
            lv_obj_remove_style_all(splash_cont);
            lv_obj_set_size(splash_cont, screen_w(), screen_h());
            lv_obj_set_style_bg_color(splash_cont, lv_color_hex(0x000000), 0);
            lv_obj_set_style_bg_opa(splash_cont, LV_OPA_COVER, 0);
            lv_obj_center(splash_cont);

            /* Vertical flex stack: logo, name, divider, version */
            lv_obj_set_flex_flow(splash_cont, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(splash_cont, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(splash_cont, 14, 0);

            /* Red Night gate: same saved-theme resolve the logo remap uses */
            const theme_t *splash_theme = themes_get(app_config_get()->theme_index);
            bool red_night = theme_is_red_night(splash_theme);
            lv_color_t credit_col  = red_night ? lv_color_hex(0xB81D1D) : lv_color_hex(0xC8C8C8);
            lv_color_t divider_col = red_night ? lv_color_hex(0x7A1414) : lv_color_hex(0x3C3C3C);

            lv_obj_t *img = lv_image_create(splash_cont);
            lv_image_set_src(img, &splash_dsc);

            lv_obj_t *name_lbl = lv_label_create(splash_cont);
            lv_label_set_text(name_lbl, "Kumar Challa");
            lv_obj_set_style_text_font(name_lbl, &lv_font_overpass_27, 0);
            lv_obj_set_style_text_color(name_lbl, credit_col, 0);

            lv_obj_t *divider = lv_obj_create(splash_cont);
            lv_obj_remove_style_all(divider);
            lv_obj_set_size(divider, 180, 2);
            lv_obj_set_style_bg_color(divider, divider_col, 0);
            lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);

            char ver_buf[48];
            snprintf(ver_buf, sizeof(ver_buf), "v%s", BUILD_VERSION);
            lv_obj_t *ver_lbl = lv_label_create(splash_cont);
            lv_label_set_text(ver_lbl, ver_buf);
            lv_obj_set_style_text_font(ver_lbl, &lv_font_overpass_16, 0);
            lv_obj_set_style_text_color(ver_lbl, credit_col, 0);

            /* Delayed fade: hold 3 s, then fade out over 500 ms */
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, splash_cont);
            lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
            lv_anim_set_delay(&a, 3000);
            lv_anim_set_duration(&a, 500);
            lv_anim_set_exec_cb(&a, splash_fade_cb);
            lv_anim_set_completed_cb(&a, splash_fade_done);
            lv_anim_start(&a);
        }

        /* Initialize notification overlays (must be after dashboard so they float on top) */
        nina_toast_init(scr);
        nina_alerts_init(scr);
        nina_safety_create(scr);

        /* Navigation is owned by the arbiter. Boot does not force-navigate:
         * active_page_override is the Home Page (DEFAULT rung), not a boot
         * override, and deep-sleep no longer restores a stale saved page.
         * The arbiter resolves the correct page from current state below. */
        nav_arbiter_init();

        } /* end else (normal mode) */

        bsp_display_unlock();
    } else if (!bsp_display_started()) {
        ESP_LOGW(TAG, "Headless boot: no UI built");
    } else {
        ESP_LOGE(TAG, "Failed to acquire display lock during init!");
    }

    if (!setup_mode) {
        if (bsp_display_started()) {
            nina_dashboard_set_page_change_cb(on_page_changed);

            /* Fresh first resolution - let the arbiter pick the page from
             * current state instead of force-navigating on boot. */
            nav_arbiter_resolve(esp_timer_get_time() / 1000);

            /* WiFi comes up before the display, so the got-IP handler may have
             * run while there was no screen to draw on. Re-check now that the
             * dashboard exists; a no-op unless the device is factory-fresh and
             * has an IP. */
            nina_setup_hint_show_if_needed();
        }

        /* Voice alerts — spawns the playback task. Deliberately outside the
         * display lock above (codec init + task create, no LVGL work). */
        audio_alert_init();
        /* Custom voice-clip overrides — background task mounts the "storage"
         * SPIFFS partition at /spiffs_store (first-ever mount formats it,
         * ~70 s) and hot-applies saved clips.  Never blocks boot. */
        voice_store_init();
        /* Startup jingle — plays only when enabled; the queue drain naturally
         * delays it until the codec opens. */
        audio_alert_play_boot_jingle();

        nina_client_init();  // DNS cache mutex — must be called before poll tasks spawn
        /* The 1 MB image fetch buffer and 4 MB thumbnail zoom buffer are
         * allocated on first thumbnail use, not at boot. */

        /* Spotify init — always called so web handlers (config, login) work even when disabled.
         * spotify_auth_init() already ran before dashboard creation above. */
        spotify_client_init();

        /* weather_client_init() already called above, before dashboard creation */

        /* input_task polls the BOOT button and calls lvgl_port_lock() directly
         * (tasks.c:375); data_update_task does the same in six places
         * (tasks.c:2573 onward). Neither is meaningful without a screen, so on
         * a headless boot they are not spawned at all. Everything that reads
         * data_task_handle already NULL-checks it (nina_websocket.c:976,
         * tasks.c:302/540/1257, nina_nav_arbiter.c:79/129,
         * settings_hub.c:436). Gated on bsp_display_started(), not on the RDDID
         * verdict: a valid id whose display start failed must stay headless. */
        if (bsp_display_started()) {
            /* Allocate task stacks in PSRAM to save internal heap; TCBs stay internal */
            StackType_t *input_stack = heap_caps_malloc(6144 * sizeof(StackType_t), MALLOC_CAP_SPIRAM);
            StaticTask_t *input_tcb  = heap_caps_calloc(1, sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (input_stack && input_tcb) {
                xTaskCreateStaticPinnedToCore(input_task, "input_task", 6144, NULL, 5,
                                              input_stack, input_tcb, 0);
            } else {
                ESP_LOGE(TAG, "Failed to alloc input_task stack from PSRAM, falling back");
                if (input_stack) heap_caps_free(input_stack);
                if (input_tcb) heap_caps_free(input_tcb);
                xTaskCreatePinnedToCore(input_task, "input_task", 6144, NULL, 5, NULL, 0);
            }

            StackType_t *data_stack = heap_caps_malloc(12288 * sizeof(StackType_t), MALLOC_CAP_SPIRAM);
            StaticTask_t *data_tcb  = heap_caps_calloc(1, sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (data_stack && data_tcb) {
                data_task_handle = xTaskCreateStaticPinnedToCore(data_update_task, "data_task", 12288, NULL, 4,
                                                                 data_stack, data_tcb, 1);
            } else {
                ESP_LOGE(TAG, "Failed to alloc data_task stack from PSRAM, falling back");
                if (data_stack) heap_caps_free(data_stack);
                if (data_tcb) heap_caps_free(data_tcb);
                xTaskCreatePinnedToCore(data_update_task, "data_task", 12288, NULL, 4, &data_task_handle, 1);
            }
        }

        /* Spotify poll task — only when enabled (Core 0, 10KB PSRAM stack for HTTPS+JSON) */
        if (app_config_get()->spotify_enabled) {
            spotify_ensure_task_running();
        }

        /* Weather poll task — always start; task sleeps when no location configured */
        weather_client_start();
    } /* end if (!setup_mode) */

    /* Marking the firmware valid (cancelling bootloader rollback) is owned by
     * the confirm guard armed early in app_main (ota_github_boot_guard_init):
     * it fires once display and network are up, or after an uptime fallback,
     * and checks + retries the mark-valid result instead of ignoring it.
     * Use the pending-verify state captured at guard init — the guard may
     * already have confirmed the image (state VALID) by the time we get here.
     * Only a first boot of a freshly-OTA'd image promotes the pending OTA
     * version to installed; a rollback/normal boot discards the stale stamp. */
    ota_github_reconcile_version(ota_github_image_was_pending());
}

/* ── Cache arbitration guard, ESP32-P4 v3.x ──
 * Kept at the end of this file on purpose: ESP_ERROR_CHECK embeds __LINE__, so
 * lines added higher up would change the square and round binaries.
 *
 * Any L1 D-cache arbitration mode other than 0 can livelock the two cores. It
 * shows as a Load/Store access fault while the first tasks are created
 * (esp-idf issue 19369). ESP-IDF 5.5.7 never writes the field, yet it has been
 * read as 2 at app start on v3.2. Runs before CPU1 enters its startup spin.
 * Remove once the ESP-IDF in use sets the field itself. */
#if CONFIG_NINA_FAMILY_LANDSCAPE && !CONFIG_ESP32P4_SELECTS_REV_LESS_V3
#include <inttypes.h>
#include "soc/soc.h"
#include "soc/cache_reg.h"

/* l1_dcache_undef_op, bits 15:8. Named in the 6.1.1 headers, not in 5.5.7. */
#define L1_DCACHE_ARB_S  8
#define L1_DCACHE_ARB_M  (0xFFU << L1_DCACHE_ARB_S)

static void __attribute__((constructor(101))) cache_arbitration_guard(void)
{
    const uint32_t found = REG_READ(CACHE_L1_DCACHE_CTRL_REG);
    REG_WRITE(CACHE_L1_DCACHE_CTRL_REG, found & ~L1_DCACHE_ARB_M);
    const uint32_t now = REG_READ(CACHE_L1_DCACHE_CTRL_REG);

    /* Early log: no scheduler yet. Serial only, the /api/logs ring starts later. */
    ESP_EARLY_LOGI(TAG, "L1 D-cache arbitration: found 0x%02" PRIx32 ", now 0x%02" PRIx32,
                   (found & L1_DCACHE_ARB_M) >> L1_DCACHE_ARB_S,
                   (now & L1_DCACHE_ARB_M) >> L1_DCACHE_ARB_S);
}
#endif
