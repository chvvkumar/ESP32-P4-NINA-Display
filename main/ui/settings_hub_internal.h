#pragma once

/**
 * @file settings_hub_internal.h
 * @brief Layout seam for the Panel Mode settings hub.
 *
 * settings_hub.c owns every screen's data, callbacks, persistence and colours
 * and builds the square composition. A round fit pass, compiled only on the
 * round family, re-places the widgets that screen already built. The two
 * handles below are the contract: the builder writes them, the fit pass reads
 * them, and they are NULL on a screen that has no such object. The landscape
 * family replaces the builders instead: see the last section.
 *
 * Display lock held by the caller.
 */

#include "settings_hub.h"
#include "page_registry.h"
#include "esp_wifi_types.h"    /* wifi_ap_record_t */
#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern lv_obj_t *hub_header_obj;   /* header row of the screen just built, else NULL */
extern lv_obj_t *hub_grid_obj;     /* hub tile grid or theme card grid, else NULL */

/** One hub tile: big name label (child 0) + status line (child 1), whole tile
 *  is the target. Square passes HUB_TILE_W / HUB_TILE_H. */
lv_obj_t *settings_hub_make_tile(lv_obj_t *parent, const char *name, const char *status,
                                 lv_event_cb_t cb, int w, int h);

/** One theme preview card painted in theme @p idx's own palette. @p active is
 *  the currently applied theme index; @p red_only forces the Red Night
 *  single-hue preview. Square passes HUB_CARD_W / HUB_CARD_H. */
lv_obj_t *settings_hub_make_theme_card(lv_obj_t *parent, int idx, int active,
                                       bool red_only, int w, int h);

/** Round composition pass, called once at the end of settings_hub_goto().
 *  Re-places what the screen builder produced; creates nothing new except the
 *  theme screen's BACK pill styling. */
void settings_hub_round_fit(lv_obj_t *screen, hub_screen_t which);

/** Width of the shared BACK button on round: "< BACK" at montserrat_28 is
 *  about 100 px and the square 96 px button clipped it. Used by the header
 *  font pass, the WiFi header fit and the Home Page picker's own BACK. */
#define HUB_BACK_W_ROUND 116

/** Raise the shared header's BACK label to the 27 px round floor (it ships at
 *  lv_font_montserrat_24) and widen the button to HUB_BACK_W_ROUND. Called by
 *  every round fit pass that keeps a header, including the WiFi ones in
 *  settings_wifi_round.c. */
void settings_hub_round_header_font(lv_obj_t *header);

/** Raise every label under @p cont, at any depth, still using an under-floor
 *  Montserrat face to lv_font_montserrat_28 (addendum section 5). Compares font
 *  pointers, not line heights. Shared with settings_wifi_round.c. */
void settings_hub_round_raise_small_labels(lv_obj_t *cont);

/* ── Shared with settings_hub_landscape.c ────────────────────────────────
 * The landscape family builds its own screens. settings_hub.c still owns the
 * callbacks, the persistence and the handles below: a landscape builder writes
 * a handle, the callbacks read it. settings_hub_goto() clears them all. */

#define HUB_DANGER_COLOR      0xB02A2A
#define HUB_DANGER_TEXT_COLOR 0xE05555

extern lv_obj_t *hub_bl_slider, *hub_bl_val, *hub_tb_slider, *hub_tb_val;
extern lv_obj_t *hub_seg_mode, *hub_cycle_val;
extern lv_obj_t *hub_rotate_val, *hub_mute_val, *hub_reboot_lbl;
extern const char *hub_seg_map[];
extern int hub_pages_tab;          /* 0 MANUAL / 1 HOME PAGE / 2 CYCLE; -1 = derive */

void hub_back_cb(lv_event_t *e);
void hub_tile_theme_cb(lv_event_t *e);
void hub_tile_brightness_cb(lv_event_t *e);
void hub_tile_wifi_cb(lv_event_t *e);
void hub_tile_pages_cb(lv_event_t *e);
void hub_tile_demo_cb(lv_event_t *e);
void hub_tile_more_cb(lv_event_t *e);
void hub_bl_slider_cb(lv_event_t *e);
void hub_bl_step_cb(lv_event_t *e);       /* user_data: signed step in percent */
void hub_tb_slider_cb(lv_event_t *e);
void hub_tb_step_cb(lv_event_t *e);
void hub_pages_mode_cb(lv_event_t *e);
void hub_home_pick_row_cb(lv_event_t *e); /* user_data: page registry id */
void hub_cycle_toggle_cb(lv_event_t *e);
void hub_cycle_chip_cb(lv_event_t *e);    /* user_data: page registry id */
void hub_more_rotate_cb(lv_event_t *e);
void hub_more_mute_cb(lv_event_t *e);
void hub_more_reboot_cb(lv_event_t *e);
void hub_more_factory_cb(lv_event_t *e);
void hub_fr_cancel_cb(lv_event_t *e);
void hub_fr_confirm_cb(lv_event_t *e);

/** Current WiFi link, empty ssid = not connected. Returns the last answer
 *  while a scan runs, from the panel or the web page. The only place the
 *  settings screens ask the radio for link data. */
const wifi_ap_record_t *hub_wifi_link(void);

/** Status line of a hub tile or rail row. HUB_SCREEN_HUB stands for the demo
 *  mode entry, which has no screen of its own. */
void hub_status_text(hub_screen_t section, char *buf, size_t n);

/** Read-only values of the More screen. */
typedef enum {
    HUB_INFO_HOSTNAME = 0,
    HUB_INFO_IP,
    HUB_INFO_RSSI,
    HUB_INFO_URL,
} hub_info_t;
void hub_info_text(hub_info_t what, char *buf, size_t n);

/** True if a registry entry belongs in the Home Page and Cycle lists. */
bool home_entry_is_listed(const page_ref_entry_t *e);
bool hub_order2_contains(const uint8_t *order, uint8_t id);

/** Colours of the MANUAL / HOME PAGE / CYCLE buttonmatrix. */
void hub_style_segmented(lv_obj_t *seg);

/** Take over a factory-reset confirm: @p yes stays disabled for 3 s, and
 *  hub_fr_cancel_cb() deletes @p overlay. */
void hub_factory_confirm_arm(lv_obj_t *overlay, lv_obj_t *yes);

/* Implemented in settings_hub_landscape.c, landscape build only. */

/** Build the rail and the pane of a section other than WiFi. */
void settings_hub_landscape_build(lv_obj_t *screen, hub_screen_t which);
/** Section list on the left edge. @p which is the open screen; every WiFi
 *  screen marks the WIFI row. */
void settings_hub_landscape_rail(lv_obj_t *screen, hub_screen_t which);
/** Update the rail's status lines after a saved change. No-op without a rail. */
void settings_hub_landscape_rail_refresh(void);
/** Restyle the REBOOT row between its two taps. */
void settings_hub_landscape_reboot_armed(bool armed);
/** Factory-reset confirm over the More screen. */
void settings_hub_landscape_factory(lv_obj_t *screen);
/** Tappable card. Labels on it are siblings and let taps through. */
lv_obj_t *land_row(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb);
/** Limit a label with a fixed width to @p lines lines, dots at the end. */
void land_limit_lines(lv_obj_t *lbl, int lines);
/** Warning colour @p color, or its Red Night replacement. */
uint32_t land_danger(uint32_t color);

#ifdef __cplusplus
}
#endif
