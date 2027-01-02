#pragma once

/**
 * @file settings_wifi_internal.h
 * @brief Layout seam for the Panel Mode WiFi screens.
 *
 * settings_wifi.c builds every WiFi screen exactly as it does on square and
 * publishes the handles below; a round fit pass, compiled only on the round
 * family and called from settings_hub_round_fit(), re-places them. No radio
 * call, no state machine change, no new event callback.
 *
 * The header row is NOT published here: settings_hub_make_header() already
 * publishes hub_header_obj (settings_hub_internal.h) for every settings and
 * WiFi screen that has one, and settings_hub_goto() clears it before each
 * build, so a second parallel handle would only be a copy that can go stale.
 *
 * The landscape family replaces the builders instead (last section): callbacks,
 * timers and join handling stay in settings_wifi.c.
 *
 * Display lock held by the caller.
 */

#include "settings_hub.h"
#include "wifi_join.h"
#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

extern lv_obj_t *wifi_list_obj;        /* scan screen's scroller; NULL on the home screen,
                                          whose rows are direct children of the screen */
extern lv_obj_t *wifi_prow_obj;        /* password row, else NULL */
extern lv_obj_t *wifi_srow_obj;        /* hidden-network SSID row, else NULL */
extern lv_obj_t *wifi_rescan_obj;      /* RESCAN button (scan screen), else NULL */
extern lv_obj_t *wifi_connect_obj;     /* CONNECT button, else NULL */
extern lv_obj_t *wifi_kb_obj;          /* on-screen keyboard, else NULL */
extern bool      wifi_hidden_variant;  /* password screen built without a candidate SSID */

/** Round composition pass for the four WiFi screens. */
void settings_wifi_round_fit(lv_obj_t *screen, hub_screen_t which);

/* ── Shared with settings_wifi_landscape.c ───────────────────────────── */

#define WIFI_SCAN_MAX   20         /* backend dedupes and caps at 20 strongest */
#define WIFI_SLOT_COUNT  3         /* cfg->wifi_networks[3] */
#define WIFI_OK_COLOR   0x2FA84F   /* success green (no theme field for it) */

extern wifi_join_ap_t wifi_scan_list[];  /* scan snapshot; the row callback indexes it */
extern int            wifi_scan_count;
extern char           wifi_cand_ssid[];  /* chosen network, empty = hidden network */
extern lv_obj_t      *wifi_pw_ta;        /* password field, else NULL */
extern lv_obj_t      *wifi_ssid_ta;      /* hidden-network name field, else NULL */
extern lv_obj_t      *wifi_eye_lbl;      /* label of the show/hide button, else NULL */
#if CONFIG_NINA_FAMILY_LANDSCAPE
extern bool           wifi_wrong_password;  /* the last password was refused */
#endif

void wifi_saved_row_cb(lv_event_t *e);   /* user_data: slot */
void wifi_forget_cb(lv_event_t *e);      /* user_data: slot; button label = child 0 */
void wifi_add_cb(lv_event_t *e);
void wifi_rescan_cb(lv_event_t *e);
void wifi_scan_row_cb(lv_event_t *e);    /* user_data: index into wifi_scan_list */
void wifi_hidden_row_cb(lv_event_t *e);
void wifi_ta_event_cb(lv_event_t *e);
void wifi_eye_cb(lv_event_t *e);
void wifi_connect_btn_cb(lv_event_t *e);
void wifi_kb_ready_cb(lv_event_t *e);
void wifi_cancel_cb(lv_event_t *e);
void wifi_try_again_cb(lv_event_t *e);
void wifi_result_back_cb(lv_event_t *e);

/** Drop the result of a finished join. First call of the home screen. */
void wifi_home_begin(void);
/** Start a scan unless one runs or has a result. Returns the state to draw. */
wifi_join_state_t wifi_scan_begin(void);
/** Signal strength as 1 to 4 bars. */
int wifi_rssi_level(int rssi);
/** Enable or disable CONNECT from what is typed. */
void wifi_connect_gate_update(void);
/** Return to the saved networks 2 s after a successful join. */
void wifi_result_timer_start(void);
lv_obj_t *wifi_make_spinner(lv_obj_t *parent);
/** @p wrap: several lines instead of one scrolling line. */
lv_obj_t *wifi_make_ta(lv_obj_t *parent, const char *placeholder, int h,
                       uint32_t max_len, bool wrap);

/* Implemented in settings_wifi_landscape.c, landscape build only. */
void settings_wifi_landscape_build(lv_obj_t *screen, hub_screen_t which);
/** CONNECT button look after wifi_connect_gate_update(). */
void settings_wifi_landscape_gate(bool enabled);

#ifdef __cplusplus
}
#endif
