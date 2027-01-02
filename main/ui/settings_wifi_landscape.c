/**
 * @file settings_wifi_landscape.c
 * @brief WiFi screens on the landscape (1024x600) panel: saved networks and
 *        scan next to the settings rail, password entry with the keyboard
 *        beside the field, connect result.
 *
 * Builders only. Callbacks, timers and join handling belong to settings_wifi.c
 * (contract in settings_wifi_internal.h). No radio call here. Display lock held
 * by the caller.
 */

#include "settings_wifi_internal.h"
#include "settings_hub_internal.h"
#include "ui_landscape.h"

#include "app_config.h"
#include "lv_font_warning_128.h"
#include "themes.h"
#include "ui_helpers.h"
#include "wifi_manager.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define PANE_X   320
#define PANE_W   688
#define PANE_CX  664
#define PANEL_CX 512

/* ── Shared pieces ───────────────────────────────────────────────────── */

/* Label centred on @p cy whatever its line count, cut with dots after
 * @p max_lines lines. @p x is read as in ui_land_text(). */
static lv_obj_t *text_mid(lv_obj_t *parent, const char *text, const lv_font_t *font,
                          uint32_t color, int x, int cy, int w, ui_land_align_t align,
                          int max_lines)
{
    lv_obj_t *lbl = ui_land_text(parent, text, font, color, x, 0, w, align);
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
    int lines = size.y / font->line_height;
    if (lines < 1) {
        lines = 1;
    }
    if (lines > max_lines) {
        lines = max_lines;
    }
    land_limit_lines(lbl, lines);
    lv_obj_set_y(lbl, cy - lines * font->line_height / 2);
    return lbl;
}

/* Plain filled rectangle that lets taps through. */
static lv_obj_t *fill(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

static uint32_t ok_color(void)
{
    return theme_is_red_night(current_theme) ? current_theme->hfr_color : WIFI_OK_COLOR;
}

static uint32_t bad_color(void)
{
    return land_danger(HUB_DANGER_COLOR);
}

/* ── Saved networks and scan ─────────────────────────────────────────── */

/* The three saved slots. Returns how many are in use. */
static int build_slots(lv_obj_t *screen)
{
    static const int xs[WIFI_SLOT_COUNT] = { 320, 553, 787 };
    const app_config_t *cfg = app_config_get();
    const int cur = wifi_get_current_network_index();
    const uint32_t bad = bad_color();
    int used = 0;

    ui_land_text(screen, "SAVED", &lv_font_montserrat_20, UI_THEME_COLOR(label_color),
                 PANE_X, 35, 0, LAND_L);

    for (int i = 0; i < WIFI_SLOT_COUNT; i++) {
        const int x = xs[i];
        const char *ssid = cfg->wifi_networks[i].ssid;

        if (ssid[0] == '\0') {
            ui_land_box(screen, x, 50, 221, 164, 14);
            ui_land_text(screen, "(empty slot)", &lv_font_montserrat_20,
                         UI_THEME_COLOR(label_color), x + 13, 139, 0, LAND_L);
            continue;
        }
        used++;

        lv_obj_t *card = land_row(screen, x, 50, 221, 164, NULL);
        lv_obj_add_event_cb(card, wifi_saved_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        int name_x = x + 13;
        if (i == cur) {
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(ok_color()), 0);
            fill(screen, x + 14, 89, 16, 16, LV_RADIUS_CIRCLE, ok_color());
            name_x = x + 40;
        }
        text_mid(screen, ssid, &lv_font_montserrat_20, UI_THEME_COLOR(text_color),
                 name_x, 97, x + 208 - name_x, LAND_L, 3);

        /* Next to the card, not in it: a tap here does not switch networks.
         * wifi_forget_cb() sets the checked state between the two taps. */
        lv_obj_t *forget = ui_land_button(screen, "FORGET", &lv_font_montserrat_22,
                                          x + 13, 141, 195, 64,
                                          wifi_forget_cb, (void *)(intptr_t)i);
        lv_obj_set_style_bg_color(forget, ui_land_tint(bad, 40), LV_STATE_CHECKED);
        lv_obj_set_style_border_color(forget, lv_color_hex(bad), LV_STATE_CHECKED);
        lv_obj_set_style_border_width(forget, 3, LV_STATE_CHECKED);
    }
    return used;
}

/* Padlock in a 26 x 26 box: LVGL's symbol font has none. */
static void draw_padlock(lv_obj_t *parent, int x, int y)
{
    const uint32_t color = app_config_apply_brightness(UI_THEME_COLOR(label_color),
                                                       app_config_get()->color_brightness);
    fill(parent, x + 6, y + 12, 14, 10, 2, color);

    lv_obj_t *ring = lv_arc_create(parent);
    lv_obj_remove_style_all(ring);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(ring, x + 7, y + 6);
    lv_obj_set_size(ring, 12, 12);
    lv_arc_set_bg_angles(ring, 180, 360);
    lv_obj_set_style_arc_width(ring, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring, lv_color_hex(color), LV_PART_MAIN);
}

static void build_network_list(lv_obj_t *screen)
{
    static const int bar_h[4] = { 10, 16, 22, 28 };
    uint8_t shown[WIFI_SCAN_MAX];
    int n = 0;

    wifi_scan_count = wifi_join_get_scan_results(wifi_scan_list, WIFI_SCAN_MAX);
    for (int i = 0; i < wifi_scan_count; i++) {
        /* A longer name cannot be saved, so it is not offered. */
        if (strlen(wifi_scan_list[i].ssid) <= 31) {
            shown[n] = (uint8_t)i;
            n++;
        }
    }
    if (n == 0) {
        ui_land_text(screen, "No networks found", &lv_font_montserrat_28,
                     UI_THEME_COLOR(label_color), PANE_CX, 450, PANE_W, LAND_C);
        return;
    }

    lv_obj_t *list = lv_obj_create(screen);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, PANE_X, 298);
    lv_obj_set_size(list, PANE_W, 286);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    /* Left column first, so the strongest networks read top to bottom. */
    const int rows = n > 8 ? (n + 1) / 2 : 4;
    for (int i = 0; i < n; i++) {
        const wifi_join_ap_t *ap = &wifi_scan_list[shown[i]];
        const ui_land_rect_t c = ui_land_grid_cell((i % rows) * 2 + i / rows, 2,
                                                   0, 0, 338, 66, 12, 8);
        lv_obj_t *row = land_row(list, c.x, c.y, c.w, c.h, NULL);
        lv_obj_add_event_cb(row, wifi_scan_row_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)shown[i]);

        text_mid(list, ap->ssid, &lv_font_montserrat_18, UI_THEME_COLOR(text_color),
                 c.x + 13, c.y + 33, 225, LAND_L, 2);

        const int level = wifi_rssi_level(ap->rssi);
        for (int b = 0; b < 4 && current_theme; b++) {
            fill(list, c.x + 248 + 11 * b, c.y + 47 - bar_h[b], 8, bar_h[b], 2,
                 b < level ? current_theme->progress_color : current_theme->bento_border);
        }
        if (ap->secured) {
            draw_padlock(list, c.x + 299, c.y + 20);
        }
    }
}

static void build_networks(lv_obj_t *screen, hub_screen_t which)
{
    /* Before the rail: a scan started here must be known when the rail decides
     * whether it may ask the radio. */
    wifi_join_state_t st = WIFI_JOIN_IDLE;
    if (which == HUB_SCREEN_WIFI_SCAN) {
        st = wifi_scan_begin();
    } else {
        wifi_home_begin();
    }

    settings_hub_landscape_rail(screen, which);
    const int used = build_slots(screen);

    if (which != HUB_SCREEN_WIFI_SCAN) {
        const bool full = used >= WIFI_SLOT_COUNT;
        lv_obj_t *add = ui_land_button(screen, LV_SYMBOL_PLUS "  ADD NETWORK",
                                       &lv_font_montserrat_28, 454, full ? 324 : 348, 420, 112,
                                       wifi_add_cb, NULL);
        if (full) {
            lv_obj_add_state(add, LV_STATE_DISABLED);
            ui_land_text(screen, "All 3 slots full - forget one first", &lv_font_montserrat_20,
                         UI_THEME_COLOR(label_color), PANE_CX, 478, PANE_W, LAND_C);
        }
        return;
    }

    ui_land_text(screen, "CHOOSE NETWORK", &lv_font_montserrat_20, UI_THEME_COLOR(label_color),
                 PANE_X, 263, 0, LAND_L);
    ui_land_button(screen, "Hidden network...", &lv_font_montserrat_20, 651, 224, 220, 64,
                   wifi_hidden_row_cb, NULL);
    ui_land_button(screen, "RESCAN", &lv_font_montserrat_20, 883, 224, 125, 64,
                   wifi_rescan_cb, NULL);

    if (st == WIFI_JOIN_SCANNING) {
        lv_obj_t *spinner = wifi_make_spinner(screen);
        lv_obj_set_pos(spinner, 612, 359);
        lv_obj_set_size(spinner, 104, 104);
        ui_land_text(screen, "Scanning...", &lv_font_montserrat_32, UI_THEME_COLOR(text_color),
                     PANE_CX, 515, PANE_W, LAND_C);
    } else if (st == WIFI_JOIN_SCAN_FAILED) {
        text_mid(screen, LV_SYMBOL_WARNING, &lv_font_montserrat_48, bad_color(),
                 PANE_CX, 362, 100, LAND_C, 1);
        ui_land_text(screen, "Scan failed", &lv_font_montserrat_32, UI_THEME_COLOR(text_color),
                     PANE_CX, 450, PANE_W, LAND_C);
        ui_land_button(screen, "RETRY", &lv_font_montserrat_26, 544, 472, 240, 84,
                       wifi_rescan_cb, NULL);
    } else {
        build_network_list(screen);
    }
}

/* ── Password entry ──────────────────────────────────────────────────── */

/* LVGL keeps pointers to these maps for good, so they are static. Its key
 * handler matches on the key texts: ABC, abc, 1# and the symbols stay as they
 * are. K = character key, C = control key (drawn in the checked look), M = mode
 * key or OK (acts on release, no repeat). */
#define K(w) ((lv_buttonmatrix_ctrl_t)(w))
#define C(w) ((lv_buttonmatrix_ctrl_t)(LV_BUTTONMATRIX_CTRL_CHECKED | (w)))
#define M(w) ((lv_buttonmatrix_ctrl_t)(LV_KEYBOARD_CTRL_BUTTON_FLAGS | (w)))
#define KEYS10(w) K(w), K(w), K(w), K(w), K(w), K(w), K(w), K(w), K(w), K(w)
#define KEYS9(w)  K(w), K(w), K(w), K(w), K(w), K(w), K(w), K(w), K(w)

static const char * const s_map_lower[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_BACKSPACE, "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "-", "\n",
    "1#", "_", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const char * const s_map_upper[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "-", "\n",
    "1#", "_", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const lv_buttonmatrix_ctrl_t s_ctrl_letters[] = {
    KEYS10(1),
    KEYS10(1),
    KEYS9(1), C(1),
    M(9), KEYS9(7),
    M(5), K(4), C(4), K(15), C(4), M(6)
};

/* With "_", "`" and "~" in the last row: every punctuation character a
 * password can hold. */
static const char * const s_map_symbols[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "\n",
    "-", "+", "=", "/", "\\", ":", ";", "\"", "|", LV_SYMBOL_BACKSPACE, "\n",
    "'", ",", ".", "?", "<", ">", "[", "]", "{", "}", "\n",
    "abc", "_", "`", "~", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const lv_buttonmatrix_ctrl_t s_ctrl_symbols[] = {
    KEYS10(1),
    KEYS10(1),
    KEYS9(1), C(1),
    KEYS10(1),
    M(5), K(4), K(4), K(4), C(4), K(7), C(4), M(6)
};

/* LVGL reads one control entry per key: the map minus 4 line breaks and the end. */
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
_Static_assert(COUNT(s_ctrl_letters) == COUNT(s_map_lower) - 5, "lower-case keys");
_Static_assert(COUNT(s_ctrl_letters) == COUNT(s_map_upper) - 5, "upper-case keys");
_Static_assert(COUNT(s_ctrl_symbols) == COUNT(s_map_symbols) - 5, "symbol keys");

static void build_keyboard(lv_obj_t *screen)
{
    lv_obj_t *kb = lv_keyboard_create(screen);
    lv_obj_remove_style_all(kb);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, s_map_lower, s_ctrl_letters);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, s_map_upper, s_ctrl_letters);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, s_map_symbols, s_ctrl_symbols);
    lv_obj_align(kb, LV_ALIGN_TOP_LEFT, 292, 16);
    lv_obj_set_size(kb, 718, 568);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_pad_row(kb, 8, 0);

    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 1, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_32, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_22, LV_PART_ITEMS | LV_STATE_CHECKED);
    if (current_theme) {
        const int gb = app_config_get()->color_brightness;
        lv_obj_set_style_bg_color(kb, lv_color_hex(current_theme->bento_bg), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(kb, lv_color_hex(current_theme->bento_border),
                                  LV_PART_ITEMS | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(kb,
            lv_color_hex(app_config_apply_brightness(current_theme->progress_color, gb)),
            LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_set_style_border_color(kb, lv_color_hex(current_theme->bento_border),
                                      LV_PART_ITEMS);
        lv_obj_set_style_text_color(kb,
            lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)),
            LV_PART_ITEMS);
    }
    lv_obj_add_event_cb(kb, wifi_kb_ready_cb, LV_EVENT_READY, NULL);
    wifi_kb_obj = kb;
}

static lv_obj_t *build_field(lv_obj_t *screen, const char *placeholder, uint32_t max_len,
                             int y, int h)
{
    lv_obj_t *ta = wifi_make_ta(screen, placeholder, h, max_len, true);
    lv_obj_set_pos(ta, 14, y);
    lv_obj_set_width(ta, 264);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_22, LV_PART_TEXTAREA_PLACEHOLDER);
    /* Text stays 17 px from the edge while the border grows from 1 to 3 px. */
    lv_obj_set_style_pad_all(ta, 16, 0);
    lv_obj_set_style_pad_all(ta, 14, LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 3, LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 3, LV_PART_CURSOR | LV_STATE_FOCUSED);
    if (current_theme) {
        lv_obj_set_style_border_color(ta, lv_color_hex(current_theme->progress_color),
                                      LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(ta, lv_color_hex(current_theme->text_color),
                                      LV_PART_CURSOR | LV_STATE_FOCUSED);
        lv_obj_set_style_text_color(ta, lv_color_hex(current_theme->label_color),
                                    LV_PART_TEXTAREA_PLACEHOLDER);
    }
    return ta;
}

void settings_wifi_landscape_gate(bool enabled)
{
    ui_land_set_selected(wifi_connect_obj, enabled);
    lv_label_set_text(lv_obj_get_child(wifi_connect_obj, 0),
                      wifi_wrong_password && !enabled ? "TRY AGAIN" : "CONNECT");
}

static void build_password(lv_obj_t *screen)
{
    const bool hidden = wifi_cand_ssid[0] == '\0';
    int pw_y = 162;
    int pw_h = 238;

    wifi_hidden_variant = hidden;
    ui_land_button(screen, LV_SYMBOL_LEFT " BACK", &lv_font_montserrat_24, 14, 16, 264, 64,
                   hub_back_cb, NULL);
    lv_obj_t *name = ui_land_text(screen, hidden ? "HIDDEN NETWORK" : wifi_cand_ssid,
                                  &lv_font_montserrat_24, UI_THEME_COLOR(header_text_color),
                                  14, 114, 264, LAND_L);
    land_limit_lines(name, hidden ? 1 : 2);

    if (hidden) {
        /* 31 characters: what a saved slot holds. */
        wifi_ssid_ta = build_field(screen, "Network name", 31, 133, 130);
        pw_y = 274;
        pw_h = 126;
    } else if (wifi_wrong_password) {
        text_mid(screen, LV_SYMBOL_WARNING, &lv_font_montserrat_28, bad_color(),
                 30, 178, 36, LAND_C, 1);
        ui_land_text(screen, "Wrong password", &lv_font_montserrat_24, bad_color(),
                     56, 185, 0, LAND_L);
        pw_y = 206;
        pw_h = 194;
    }

    wifi_pw_ta = build_field(screen, "Password", 63, pw_y, pw_h);
    lv_textarea_set_password_mode(wifi_pw_ta, true);
    lv_obj_set_style_text_font(wifi_pw_ta, &lv_font_montserrat_40, 0);   /* large dots */

    lv_obj_t *eye = ui_land_button(screen, LV_SYMBOL_EYE_OPEN, &lv_font_montserrat_36,
                                   14, 412, 264, 64, wifi_eye_cb, NULL);
    lv_obj_remove_flag(eye, LV_OBJ_FLAG_CLICK_FOCUSABLE);   /* the field keeps its cursor */
    wifi_eye_lbl = lv_obj_get_child(eye, 0);

    wifi_connect_obj = ui_land_button(screen, "CONNECT", &lv_font_montserrat_24,
                                      14, 488, 264, 96, wifi_connect_btn_cb, NULL);
    wifi_connect_gate_update();

    build_keyboard(screen);
    lv_keyboard_set_textarea(wifi_kb_obj, hidden ? wifi_ssid_ta : wifi_pw_ta);
}

/* ── Connect result ──────────────────────────────────────────────────── */

static void build_connect(lv_obj_t *screen)
{
    const wifi_join_state_t st = wifi_join_get_state();
    char buf[64];

    if (st == WIFI_JOIN_CONNECTING || st == WIFI_JOIN_REJOINING) {
        lv_obj_t *spinner = wifi_make_spinner(screen);
        lv_obj_set_pos(spinner, 460, 123);
        lv_obj_set_size(spinner, 104, 104);
        if (st == WIFI_JOIN_CONNECTING) {
            snprintf(buf, sizeof(buf), "Connecting to\n%.32s...", wifi_cand_ssid);
        } else {
            snprintf(buf, sizeof(buf), "Restoring previous network...");
        }
        lv_obj_t *lbl = ui_land_text(screen, buf, &lv_font_montserrat_36,
                                     UI_THEME_COLOR(text_color), PANEL_CX, 293, 700, LAND_C);
        lv_obj_set_style_text_line_space(lbl, 8, 0);
        lv_obj_set_height(lbl, 2 * lv_font_montserrat_36.line_height + 8);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        ui_land_button(screen, "BACK", &lv_font_montserrat_28, 362, 381, 300, 96,
                       wifi_cancel_cb, NULL);
        return;
    }

    if (st == WIFI_JOIN_SUCCESS) {
        static const lv_point_precise_t check[] = { { 468, 256 }, { 496, 284 }, { 556, 222 } };
        lv_obj_t *line = lv_line_create(screen);
        lv_line_set_points(line, check, 3);
        lv_obj_set_style_line_width(line, 15, 0);
        lv_obj_set_style_line_rounded(line, true, 0);
        lv_obj_set_style_line_color(line, lv_color_hex(ok_color()), 0);
        snprintf(buf, sizeof(buf), "Connected, %d dBm", (int)wifi_join_success_rssi());
        ui_land_text(screen, buf, &lv_font_montserrat_48, UI_THEME_COLOR(text_color),
                     PANEL_CX, 411, 960, LAND_C);
        wifi_result_timer_start();
        return;
    }

    /* A refused password normally never gets here: wifi_ui_notify() returns to
     * the password screen. */
    text_mid(screen, WARNING_GLYPH, &lv_font_warning_128, bad_color(),
             PANEL_CX, 168, 160, LAND_C, 1);
    ui_land_text(screen, "Could not connect", &lv_font_montserrat_44, UI_THEME_COLOR(text_color),
                 PANEL_CX, 296, 960, LAND_C);
    ui_land_text(screen, "Your previous network was restored", &lv_font_montserrat_26,
                 UI_THEME_COLOR(label_color), PANEL_CX, 356, 960, LAND_C);
    ui_land_button(screen, "BACK", &lv_font_montserrat_28, 200, 391, 300, 96,
                   wifi_result_back_cb, NULL);
    ui_land_button(screen, "TRY AGAIN", &lv_font_montserrat_28, 524, 391, 300, 96,
                   wifi_try_again_cb, NULL);
}

/* ── Dispatch ────────────────────────────────────────────────────────── */

void settings_wifi_landscape_build(lv_obj_t *screen, hub_screen_t which)
{
    /* Set by wifi_ui_notify() right before the password screen opens. Every
     * other way on (connect, BACK, another network) passes one of these. */
    if (which != HUB_SCREEN_WIFI_PASSWORD) {
        wifi_wrong_password = false;
    }

    switch (which) {
    case HUB_SCREEN_WIFI_PASSWORD:
        build_password(screen);
        break;
    case HUB_SCREEN_WIFI_CONNECT:
        build_connect(screen);
        break;
    default:
        build_networks(screen, which);
        break;
    }
}
