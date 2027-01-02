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
LV_FONT_DECLARE(lv_font_montserrat_96);

#define DL_CARD_RADIUS   14
#define DL_MID_X         512    /* middle of the panel, see dl_side() */

/* Header card. The rig and target names are its children, because the update
 * path hides the whole header while the rig is offline. */
#define DL_HEAD_X        12
#define DL_HEAD_Y        10

/* Picture box: nina_layout_capture_request_size() asks for this size. */
#define DL_PIC_X         724
#define DL_PIC_Y         322
#define DL_PIC_W         288
#define DL_PIC_H         192

/* Exposure ring, centred on 177, 255. */
#define DL_RING_X        26
#define DL_RING_Y        104
#define DL_RING_D        302
#define DL_RING_CX       (DL_RING_X + DL_RING_D / 2)

/* Trend graph and the column of its limit values. */
#define DL_SPARK_W       261
#define DL_SPARK_H       136
#define DL_LIMIT_W       40

#define DL_POWER_X       28
#define DL_POWER_Y       524
#define DL_POWER_W       967
#define DL_POWER_H       52

/* p->alt.lbl_caption[] slots of this layout. */
enum { DL_CAP_SEQUENCE, DL_CAP_STEP, DL_CAP_NO_PICTURE };

/* Montserrat 96 holds the digits and "-" but no "s"; the fallback draws that
 * letter smaller on the same baseline. */
static lv_font_t s_secs_font;

/* A caption and its value share one edge: the left one when their box lies in
 * the left half of the panel, else the right one. RMS and the power row differ. */
static lv_text_align_t dl_side(int x, int w)
{
    return (2 * x + w < 2 * DL_MID_X) ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT;
}

static lv_obj_t *dl_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *card = ui_land_box(parent, x, y, w, h, DL_CARD_RADIUS);
    lv_obj_set_style_border_width(card, 0, 0);   /* same colour as the fill */
    return card;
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

static void dl_build_header(dashboard_page_t *p, lv_obj_t *cards, lv_obj_t *page, int inst)
{
    /* The spine binds the header's tap through header_box. */
    p->header_box = dl_card(cards, DL_HEAD_X, DL_HEAD_Y, 1000, 70);
    char host[64] = {0};
    char ident[96];
    extract_host_from_url(app_config_get_instance_url(inst), host, sizeof(host));
    if (host[0] != '\0') {
        snprintf(ident, sizeof(ident), "%s - Not Connected", host);
    } else {
        snprintf(ident, sizeof(ident), "N.I.N.A.");
    }
    p->lbl_instance_name = nina_land_label(p->header_box, &lv_font_montserrat_20, ident,
        28 - DL_HEAD_X, 15 - DL_HEAD_Y, 540, 24, LV_TEXT_ALIGN_LEFT);
    p->lbl_target_name = nina_land_label(p->header_box, &lv_font_montserrat_36, "----",
        28 - DL_HEAD_X, 39 - DL_HEAD_Y, 540, 40, LV_TEXT_ALIGN_LEFT);

    nina_dashboard_bind_tap(nina_land_area(page, 582, 10, 430, 70), NINA_TAP_SEQUENCE);
    p->alt.lbl_caption[DL_CAP_SEQUENCE] = dl_title(page, &lv_font_montserrat_16, "SEQUENCE",
        590, 17, 170, 20, dl_side(590, 170));
    p->lbl_seq_container = nina_land_label(page, &lv_font_montserrat_26, "----",
        590, 39, 170, 32, dl_side(590, 170));
    p->alt.lbl_caption[DL_CAP_STEP] = dl_title(page, &lv_font_montserrat_16, "STEP",
        770, 17, 182, 20, dl_side(770, 182));
    p->lbl_seq_step = nina_land_label(page, &lv_font_montserrat_22, "----",
        770, 41, 182, 30, dl_side(770, 182));

    p->safety_icon = nina_land_label(page, &lv_font_material_safety, "",
                                     960, 25, 40, 40, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(p->safety_icon, LV_LABEL_LONG_CLIP);
    lv_obj_add_flag(p->safety_icon, LV_OBJ_FLAG_HIDDEN);
}

static void dl_build_ring(dashboard_page_t *p, lv_obj_t *page)
{
    lv_obj_t *arc = lv_arc_create(page);
    p->arc_exposure = arc;
    lv_obj_set_pos(arc, DL_RING_X, DL_RING_Y);
    lv_obj_set_size(arc, DL_RING_D, DL_RING_D);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, ARC_RANGE);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_width(arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc,
        lv_color_hex(nina_land_tone(LAND_TONE_PROGRESS, app_config_get()->color_brightness)),
        LV_PART_INDICATOR);

    /* Filter name and loop count, centred as one row on one baseline. The row
     * is as wide as the ring at that height and takes the tap of the pair. */
    lv_obj_t *row = nina_land_area(page, DL_RING_CX - NINA_LAND_FILTER_ROW_W / 2, 177,
                                   NINA_LAND_FILTER_ROW_W, 44);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, NINA_LAND_FILTER_ROW_GAP, 0);
    lv_obj_set_style_pad_bottom(row, 7, 0);
    nina_dashboard_bind_tap(row, NINA_TAP_FILTER);
    p->lbl_exposure_total = dl_row_label(row, &lv_font_montserrat_34);
    p->lbl_loop_count = dl_row_label(row, &lv_font_montserrat_26);

    s_secs_font = lv_font_montserrat_96;
    s_secs_font.fallback = &lv_font_montserrat_44;
    p->lbl_exposure_current = nina_land_label(page, &s_secs_font, "--",
        DL_RING_CX - 132, 210, 264, 94, LV_TEXT_ALIGN_CENTER);
    /* Tight enough that four digits stay inside the ring. */
    lv_obj_set_style_text_letter_space(p->lbl_exposure_current, -3, 0);

    p->row_filter_total = nina_land_area(page, 28, 426, 298, 74);
    p->lbl_filter_done_header = dl_title(p->row_filter_total, &lv_font_montserrat_16,
        "COMPLETED", 0, 0, 298, 20, dl_side(28, 298));
    p->lbl_filter_done_value = nina_land_label(p->row_filter_total, &lv_font_montserrat_44,
        "", 0, 22, 298, 52, dl_side(28, 298));
    lv_obj_add_flag(p->row_filter_total, LV_OBJ_FLAG_HIDDEN);
}

static void dl_build_trends(dashboard_page_t *p, lv_obj_t *page, int inst)
{
    /* RMS is right aligned although its card lies left of the middle, so that
     * the two trend cards read as a pair. */
    p->lbl_rms_title = dl_title(page, &lv_font_montserrat_18, "RMS",
                                413, 93, 250, 22, LV_TEXT_ALIGN_RIGHT);
    p->lbl_rms_value = nina_land_label(page, &lv_font_montserrat_56, "--",
                                       413, 110, 250, 58, LV_TEXT_ALIGN_RIGHT);
    nina_land_spark_create(&p->alt.spark_rms, page, 366, 166, DL_SPARK_W, DL_SPARK_H, true);
    nina_land_spark_labels(&p->alt.spark_rms, DL_LIMIT_W);
    nina_land_spark_seed(&p->alt.spark_rms, inst, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;

    p->lbl_hfr_title = dl_title(page, &lv_font_montserrat_18, "HFR",
                                748, 93, 250, 22, dl_side(748, 250));
    p->lbl_hfr_value = nina_land_label(page, &lv_font_montserrat_56, "--",
                                       748, 110, 250, 58, dl_side(748, 250));
    nina_land_spark_create(&p->alt.spark_hfr, page, 701, 166, DL_SPARK_W, DL_SPARK_H, true);
    nina_land_spark_labels(&p->alt.spark_hfr, DL_LIMIT_W);
    nina_land_spark_seed(&p->alt.spark_hfr, inst, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;
}

static void dl_build_power(dashboard_page_t *p, lv_obj_t *page)
{
    lv_obj_t *row = nina_land_area(page, DL_POWER_X, DL_POWER_Y, DL_POWER_W, DL_POWER_H);
    /* The visible cells share the width equally and centre their texts, which
     * keeps the row even for any number of readings. */
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);

    for (int i = 0; i < MAX_POWER_WIDGETS; i++) {
        lv_obj_t *cell = nina_land_area(row, 0, 0, 0, DL_POWER_H);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
        p->box_pwr[i] = cell;
        p->lbl_pwr_title[i] = dl_title(cell, &lv_font_montserrat_16, "--",
            0, 2, LV_PCT(100), 19, LV_TEXT_ALIGN_CENTER);
        p->lbl_pwr_value[i] = nina_land_label(cell, &lv_font_montserrat_26, "--",
            0, 20, LV_PCT(100), 31, LV_TEXT_ALIGN_CENTER);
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
    lv_obj_t *cards = nina_land_area(parent, 0, 0, LV_PCT(100), LV_PCT(100));
    p->alt.grp_mid = cards;

    dl_build_header(p, cards, parent, page_index);

    nina_dashboard_bind_tap(dl_card(cards, 12, 90, 330, 424), NINA_TAP_EXPOSURE);
    dl_build_ring(p, parent);

    nina_dashboard_bind_tap(dl_card(cards, 352, 90, 325, 222), NINA_TAP_RMS);
    nina_dashboard_bind_tap(dl_card(cards, 687, 90, 325, 222), NINA_TAP_HFR);
    dl_build_trends(p, parent, page_index);

    nina_dashboard_bind_tap(dl_card(cards, 352, 322, 362, 91), NINA_TAP_STARS);
    p->lbl_stars_header = dl_title(parent, &lv_font_montserrat_18, "STARS",
                                   366, 328, 334, 22, dl_side(366, 334));
    p->lbl_stars_value = nina_land_label(parent, &lv_font_montserrat_56, "--",
                                         366, 350, 334, 58, dl_side(366, 334));

    /* Time until flip | time limit */
    nina_dashboard_bind_tap(dl_card(cards, 352, 423, 176, 91), NINA_TAP_FLIP);
    p->lbl_flip_title = dl_title(parent, &lv_font_montserrat_16, "TIME UNTIL FLIP",
                                 364, 433, 156, 20, dl_side(364, 156));
    p->lbl_flip_value = nina_land_label(parent, &lv_font_montserrat_40, "--",
                                        364, 457, 156, 48, dl_side(364, 156));
    nina_dashboard_bind_tap(dl_card(cards, 538, 423, 176, 91), NINA_TAP_SESSION);
    p->lbl_target_time_header = dl_title(parent, &lv_font_montserrat_16, "TIME LIMIT",
                                         546, 433, 156, 20, dl_side(546, 156));
    p->lbl_target_time_value = nina_land_label(parent, &lv_font_montserrat_40, "--",
                                               546, 457, 156, 48, dl_side(546, 156));

    /* The picture arrives prepared for this box and is drawn at 1:1. The card
     * shows beside a picture of another shape. */
    dl_card(cards, DL_PIC_X, DL_PIC_Y, DL_PIC_W, DL_PIC_H);
    p->alt.lbl_caption[DL_CAP_NO_PICTURE] = nina_land_label(parent, &lv_font_montserrat_20,
        "No image data", DL_PIC_X, DL_PIC_Y, DL_PIC_W, DL_PIC_H, LV_TEXT_ALIGN_CENTER);
    p->alt.cap_img = lv_image_create(parent);
    lv_obj_set_pos(p->alt.cap_img, DL_PIC_X, DL_PIC_Y);
    lv_obj_set_size(p->alt.cap_img, DL_PIC_W, DL_PIC_H);
    lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_src(p->alt.cap_img, NULL);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE);

    nina_dashboard_bind_tap(dl_card(cards, 12, DL_POWER_Y, 1000, DL_POWER_H), NINA_TAP_POWER);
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
