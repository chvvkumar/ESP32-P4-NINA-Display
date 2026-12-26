/**
 * @file nina_layout_rail_landscape.c
 * @brief Layout 5 (Night rail) on the 1024x600 landscape panel.
 *
 * Names and the running seconds on the left, a small picture with the RMS and
 * HFR trends on the right, and across the full width the exposure rail with the
 * planned images under it, four readings and the power strip.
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
#include "nina_layout_common_landscape.h"
#include "themes.h"
#include "ui_landscape.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_hanken_black_182);
LV_FONT_DECLARE(lv_font_hanken_bold_64);

#define RL_X             32
#define RL_W            960
#define RL_NAME_W       616

/* Tap area of the seconds. The digits stand on the same baseline as "s". */
#define RL_HERO_X        26
#define RL_HERO_Y       172
#define RL_HERO_W       440
#define RL_HERO_H       190
#define RL_HERO_BASE    331          /* baseline, panel pixels */
#define RL_HERO_SPACE   (-4)
#define RL_UNIT_GAP       4          /* 8 px less the digits' letter spacing */

/* Picture area: nina_layout_capture_request_size() asks for this size. */
#define RL_PIC_X        673
#define RL_PIC_Y         17
#define RL_PIC_W        318
#define RL_PIC_H        212

#define RL_VALUE_W      136          /* RMS and HFR value, up to the graph */

#define RL_FILTER_W     410

#define RL_PWR_Y        526
#define RL_PWR_H         66
#define RL_PWR_CELLS      6
#define RL_PWR_PAD        8
#define RL_PWR_VALUE_W  110          /* room for "888.8W" at 26 px */

enum {
    RL_CAP_STARS, RL_CAP_RMS, RL_CAP_HFR, RL_CAP_FILTER, RL_CAP_DONE, RL_CAP_FLIP, RL_CAP_LIMIT,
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
    uint32_t  power_sig;             /* titles the cell widths were made for */
} rail_land_t;

static rail_land_t s_rl[MAX_NINA_INSTANCES];

static const lv_font_t *const RL_VALUE_LADDER[] = {
    &lv_font_montserrat_44, &lv_font_montserrat_40, &lv_font_montserrat_36,
};
#define RL_VALUE_LADDER_N  (int)(sizeof(RL_VALUE_LADDER) / sizeof(RL_VALUE_LADDER[0]))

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
    const lv_font_t *digits = &lv_font_hanken_black_182;
    const lv_font_t *idle = &lv_font_hanken_bold_64;

    const ui_land_rect_t box = { RL_HERO_X, RL_HERO_Y, RL_HERO_W, RL_HERO_H };
    lv_obj_t *row = nina_land_secs_create(page, box, digits, RL_HERO_SPACE, RL_UNIT_GAP,
        RL_HERO_Y + RL_HERO_H - RL_HERO_BASE - digits->base_line, LV_FLEX_ALIGN_START,
        &p->alt.lbl_hero, &p->alt.lbl_hero_unit);
    nina_dashboard_bind_tap(row, NINA_TAP_EXPOSURE);

    w->idle = nina_land_label(page, idle, "--", RL_HERO_X,
                              RL_HERO_BASE + idle->base_line - idle->line_height,
                              200, idle->line_height, LV_TEXT_ALIGN_LEFT);
}

/* ---- power strip --------------------------------------------------------- */

/* Cell widths that add up to @p total. Each cell gets the room its text wants
 * (@p want) and an equal share of the rest. When the texts want more than there
 * is, every cell keeps @p min and the texts share what is left. */
static void rl_cell_widths(const int *want, int n, int min, int total, int *out)
{
    if (n <= 0) return;
    int sum = 0;
    for (int i = 0; i < n; i++) sum += want[i];
    const int rest = total - sum;
    const int over = sum - n * min;
    int used = 0;
    for (int i = 0; i < n; i++) {
        out[i] = (rest >= 0 || over <= 0)
               ? want[i] + rest / n
               : min + (want[i] - min) * (total - n * min) / over;
        used += out[i];
    }
    out[n - 1] += total - used;
}

static void rl_build_power(rail_land_t *w, lv_obj_t *page)
{
    w->power = nina_land_area(page, RL_X, RL_PWR_Y, RL_W, RL_PWR_H);
    nina_dashboard_bind_tap(w->power, NINA_TAP_POWER);
    for (int i = 0; i < RL_PWR_CELLS; i++) {
        lv_obj_t *cell = nina_land_area(w->power, 0, 0, RL_W / RL_PWR_CELLS, RL_PWR_H);
        lv_obj_set_style_pad_hor(cell, RL_PWR_PAD, 0);
        if (i > 0) {
            lv_obj_set_style_border_side(cell, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(cell, 1, 0);
        }
        w->cell[i] = cell;
        w->pwr_value[i] = nina_land_label(cell, &lv_font_montserrat_26, "",
                                          0, 534 - RL_PWR_Y, LV_PCT(100), 30, LV_TEXT_ALIGN_CENTER);
        w->pwr_title[i] = nina_land_label(cell, &lv_font_montserrat_16, "",
                                          0, 564 - RL_PWR_Y, LV_PCT(100), 20, LV_TEXT_ALIGN_CENTER);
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

    uint32_t sig = 2166136261u;                /* FNV-1a over all titles */
    for (int i = 0; i < n; i++) {
        ui_label_set_text(w->pwr_value[i], pw[i].value);
        ui_label_set_text(w->pwr_title[i], pw[i].title);
        for (const char *c = pw[i].title; *c; c++) sig = (sig ^ (uint8_t)*c) * 16777619u;
        sig = (sig ^ 0xffu) * 16777619u;
    }
    if (sig == w->power_sig) return;
    w->power_sig = sig;

    int want[RL_PWR_CELLS], width[RL_PWR_CELLS];
    const int frame = 2 * RL_PWR_PAD + 2;      /* padding, divider, rounding */
    for (int i = 0; i < n; i++) {
        lv_point_t size;
        lv_text_get_size(&size, pw[i].title, &lv_font_montserrat_16, 0, 0,
                         LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        want[i] = LV_MAX((int)size.x, RL_PWR_VALUE_W) + frame;
    }
    rl_cell_widths(want, n, RL_PWR_VALUE_W + frame, RL_W, width);
    int x = 0;
    for (int i = 0; i < RL_PWR_CELLS; i++) {
        if (i < n) {
            lv_obj_set_pos(w->cell[i], x, 0);
            lv_obj_set_width(w->cell[i], width[i]);
            x += width[i];
        }
        nina_land_show(w->cell[i], i < n);
    }
}

/* ---- create -------------------------------------------------------------- */

static void rl_build_names(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page)
{
    w->ident = nina_land_label(page, &lv_font_montserrat_20, "N.I.N.A.",
                               RL_X, 14, 560, 24, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_safety = nina_land_label(page, &lv_font_material_safety, "",
                                        606, 6, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->alt.lbl_safety, LV_LABEL_LONG_CLIP);

    p->alt.lbl_target = nina_land_label(page, UI_FIT_LADDER_NAME[0], "----",
                                        RL_X, 40, RL_NAME_W, 52, LV_TEXT_ALIGN_LEFT);
    rl_tap(page, RL_X, 40, RL_NAME_W, 52, NINA_TAP_CAPTURE);

    w->sequence = nina_land_label(page, &lv_font_montserrat_20, "----",
                                  RL_X, 96, 332, 28, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_seq_step = nina_land_label(page, &lv_font_montserrat_20, "----",
                                          380, 96, 268, 28, LV_TEXT_ALIGN_RIGHT);
    rl_tap(page, RL_X, 92, RL_NAME_W, 44, NINA_TAP_SEQUENCE);

    w->rule = nina_land_area(page, RL_X, 138, RL_NAME_W, 1);
    lv_obj_set_style_bg_opa(w->rule, LV_OPA_COVER, 0);
}

static void rl_build_right(dashboard_page_t *p, rail_land_t *w, lv_obj_t *page, int inst)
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

    w->cap[RL_CAP_RMS] = nina_land_cap(page, "RMS", 672, 238, 95, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_rms = nina_land_label(page, &lv_font_montserrat_44, "--",
                                     672, 258, RL_VALUE_W, 46, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_rms, page, 812, 241, 180, 60, false);
    nina_land_spark_seed(&p->alt.spark_rms, inst, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;
    rl_tap(page, 672, 238, 320, 66, NINA_TAP_RMS);

    w->cap[RL_CAP_HFR] = nina_land_cap(page, "HFR", 672, 314, 102, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_hfr = nina_land_label(page, &lv_font_montserrat_44, "--",
                                     672, 334, RL_VALUE_W, 46, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_hfr, page, 812, 317, 180, 60, false);
    nina_land_spark_seed(&p->alt.spark_hfr, inst, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;
    rl_tap(page, 672, 314, 320, 66, NINA_TAP_HFR);
}

static void rl_build_rail(dashboard_page_t *p, lv_obj_t *page)
{
    /* The spine owns the value and dims the fill while the data is old. */
    lv_obj_t *bar = lv_bar_create(page);
    lv_obj_remove_style_all(bar);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(bar, RL_X, 396);
    lv_obj_set_size(bar, RL_W, 28);
    lv_bar_set_range(bar, 0, 1000);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    p->alt.bar_progress = bar;

    nina_subbar_create(&p->subbar, nina_land_area(page, RL_X, 432, RL_W, 16), 16);
}

/* One reading of the row under the rail: caption over value, one tap area. */
static lv_obj_t *rl_reading(rail_land_t *w, lv_obj_t *page, int cap, const char *title,
                            int x, int width, lv_text_align_t align, nina_tap_target_t tap)
{
    w->cap[cap] = nina_land_cap(page, title, x, 461, width, align);
    lv_obj_t *value = nina_land_label(page, &lv_font_montserrat_28, "--", x, 481, width, 34, align);
    rl_tap(page, x, 454, width, 66, tap);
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
    rl_build_hero(p, w, parent);
    p->alt.lbl_stars = nina_land_label(parent, &lv_font_montserrat_48, "--",
                                       474, 234, 174, 53, LV_TEXT_ALIGN_RIGHT);
    w->cap[RL_CAP_STARS] = nina_land_cap(parent, "STARS", 474, 287, 174, LV_TEXT_ALIGN_RIGHT);
    rl_tap(parent, 474, 234, 174, 72, NINA_TAP_STARS);
    rl_build_right(p, w, parent, page_index);
    rl_build_rail(p, parent);

    p->alt.lbl_filter = rl_reading(w, parent, RL_CAP_FILTER, "FILTER", RL_X, RL_FILTER_W,
                                   LV_TEXT_ALIGN_LEFT, NINA_TAP_FILTER);
    p->alt.lbl_count = rl_reading(w, parent, RL_CAP_DONE, "COMPLETED", 452, 240,
                                  LV_TEXT_ALIGN_LEFT, NINA_TAP_FILTER);
    p->alt.lbl_flip = rl_reading(w, parent, RL_CAP_FLIP, "FLIP", 702, 160,
                                 LV_TEXT_ALIGN_LEFT, NINA_TAP_FLIP);
    p->alt.lbl_limit = rl_reading(w, parent, RL_CAP_LIMIT, "TIME LIMIT", 872, 120,
                                  LV_TEXT_ALIGN_RIGHT, NINA_TAP_SESSION);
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
    ui_label_set_text(p->alt.lbl_seq_step, d->container_step[0] ? d->container_step : "----");

    nina_land_stars_write(p->alt.lbl_stars, d);
    nina_land_rms_write(p->alt.lbl_rms, d, instance_idx, gb, true);
    ui_fit_label(p->alt.lbl_rms, RL_VALUE_LADDER, RL_VALUE_LADDER_N, RL_VALUE_W);
    nina_land_hfr_write(p->alt.lbl_hfr, d, instance_idx, gb);
    ui_fit_label(p->alt.lbl_hfr, RL_VALUE_LADDER, RL_VALUE_LADDER_N, RL_VALUE_W);

    nina_subbar_update(&p->subbar, d, instance_idx, gb);

    const char *filter = d->current_filter[0] ? d->current_filter : "--";
    const uint32_t fc = nina_land_filter_tone(filter, instance_idx, gb);
    if (d->exposure_iterations > 0) {
        snprintf(buf, sizeof(buf), "%s x %d/%d", filter, d->exposure_count, d->exposure_iterations);
    } else {
        snprintf(buf, sizeof(buf), "%s", filter);
    }
    ui_label_set_text(p->alt.lbl_filter, buf);
    ui_fit_label(p->alt.lbl_filter, UI_FIT_LADDER_NAME_28, UI_FIT_LADDER_NAME_28_N, RL_FILTER_W);
    nina_land_set_color(p->alt.lbl_filter, fc);
    nina_land_done_text(d, buf, sizeof(buf));
    ui_label_set_text(p->alt.lbl_count, buf);
    nina_land_set_color(p->alt.lbl_count, fc);
    rl_set_bar_color(p->alt.bar_progress, fc);

    nina_land_flip_text(d, buf, sizeof(buf));
    ui_label_set_text(p->alt.lbl_flip, buf);

    char cap[24];
    nina_land_limit_text(d, cap, sizeof(cap), buf, sizeof(buf));
    ui_label_set_text(w->cap[RL_CAP_LIMIT], cap);
    ui_label_set_text(p->alt.lbl_limit, buf);

    rl_write_power(w, d);

    if (d->exposure_total <= 0.0f) rl_elapsed_cb(p, -1);
}
