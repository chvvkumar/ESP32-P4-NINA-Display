/**
 * @file nina_layout_dashboard_landscape.c
 * @brief Layout 0 (Dashboard) on the 1024x600 landscape panel.
 *
 * Builds the page and stores its widgets in the same dashboard_page_t handles
 * the square grid fills, so nina_dashboard_update.c drives both. Several of its
 * updaters write a handle without a NULL check: every handle set here is needed.
 *
 * All rectangles are panel pixels. The page root is the full panel.
 */

#include "nina_layout_alt.h"

#include <stdio.h>

#include "app_config.h"
#include "nina_layout_common_landscape.h"
#include "themes.h"
#include "ui_landscape.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_montserrat_56);

#define DL_CARD_RADIUS   24

/* Origin of the header card. Its labels are its children, because the update
 * path hides the whole header while the rig is offline. */
#define DL_HEAD_X        16
#define DL_HEAD_Y        14

/* Picture box: nina_layout_capture_request_size() asks for this size. */
#define DL_PIC_X         753
#define DL_PIC_Y         123
#define DL_PIC_W         242
#define DL_PIC_H         166

/* Text rows inside the exposure ring, all centred on x 188. */
#define DL_RING_CX       188

#define DL_POWER_X       25
#define DL_POWER_Y       506
#define DL_POWER_W       974
#define DL_POWER_H       64

/* p->alt.lbl_caption[] slots of this layout. */
enum { DL_CAP_SEQUENCE, DL_CAP_STEP, DL_CAP_NO_PICTURE };

static lv_obj_t *dl_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *card = ui_land_box(parent, x, y, w, h, DL_CARD_RADIUS);
    lv_obj_set_style_border_width(card, 0, 0);   /* same colour as the fill */
    return card;
}

/* Transparent box that only takes taps or groups labels. */
static lv_obj_t *dl_area(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *a = lv_obj_create(parent);
    lv_obj_remove_style_all(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(a, x, y);
    lv_obj_set_size(a, w, h);
    return a;
}

static lv_obj_t *dl_title(lv_obj_t *parent, const lv_font_t *font, const char *text,
                          int x, int y, int w, int h, lv_text_align_t align)
{
    lv_obj_t *l = nina_land_label(parent, font, text, x, y, w, h, align);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    return l;
}

/* Label of the filter row, which lays its two labels out side by side. */
static lv_obj_t *dl_row_label(lv_obj_t *row, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

static void dl_build_ring(dashboard_page_t *p, lv_obj_t *page)
{
    lv_obj_t *arc = lv_arc_create(page);
    p->arc_exposure = arc;
    lv_obj_set_pos(arc, 30, 144);
    lv_obj_set_size(arc, 316, 316);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, ARC_RANGE);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_width(arc, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc,
        lv_color_hex(nina_land_tone(LAND_TONE_PROGRESS, app_config_get()->color_brightness)),
        LV_PART_INDICATOR);

    /* Filter name and loop count, centred as one row on one baseline. The row
     * is as wide as the ring at that height. */
    lv_obj_t *row = dl_area(page, DL_RING_CX - NINA_LAND_FILTER_ROW_W / 2, 219,
                            NINA_LAND_FILTER_ROW_W, 30);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, NINA_LAND_FILTER_ROW_GAP, 0);
    p->lbl_exposure_total = dl_row_label(row, &lv_font_montserrat_28);
    nina_dashboard_bind_tap(p->lbl_exposure_total, NINA_TAP_FILTER);
    p->lbl_loop_count = dl_row_label(row, &lv_font_montserrat_24);

    p->lbl_exposure_current = nina_land_label(page, &lv_font_montserrat_56, "--",
        DL_RING_CX - 120, 257, 240, 62, LV_TEXT_ALIGN_CENTER);

    p->row_filter_total = dl_area(page, DL_RING_CX - 116, 323, 232, 63);
    p->lbl_filter_done_header = dl_title(p->row_filter_total, &lv_font_montserrat_18,
        "COMPLETED", 0, 0, 232, 22, LV_TEXT_ALIGN_CENTER);
    p->lbl_filter_done_value = nina_land_label(p->row_filter_total, &lv_font_montserrat_32,
        "", 0, 25, 232, 38, LV_TEXT_ALIGN_CENTER);
    lv_obj_add_flag(p->row_filter_total, LV_OBJ_FLAG_HIDDEN);
}

static void dl_build_trends(dashboard_page_t *p, lv_obj_t *page, int inst)
{
    p->lbl_rms_title = dl_title(page, &lv_font_montserrat_18, "RMS",
                                391, 128, 133, 22, LV_TEXT_ALIGN_LEFT);
    p->lbl_rms_value = nina_land_label(page, &lv_font_montserrat_56, "--",
                                       391, 150, 140, 62, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_rms, page, 537, 124, 172, 92, true);
    nina_land_spark_seed(&p->alt.spark_rms, inst, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;

    p->lbl_hfr_title = dl_title(page, &lv_font_montserrat_18, "HFR",
                                391, 260, 133, 22, LV_TEXT_ALIGN_LEFT);
    p->lbl_hfr_value = nina_land_label(page, &lv_font_montserrat_56, "--",
                                       391, 282, 140, 62, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_hfr, page, 537, 256, 172, 92, true);
    nina_land_spark_seed(&p->alt.spark_hfr, inst, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;
}

static void dl_build_power(dashboard_page_t *p, lv_obj_t *page)
{
    lv_obj_t *row = dl_area(page, DL_POWER_X, DL_POWER_Y, DL_POWER_W, DL_POWER_H);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);   /* visible cells share the width */

    for (int i = 0; i < MAX_POWER_WIDGETS; i++) {
        lv_obj_t *cell = dl_area(row, 0, 0, 0, DL_POWER_H);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
        p->box_pwr[i] = cell;
        p->lbl_pwr_title[i] = dl_title(cell, &lv_font_montserrat_16, "--",
            0, 513 - DL_POWER_Y, LV_PCT(100), 19, LV_TEXT_ALIGN_CENTER);
        p->lbl_pwr_value[i] = nina_land_label(cell, &lv_font_montserrat_28, "--",
            0, 532 - DL_POWER_Y, LV_PCT(100), 31, LV_TEXT_ALIGN_CENTER);
    }
}

void nina_layout_dashboard_landscape_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    if (!p || !parent) return;

    p->alt.inst = page_index;
    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* Every card is a direct child of this group, which is how a theme change
     * finds them. */
    lv_obj_t *cards = dl_area(parent, 0, 0, LV_PCT(100), LV_PCT(100));
    p->alt.grp_mid = cards;

    /* Header. The spine binds its tap through header_box. */
    p->header_box = dl_card(cards, DL_HEAD_X, DL_HEAD_Y, 992, 84);
    char host[64] = {0};
    char ident[96];
    extract_host_from_url(app_config_get_instance_url(page_index), host, sizeof(host));
    if (host[0] != '\0') {
        snprintf(ident, sizeof(ident), "%s - Not Connected", host);
    } else {
        snprintf(ident, sizeof(ident), "N.I.N.A.");
    }
    p->lbl_instance_name = nina_land_label(p->header_box, &lv_font_montserrat_20, ident,
        37 - DL_HEAD_X, 23 - DL_HEAD_Y, 700, 24, LV_TEXT_ALIGN_LEFT);
    p->lbl_target_name = nina_land_label(p->header_box, &lv_font_montserrat_36, "----",
        37 - DL_HEAD_X, 48 - DL_HEAD_Y, 950, 41, LV_TEXT_ALIGN_LEFT);

    nina_dashboard_bind_tap(dl_card(cards, 16, 110, 344, 384), NINA_TAP_EXPOSURE);
    dl_build_ring(p, parent);

    nina_dashboard_bind_tap(dl_card(cards, 374, 110, 352, 120), NINA_TAP_RMS);
    nina_dashboard_bind_tap(dl_card(cards, 374, 242, 352, 120), NINA_TAP_HFR);
    dl_build_trends(p, parent, page_index);

    /* Time until flip | time limit */
    dl_card(cards, 374, 374, 352, 120);
    nina_dashboard_bind_tap(dl_area(parent, 374, 374, 176, 120), NINA_TAP_FLIP);
    nina_dashboard_bind_tap(dl_area(parent, 550, 374, 176, 120), NINA_TAP_SESSION);
    p->lbl_flip_title = dl_title(parent, &lv_font_montserrat_16, "TIME UNTIL FLIP",
                                 381, 402, 169, 19, LV_TEXT_ALIGN_CENTER);
    p->lbl_flip_value = nina_land_label(parent, &lv_font_montserrat_36, "--",
                                        381, 427, 169, 40, LV_TEXT_ALIGN_CENTER);
    p->lbl_target_time_header = dl_title(parent, &lv_font_montserrat_16, "TIME LIMIT",
                                         550, 402, 169, 19, LV_TEXT_ALIGN_CENTER);
    p->lbl_target_time_value = nina_land_label(parent, &lv_font_montserrat_36, "--",
                                               550, 427, 169, 40, LV_TEXT_ALIGN_CENTER);

    /* Picture and stars. The picture arrives prepared for this box and is drawn
     * at 1:1. */
    dl_card(cards, 740, 110, 268, 252);
    p->alt.lbl_caption[DL_CAP_NO_PICTURE] = nina_land_label(parent, &lv_font_montserrat_20,
        "No image data", DL_PIC_X, DL_PIC_Y, DL_PIC_W, DL_PIC_H, LV_TEXT_ALIGN_CENTER);
    p->alt.cap_img = lv_image_create(parent);
    lv_obj_set_pos(p->alt.cap_img, DL_PIC_X, DL_PIC_Y);
    lv_obj_set_size(p->alt.cap_img, DL_PIC_W, DL_PIC_H);
    lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_src(p->alt.cap_img, NULL);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE);

    nina_dashboard_bind_tap(dl_area(parent, 740, 290, 268, 72), NINA_TAP_STARS);
    p->lbl_stars_header = dl_title(parent, &lv_font_montserrat_18, "STARS",
                                   759, 314, 70, 22, LV_TEXT_ALIGN_LEFT);
    p->lbl_stars_value = nina_land_label(parent, &lv_font_montserrat_40, "--",
                                         829, 301, 160, 48, LV_TEXT_ALIGN_RIGHT);

    /* Sequence, step and safety */
    nina_dashboard_bind_tap(dl_card(cards, 740, 374, 268, 120), NINA_TAP_SEQUENCE);
    p->alt.lbl_caption[DL_CAP_SEQUENCE] = nina_land_cap(parent, "SEQUENCE", 757, 383, 190,
                                                        LV_TEXT_ALIGN_LEFT);
    p->lbl_seq_container = nina_land_label(parent, &lv_font_montserrat_24, "----",
                                           757, 402, 190, 28, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_caption[DL_CAP_STEP] = nina_land_cap(parent, "STEP", 757, 438, 234,
                                                    LV_TEXT_ALIGN_LEFT);
    p->lbl_seq_step = nina_land_label(parent, &lv_font_montserrat_24, "----",
                                      757, 457, 234, 28, LV_TEXT_ALIGN_LEFT);
    p->safety_icon = nina_land_label(parent, &lv_font_material_safety, "",
                                     955, 385, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->safety_icon, LV_LABEL_LONG_CLIP);
    lv_obj_add_flag(p->safety_icon, LV_OBJ_FLAG_HIDDEN);

    nina_dashboard_bind_tap(dl_card(cards, 16, 506, 992, 64), NINA_TAP_POWER);
    dl_build_power(p, parent);

    nina_layout_dashboard_landscape_apply_theme(p);
}

void nina_layout_dashboard_landscape_set_view(dashboard_page_t *p, nina_view_mode_t mode)
{
    if (!p) return;
    /* NUMBERS is what the spine passes while there is no picture. */
    nina_land_show(p->alt.lbl_caption[DL_CAP_NO_PICTURE], mode == NINA_VIEW_NUMBERS);
}

void nina_layout_dashboard_landscape_apply_theme(dashboard_page_t *p)
{
    if (!p || !p->alt.grp_mid || !current_theme) return;

    const int gb = app_config_get()->color_brightness;
    nina_layout_image_note_theme_switch(p->alt.inst);

    const uint32_t n = lv_obj_get_child_count(p->alt.grp_mid);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_set_style_bg_color(lv_obj_get_child(p->alt.grp_mid, (int32_t)i),
                                  lv_color_hex(current_theme->bento_bg), 0);
    }

    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    lv_obj_t *const texts[] = {
        p->lbl_exposure_current, p->lbl_filter_done_header, p->lbl_rms_title, p->lbl_hfr_title,
        p->lbl_flip_title, p->lbl_flip_value, p->lbl_target_time_header,
        p->lbl_target_time_value, p->lbl_stars_header, p->lbl_stars_value, p->lbl_seq_step,
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        nina_land_set_color(texts[i], text);
    }
    for (int i = 0; i < MAX_POWER_WIDGETS; i++) {
        nina_land_set_color(p->lbl_pwr_title[i], text);
        nina_land_set_color(p->lbl_pwr_value[i], text);
    }

    const uint32_t label = nina_land_tone(LAND_TONE_LABEL, gb);
    nina_land_set_color(p->lbl_loop_count, label);
    nina_land_set_color(p->alt.lbl_caption[DL_CAP_SEQUENCE], label);
    nina_land_set_color(p->alt.lbl_caption[DL_CAP_STEP], label);
    nina_land_set_color(p->alt.lbl_caption[DL_CAP_NO_PICTURE], label);

    nina_land_set_color(p->lbl_instance_name,
                        nina_land_tone(p->nina_connected ? LAND_TONE_OK : LAND_TONE_BAD, gb));
    nina_land_set_color(p->lbl_target_name, nina_land_tone(LAND_TONE_TARGET, gb));
    nina_land_set_color(p->lbl_seq_container, nina_land_tone(LAND_TONE_HEADER, gb));

    lv_obj_set_style_arc_color(p->arc_exposure,
                               lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb)), LV_PART_MAIN);

    /* The next poll puts the reading's own colour on the value and its graph. */
    const uint32_t rms = nina_land_tone(LAND_TONE_RMS, gb);
    const uint32_t hfr = nina_land_tone(LAND_TONE_HFR, gb);
    nina_land_set_color(p->lbl_rms_value, rms);
    nina_land_set_color(p->lbl_hfr_value, hfr);
    if (p->rms_ser) lv_chart_set_series_color(p->rms_chart, p->rms_ser, lv_color_hex(rms));
    if (p->hfr_ser) lv_chart_set_series_color(p->hfr_chart, p->hfr_ser, lv_color_hex(hfr));
    nina_land_spark_limits(&p->alt.spark_rms, p->alt.inst, LAND_METRIC_RMS, gb);
    nina_land_spark_limits(&p->alt.spark_hfr, p->alt.inst, LAND_METRIC_HFR, gb);
}
