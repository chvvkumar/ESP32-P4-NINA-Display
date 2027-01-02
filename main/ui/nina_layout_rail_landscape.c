/**
 * @file nina_layout_rail_landscape.c
 * @brief Layout 5 (Night rail) on the 1024x600 landscape panel.
 *
 * Names across the top, two wide trend bands (RMS and HFR) on the left, the
 * picture with the running seconds and the star count under it on the right,
 * and across the full width the exposure rail with the planned images under it,
 * four readings and the power strip.
 *
 * Every caption stands above its value. Both are left aligned when the value
 * lies in the left half of the panel and right aligned in the right half. The
 * readings row and the power strip differ: equal cells with centred texts, which
 * keeps them even for any number of readings.
 *
 * The spine drives the rail (p->alt.bar_progress), the image blocks and the
 * seconds (p->alt.elapsed_cb) from its 200 ms tick, and adds the trend points.
 * nina_subbar_set_elapsed_cb() is not used: the seconds have one writer.
 *
 * All rectangles are panel pixels. The page root is the full panel. Every entry
 * point runs with the LVGL display lock held by the caller.
 */

#include "nina_layout_alt.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "nina_land_math.h"
#include "nina_layout_common_landscape.h"
#include "themes.h"
#include "ui_landscape.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_montserrat_num_84);
LV_FONT_DECLARE(lv_font_montserrat_56);

#define RL_X             24
#define RL_W            976
#define RL_RIGHT       1000
#define RL_NAME_W       550

/* Trend bands: caption and value left, then the graph and its limit values, one
 * tap area. */
#define RL_VALUE_W      188
#define RL_SPARK_X      220
#define RL_SPARK_W      374
#define RL_SPARK_H      144
#define RL_SPARK_LBL_W   40
#define RL_BAND_W       (RL_SPARK_X + RL_SPARK_W + NINA_LAND_SPARK_GAP + RL_SPARK_LBL_W - RL_X)
#define RL_RMS_Y        100
#define RL_HFR_Y        254

/* Picture area: nina_layout_capture_request_size() asks for this size. */
#define RL_PIC_X        664
#define RL_PIC_Y        100
#define RL_PIC_W        336
#define RL_PIC_H        224

#define RL_SEQ_W        142
#define RL_STEP_X       816
#define RL_STEP_W       184

/* Seconds under the picture, baseline at y 396. Four digits and "s" take up to
 * 247 px, three digits 191 px. */
#define RL_HERO_Y       325
#define RL_HERO_W       252
#define RL_HERO_H        83          /* line height of the digits */
#define RL_UNIT_GAP       8

/* Star count beside the seconds. An exposure of 1000 s or more needs four
 * digits, so the count then gets the narrow box. Both end at RL_RIGHT. */
#define RL_STARS_W      140
#define RL_STARS_W_LONG  84

/* Readings row and power strip: equal cells across RL_W, texts centred. */
#define RL_CELL_PAD       8
#define RL_READ_CELLS     4
#define RL_READ_W        (RL_W / RL_READ_CELLS - 2 * RL_CELL_PAD)
#define RL_PWR_Y        534
#define RL_PWR_H         56
#define RL_PWR_CELLS      6

enum {
    RL_CAP_SEQ, RL_CAP_STEP, RL_CAP_STARS, RL_CAP_RMS, RL_CAP_HFR,
    RL_CAP_FILTER, RL_CAP_DONE, RL_CAP_FLIP, RL_CAP_LIMIT,
    RL_CAP_N
};

/* Widgets with no handle in dashboard_page_t. create() clears the slot first. */
typedef struct {
    lv_obj_t *ident;
    lv_obj_t *sequence;
    lv_obj_t *rule;
    lv_obj_t *idle;                  /* "--" in place of the seconds */
    lv_obj_t *pic_box;               /* border, fill and "No image data" */
    lv_obj_t *no_picture;
    lv_obj_t *cap[RL_CAP_N];
    lv_obj_t *power;
    lv_obj_t *cell[RL_PWR_CELLS];
    lv_obj_t *pwr_value[RL_PWR_CELLS];
    lv_obj_t *pwr_title[RL_PWR_CELLS];
    int       power_n;               /* number of cells the strip is laid out for */
} rail_land_t;

static rail_land_t s_rl[MAX_NINA_INSTANCES];

static const lv_font_t *const RL_VALUE_LADDER[] = {
    &lv_font_montserrat_56, &lv_font_montserrat_48, &lv_font_montserrat_44, &lv_font_montserrat_36,
};
static const lv_font_t *const RL_STARS_LADDER[] = {
    &lv_font_montserrat_44, &lv_font_montserrat_40, &lv_font_montserrat_36,
    &lv_font_montserrat_30, &lv_font_montserrat_24, &lv_font_montserrat_20,
};
static const lv_font_t *const RL_SEQ_LADDER[] = {
    &lv_font_montserrat_26, &lv_font_montserrat_24, &lv_font_montserrat_22,
    &lv_font_montserrat_20, &lv_font_montserrat_18, &lv_font_montserrat_16,
};
#define RL_LADDER_N(l)  (int)(sizeof(l) / sizeof((l)[0]))

/* Readings row: the name ladder from 32 px down. */
#define RL_READ_LADDER    (&UI_FIT_LADDER_NAME[3])
#define RL_READ_LADDER_N  (UI_FIT_LADDER_NAME_N - 3)

static rail_land_t *rl_store(int inst)
{
    return (inst >= 0 && inst < MAX_NINA_INSTANCES) ? &s_rl[inst] : NULL;
}

static void rl_tap(lv_obj_t *parent, int x, int y, int w, int h, nina_tap_target_t which)
{
    nina_dashboard_bind_tap(nina_land_area(parent, x, y, w, h), which);
}

/* ---- seconds ------------------------------------------------------------- */

/* The only writer of the seconds: the 200 ms tick, and the idle reset (-1). */
static void rl_elapsed_cb(dashboard_page_t *p, int secs)
{
    rail_land_t *w = p ? rl_store(p->alt.inst) : NULL;
    if (!w || !p->alt.lbl_hero) return;

    nina_land_secs_write(p->alt.lbl_hero, p->alt.lbl_hero_unit, w->idle, secs);
}

static void rl_build_hero(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page)
{
    const lv_font_t *face = &lv_font_montserrat_num_84;
    const ui_land_rect_t box = { RL_PIC_X, RL_HERO_Y, RL_HERO_W, RL_HERO_H };
    lv_obj_t *row = nina_land_secs_create(page, box, face, 0, RL_UNIT_GAP, 0, LV_FLEX_ALIGN_START,
                                          &p->alt.lbl_hero, &p->alt.lbl_hero_unit);
    nina_dashboard_bind_tap(row, NINA_TAP_EXPOSURE);

    w->idle = nina_land_label(page, face, "--", RL_PIC_X, RL_HERO_Y, 191, RL_HERO_H,
                              LV_TEXT_ALIGN_LEFT);
}

/* ---- power strip --------------------------------------------------------- */

static void rl_build_power(rail_land_t *w, lv_obj_t *page)
{
    w->power = nina_land_area(page, RL_X, RL_PWR_Y, RL_W, RL_PWR_H);
    nina_dashboard_bind_tap(w->power, NINA_TAP_POWER);
    for (int i = 0; i < RL_PWR_CELLS; i++) {
        lv_obj_t *cell = nina_land_area(w->power, 0, 2, RL_W / RL_PWR_CELLS, RL_PWR_H - 4);
        lv_obj_set_style_pad_hor(cell, RL_CELL_PAD, 0);
        if (i > 0) {
            lv_obj_set_style_border_side(cell, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(cell, 1, 0);
        }
        w->cell[i] = cell;
        w->pwr_title[i] = nina_land_cap(cell, "", 0, 0, LV_PCT(100), LV_TEXT_ALIGN_CENTER);
        w->pwr_value[i] = nina_land_label(cell, &lv_font_montserrat_26, "",
                                          0, 19, LV_PCT(100), 30, LV_TEXT_ALIGN_CENTER);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(w->power, LV_OBJ_FLAG_HIDDEN);
}

static void rl_write_power(rail_land_t *w, const nina_client_t *d)
{
    nina_land_power_t pw[RL_PWR_CELLS];
    const int n = nina_land_power_fill(d, pw);

    nina_land_show(w->power, n > 0);
    if (n <= 0) return;

    for (int i = 0; i < n; i++) {
        ui_label_set_text(w->pwr_value[i], pw[i].value);
        ui_label_set_text(w->pwr_title[i], pw[i].title);
    }
    if (n == w->power_n) return;
    w->power_n = n;

    /* The divider is the left border of a cell, so it sits on the cell edge. */
    for (int i = 0; i < RL_PWR_CELLS; i++) {
        if (i < n) {
            const int x = nina_land_cell_x(i, n, RL_W);
            lv_obj_set_x(w->cell[i], x);
            lv_obj_set_width(w->cell[i], nina_land_cell_x(i + 1, n, RL_W) - x);
        }
        nina_land_show(w->cell[i], i < n);
    }
}

/* ---- create -------------------------------------------------------------- */

static void rl_build_names(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page)
{
    w->ident = nina_land_label(page, &lv_font_montserrat_20, "N.I.N.A.",
                               RL_X, 10, RL_NAME_W, 26, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_target = nina_land_label(page, UI_FIT_LADDER_NAME[0], "----",
                                        RL_X, 36, RL_NAME_W, 48, LV_TEXT_ALIGN_LEFT);
    rl_tap(page, RL_X, 8, RL_NAME_W, 78, NINA_TAP_CAPTURE);

    p->alt.lbl_safety = nina_land_label(page, &lv_font_material_safety, "",
                                        594, 28, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->alt.lbl_safety, LV_LABEL_LONG_CLIP);

    w->cap[RL_CAP_SEQ] = nina_land_cap(page, "SEQUENCE", RL_PIC_X, 14, RL_SEQ_W,
                                       LV_TEXT_ALIGN_RIGHT);
    w->sequence = nina_land_label(page, RL_SEQ_LADDER[0], "----",
                                  RL_PIC_X, 38, RL_SEQ_W, 34, LV_TEXT_ALIGN_RIGHT);
    w->cap[RL_CAP_STEP] = nina_land_cap(page, "STEP", RL_STEP_X, 14, RL_STEP_W,
                                        LV_TEXT_ALIGN_RIGHT);
    p->alt.lbl_seq_step = nina_land_label(page, RL_SEQ_LADDER[0], "----",
                                          RL_STEP_X, 38, RL_STEP_W, 34, LV_TEXT_ALIGN_RIGHT);
    rl_tap(page, RL_PIC_X, 8, RL_PIC_W, 78, NINA_TAP_SEQUENCE);

    w->rule = nina_land_area(page, RL_X, 90, RL_W, 1);
    lv_obj_set_style_bg_opa(w->rule, LV_OPA_COVER, 0);
}

/* One trend band at row @p y: caption over value, graph beside them. Returns
 * the value label. */
static lv_obj_t *rl_build_band(rail_land_t *w, lv_obj_t *page, int cap, const char *title, int y,
                               nina_land_spark_t *spark, int inst, nina_land_metric_t metric,
                               nina_tap_target_t tap)
{
    w->cap[cap] = nina_land_label(page, &lv_font_montserrat_20, title,
                                  RL_X, y + 26, RL_VALUE_W, 24, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_letter_space(w->cap[cap], 1, 0);
    lv_obj_t *value = nina_land_label(page, RL_VALUE_LADDER[0], "--",
                                      RL_X, y + 52, RL_VALUE_W, 66, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(spark, page, RL_SPARK_X, y, RL_SPARK_W, RL_SPARK_H, true);
    nina_land_spark_labels(spark, RL_SPARK_LBL_W);
    nina_land_spark_seed(spark, inst, metric);
    rl_tap(page, RL_X, y, RL_BAND_W, RL_SPARK_H, tap);
    return value;
}

static void rl_build_picture(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page)
{
    /* The box shows only while there is no picture: its rounded corners would
     * cut the picture. Its 1 px border is outside the picture area. */
    w->pic_box = ui_land_box(page, RL_PIC_X - 1, RL_PIC_Y - 1, RL_PIC_W + 2, RL_PIC_H + 2, 16);
    w->no_picture = nina_land_label(w->pic_box, &lv_font_montserrat_20, "No image data",
                                    0, 0, RL_PIC_W, RL_PIC_H, LV_TEXT_ALIGN_CENTER);
    /* The picture arrives prepared for this box and is drawn at 1:1. */
    p->alt.cap_img = lv_image_create(page);
    lv_obj_set_pos(p->alt.cap_img, RL_PIC_X, RL_PIC_Y);
    lv_obj_set_size(p->alt.cap_img, RL_PIC_W, RL_PIC_H);
    lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_src(p->alt.cap_img, NULL);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE);
}

static void rl_build_stars(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page)
{
    const int x = RL_RIGHT - RL_STARS_W;
    w->cap[RL_CAP_STARS] = nina_land_cap(page, "STARS", x, 332, RL_STARS_W, LV_TEXT_ALIGN_RIGHT);
    /* At 44 px the count stands on the baseline of the seconds. */
    p->alt.lbl_stars = nina_land_label(page, RL_STARS_LADDER[0], "--",
                                       x, 356, RL_STARS_W, 49, LV_TEXT_ALIGN_RIGHT);
    rl_tap(page, x, 328, RL_STARS_W, 76, NINA_TAP_STARS);
}

static void rl_build_rail(dashboard_page_t *p, lv_obj_t *page)
{
    /* The spine owns the value and dims the fill while the data is old. */
    lv_obj_t *bar = lv_bar_create(page);
    lv_obj_remove_style_all(bar);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(bar, RL_X, 408);
    lv_obj_set_size(bar, RL_W, 28);
    lv_bar_set_range(bar, 0, 1000);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    p->alt.bar_progress = bar;

    nina_subbar_create(&p->subbar, nina_land_area(page, RL_X, 443, RL_W, 18), 18);
}

/* Cell @p i of the row under the rail: caption over value, centred. The whole
 * cell takes the tap. */
static lv_obj_t *rl_reading(rail_land_t *w, lv_obj_t *page, int i, int cap, const char *title,
                            nina_tap_target_t tap)
{
    const int cell_x = RL_X + nina_land_cell_x(i, RL_READ_CELLS, RL_W);
    const int x = cell_x + RL_CELL_PAD;
    w->cap[cap] = nina_land_cap(page, title, x, 470, RL_READ_W, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *value = nina_land_label(page, RL_READ_LADDER[0], "--", x, 489, RL_READ_W, 37,
                                      LV_TEXT_ALIGN_CENTER);
    rl_tap(page, cell_x, 466, RL_W / RL_READ_CELLS, 64, tap);
    return value;
}

void nina_layout_rail_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    rail_land_t *w = rl_store(page_index);
    if (!p || !parent || !w) return;
    memset(w, 0, sizeof(*w));

    p->alt.inst = page_index;
    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    rl_build_names(p, w, parent);
    p->alt.lbl_rms = rl_build_band(w, parent, RL_CAP_RMS, "RMS", RL_RMS_Y, &p->alt.spark_rms,
                                   page_index, LAND_METRIC_RMS, NINA_TAP_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;
    p->alt.lbl_hfr = rl_build_band(w, parent, RL_CAP_HFR, "HFR", RL_HFR_Y, &p->alt.spark_hfr,
                                   page_index, LAND_METRIC_HFR, NINA_TAP_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;
    rl_build_picture(p, w, parent);
    rl_build_hero(p, w, parent);
    rl_build_stars(p, w, parent);
    rl_build_rail(p, parent);

    p->alt.lbl_filter = rl_reading(w, parent, 0, RL_CAP_FILTER, "FILTER", NINA_TAP_FILTER);
    p->alt.lbl_count = rl_reading(w, parent, 1, RL_CAP_DONE, "COMPLETED", NINA_TAP_FILTER);
    p->alt.lbl_flip = rl_reading(w, parent, 2, RL_CAP_FLIP, "FLIP", NINA_TAP_FLIP);
    p->alt.lbl_limit = rl_reading(w, parent, 3, RL_CAP_LIMIT, "TIME LIMIT", NINA_TAP_SESSION);
    rl_build_power(w, parent);

    p->alt.elapsed_cb = rl_elapsed_cb;
    rl_elapsed_cb(p, -1);

    nina_layout_rail_apply_theme(p);
    nina_layout_image_reattach_capture(page_index);
}

/* ---- view and theme ------------------------------------------------------ */

void nina_layout_rail_set_view(dashboard_page_t *p, nina_view_mode_t mode)
{
    rail_land_t *w = p ? rl_store(p->alt.inst) : NULL;
    if (!w) return;
    /* NUMBERS is what the spine passes while there is no picture. */
    nina_land_show(w->pic_box, mode == NINA_VIEW_NUMBERS);
}

static void rl_set_bar_color(lv_obj_t *bar, uint32_t rgb)
{
    if (!bar) return;
    const lv_color_t c = lv_color_hex(rgb);
    if (!lv_color_eq(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR), c)) {
        lv_obj_set_style_bg_color(bar, c, LV_PART_INDICATOR);
    }
}

void nina_layout_rail_apply_theme(dashboard_page_t *p)
{
    rail_land_t *w = p ? rl_store(p->alt.inst) : NULL;
    if (!w || !w->ident || !current_theme) return;

    const int gb = app_config_get()->color_brightness;
    nina_layout_image_note_theme_switch(p->alt.inst);

    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    lv_obj_t *const texts[] = {
        p->alt.lbl_seq_step, p->alt.lbl_hero, p->alt.lbl_stars, p->alt.lbl_flip, p->alt.lbl_limit,
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        nina_land_set_color(texts[i], text);
    }

    /* RMS, HFR and the shield get their own tone back with the next poll. */
    const uint32_t label = nina_land_tone(LAND_TONE_LABEL, gb);
    lv_obj_t *const labels[] = {
        p->alt.lbl_hero_unit, w->idle, w->no_picture, p->alt.lbl_rms, p->alt.lbl_hfr,
        p->alt.lbl_safety,
    };
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        nina_land_set_color(labels[i], label);
    }
    for (int i = 0; i < RL_CAP_N; i++) nina_land_set_color(w->cap[i], label);

    nina_land_set_color(w->ident, nina_land_tone(LAND_TONE_OK, gb));
    nina_land_set_color(p->alt.lbl_target, nina_land_tone(LAND_TONE_TARGET, gb));
    nina_land_set_color(w->sequence, nina_land_tone(LAND_TONE_HEADER, gb));

    const lv_color_t border = lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb));
    lv_obj_set_style_bg_color(w->rule, border, 0);
    lv_obj_set_style_bg_color(p->alt.bar_progress, border, LV_PART_MAIN);
    lv_obj_set_style_border_color(w->pic_box, border, 0);
    lv_obj_set_style_bg_color(w->pic_box, lv_color_hex(nina_land_tone(LAND_TONE_CARD, gb)), 0);
    for (int i = 0; i < RL_PWR_CELLS; i++) {
        lv_obj_set_style_border_color(w->cell[i], border, 0);
        nina_land_set_color(w->pwr_value[i], text);
        nina_land_set_color(w->pwr_title[i], label);
    }

    const uint32_t fc = nina_land_filter_tone(p->subbar.cached_filter, p->alt.inst, gb);
    nina_land_set_color(p->alt.lbl_filter, fc);
    nina_land_set_color(p->alt.lbl_count, fc);
    rl_set_bar_color(p->alt.bar_progress, fc);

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

static void rl_write_reading(lv_obj_t *lbl, const char *text)
{
    ui_label_set_text(lbl, text);
    ui_fit_label(lbl, RL_READ_LADDER, RL_READ_LADDER_N, RL_READ_W);
}

/* Filter and images done. A name too long for the smallest face is cut before
 * the count, so the count is always shown whole. */
static void rl_write_filter(lv_obj_t *lbl, const nina_client_t *d)
{
    char name[sizeof(d->current_filter)];
    char count[32] = "";
    char buf[80];
    const char *dots = "";

    snprintf(name, sizeof(name), "%s", d->current_filter[0] ? d->current_filter : "--");
    if (d->exposure_iterations > 0) {
        snprintf(count, sizeof(count), " x %d/%d", d->exposure_count, d->exposure_iterations);
    }
    for (;;) {
        snprintf(buf, sizeof(buf), "%s%s%s", name, dots, count);
        lv_point_t size;
        lv_text_get_size(&size, buf, RL_READ_LADDER[RL_READ_LADDER_N - 1], 0, 0,
                         LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        size_t n = strlen(name);
        if (size.x <= RL_READ_W || n == 0) break;
        do {
            n--;
        } while (n > 0 && ((uint8_t)name[n] & 0xC0) == 0x80);   /* whole UTF-8 characters */
        name[n] = '\0';
        dots = "...";
    }
    rl_write_reading(lbl, buf);
}

void nina_layout_rail_update(dashboard_page_t *p, const nina_client_t *d,
                             int instance_idx, int gb)
{
    rail_land_t *w = rl_store(instance_idx);
    if (!p || !d || !w || !w->ident || !current_theme) return;
    char buf[64];

    nina_land_ident_write(w->ident, d, gb);
    nina_land_shield_write(p->alt.lbl_safety, d, gb);

    ui_label_set_text(p->alt.lbl_target, d->target_name[0] ? d->target_name : "----");
    ui_fit_label(p->alt.lbl_target, UI_FIT_LADDER_NAME, UI_FIT_LADDER_NAME_N, RL_NAME_W);
    ui_label_set_text(w->sequence, d->container_name[0] ? d->container_name : "----");
    ui_fit_label(w->sequence, RL_SEQ_LADDER, RL_LADDER_N(RL_SEQ_LADDER), RL_SEQ_W);
    ui_label_set_text(p->alt.lbl_seq_step, d->container_step[0] ? d->container_step : "----");
    ui_fit_label(p->alt.lbl_seq_step, RL_SEQ_LADDER, RL_LADDER_N(RL_SEQ_LADDER), RL_STEP_W);

    const int stars_w = (d->exposure_total >= 1000.0f) ? RL_STARS_W_LONG : RL_STARS_W;
    nina_land_stars_write(p->alt.lbl_stars, d);
    lv_obj_set_x(p->alt.lbl_stars, RL_RIGHT - stars_w);
    ui_fit_label(p->alt.lbl_stars, RL_STARS_LADDER, RL_LADDER_N(RL_STARS_LADDER), stars_w);
    nina_land_rms_write(p->alt.lbl_rms, d, instance_idx, gb, true);
    ui_fit_label(p->alt.lbl_rms, RL_VALUE_LADDER, RL_LADDER_N(RL_VALUE_LADDER), RL_VALUE_W);
    nina_land_hfr_write(p->alt.lbl_hfr, d, instance_idx, gb);
    ui_fit_label(p->alt.lbl_hfr, RL_VALUE_LADDER, RL_LADDER_N(RL_VALUE_LADDER), RL_VALUE_W);

    nina_subbar_update(&p->subbar, d, instance_idx, gb);

    const uint32_t fc = nina_land_filter_tone(d->current_filter, instance_idx, gb);
    rl_write_filter(p->alt.lbl_filter, d);
    nina_land_set_color(p->alt.lbl_filter, fc);
    nina_land_done_text(d, buf, sizeof(buf));
    rl_write_reading(p->alt.lbl_count, buf);
    nina_land_set_color(p->alt.lbl_count, fc);
    rl_set_bar_color(p->alt.bar_progress, fc);

    nina_land_flip_text(d, buf, sizeof(buf));
    rl_write_reading(p->alt.lbl_flip, buf);

    char cap[24];
    nina_land_limit_text(d, cap, sizeof(cap), buf, sizeof(buf));
    ui_label_set_text(w->cap[RL_CAP_LIMIT], cap);
    rl_write_reading(p->alt.lbl_limit, buf);

    rl_write_power(w, d);

    if (d->exposure_total <= 0.0f) rl_elapsed_cb(p, -1);
}
