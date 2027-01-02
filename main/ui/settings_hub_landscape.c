/**
 * @file settings_hub_landscape.c
 * @brief On-device settings on the landscape (1024x600) panel: a section list
 *        on the left edge (the rail) and one pane next to it.
 *
 * Builders only. Callbacks, persistence and the widget handles the callbacks
 * read belong to settings_hub.c (contract in settings_hub_internal.h). Every
 * pane is rebuilt by settings_hub_goto(), theme changes included, so colours
 * are read once at creation. Display lock held by the caller.
 */

#include "settings_hub_internal.h"
#include "ui_landscape.h"

#include "app_config.h"
#include "ota_github.h"        /* firmware version */
#include "page_registry.h"
#include "screen_geom.h"
#include "themes.h"
#include "ui_helpers.h"

#include <stdio.h>

LV_FONT_DECLARE(lv_font_montserrat_64);

#define PANE_X   320
#define PANE_W   688
#define PANE_CX  664

/* ── Shared pieces ───────────────────────────────────────────────────── */

/* Tappable card. Its labels are siblings, not children: LVGL shifts children
 * by the border width, which changes with the selected look. Labels let taps
 * through. */
lv_obj_t *land_row(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *row = ui_land_box(parent, x, y, w, h, 14);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    if (current_theme) {
        lv_obj_set_style_bg_color(row, lv_color_hex(current_theme->bento_border),
                                  LV_STATE_PRESSED);
    }
    if (cb) {
        lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, NULL);
    }
    return row;
}

/* Limit a label with a fixed width to @p lines lines, dots at the end. */
void land_limit_lines(lv_obj_t *lbl, int lines)
{
    const lv_font_t *font = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    lv_obj_set_height(lbl, lines * font->line_height);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
}

/* Warning colours have no theme field. Red Night uses its text red. */
uint32_t land_danger(uint32_t color)
{
    return theme_is_red_night(current_theme) ? current_theme->text_color : color;
}

/* ── Rail ────────────────────────────────────────────────────────────── */

typedef struct {
    const char   *name;
    hub_screen_t  section;     /* HUB_SCREEN_HUB = demo mode, no screen */
    lv_event_cb_t cb;
} rail_row_t;

static const rail_row_t s_rail_rows[] = {
    { "THEME",      HUB_SCREEN_THEME,      hub_tile_theme_cb },
    { "BRIGHTNESS", HUB_SCREEN_BRIGHTNESS, hub_tile_brightness_cb },
    { "WIFI",       HUB_SCREEN_WIFI_HOME,  hub_tile_wifi_cb },
    { "PAGES",      HUB_SCREEN_PAGES,      hub_tile_pages_cb },
    { "DEMO MODE",  HUB_SCREEN_HUB,        hub_tile_demo_cb },
    { "MORE",       HUB_SCREEN_MORE,       hub_tile_more_cb },
};
#define RAIL_ROWS ((int)(sizeof(s_rail_rows) / sizeof(s_rail_rows[0])))

static lv_obj_t *s_rail_status[RAIL_ROWS];

static void rail_delete_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    for (int i = 0; i < RAIL_ROWS; i++) {
        s_rail_status[i] = NULL;
    }
}

void settings_hub_landscape_rail(lv_obj_t *screen, hub_screen_t which)
{
    const bool demo = app_config_get()->demo_mode;
    char buf[64];

    if (which == HUB_SCREEN_WIFI_SCAN || which == HUB_SCREEN_WIFI_PASSWORD ||
        which == HUB_SCREEN_WIFI_CONNECT) {
        which = HUB_SCREEN_WIFI_HOME;
    }

    lv_obj_t *rail = lv_obj_create(screen);
    lv_obj_remove_style_all(rail);
    lv_obj_remove_flag(rail, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(rail, 0, 0);
    lv_obj_set_size(rail, 312, screen_h());
    lv_obj_add_event_cb(rail, rail_delete_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *back = ui_land_button(rail, LV_SYMBOL_LEFT " SETTINGS", &lv_font_montserrat_24,
                                    16, 16, 288, 64, hub_back_cb, NULL);
    lv_obj_align(lv_obj_get_child(back, 0), LV_ALIGN_LEFT_MID, 14, 0);
    if (demo && current_theme) {
        lv_obj_set_style_outline_width(back, 5, 0);
        lv_obj_set_style_outline_color(back, lv_color_hex(current_theme->progress_color), 0);
        lv_obj_set_style_outline_opa(back, LV_OPA_COVER, 0);
    }

    for (int i = 0; i < RAIL_ROWS; i++) {
        const rail_row_t *r = &s_rail_rows[i];
        const int y = 88 + 84 * i;
        const bool is_demo = r->section == HUB_SCREEN_HUB;
        const bool is_wifi = r->section == HUB_SCREEN_WIFI_HOME;
        const bool on = is_demo ? demo : r->section == which;
        const uint32_t dim = on ? UI_THEME_COLOR(text_color) : UI_THEME_COLOR(label_color);

        lv_obj_t *row = land_row(rail, 16, y, 288, 76, r->cb);
        ui_land_set_selected(row, on);

        ui_land_text(rail, is_demo && demo ? "DEMO MODE ON" : r->name, &lv_font_montserrat_22,
                     UI_THEME_COLOR(text_color), 31, y + (is_wifi ? 25 : 35), 0, LAND_L);

        const wifi_ap_record_t *link = is_wifi ? hub_wifi_link() : NULL;
        const bool up = link && link->ssid[0] != '\0';
        if (is_wifi) {
            snprintf(buf, sizeof(buf), "%.32s", up ? (const char *)link->ssid : "Not connected");
        } else {
            hub_status_text(r->section, buf, sizeof(buf));
        }
        s_rail_status[i] = ui_land_text(rail, buf, &lv_font_montserrat_16, dim,
                                        31, y + (is_wifi ? 48 : 57), 258, LAND_L);
        land_limit_lines(s_rail_status[i], is_wifi ? 2 : 1);   /* long network names wrap */

        if (up) {
            snprintf(buf, sizeof(buf), "%d dBm", (int)link->rssi);
            ui_land_text(rail, buf, &lv_font_montserrat_16, dim, 289, y + 25, 120, LAND_R);
        }
    }
}

void settings_hub_landscape_rail_refresh(void)
{
    char buf[64];
    for (int i = 0; i < RAIL_ROWS; i++) {
        /* WIFI follows the radio, not a setting saved here. */
        if (s_rail_status[i] && s_rail_rows[i].section != HUB_SCREEN_WIFI_HOME) {
            hub_status_text(s_rail_rows[i].section, buf, sizeof(buf));
            lv_label_set_text(s_rail_status[i], buf);
        }
    }
}

/* ── Theme ───────────────────────────────────────────────────────────── */

static void build_theme(lv_obj_t *screen)
{
    static const int cols[3] = { 320, 553, 787 };
    static const int rows[3] = { 16, 209, 403 };
    int count = themes_get_count();
    if (count > 9) {
        count = 9;   /* the pane holds the frozen 9 themes */
    }
    const int active = app_config_get()->theme_index;
    /* While Red Night is on, every card is drawn in red shades only. */
    const bool red_only = theme_is_red_night(themes_get(active));

    for (int i = 0; i < count; i++) {
        lv_obj_t *card = settings_hub_make_theme_card(screen, i, active, red_only, 221, 181);
        lv_obj_set_pos(card, cols[i % 3], rows[i / 3]);
    }
}

/* ── Brightness ──────────────────────────────────────────────────────── */

static void bright_row(lv_obj_t *screen, const char *name, int value, int y, int name_b,
                       int btn_y, int val_b, int slider_y, lv_obj_t **out_slider,
                       lv_obj_t **out_val, lv_event_cb_t slider_cb, lv_event_cb_t step_cb)
{
    if (value < 5) {
        value = 5;
    }
    ui_land_box(screen, PANE_X, y, PANE_W, 257, 24);
    ui_land_text(screen, name, &lv_font_montserrat_34, UI_THEME_COLOR(text_color),
                 349, name_b, 0, LAND_L);
    ui_land_button(screen, LV_SYMBOL_MINUS, &lv_font_montserrat_36, 563, btn_y, 104, 84,
                   step_cb, (void *)(intptr_t)-5);
    ui_land_button(screen, LV_SYMBOL_PLUS, &lv_font_montserrat_36, 875, btn_y, 104, 84,
                   step_cb, (void *)(intptr_t)5);

    lv_obj_t *val = ui_land_text(screen, NULL, &lv_font_montserrat_64,
                                 UI_THEME_COLOR(header_text_color), 771, val_b, 200, LAND_C);
    lv_label_set_text_fmt(val, "%d%%", value);

    lv_obj_t *slider = lv_slider_create(screen);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, 383, slider_y);
    lv_obj_set_size(slider, 562, 26);
    lv_slider_set_range(slider, 5, 100);   /* never fully dark */
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_style_radius(slider, 13, LV_PART_MAIN);
    lv_obj_set_style_radius(slider, 13, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 22, LV_PART_KNOB);   /* 26 + 2 x 22 = 70 px knob */
    lv_obj_set_ext_click_area(slider, 35);                /* the knob overhangs the track */
    if (current_theme) {
        /* Undimmed: the TEXT slider must stay visible at its own low end. */
        const lv_color_t accent = lv_color_hex(current_theme->progress_color);
        lv_obj_set_style_bg_color(slider, lv_color_hex(current_theme->bento_border), LV_PART_MAIN);
        lv_obj_set_style_bg_color(slider, accent, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(slider, accent, LV_PART_KNOB);
        lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    }
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_RELEASED, NULL);

    *out_slider = slider;
    *out_val = val;
}

static void build_brightness(lv_obj_t *screen)
{
    const app_config_t *cfg = app_config_get();

    bright_row(screen, "SCREEN", cfg->brightness, 16, 114, 60, 123, 203,
               &hub_bl_slider, &hub_bl_val, hub_bl_slider_cb, hub_bl_step_cb);
    bright_row(screen, "TEXT", cfg->color_brightness, 287, 385, 332, 395, 474,
               &hub_tb_slider, &hub_tb_val, hub_tb_slider_cb, hub_tb_step_cb);
    ui_land_text(screen, "Live preview: the panel shows the change as you drag",
                 &lv_font_montserrat_20, UI_THEME_COLOR(label_color),
                 PANE_CX, 579, PANE_W, LAND_C);
}

/* ── Pages ───────────────────────────────────────────────────────────── */

/* Home Page in use. An unset choice (-1) means Summary. */
static const page_ref_entry_t *home_entry(void)
{
    const page_ref_entry_t *pe =
        page_ref_by_id((page_ref_t)app_config_get()->active_page_override);
    return pe ? pe : page_ref_by_id(PAGE_REF_SUMMARY);
}

static bool chip_is_home(page_ref_t id)
{
    const page_ref_entry_t *pe = home_entry();
    return pe && pe->id == id;
}

static bool chip_is_cycled(page_ref_t id)
{
    return hub_order2_contains(app_config_get()->auto_rotate_order2, id);
}

/* One chip per listed page. @p checkable: a tap flips the chip and sends
 * VALUE_CHANGED; otherwise it sends CLICKED and the callback rebuilds. */
static void page_chips(lv_obj_t *screen, bool (*chosen)(page_ref_t id),
                       lv_event_cb_t cb, bool checkable)
{
    lv_obj_t *grid = lv_obj_create(screen);
    lv_obj_remove_style_all(grid);
    lv_obj_set_pos(grid, PANE_X, 189);
    lv_obj_set_size(grid, PANE_W, 352);   /* five rows */
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);

    int n = 0;
    const int count = page_ref_count();
    for (int i = 0; i < count; i++) {
        const page_ref_entry_t *pe = page_ref_get(i);
        if (!home_entry_is_listed(pe)) {
            continue;
        }
        const ui_land_rect_t c = ui_land_grid_cell(n, 4, 0, 0, 166, 64, 8, 8);
        lv_obj_t *chip = land_row(grid, c.x, c.y, c.w, c.h, NULL);
        lv_obj_set_style_radius(chip, 12, 0);
        /* Install the selected look on every chip, so that a tap can show it. */
        ui_land_set_selected(chip, true);
        ui_land_set_selected(chip, chosen(pe->id));
        if (checkable) {
            lv_obj_add_flag(chip, LV_OBJ_FLAG_CHECKABLE);
        }
        lv_obj_add_event_cb(chip, cb, checkable ? LV_EVENT_VALUE_CHANGED : LV_EVENT_CLICKED,
                            (void *)(intptr_t)pe->id);

        lv_obj_t *lbl = ui_label(chip, pe->label, &lv_font_montserrat_18,
                                 UI_THEME_COLOR(text_color));
        lv_obj_set_width(lbl, 156);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(lbl);
        n++;
    }
    if (n > 20) {
        lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    }
}

static lv_obj_t *pages_value_row(lv_obj_t *screen, const char *name, const char *value,
                                 lv_event_cb_t cb)
{
    if (cb) {
        land_row(screen, PANE_X, 108, PANE_W, 64, cb);
    } else {
        ui_land_box(screen, PANE_X, 108, PANE_W, 64, 14);
    }
    ui_land_text(screen, name, &lv_font_montserrat_26, UI_THEME_COLOR(text_color),
                 341, 148, 0, LAND_L);
    return ui_land_text(screen, value, &lv_font_montserrat_26, UI_THEME_COLOR(label_color),
                        987, 148, 420, LAND_R);
}

static void build_pages(lv_obj_t *screen)
{
    const app_config_t *cfg = app_config_get();

    if (hub_pages_tab < 0 || hub_pages_tab > 2) {
        hub_pages_tab = cfg->auto_rotate_enabled ? 2 : 1;
    }

    hub_seg_mode = lv_buttonmatrix_create(screen);
    lv_buttonmatrix_set_map(hub_seg_mode, hub_seg_map);
    lv_obj_set_pos(hub_seg_mode, PANE_X, 16);
    lv_obj_set_size(hub_seg_mode, PANE_W, 74);
    /* Never focused: the focused style would outrank the checked one. */
    lv_obj_remove_flag(hub_seg_mode, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    hub_style_segmented(hub_seg_mode);
    lv_obj_add_event_cb(hub_seg_mode, hub_pages_mode_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_buttonmatrix_set_button_ctrl(hub_seg_mode, (uint32_t)hub_pages_tab,
                                    LV_BUTTONMATRIX_CTRL_CHECKED);

    const char *hint;
    if (hub_pages_tab == 0) {
        lv_obj_t *info = ui_land_text(screen,
                                      "Pages change only when you swipe or use the button.",
                                      &lv_font_montserrat_32, UI_THEME_COLOR(text_color),
                                      PANE_CX, 327, 540, LAND_C);
        lv_obj_set_style_text_line_space(info, 8, 0);
        return;
    }
    if (hub_pages_tab == 1) {
        const page_ref_entry_t *pe = home_entry();
        pages_value_row(screen, "HOME PAGE", pe ? pe->label : "Summary", NULL);
        page_chips(screen, chip_is_home, hub_home_pick_row_cb, false);
        hint = "Tap to choose the page shown by default.";
    } else {
        hub_cycle_val = pages_value_row(screen, "CYCLE PAGES",
                                        cfg->auto_rotate_enabled ? "ON" : "OFF",
                                        hub_cycle_toggle_cb);
        page_chips(screen, chip_is_cycled, hub_cycle_chip_cb, true);
        hint = "Order and speed: web UI";
    }
    ui_land_text(screen, hint, &lv_font_montserrat_20, UI_THEME_COLOR(label_color),
                 PANE_X, 579, 0, LAND_L);
}

/* ── More ────────────────────────────────────────────────────────────── */

#define ACTION_W 338
#define ACTION_H 112

/* Valid while hub_reboot_lbl is: built and deleted with the same screen. */
static lv_obj_t *s_reboot_row  = NULL;
static lv_obj_t *s_reboot_name = NULL;

/* Value line under an action row's name. */
static lv_obj_t *action_value(lv_obj_t *screen, int x, int y, const char *text, uint32_t color)
{
    return ui_land_text(screen, text, &lv_font_montserrat_22, color,
                        x + 21, y + 81, ACTION_W - 42, LAND_L);
}

void settings_hub_landscape_reboot_armed(bool armed)
{
    if (!hub_reboot_lbl) {
        return;
    }
    ui_land_set_selected(s_reboot_row, armed);
    ui_land_text_place(s_reboot_name, PANE_X + 21, 140 + (armed ? 49 : 65), 0, LAND_L);
}

static void info_item(lv_obj_t *screen, const char *key, const char *value, int x, int baseline)
{
    ui_land_text(screen, key, &lv_font_montserrat_18, UI_THEME_COLOR(label_color),
                 x, baseline, 0, LAND_L);
    lv_obj_t *val = ui_land_text(screen, value, &lv_font_montserrat_22,
                                 UI_THEME_COLOR(text_color), x, baseline + 27, 311, LAND_L);
    land_limit_lines(val, 2);   /* long names and version tags wrap once */
}

static void build_more(lv_obj_t *screen)
{
    const app_config_t *cfg = app_config_get();
    const uint32_t text = UI_THEME_COLOR(text_color);
    const uint32_t label = UI_THEME_COLOR(label_color);
    const int xl = PANE_X, xr = 670, y1 = 16, y2 = 140;
    char buf[64];

    land_row(screen, xl, y1, ACTION_W, ACTION_H, hub_more_rotate_cb);
    ui_land_text(screen, "ROTATE SCREEN", &lv_font_montserrat_24, text,
                 xl + 21, y1 + 49, 0, LAND_L);
    snprintf(buf, sizeof(buf), "%d\xc2\xb0",
             screen_rotation_normalize(cfg->screen_rotation) * 90);
    hub_rotate_val = action_value(screen, xl, y1, buf, label);

    land_row(screen, xr, y1, ACTION_W, ACTION_H, hub_more_mute_cb);
    ui_land_text(screen, "MUTE ALL SOUNDS", &lv_font_montserrat_24, text,
                 xr + 21, y1 + 49, 0, LAND_L);
    hub_mute_val = action_value(screen, xr, y1, cfg->audio_muted ? "ON" : "OFF", label);

    s_reboot_row = land_row(screen, xl, y2, ACTION_W, ACTION_H, hub_more_reboot_cb);
    s_reboot_name = ui_land_text(screen, "REBOOT", &lv_font_montserrat_24, text,
                                 xl + 21, y2 + 65, 0, LAND_L);
    hub_reboot_lbl = action_value(screen, xl, y2, "", text);

    land_row(screen, xr, y2, ACTION_W, ACTION_H, hub_more_factory_cb);
    ui_land_text(screen, "FACTORY RESET", &lv_font_montserrat_24,
                 land_danger(HUB_DANGER_TEXT_COLOR), xr + 21, y2 + 65, 0, LAND_L);

    ui_land_box(screen, PANE_X, 280, PANE_W, 227, 24);
    hub_info_text(HUB_INFO_HOSTNAME, buf, sizeof(buf));
    info_item(screen, "HOSTNAME", buf, 343, 328);
    info_item(screen, "VERSION", ota_github_get_current_version(), 674, 328);
    hub_info_text(HUB_INFO_IP, buf, sizeof(buf));
    info_item(screen, "IP", buf, 343, 441);
    hub_info_text(HUB_INFO_RSSI, buf, sizeof(buf));
    info_item(screen, "WIFI RSSI", buf, 674, 441);

    ui_land_text(screen, "Everything else:", &lv_font_montserrat_20, label,
                 324, 541, 0, LAND_L);
    hub_info_text(HUB_INFO_URL, buf, sizeof(buf));
    lv_obj_t *url = ui_land_text(screen, buf, &lv_font_montserrat_24,
                                 UI_THEME_COLOR(header_text_color), 324, 574, 684, LAND_L);
    land_limit_lines(url, 1);
}

/* ── Factory reset ───────────────────────────────────────────────────── */

void settings_hub_landscape_factory(lv_obj_t *screen)
{
    const lv_color_t bg = lv_color_hex(current_theme ? current_theme->bg_main : 0x000000);
    const uint32_t bad = land_danger(HUB_DANGER_COLOR);

    /* Covers the whole screen and takes every tap, so neither the rail nor the
     * rows below react. Deleting it brings both back. */
    lv_obj_t *overlay = lv_obj_create(screen);
    lv_obj_remove_style_all(overlay);
    lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_size(overlay, screen_w(), screen_h());

    /* The rail shows through at 35 percent, the More pane not at all. */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *shade = lv_obj_create(overlay);
        lv_obj_remove_style_all(shade);
        lv_obj_remove_flag(shade, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(shade, i == 0 ? 0 : 312, 0);
        lv_obj_set_size(shade, i == 0 ? 312 : screen_w() - 312, screen_h());
        lv_obj_set_style_bg_color(shade, bg, 0);
        lv_obj_set_style_bg_opa(shade, i == 0 ? LV_OPA_COVER * 65 / 100 : LV_OPA_COVER, 0);
    }

    lv_obj_t *box = ui_land_box(overlay, PANE_X, 16, PANE_W, 568, 24);
    lv_obj_set_style_bg_color(box, bg, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(bad), 0);
    lv_obj_set_style_border_width(box, 3, 0);

    ui_land_text(overlay, "FACTORY RESET", &lv_font_montserrat_44, bad,
                 PANE_CX, 136, 640, LAND_C);
    lv_obj_t *warn = ui_land_text(overlay, "This erases ALL settings\nand reboots the device.",
                                  &lv_font_montserrat_32, UI_THEME_COLOR(text_color),
                                  PANE_CX, 209, 640, LAND_C);
    lv_obj_set_style_text_line_space(warn, 8, 0);

    lv_obj_t *yes = ui_land_button(overlay, "YES, ERASE EVERYTHING", &lv_font_montserrat_28,
                                   404, 294, 520, 96, hub_fr_confirm_cb, NULL);
    lv_obj_set_style_bg_color(yes, ui_land_tint(bad, 40), 0);
    lv_obj_set_style_bg_color(yes, lv_color_hex(bad), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(yes, lv_color_hex(bad), 0);
    lv_obj_set_style_border_width(yes, 3, 0);

    ui_land_button(overlay, "CANCEL", &lv_font_montserrat_28,
                   404, 408, 520, 96, hub_fr_cancel_cb, NULL);

    hub_factory_confirm_arm(overlay, yes);
}

/* ── Dispatch ────────────────────────────────────────────────────────── */

void settings_hub_landscape_build(lv_obj_t *screen, hub_screen_t which)
{
    settings_hub_landscape_rail(screen, which);

    switch (which) {
    case HUB_SCREEN_BRIGHTNESS:
        build_brightness(screen);
        break;
    case HUB_SCREEN_PAGES:
        build_pages(screen);
        break;
    case HUB_SCREEN_MORE:
        build_more(screen);
        break;
    case HUB_SCREEN_THEME:
    default:
        build_theme(screen);
        break;
    }
}
