/**
 * @file octoprint_layout_overlay_landscape.c
 * @brief OctoPrint "Floating overlay" on the 1024x600 panel. Geometry only; see
 *        nina_octoprint_internal.h for the contract.
 *
 * The picture sits on the page, whole, in a 1024 x 576 box. Every reading is on
 * the overlay layer above it, so one object hides them all: four see-through
 * panels in the corners of the picture and the progress bar along the bottom
 * edge of the panel.
 */

#include "nina_octoprint_internal.h"

#define OL_TINT_OPA   173   /* 68 percent */
#define OL_RADIUS     16
#define OL_PIC_Y      12
#define OL_TOP_H      68
#define OL_BOTTOM_H   72
#define OL_BAR_H      12
#define OL_STRIP_H    32

static void tint(lv_obj_t *obj)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(octo_color(OCTO_COL_BG)), 0);
    lv_obj_set_style_bg_opa(obj, OL_TINT_OPA, 0);
}

/**
 * Corner panel, @p pad inside, as wide as its content.
 *
 * Only the corner that points into the picture is round. LVGL has one radius
 * for all four, so the panel reaches OL_RADIUS further out on its two outer
 * sides and the padding takes that back: the other three corners fall off the
 * panel edge, in the band above the picture (page ground on page ground) or
 * under the progress bar.
 */
static lv_obj_t *corner_panel(lv_obj_t *layer, bool right, bool bottom, int pad, int gap)
{
    static const lv_align_t aligns[2][2] = {
        { LV_ALIGN_TOP_LEFT,    LV_ALIGN_TOP_RIGHT },
        { LV_ALIGN_BOTTOM_LEFT, LV_ALIGN_BOTTOM_RIGHT },
    };
    lv_obj_t *p = octo_w_row(layer, true, gap);
    lv_obj_set_size(p, LV_SIZE_CONTENT, (bottom ? OL_BOTTOM_H : OL_TOP_H) + OL_RADIUS);
    lv_obj_align(p, aligns[bottom][right], right ? OL_RADIUS : -OL_RADIUS,
                 bottom ? OL_RADIUS - OL_BAR_H : OL_PIC_Y - OL_RADIUS);
    lv_obj_set_style_radius(p, OL_RADIUS, 0);
    lv_obj_set_style_pad_left(p, right ? pad : pad + OL_RADIUS, 0);
    lv_obj_set_style_pad_right(p, right ? pad + OL_RADIUS : pad, 0);
    if (bottom) {
        /* 72 high with a 59 px line: 6 above it, 7 below. */
        lv_obj_set_style_pad_top(p, 6, 0);
        lv_obj_set_style_pad_bottom(p, 7 + OL_RADIUS, 0);
        lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    } else {
        /* 68 high with 47 px cells. From the top, so all captions share a line. */
        lv_obj_set_style_pad_top(p, 10 + OL_RADIUS, 0);
        lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
    }
    tint(p);
    return p;
}

static void caption_dress(lv_obj_t *cap)
{
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_letter_space(cap, 1, 0);
}

static void rule(lv_obj_t *parent)
{
    lv_obj_t *r = octo_w_row(parent, false, 0);
    lv_obj_set_size(r, 1, 44);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(octo_color(OCTO_COL_LABEL)), 0);
}

/** One line as wide as its text, ending in dots past @p max_w. */
static void one_line_max(lv_obj_t *lbl, const lv_font_t *font, int32_t max_w)
{
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_letter_space(lbl, 0, 0);
    lv_obj_set_style_max_width(lbl, max_w, 0);
    lv_obj_set_style_max_height(lbl, lv_font_get_line_height(font), 0);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
}

static void build_top_left(lv_obj_t *layer, octoprint_widgets_t *w)
{
    lv_obj_t *p = corner_panel(layer, false, false, 18, 18);

    lv_obj_t *status = octo_w_row(p, false, 2);
    lv_obj_set_size(status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    caption_dress(octo_w_caption(status, "STATUS"));
    octo_w_state_line(status, w);
    lv_obj_add_flag(w->state_dot, LV_OBJ_FLAG_HIDDEN);
    /* Printers send their own words here. 300 px keeps this panel clear of the
     * temperatures with the widest time and layer readings. */
    one_line_max(w->lbl_state, &lv_font_montserrat_bold_22, 300);

    rule(p);
    lv_obj_t *elapsed = octo_w_time_tile(p, "TIME ELAPSED", &lv_font_montserrat_24,
                                         &w->lbl_elapsed);
    caption_dress(lv_obj_get_child(elapsed, 0));

    /* The rule belongs to the layer cell, so both go when there is no layer. */
    w->layer_cell = octo_w_row(p, true, 18);
    lv_obj_set_size(w->layer_cell, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    rule(w->layer_cell);
    lv_obj_t *layer_col = octo_w_row(w->layer_cell, false, 2);
    lv_obj_set_size(layer_col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    caption_dress(octo_w_caption(layer_col, "LAYER"));
    lv_obj_t *nums = octo_w_row(layer_col, true, 6);
    lv_obj_set_size(nums, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    w->lbl_layer_cur = octo_w_label(nums, "--", &lv_font_montserrat_24, &octo_style_value);
    w->lbl_layer_total = octo_w_label(nums, "/ --", &lv_font_montserrat_24,
                                      &octo_style_value);
}

/** Fixed width, so a new reading never moves its neighbour. */
static void temp_cell(lv_obj_t *parent, const char *name, bool hot, octo_temp_el_t *t)
{
    lv_obj_t *root = octo_w_temp(parent, name, OCTO_TEMP_COMPACT, hot, t);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    caption_dress(t->lbl_name);
    lv_obj_set_width(t->lbl_value,
                     octo_text_width(&lv_font_montserrat_bold_22, "000.0\xC2\xB0") + 2);
    lv_label_set_long_mode(t->lbl_value, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(t->lbl_value, LV_TEXT_ALIGN_RIGHT, 0);
}

/** Warning row at the left edge, @p y down the panel. */
static void strip_dress(lv_obj_t *strip, lv_obj_t *dot, lv_obj_t *lbl, int y)
{
    lv_obj_set_pos(strip, 0, y);
    lv_obj_set_height(strip, OL_STRIP_H);
    lv_obj_set_style_pad_hor(strip, 18, 0);
    lv_obj_set_style_pad_column(strip, 10, 0);
    lv_obj_set_style_border_width(strip, 0, 0);
    lv_obj_set_style_radius(strip, 0, 0);
    tint(strip);
    lv_obj_set_size(dot, 10, 10);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);   /* taps go to the page */
    one_line_max(lbl, &lv_font_montserrat_20, 1024 - 2 * 18 - 10 - 10);
}

static void build_bottom(lv_obj_t *layer, octoprint_widgets_t *w)
{
    const lv_font_t *big = &lv_font_montserrat_bold_56;

    lv_obj_t *left = corner_panel(layer, false, true, 20, 8);
    w->lbl_pct = octo_w_label(left, "--", big, &octo_style_value);
    w->lbl_pct_unit = octo_w_label(left, "%", &lv_font_montserrat_bold_28,
                                   &octo_style_accent);
    lv_obj_set_style_margin_bottom(w->lbl_pct_unit,
                                   big->base_line - lv_font_montserrat_bold_28.base_line, 0);

    /* The whole panel goes when the printer sends no finish time. */
    w->finish_cell = corner_panel(layer, true, true, 20, 10);
    lv_obj_t *eta = octo_w_label(w->finish_cell, "ETA", &lv_font_montserrat_20,
                                 &octo_style_value);
    lv_obj_set_style_text_letter_space(eta, 1, 0);
    lv_obj_set_style_margin_bottom(eta, big->base_line - lv_font_montserrat_20.base_line, 0);
    w->lbl_finish = octo_w_label(w->finish_cell, "--", big, &octo_style_value);

    /* Last, so it covers the part of both panels that reaches below 588. */
    octo_w_progress_bar(layer, w);
    lv_obj_set_pos(w->bar_progress, 0, 600 - OL_BAR_H);
    lv_obj_set_size(w->bar_progress, 1024, OL_BAR_H);
    lv_obj_set_style_radius(w->bar_progress, 0, 0);
    lv_obj_set_style_radius(w->bar_progress, 0, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(w->bar_progress, 0, 0);
    lv_obj_set_style_bg_opa(w->bar_progress, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(w->bar_progress,
                              lv_color_hex(octo_color(OCTO_COL_BORDER)), 0);
}

static void build(lv_obj_t *page, octoprint_widgets_t *w)
{
    lv_obj_set_layout(page, LV_LAYOUT_NONE);

    lv_obj_t *host = octo_w_image_hero(page, w);
    lv_obj_set_pos(host, 0, OL_PIC_Y);
    lv_obj_set_size(host, 1024, 576);
    lv_obj_set_style_radius(host, 0, 0);
    lv_obj_set_style_border_width(host, 0, 0);
    lv_obj_set_style_bg_color(host, lv_color_hex(octo_color(OCTO_COL_BG)), 0);
    lv_obj_set_style_text_font(w->img_placeholder, &lv_font_montserrat_24, 0);

    lv_obj_t *layer = octo_w_overlay_layer(page, w);
    build_top_left(layer, w);

    lv_obj_t *temps = corner_panel(layer, true, false, 18, 24);
    temp_cell(temps, "NOZZLE", true, &w->nozzle);
    temp_cell(temps, "BED", false, &w->bed);

    octo_w_status_strip(layer, w);
    strip_dress(w->error_strip, w->error_dot, w->lbl_error, 88);
    octo_w_conn_chip(layer, w);
    strip_dress(w->conn_chip, w->conn_dot, w->lbl_conn, 124);

    build_bottom(layer, w);
}

const octoprint_layout_ops_t octoprint_layout_overlay_landscape = {
    .name        = "Floating overlay",
    .full_bleed  = true,
    .image_cover = false,
    .build       = build,
};
