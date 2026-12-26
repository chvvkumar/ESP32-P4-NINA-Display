/**
 * @file nina_sysinfo_landscape.c
 * @brief System page on the landscape (1024x600) panel: the normal view and the
 *        debug mode view. Builders and the history bars only; values are
 *        written by nina_sysinfo.c through nina_sysinfo_internal.h.
 *
 * Colours are read once at creation: nina_sysinfo.c rebuilds on a theme change.
 */

#include "nina_sysinfo.h"
#include "nina_sysinfo_internal.h"
#include "settings_hub_internal.h"   /* land_limit_lines() */
#include "sysinfo_history.h"
#include "ui_helpers.h"
#include "ui_landscape.h"

#include "freertos/FreeRTOS.h"

/* ── History ─────────────────────────────────────────────────────────── */

typedef enum { HIST_WIFI, HIST_HEAP, HIST_PSRAM, HIST_COUNT } hist_id_t;

static portMUX_TYPE   s_hist_mux = portMUX_INITIALIZER_UNLOCKED;
static sysinfo_hist_t s_hist[HIST_COUNT];

typedef struct {
    lv_obj_t      *obj;    /* NULL when this view has no such history */
    lv_obj_t      *bar;    /* progress bar whose colour the history takes */
    int            bar_w;
    sysinfo_hist_t shown;  /* copy the draw callback reads */
} hist_view_t;

static hist_view_t s_views[HIST_COUNT];
static lv_obj_t   *s_lbl_dbm;    /* normal view only */

void sysinfo_history_sample(int rssi_pct, int heap_pct, int psram_pct)
{
    taskENTER_CRITICAL(&s_hist_mux);
    sysinfo_hist_push(&s_hist[HIST_WIFI], rssi_pct);
    sysinfo_hist_push(&s_hist[HIST_HEAP], heap_pct);
    sysinfo_hist_push(&s_hist[HIST_PSRAM], psram_pct);
    taskEXIT_CRITICAL(&s_hist_mux);
}

/* First bar at the left edge, last one ending at the right edge. */
static void hist_draw_cb(lv_event_t *e)
{
    const hist_view_t *v = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    const int span = lv_area_get_width(&o) - v->bar_w;
    const int h = lv_area_get_height(&o);

    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_obj_get_style_bg_color(v->bar, LV_PART_INDICATOR);
    d.bg_opa = LV_OPA_COVER * 75 / 100;
    d.radius = 2;

    for (int i = 0; i < SYSINFO_HIST_N; i++) {
        const int pct = sysinfo_hist_at(&v->shown, i);
        if (pct < 0) break;
        const int x = o.x1 + span * i / (SYSINFO_HIST_N - 1);
        const int bh = LV_MAX(2, pct * h / 100);
        const lv_area_t a = { x, o.y2 - bh + 1, x + v->bar_w - 1, o.y2 };
        lv_draw_rect(layer, &d, &a);
    }
}

static void add_history(lv_obj_t *parent, hist_id_t id, lv_obj_t *bar,
                        int x, int y, int w, int h, int bar_w)
{
    hist_view_t *v = &s_views[id];
    v->obj = lv_obj_create(parent);
    lv_obj_remove_style_all(v->obj);
    lv_obj_remove_flag(v->obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(v->obj, x, y);
    lv_obj_set_size(v->obj, w, h);
    v->bar = bar;
    v->bar_w = bar_w;
    lv_obj_add_event_cb(v->obj, hist_draw_cb, LV_EVENT_DRAW_MAIN, v);
}

void sysinfo_landscape_refresh_history(void)
{
    for (int i = 0; i < HIST_COUNT; i++) {
        if (!s_views[i].obj) continue;
        taskENTER_CRITICAL(&s_hist_mux);
        s_views[i].shown = s_hist[i];
        taskEXIT_CRITICAL(&s_hist_mux);
        lv_obj_invalidate(s_views[i].obj);
    }

    if (s_lbl_dbm) {
        const char *val = lv_label_get_text(si_lbl_rssi_val);
        const bool number = val[0] == '-' ? val[1] >= '0' && val[1] <= '9'
                                          : val[0] >= '0' && val[0] <= '9';
        if (number) {
            lv_obj_update_layout(si_lbl_rssi_val);
            ui_land_text_place(s_lbl_dbm, 372 + lv_obj_get_width(si_lbl_rssi_val) + 6,
                               186, 0, LAND_L);
            lv_obj_remove_flag(s_lbl_dbm, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_lbl_dbm, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* ── Shared pieces ───────────────────────────────────────────────────── */

static void caption(lv_obj_t *p, const char *text, int x, int baseline)
{
    lv_obj_t *lbl = ui_land_text(p, text, &lv_font_montserrat_16, UI_THEME_COLOR(label_color),
                                 x, baseline, 0, LAND_L);
    lv_obj_set_style_text_letter_space(lbl, 1, 0);
}

static void key(lv_obj_t *p, const char *text, const lv_font_t *font, int x, int baseline)
{
    ui_land_text(p, text, font, UI_THEME_COLOR(label_color), x, baseline, 0, LAND_L);
}

/* Left aligned value, cut with dots after @p lines lines. */
static lv_obj_t *value(lv_obj_t *p, const lv_font_t *font, int x, int baseline, int w, int lines)
{
    lv_obj_t *lbl = ui_land_text(p, "--", font, UI_THEME_COLOR(text_color),
                                 x, baseline, w, LAND_L);
    land_limit_lines(lbl, lines);
    return lbl;
}

/* ── Normal view ─────────────────────────────────────────────────────── */

static void build_normal(lv_obj_t *p)
{
    const lv_font_t *f18 = &lv_font_montserrat_18;
    const lv_font_t *f20 = &lv_font_montserrat_20;
    const lv_font_t *f22 = &lv_font_montserrat_22;
    const lv_font_t *f32 = &lv_font_montserrat_32;

    ui_land_text(p, "System", f32, UI_THEME_COLOR(header_text_color), 24, 55, 0, LAND_L);
    ui_land_box(p, 16, 90, 321, 354, 24);
    ui_land_box(p, 351, 90, 321, 354, 24);
    ui_land_box(p, 687, 90, 321, 354, 24);
    ui_land_box(p, 16, 458, 992, 112, 24);

    caption(p, "NETWORK", 37, 122);
    key(p, "Hostname", f18, 37, 158);
    si_lbl_hostname_val = value(p, f22, 37, 188, 279, 2);
    key(p, "STA IP", f18, 37, 254);
    si_lbl_sta_ip_val = value(p, f22, 37, 284, 279, 1);
    key(p, "AP IP", f18, 37, 322);
    si_lbl_ap_ip_val = value(p, f22, 37, 352, 279, 1);
    key(p, "MAC", f18, 37, 391);
    si_lbl_mac_val = value(p, f22, 37, 420, 279, 1);

    caption(p, "WIFI", 372, 122);
    si_lbl_rssi_val = ui_land_text(p, "--", &lv_font_montserrat_48, UI_THEME_COLOR(text_color),
                                   372, 186, 0, LAND_L);
    s_lbl_dbm = ui_land_text(p, "dBm", f20, UI_THEME_COLOR(label_color), 372, 186, 0, LAND_L);
    lv_obj_add_flag(s_lbl_dbm, LV_OBJ_FLAG_HIDDEN);
    si_bar_wifi = ui_land_bar(p, 372, 285, 279, 10);
    add_history(p, HIST_WIFI, si_bar_wifi, 372, 209, 279, 64, 7);
    key(p, "SSID", f18, 372, 325);
    si_lbl_ssid_val = value(p, f22, 372, 355, 279, 2);
    si_lbl_channel_val = ui_land_kv(p, "Channel", f18, f20, 372, 419, 279);

    caption(p, "MEMORY", 708, 122);
    si_lbl_heap_val = ui_land_kv(p, "Heap", f18, f20, 708, 163, 279);
    si_bar_heap = ui_land_bar(p, 708, 186, 279, 10);
    add_history(p, HIST_HEAP, si_bar_heap, 708, 213, 279, 64, 7);
    si_lbl_psram_val = ui_land_kv(p, "PSRAM", f18, f20, 708, 314, 279);
    si_bar_psram = ui_land_bar(p, 708, 336, 279, 10);
    add_history(p, HIST_PSRAM, si_bar_psram, 708, 363, 279, 64, 7);

    caption(p, "UPTIME", 37, 502);
    si_lbl_uptime_val = value(p, f32, 37, 535, 275, 1);
    caption(p, "CHIP", 322, 502);
    si_lbl_chip_val = value(p, f32, 322, 535, 429, 1);
    caption(p, "IDF", 761, 502);
    si_lbl_idf_val = value(p, f32, 761, 535, 160, 1);
    caption(p, "TASKS", 931, 502);
    si_lbl_tasks_val = ui_land_text(p, "--", f32, UI_THEME_COLOR(text_color), 931, 535, 0, LAND_L);
}

/* ── Debug mode view ─────────────────────────────────────────────────── */

static lv_obj_t *kv20(lv_obj_t *p, const char *text, int x, int baseline, int w)
{
    return ui_land_kv(p, text, &lv_font_montserrat_20, &lv_font_montserrat_20, x, baseline, w);
}

static void build_debug(lv_obj_t *p)
{
    const lv_font_t *f18 = &lv_font_montserrat_18;
    const lv_font_t *f20 = &lv_font_montserrat_20;

    ui_land_text(p, "System", &lv_font_montserrat_32, UI_THEME_COLOR(header_text_color),
                 24, 53, 0, LAND_L);

    ui_land_box(p, 16, 86, 340, 231, 24);
    caption(p, "NETWORK", 33, 114);
    key(p, "Hostname", f20, 33, 153);
    si_lbl_hostname_val = value(p, f18, 33, 178, 306, 2);
    si_lbl_sta_ip_val = kv20(p, "STA IP", 33, 219, 306);
    si_lbl_ap_ip_val  = kv20(p, "AP IP", 33, 259, 306);
    si_lbl_mac_val    = kv20(p, "MAC", 33, 299, 306);

    ui_land_box(p, 16, 329, 340, 261, 24);
    caption(p, "WIFI", 33, 357);
    key(p, "SSID", f20, 33, 393);
    si_lbl_ssid_val    = value(p, f18, 33, 418, 306, 2);
    si_lbl_rssi_val    = kv20(p, "RSSI", 33, 456, 306);
    si_lbl_channel_val = kv20(p, "Channel", 33, 492, 306);
    si_bar_wifi = ui_land_bar(p, 33, 510, 306, 10);
    add_history(p, HIST_WIFI, si_bar_wifi, 33, 533, 306, 44, 8);

    si_cpu_card = ui_land_box(p, 368, 86, 304, 299, 24);
    caption(p, "CPU", 385, 114);
    si_lbl_core0_val    = kv20(p, "Core 0", 385, 146, 270);
    si_bar_core0        = ui_land_bar(p, 385, 160, 270, 10);
    si_lbl_core1_val    = kv20(p, "Core 1", 385, 198, 270);
    si_bar_core1        = ui_land_bar(p, 385, 212, 270, 10);
    si_lbl_cputotal_val = kv20(p, "Total", 385, 250, 270);
    si_bar_cputotal     = ui_land_bar(p, 385, 263, 270, 10);
    si_lbl_headroom_val = kv20(p, "Headroom", 385, 301, 270);
    si_lbl_lvgl_fps_val = kv20(p, "Render", 385, 334, 270);
    /* Task names run to 15 characters: one size down, and never over the key. */
    si_lbl_top_task_val = ui_land_kv(p, "Top Task", f20, f18, 385, 367, 270);
    ui_land_text_place(si_lbl_top_task_val, 655, 367, 174, LAND_R);
    land_limit_lines(si_lbl_top_task_val, 1);

    ui_land_box(p, 368, 397, 304, 193, 24);
    caption(p, "MEMORY", 385, 425);
    si_lbl_heap_val  = kv20(p, "Heap", 385, 468, 270);
    si_bar_heap      = ui_land_bar(p, 385, 493, 270, 10);
    si_lbl_psram_val = kv20(p, "PSRAM", 385, 542, 270);
    si_bar_psram     = ui_land_bar(p, 385, 567, 270, 10);

    si_perf_card = ui_land_box(p, 684, 86, 324, 270, 24);
    caption(p, "PERFORMANCE", 701, 114);
    si_lbl_poll_cycle_val  = kv20(p, "Poll Cycle", 701, 151, 290);
    si_lbl_http_reqs_val   = kv20(p, "HTTP Reqs", 701, 188, 290);
    si_lbl_ws_events_val   = kv20(p, "WS Events", 701, 226, 290);
    si_lbl_json_parses_val = kv20(p, "JSON Parses", 701, 263, 290);
    si_lbl_lock_wait_val   = kv20(p, "Lock Wait", 701, 301, 290);
    si_lbl_stack_hwm_val   = kv20(p, "Stack HWM", 701, 338, 290);

    ui_land_box(p, 684, 368, 324, 222, 24);
    caption(p, "SYSTEM", 701, 396);
    si_lbl_chip_val   = kv20(p, "Chip", 701, 439, 290);
    si_lbl_idf_val    = kv20(p, "IDF", 701, 484, 290);
    si_lbl_uptime_val = kv20(p, "Uptime", 701, 528, 290);
    si_lbl_tasks_val  = kv20(p, "Tasks", 701, 572, 290);
}

void sysinfo_landscape_build(lv_obj_t *page, bool debug)
{
    /* The content is the page's first child; the tap layer, the Settings button
     * and the idle indicator sit above it and stay. */
    lv_obj_t *content = lv_obj_get_child(page, 0);
    if (content) {
        lv_obj_clean(content);
    } else {
        content = ui_land_root(page);
    }

    for (int i = 0; i < HIST_COUNT; i++) {
        s_views[i].obj = NULL;
    }
    s_lbl_dbm = NULL;
    si_cpu_card = NULL;
    si_perf_card = NULL;

    if (debug) {
        build_debug(content);
    } else {
        build_normal(content);
    }
}
