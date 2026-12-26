/**
 * @file nina_layout_image_landscape.c
 * @brief Layout 1 (Image-forward) on the 1024x600 landscape panel.
 *
 * The whole picture on the left with nothing drawn over it, the readings in a
 * column beside it, the target name and the safety shield below, the image
 * blocks along the bottom edge. The retained picture itself lives in
 * nina_layout_image.c, which every family compiles.
 *
 * All rectangles are panel pixels. The page root is the full panel.
 */

#include "nina_layout_alt.h"

#include <stdio.h>

#include "app_config.h"
#include "nina_layout_common_landscape.h"
#include "themes.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_hanken_bold_72);
LV_FONT_DECLARE(lv_font_hanken_bold_52);
LV_FONT_DECLARE(lv_font_hanken_bold_32);
LV_FONT_DECLARE(lv_font_hanken_bold_28);

/* Picture box: nina_layout_capture_request_size() asks for this size. */
#define IL_PIC_W      780
#define IL_PIC_H      516

/* Readings column. */
#define IL_COL_X      798
#define IL_COL_W      208
#define IL_COL_R      (IL_COL_X + IL_COL_W)
#define IL_VALUE_W    144     /* RMS and HFR, right of their caption */
#define IL_COUNT_GAP  10      /* exposure length -> image count */

#define IL_NAME_W     916
#define IL_BLOCKS_Y   586
#define IL_BLOCKS_H   14

/* p->alt.lbl_caption[] slots of this layout. */
enum { IL_CAP_RMS, IL_CAP_HFR, IL_CAP_NO_PICTURE };

#define IL_FIT(label, ladder, w) \
    ui_fit_label((label), (ladder), (int)(sizeof(ladder) / sizeof((ladder)[0])), (w))

/* Transparent box that takes taps or holds the image blocks. */
static lv_obj_t *il_area(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *a = lv_obj_create(parent);
    lv_obj_remove_style_all(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(a, x, y);
    lv_obj_set_size(a, w, h);
    return a;
}

static lv_obj_t *il_caption(lv_obj_t *parent, const char *text, int y)
{
    lv_obj_t *l = nina_land_label(parent, &lv_font_montserrat_22, text,
                                  IL_COL_X, y, 60, 26, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    return l;
}

/* Sole writer of the seconds: the sub bar's 200 ms tick, -1 when idle. */
static void il_elapsed_cb(void *ud, int secs)
{
    dashboard_page_t *p = (dashboard_page_t *)ud;
    if (!p || !p->alt.lbl_elapsed) return;
    char buf[16] = "--s";
    if (secs >= 0) snprintf(buf, sizeof(buf), "%ds", secs);
    ui_label_set_text(p->alt.lbl_elapsed, buf);
}

/* Each graph is drawn in the colour of its reading. */
static void il_tone_series(lv_obj_t *chart, lv_chart_series_t *ser, lv_obj_t *reading)
{
    if (!chart || !ser) return;
    const lv_color_t c = lv_obj_get_style_text_color(reading, LV_PART_MAIN);
    if (!lv_color_eq(lv_chart_get_series_color(chart, ser), c)) {
        lv_chart_set_series_color(chart, ser, c);
    }
}

void nina_layout_image_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    if (!p || !parent) return;

    p->alt.inst = page_index;
    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* The picture arrives prepared for this box and is drawn at 1:1. */
    p->alt.lbl_caption[IL_CAP_NO_PICTURE] = nina_land_label(parent, &lv_font_montserrat_20,
        "No image data", 0, 0, IL_PIC_W, IL_PIC_H, LV_TEXT_ALIGN_CENTER);
    p->alt.cap_img = lv_image_create(parent);
    lv_obj_set_pos(p->alt.cap_img, 0, 0);
    lv_obj_set_size(p->alt.cap_img, IL_PIC_W, IL_PIC_H);
    lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_src(p->alt.cap_img, NULL);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE);
    nina_layout_image_reattach_capture(page_index);

    p->alt.lbl_seq_step = nina_land_label(parent, &lv_font_montserrat_24, "--",
        IL_COL_X, 14, IL_COL_W, 30, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_seq_step, NINA_TAP_SEQUENCE);

    p->alt.lbl_elapsed = nina_land_label(parent, &lv_font_hanken_bold_72, "--s",
        IL_COL_X, 73, IL_COL_W, 72, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_elapsed, NINA_TAP_EXPOSURE);

    p->alt.lbl_exp_total = nina_land_label(parent, &lv_font_hanken_bold_28, "",
        IL_COL_X, 145, 120, 34, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_count = nina_land_label(parent, &lv_font_hanken_bold_28, "--",
        0, 145, IL_COL_W, 34, LV_TEXT_ALIGN_RIGHT);
    /* The right edge stays put while il_write_count() changes the width. */
    lv_obj_set_align(p->alt.lbl_count, LV_ALIGN_TOP_RIGHT);
    lv_obj_set_x(p->alt.lbl_count, IL_COL_R - screen_w());
    nina_dashboard_bind_tap(p->alt.lbl_count, NINA_TAP_SEQUENCE);

    p->alt.lbl_filter = nina_land_label(parent, &lv_font_montserrat_22, "--",
        IL_COL_X, 179, IL_COL_W, 26, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_filter, NINA_TAP_FILTER);

    /* RMS and HFR: caption, value and trend graph, one tap area each. */
    nina_dashboard_bind_tap(il_area(parent, IL_COL_X, 234, IL_COL_W, 123), NINA_TAP_RMS);
    p->alt.lbl_caption[IL_CAP_RMS] = il_caption(parent, "RMS", 259);
    p->alt.lbl_rms = nina_land_label(parent, &lv_font_hanken_bold_52, "--",
        IL_COL_R - IL_VALUE_W, 234, IL_VALUE_W, 55, LV_TEXT_ALIGN_RIGHT);
    nina_land_spark_create(&p->alt.spark_rms, parent, IL_COL_X, 288, IL_COL_W, 68, true);
    nina_land_spark_seed(&p->alt.spark_rms, page_index, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;

    nina_dashboard_bind_tap(il_area(parent, IL_COL_X, 385, IL_COL_W, 123), NINA_TAP_HFR);
    p->alt.lbl_caption[IL_CAP_HFR] = il_caption(parent, "HFR", 410);
    p->alt.lbl_hfr = nina_land_label(parent, &lv_font_hanken_bold_52, "--",
        IL_COL_R - IL_VALUE_W, 385, IL_VALUE_W, 55, LV_TEXT_ALIGN_RIGHT);
    nina_land_spark_create(&p->alt.spark_hfr, parent, IL_COL_X, 440, IL_COL_W, 68, true);
    nina_land_spark_seed(&p->alt.spark_hfr, page_index, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;

    p->alt.lbl_target = nina_land_label(parent, &lv_font_montserrat_36, "--",
        20, 529, IL_NAME_W, 43, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_target, NINA_TAP_CAPTURE);
    p->alt.lbl_safety = nina_land_label(parent, &lv_font_material_safety, "",
        958, 531, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->alt.lbl_safety, LV_LABEL_LONG_CLIP);

    /* The spine drives the blocks, and through them the seconds. */
    nina_subbar_create(&p->subbar, il_area(parent, 0, IL_BLOCKS_Y, LV_PCT(100), IL_BLOCKS_H),
                       IL_BLOCKS_H);
    nina_subbar_set_elapsed_cb(&p->subbar, il_elapsed_cb, p);

    nina_layout_image_apply_theme(p);
}

void nina_layout_image_set_view(dashboard_page_t *p, nina_view_mode_t mode)
{
    if (!p) return;
    /* NUMBERS is what the spine passes while there is no picture. */
    nina_land_show(p->alt.lbl_caption[IL_CAP_NO_PICTURE], mode == NINA_VIEW_NUMBERS);
}

void nina_layout_image_apply_theme(dashboard_page_t *p)
{
    if (!p || !p->alt.cap_img || !current_theme) return;

    const int gb = app_config_get()->color_brightness;
    nina_layout_image_note_theme_switch(p->alt.inst);

    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    nina_land_set_color(p->alt.lbl_elapsed, text);
    nina_land_set_color(p->alt.lbl_exp_total, text);
    nina_land_set_color(p->alt.lbl_count, text);

    const uint32_t label = nina_land_tone(LAND_TONE_LABEL, gb);
    nina_land_set_color(p->alt.lbl_caption[IL_CAP_RMS], label);
    nina_land_set_color(p->alt.lbl_caption[IL_CAP_HFR], label);
    nina_land_set_color(p->alt.lbl_caption[IL_CAP_NO_PICTURE], label);

    nina_land_set_color(p->alt.lbl_seq_step, nina_land_tone(LAND_TONE_HEADER, gb));
    nina_land_set_color(p->alt.lbl_target, nina_land_tone(LAND_TONE_NAME, gb));
    nina_land_set_color(p->alt.lbl_filter,
                        nina_land_filter_tone(p->subbar.cached_filter, p->alt.inst, gb));

    /* These depend on the live data: the next poll writes their own colour. */
    nina_land_set_color(p->alt.lbl_safety, label);
    nina_land_set_color(p->alt.lbl_rms, nina_land_tone(LAND_TONE_RMS, gb));
    nina_land_set_color(p->alt.lbl_hfr, nina_land_tone(LAND_TONE_HFR, gb));
    il_tone_series(p->rms_chart, p->rms_ser, p->alt.lbl_rms);
    il_tone_series(p->hfr_chart, p->hfr_ser, p->alt.lbl_hfr);
    nina_land_spark_limits(&p->alt.spark_rms, p->alt.inst, LAND_METRIC_RMS, gb);
    nina_land_spark_limits(&p->alt.spark_hfr, p->alt.inst, LAND_METRIC_HFR, gb);
}

/* "/ 1200s" at the left and "5 / 12" at the right of one row. The count steps
 * down when the two would meet. */
static void il_write_count(dashboard_page_t *p, const nina_client_t *d)
{
    static const lv_font_t *const fonts[] = {
        &lv_font_hanken_bold_28, &lv_font_montserrat_22,
        &lv_font_montserrat_20, &lv_font_montserrat_16,
    };
    char total_txt[16] = "";
    int total = (int)d->exposure_total;
    if (total > 9999) total = 9999;
    if (total > 0) snprintf(total_txt, sizeof(total_txt), "/ %ds", total);
    ui_label_set_text(p->alt.lbl_exp_total, total_txt);

    char buf[32];
    const int target = d->exposure_iterations;
    int done = d->exposure_count;
    if (done < 0) done = 0;
    if (target > 0 && done > target) done = target;
    if (target > 0) {
        snprintf(buf, sizeof(buf), "%d / %d", done, target);
    } else {
        snprintf(buf, sizeof(buf), "%d", done);
    }
    ui_label_set_text(p->alt.lbl_count, buf);

    lv_point_t sz = { 0, 0 };
    lv_text_get_size(&sz, total_txt, &lv_font_hanken_bold_28, 0, 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    IL_FIT(p->alt.lbl_count, fonts, IL_COL_W - IL_COUNT_GAP - (int)sz.x);
}

void nina_layout_image_update(dashboard_page_t *p, const nina_client_t *d,
                              int instance_idx, int gb)
{
    static const lv_font_t *const name_fonts[] = {
        &lv_font_montserrat_36, &lv_font_montserrat_32, &lv_font_montserrat_28,
        &lv_font_montserrat_24, &lv_font_montserrat_20,
    };
    static const lv_font_t *const filter_fonts[] = {
        &lv_font_montserrat_22, &lv_font_montserrat_20, &lv_font_montserrat_18,
    };
    static const lv_font_t *const value_fonts[] = {
        &lv_font_hanken_bold_52, &lv_font_hanken_bold_32,
    };
    if (!p || !d || !p->alt.cap_img || !current_theme) return;

    p->alt.inst = instance_idx;

    nina_land_shield_write(p->alt.lbl_safety, d, gb);
    ui_label_set_text(p->alt.lbl_seq_step, d->container_step[0] != '\0' ? d->container_step : "--");
    ui_label_set_text(p->alt.lbl_target, d->target_name[0] != '\0' ? d->target_name : "--");
    IL_FIT(p->alt.lbl_target, name_fonts, IL_NAME_W);

    /* The spine owns the blocks' progress and theme. */
    nina_subbar_update(&p->subbar, d, instance_idx, gb);

    il_write_count(p, d);
    ui_label_set_text(p->alt.lbl_filter, d->current_filter[0] != '\0' ? d->current_filter : "--");
    IL_FIT(p->alt.lbl_filter, filter_fonts, IL_COL_W);
    nina_land_set_color(p->alt.lbl_filter,
                        nina_land_filter_tone(d->current_filter, instance_idx, gb));

    nina_land_rms_write(p->alt.lbl_rms, d, instance_idx, gb, true);
    IL_FIT(p->alt.lbl_rms, value_fonts, IL_VALUE_W);
    il_tone_series(p->rms_chart, p->rms_ser, p->alt.lbl_rms);
    nina_land_hfr_write(p->alt.lbl_hfr, d, instance_idx, gb);
    IL_FIT(p->alt.lbl_hfr, value_fonts, IL_VALUE_W);
    il_tone_series(p->hfr_chart, p->hfr_ser, p->alt.lbl_hfr);

    /* The tick writes the seconds; only the idle reset lives here. */
    if (d->exposure_total <= 0.0f) il_elapsed_cb(p, -1);
}
