/**
 * @file nina_layout_rings_landscape.c
 * @brief Layout 7 (Two rings) on the 1024x600 landscape panel. No picture.
 *
 * Left: a dial of two rings, the running exposure outside and the planned
 * images inside, around the filter, the seconds and the completed images.
 * Right: a column with the names, the RMS and HFR trends, four readings and
 * the power readings.
 *
 * The spine drives the outer ring (p->alt.arc_progress), the image ring and the
 * seconds (p->alt.elapsed_cb) from its 200 ms tick, and adds the trend points.
 *
 * All rectangles are panel pixels. The page root is the full panel. Every entry
 * point runs with the LVGL display lock held by the caller.
 */

#include "nina_layout_alt.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "nina_layout_common_landscape.h"
#include "themes.h"
#include "ui_text_fit.h"
#include "ui_text_subset.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_hanken_black_154);
LV_FONT_DECLARE(lv_font_hanken_bold_64);
LV_FONT_DECLARE(lv_font_hanken_bold_36);
LV_FONT_DECLARE(lv_font_hanken_bold_32);

/* Dial */
#define RD_C            300          /* centre, x and y */
#define RD_ARC_R        268          /* centre line of the exposure ring */
#define RD_ARC_W         22
#define RD_IMG_R        234          /* centre line of the image ring */
#define RD_IMG_W         14
#define RD_FILTER_W     264          /* clear width between the rings at that height */
#define RD_DONE_W       340

#define RD_HERO_Y       198
#define RD_HERO_W       380
#define RD_HERO_H       150
#define RD_HERO_SPACE   (-3)
#define RD_UNIT_GAP       5          /* 8 px less the digits' letter spacing */

#define RD_NUM36        " -/0123456789hm"  /* all that lv_font_hanken_bold_36 holds */

/* Column */
#define RD_X            604
#define RD_W            396
#define RD_HALF_W       190
#define RD_X2           810          /* left edge of the right-aligned half */
#define RD_VALUE_W      150

#define RD_PWR_Y        486
#define RD_PWR_CELLS      6

enum {
    RD_CAP_DONE, RD_CAP_SEQUENCE, RD_CAP_STEP, RD_CAP_RMS, RD_CAP_HFR,
    RD_CAP_EXPOSURE, RD_CAP_STARS, RD_CAP_FLIP, RD_CAP_LIMIT,
    RD_CAP_N
};

enum { RD_NAME_TARGET, RD_NAME_SEQUENCE, RD_NAME_STEP, RD_NAME_N };

/* Widgets with no handle in dashboard_page_t. create() clears the slot first. */
typedef struct {
    lv_obj_t *ident;
    lv_obj_t *sequence;
    lv_obj_t *idle;                  /* "--" in place of the seconds */
    lv_obj_t *done;
    lv_obj_t *length;
    lv_obj_t *rule_names, *rule_power;
    lv_obj_t *cap[RD_CAP_N];
    lv_obj_t *power;
    lv_obj_t *pwr_value[RD_PWR_CELLS];
    lv_obj_t *pwr_title[RD_PWR_CELLS];
    uint32_t  name_sig[RD_NAME_N];   /* text each wrapped name was fitted for */
} rings_land_t;

static rings_land_t s_rd[MAX_NINA_INSTANCES];

static const lv_font_t *const RD_VALUE_LADDER[] = {
    &lv_font_montserrat_48, &lv_font_montserrat_44, &lv_font_montserrat_40,
};
#define RD_VALUE_LADDER_N  (int)(sizeof(RD_VALUE_LADDER) / sizeof(RD_VALUE_LADDER[0]))

static const lv_font_t *const RD_NAME_LADDER[] = {
    &lv_font_montserrat_20, &lv_font_montserrat_18,
};
#define RD_NAME_LADDER_N   (int)(sizeof(RD_NAME_LADDER) / sizeof(RD_NAME_LADDER[0]))

/* The 32 px face holds every character, the 36 px one only RD_NUM36. */
static const lv_font_t *const RD_DONE_LADDER[] = {
    &lv_font_hanken_bold_36, &lv_font_hanken_bold_32,
};

static rings_land_t *rd_store(int inst)
{
    return (inst >= 0 && inst < MAX_NINA_INSTANCES) ? &s_rd[inst] : NULL;
}

static void rd_tap(lv_obj_t *parent, int x, int y, int w, int h, nina_tap_target_t which)
{
    nina_dashboard_bind_tap(nina_land_area(parent, x, y, w, h), which);
}

static lv_obj_t *rd_rule(lv_obj_t *parent, int y)
{
    lv_obj_t *r = nina_land_area(parent, RD_X, y, RD_W, 1);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    return r;
}

/* ---- dial ---------------------------------------------------------------- */

/* The only writer of the seconds: the 200 ms tick, and the idle reset (-1). */
static void rd_elapsed_cb(dashboard_page_t *p, int secs)
{
    rings_land_t *w = p ? rd_store(p->alt.inst) : NULL;
    if (!w || !p->alt.lbl_hero) return;

    nina_land_secs_write(p->alt.lbl_hero, p->alt.lbl_hero_unit, w->idle, secs);
}

static void rd_build_rings(dashboard_page_t *p, lv_obj_t *page)
{
    /* The spine owns the value and dims the fill while the data is old. */
    const int r_out = RD_ARC_R + RD_ARC_W / 2;
    lv_obj_t *arc = lv_arc_create(page);
    lv_obj_set_pos(arc, RD_C - r_out, RD_C - r_out);
    lv_obj_set_size(arc, 2 * r_out, 2 * r_out);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_width(arc, RD_ARC_W, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, RD_ARC_W, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_80, LV_PART_MAIN);
    p->alt.arc_progress = arc;

    /* The widget centres itself on the page: move it onto the dial. */
    nina_subbar_create_ring(&p->subbar, page, RD_IMG_R, RD_IMG_W, 0);
    if (p->subbar.cont) {
        const int half = RD_IMG_R + RD_IMG_W / 2;
        lv_obj_align(p->subbar.cont, LV_ALIGN_TOP_LEFT, RD_C - half, RD_C - half);
    }
}

static void rd_build_dial(dashboard_page_t *p, rings_land_t *w, lv_obj_t *page)
{
    rd_build_rings(p, page);

    p->alt.lbl_filter = nina_land_label(page, UI_FIT_LADDER_NAME_28[0], "--",
        RD_C - RD_FILTER_W / 2, 112, RD_FILTER_W, 34, LV_TEXT_ALIGN_CENTER);
    p->alt.lbl_count = nina_land_label(page, &lv_font_hanken_bold_32, "",
        RD_C - 150, 148, 300, 38, LV_TEXT_ALIGN_CENTER);
    rd_tap(page, RD_C - 150, 112, 300, 80, NINA_TAP_FILTER);

    /* Digits and "s", centred together on one baseline. */
    const lv_font_t *digits = &lv_font_hanken_black_154;
    const ui_land_rect_t box = { RD_C - RD_HERO_W / 2, RD_HERO_Y, RD_HERO_W, RD_HERO_H };
    lv_obj_t *row = nina_land_secs_create(page, box, digits, RD_HERO_SPACE, RD_UNIT_GAP,
        (RD_HERO_H - digits->line_height) / 2, LV_FLEX_ALIGN_CENTER,
        &p->alt.lbl_hero, &p->alt.lbl_hero_unit);
    nina_dashboard_bind_tap(row, NINA_TAP_EXPOSURE);
    w->idle = nina_land_label(page, &lv_font_hanken_bold_64, "--",
        RD_C - 100, RD_HERO_Y, 200, RD_HERO_H, LV_TEXT_ALIGN_CENTER);

    w->done = nina_land_label(page, &lv_font_hanken_bold_36, "--",
        RD_C - RD_DONE_W / 2, 372, RD_DONE_W, 42, LV_TEXT_ALIGN_CENTER);
    w->cap[RD_CAP_DONE] = nina_land_cap(page, "COMPLETED", RD_C - 100, 416, 200,
                                        LV_TEXT_ALIGN_CENTER);
    rd_tap(page, RD_C - RD_DONE_W / 2, 368, RD_DONE_W, 70, NINA_TAP_SEQUENCE);

    p->alt.lbl_safety = nina_land_label(page, &lv_font_material_safety, "",
        RD_C - 20, 452, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->alt.lbl_safety, LV_LABEL_LONG_CLIP);
}

/* ---- column -------------------------------------------------------------- */

static void rd_build_names(dashboard_page_t *p, rings_land_t *w, lv_obj_t *page)
{
    w->ident = nina_land_label(page, &lv_font_montserrat_16, "N.I.N.A.",
                               RD_X, 16, RD_W, 22, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_target = nina_land_label(page, UI_FIT_LADDER_NAME_28[0], "----",
                                        RD_X, 38, RD_W, 68, LV_TEXT_ALIGN_LEFT);
    rd_tap(page, RD_X, 38, RD_W, 70, NINA_TAP_CAPTURE);

    w->sequence = nina_land_label(page, RD_NAME_LADDER[0], "----",
                                  RD_X, 115, RD_HALF_W, 48, LV_TEXT_ALIGN_LEFT);
    w->cap[RD_CAP_SEQUENCE] = nina_land_cap(page, "SEQUENCE", RD_X, 165, RD_HALF_W,
                                            LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_seq_step = nina_land_label(page, RD_NAME_LADDER[0], "----",
                                          RD_X2, 115, RD_HALF_W, 48, LV_TEXT_ALIGN_RIGHT);
    w->cap[RD_CAP_STEP] = nina_land_cap(page, "STEP", RD_X2, 165, RD_HALF_W,
                                        LV_TEXT_ALIGN_RIGHT);
    rd_tap(page, RD_X, 115, RD_W, 72, NINA_TAP_SEQUENCE);

    w->rule_names = rd_rule(page, 195);
}

static void rd_build_trends(dashboard_page_t *p, rings_land_t *w, lv_obj_t *page, int inst)
{
    p->alt.lbl_rms = nina_land_label(page, RD_VALUE_LADDER[0], "--",
                                     RD_X, 204, RD_VALUE_W, 48, LV_TEXT_ALIGN_LEFT);
    w->cap[RD_CAP_RMS] = nina_land_cap(page, "RMS", RD_X, 252, RD_VALUE_W, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_rms, page, 764, 208, 236, 60, false);
    nina_land_spark_seed(&p->alt.spark_rms, inst, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;
    rd_tap(page, RD_X, 205, RD_W, 66, NINA_TAP_RMS);

    p->alt.lbl_hfr = nina_land_label(page, RD_VALUE_LADDER[0], "--",
                                     RD_X, 278, RD_VALUE_W, 48, LV_TEXT_ALIGN_LEFT);
    w->cap[RD_CAP_HFR] = nina_land_cap(page, "HFR", RD_X, 326, RD_VALUE_W, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_hfr, page, 764, 282, 236, 60, false);
    nina_land_spark_seed(&p->alt.spark_hfr, inst, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;
    rd_tap(page, RD_X, 279, RD_W, 66, NINA_TAP_HFR);
}

/* One of the four readings, value over caption. The two rows of tap areas
 * share the space between the HFR area and the rule, 65 px each. */
static lv_obj_t *rd_reading(rings_land_t *w, lv_obj_t *page, int cap, const char *title,
                            bool right, bool lower, nina_tap_target_t tap)
{
    const int x = right ? RD_X2 : RD_X;
    const int y = lower ? 415 : 354;
    const lv_text_align_t align = right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT;
    lv_obj_t *value = nina_land_label(page, &lv_font_montserrat_28, "--",
                                      x, y, RD_HALF_W, 34, align);
    w->cap[cap] = nina_land_cap(page, title, x, y + 34, RD_HALF_W, align);
    rd_tap(page, x, lower ? 411 : 346, RD_HALF_W, 65, tap);
    return value;
}

static void rd_build_power(rings_land_t *w, lv_obj_t *page)
{
    static const struct { int16_t x, w; } COL[3] = { { 604, 129 }, { 741, 155 }, { 904, 96 } };

    w->rule_power = rd_rule(page, 476);
    w->power = nina_land_area(page, RD_X, RD_PWR_Y, RD_W, 98);
    nina_dashboard_bind_tap(w->power, NINA_TAP_POWER);
    for (int i = 0; i < RD_PWR_CELLS; i++) {
        const int x = COL[i % 3].x - RD_X;
        const int y = (i / 3) * 52;
        w->pwr_value[i] = nina_land_label(w->power, &lv_font_montserrat_22, "",
                                          x, y, COL[i % 3].w, 26, LV_TEXT_ALIGN_LEFT);
        w->pwr_title[i] = nina_land_label(w->power, &lv_font_montserrat_16, "",
                                          x, y + 26, COL[i % 3].w, 20, LV_TEXT_ALIGN_LEFT);
    }
    lv_obj_add_flag(w->rule_power, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(w->power, LV_OBJ_FLAG_HIDDEN);
}

void nina_layout_rings_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    rings_land_t *w = rd_store(page_index);
    if (!p || !parent || !w) return;
    memset(w, 0, sizeof(*w));

    p->alt.inst = page_index;
    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    rd_build_dial(p, w, parent);
    rd_build_names(p, w, parent);
    rd_build_trends(p, w, parent, page_index);
    w->length = rd_reading(w, parent, RD_CAP_EXPOSURE, "EXPOSURE", false, false, NINA_TAP_EXPOSURE);
    p->alt.lbl_stars = rd_reading(w, parent, RD_CAP_STARS, "STARS", true, false, NINA_TAP_STARS);
    p->alt.lbl_flip = rd_reading(w, parent, RD_CAP_FLIP, "FLIP IN", false, true, NINA_TAP_FLIP);
    p->alt.lbl_limit = rd_reading(w, parent, RD_CAP_LIMIT, "TIME LIMIT", true, true,
                                  NINA_TAP_SESSION);
    rd_build_power(w, parent);

    p->alt.elapsed_cb = rd_elapsed_cb;
    rd_elapsed_cb(p, -1);

    nina_layout_rings_apply_theme(p);
}

/* ---- view and theme ------------------------------------------------------ */

/* No picture, one composition. The spine calls this on every family. */
void nina_layout_rings_set_view(dashboard_page_t *p, nina_view_mode_t mode)
{
    LV_UNUSED(p);
    LV_UNUSED(mode);
}

static void rd_set_arc_color(lv_obj_t *arc, uint32_t rgb)
{
    if (!arc) return;
    const lv_color_t c = lv_color_hex(rgb);
    if (!lv_color_eq(lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR), c)) {
        lv_obj_set_style_arc_color(arc, c, LV_PART_INDICATOR);
    }
}

void nina_layout_rings_apply_theme(dashboard_page_t *p)
{
    rings_land_t *w = p ? rd_store(p->alt.inst) : NULL;
    if (!w || !w->ident || !current_theme) return;

    const int gb = app_config_get()->color_brightness;

    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    lv_obj_t *const texts[] = {
        p->alt.lbl_count, p->alt.lbl_hero, p->alt.lbl_seq_step, p->alt.lbl_stars,
        p->alt.lbl_flip, p->alt.lbl_limit,
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        nina_land_set_color(texts[i], text);
    }

    /* RMS, HFR and the shield get their own tone back with the next poll. */
    const uint32_t label = nina_land_tone(LAND_TONE_LABEL, gb);
    lv_obj_t *const labels[] = {
        p->alt.lbl_hero_unit, w->idle, p->alt.lbl_rms, p->alt.lbl_hfr, p->alt.lbl_safety,
    };
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        nina_land_set_color(labels[i], label);
    }
    for (int i = 0; i < RD_CAP_N; i++) nina_land_set_color(w->cap[i], label);
    for (int i = 0; i < RD_PWR_CELLS; i++) {
        nina_land_set_color(w->pwr_value[i], text);
        nina_land_set_color(w->pwr_title[i], label);
    }

    nina_land_set_color(w->ident, nina_land_tone(LAND_TONE_OK, gb));
    nina_land_set_color(p->alt.lbl_target, nina_land_tone(LAND_TONE_TARGET, gb));
    nina_land_set_color(w->sequence, nina_land_tone(LAND_TONE_HEADER, gb));

    const lv_color_t border = lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb));
    lv_obj_set_style_arc_color(p->alt.arc_progress, border, LV_PART_MAIN);
    lv_obj_set_style_bg_color(w->rule_names, border, 0);
    lv_obj_set_style_bg_color(w->rule_power, border, 0);

    const uint32_t fc = nina_land_filter_tone(p->subbar.cached_filter, p->alt.inst, gb);
    nina_land_set_color(p->alt.lbl_filter, fc);
    nina_land_set_color(w->done, fc);
    nina_land_set_color(w->length, fc);
    rd_set_arc_color(p->alt.arc_progress, fc);

    if (p->rms_ser) {
        lv_chart_set_series_color(p->rms_chart, p->rms_ser,
                                  lv_color_hex(nina_land_tone(LAND_TONE_RMS, gb)));
    }
    if (p->hfr_ser) {
        lv_chart_set_series_color(p->hfr_chart, p->hfr_ser,
                                  lv_color_hex(nina_land_tone(LAND_TONE_HFR, gb)));
    }
    nina_land_spark_limits(&p->alt.spark_rms, p->alt.inst, LAND_METRIC_RMS, gb);
    nina_land_spark_limits(&p->alt.spark_hfr, p->alt.inst, LAND_METRIC_HFR, gb);
}

/* ---- update -------------------------------------------------------------- */

/* Write a wrapped name and fit it, only when it changed: once LVGL has put dots
 * into a label its text no longer tells how long the name is. */
static void rd_write_name(rings_land_t *w, int slot, lv_obj_t *lbl, const char *name,
                          const lv_font_t *const *ladder, int n, int width, int h)
{
    if (name[0] == '\0') name = "----";
    uint32_t sig = 2166136261u;                /* FNV-1a */
    for (const char *c = name; *c; c++) sig = (sig ^ (uint8_t)*c) * 16777619u;
    if (sig == w->name_sig[slot]) return;
    w->name_sig[slot] = sig;
    lv_label_set_text(lbl, name);
    nina_land_fit_wrapped(lbl, ladder, n, width, h);
}

static void rd_write_power(rings_land_t *w, const nina_client_t *d)
{
    nina_land_power_t pw[RD_PWR_CELLS];
    const int n = nina_land_power_fill(d, pw);

    nina_land_show(w->power, n > 0);
    nina_land_show(w->rule_power, n > 0);
    if (n <= 0) return;
    for (int i = 0; i < RD_PWR_CELLS; i++) {
        ui_label_set_text(w->pwr_value[i], i < n ? pw[i].value : "");
        ui_label_set_text(w->pwr_title[i], i < n ? pw[i].title : "");
    }
}

void nina_layout_rings_update(dashboard_page_t *p, const nina_client_t *d,
                              int instance_idx, int gb)
{
    rings_land_t *w = rd_store(instance_idx);
    if (!p || !d || !w || !w->ident || !current_theme) return;
    char buf[64];

    nina_land_ident_write(w->ident, d, gb);
    nina_land_shield_write(p->alt.lbl_safety, d, gb);

    rd_write_name(w, RD_NAME_TARGET, p->alt.lbl_target, d->target_name,
                  UI_FIT_LADDER_NAME_28, UI_FIT_LADDER_NAME_28_N, RD_W, 68);
    rd_write_name(w, RD_NAME_SEQUENCE, w->sequence, d->container_name,
                  RD_NAME_LADDER, RD_NAME_LADDER_N, RD_HALF_W, 48);
    rd_write_name(w, RD_NAME_STEP, p->alt.lbl_seq_step, d->container_step,
                  RD_NAME_LADDER, RD_NAME_LADDER_N, RD_HALF_W, 48);

    nina_subbar_update(&p->subbar, d, instance_idx, gb);

    const char *filter = d->current_filter[0] ? d->current_filter : "--";
    const uint32_t fc = nina_land_filter_tone(filter, instance_idx, gb);
    ui_label_set_text(p->alt.lbl_filter, filter);
    ui_fit_label(p->alt.lbl_filter, UI_FIT_LADDER_NAME_28, UI_FIT_LADDER_NAME_28_N, RD_FILTER_W);
    nina_land_set_color(p->alt.lbl_filter, fc);
    rd_set_arc_color(p->alt.arc_progress, fc);

    if (d->exposure_iterations > 0) {
        snprintf(buf, sizeof(buf), "x %d / %d", d->exposure_count, d->exposure_iterations);
    } else {
        snprintf(buf, sizeof(buf), "x %d", d->exposure_count);
    }
    ui_label_set_text(p->alt.lbl_count, buf);

    nina_land_done_text(d, buf, sizeof(buf));
    const int skip = ui_text_in_subset(buf, RD_NUM36) ? 0 : 1;
    ui_label_set_text(w->done, buf);
    ui_fit_label(w->done, RD_DONE_LADDER + skip, 2 - skip, RD_DONE_W);
    nina_land_set_color(w->done, fc);

    nina_land_rms_write(p->alt.lbl_rms, d, instance_idx, gb, true);
    ui_fit_label(p->alt.lbl_rms, RD_VALUE_LADDER, RD_VALUE_LADDER_N, RD_VALUE_W);
    nina_land_hfr_write(p->alt.lbl_hfr, d, instance_idx, gb);
    ui_fit_label(p->alt.lbl_hfr, RD_VALUE_LADDER, RD_VALUE_LADDER_N, RD_VALUE_W);

    /* Clamped as a float: casting an out-of-range float to int is undefined. */
    if (d->exposure_total > 0.0f) {
        const float total = d->exposure_total < 99999.0f ? d->exposure_total : 99999.0f;
        snprintf(buf, sizeof(buf), "%ds", (int)(total + 0.5f));
        nina_land_set_color(w->length, fc);
    } else {
        snprintf(buf, sizeof(buf), "--");
        nina_land_set_color(w->length, nina_land_tone(LAND_TONE_LABEL, gb));
    }
    ui_label_set_text(w->length, buf);
    nina_land_stars_write(p->alt.lbl_stars, d);

    nina_land_flip_text(d, buf, sizeof(buf));
    ui_label_set_text(p->alt.lbl_flip, buf);

    char cap[24];
    nina_land_limit_text(d, cap, sizeof(cap), buf, sizeof(buf));
    ui_label_set_text(w->cap[RD_CAP_LIMIT], cap);
    ui_label_set_text(p->alt.lbl_limit, buf);

    rd_write_power(w, d);

    if (d->exposure_total <= 0.0f) rd_elapsed_cb(p, -1);
}
