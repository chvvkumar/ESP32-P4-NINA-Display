/**
 * @file nina_graph_landscape.c
 * @brief Landscape (1024x600) composition of the RMS/HFR history overlay.
 *
 * A fit pass over what nina_graph_overlay_create() built, like the round one:
 * the chart, its series, the limit lines and every callback are the shipped
 * ones. The chart sits in a card on the left with its title, series buttons,
 * scale labels and summary around the plot; the point and scale buttons are two
 * columns on the right, above Back.
 *
 * Coordinates are panel pixels. Children of the card are placed relative to
 * its content area, which starts at GRL_IN (card corner plus 1 px border).
 *
 * Display lock held by the caller.
 */

#include "nina_graph_internal.h"
#include "nina_layout_common_landscape.h"
#include "lvgl.h"
#include <stdio.h>

#define GRL_CARD_X      16
#define GRL_CARD_Y      16
#define GRL_CARD_W     752
#define GRL_CARD_H     568
#define GRL_IN          17

#define GRL_TITLE_X     33
#define GRL_TITLE_Y     44
#define GRL_TITLE_H     34

/* Object rect. With GR_CHART_PAD the data area is 109,113 640x388. */
#define GRL_CHART_X    101
#define GRL_CHART_Y    105
#define GRL_CHART_W    656
#define GRL_CHART_H    404
#define GRL_ROWS         5
#define GRL_ROW_Y0     113
#define GRL_ROW_STEP    97
#define GRL_YLBL_R      99      /* right edge of the scale labels */

#define GRL_FOOT_Y     543
#define GRL_FOOT_H      26
#define GRL_SAMPLES_R  751
#define GRL_SAMPLES_Y  545

#define GRL_PTS_X      784
#define GRL_SCALE_X    902
#define GRL_COL_W      106
#define GRL_COL_CAP_H   24
#define GRL_BTN_Y       48
#define GRL_BTN_END    484
#define GRL_BTN_GAP      8
#define GRL_BTN_R       32

#define GRL_BACK_Y     500
#define GRL_BACK_W     224
#define GRL_BACK_H      84

_Static_assert(GRL_CHART_Y + GR_CHART_PAD == GRL_ROW_Y0, "top grid row");
_Static_assert(GRL_CHART_H - 2 * GR_CHART_PAD == (GRL_ROWS - 1) * GRL_ROW_STEP, "grid rows");

/* Move a label the overlay floated over the plot onto @p parent, plain. */
static void grl_place_label(lv_obj_t *lbl, lv_obj_t *parent, const lv_font_t *font,
                            int x, int y, int h)
{
    if (!lbl) return;
    lv_obj_set_parent(lbl, parent);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_bg_opa(lbl, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(lbl, 0, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, x, y + (h - lv_font_get_line_height(font)) / 2);
}

static void grl_style_btn(lv_obj_t *btn, bool selected)
{
    if (!btn) return;
    const int gb = app_config_get()->color_brightness;
    const bool red = theme_is_red_night(current_theme);
    nina_land_tone_t fill;
    if (selected) {
        fill = red ? LAND_TONE_TEXT : LAND_TONE_PROGRESS;
    } else {
        fill = red ? LAND_TONE_CARD : LAND_TONE_BORDER;
    }
    lv_obj_set_style_bg_color(btn, lv_color_hex(nina_land_tone(fill, gb)), 0);
    lv_obj_set_style_border_width(btn, (red && !selected) ? 2 : 0, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb)), 0);
    nina_land_set_color(lv_obj_get_child(btn, 0),
                        nina_land_tone(selected ? LAND_TONE_BG : LAND_TONE_TEXT, gb));
}

static void grl_style_btns(void)
{
    for (int i = 0; i < POINT_OPT_COUNT; i++) {
        grl_style_btn(btn_points[i], i == selected_points_idx);
    }
    for (int i = 0; i < RMS_SCALE_COUNT; i++) {
        grl_style_btn(btn_scale[i], i == selected_scale_idx);
    }
}

/* Runs after point_btn_cb() or scale_btn_cb(), which paint the square look. */
static void grl_btn_restyle_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    grl_style_btns();
}

void graph_landscape_restyle(void)
{
    if (!current_theme || !chart_area) return;
    const int gb = app_config_get()->color_brightness;

    /* Card fill and border stay undimmed, as in ui_land_box(). */
    lv_obj_set_style_bg_color(chart_area, lv_color_hex(current_theme->bento_bg), 0);
    lv_obj_set_style_border_color(chart_area, lv_color_hex(current_theme->bento_border), 0);

    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    nina_land_set_color(lbl_summary, text);
    nina_land_set_color(btn_back_lbl, text);
    nina_land_set_color(lbl_x_title, nina_land_tone(LAND_TONE_LABEL, gb));
    grl_style_btns();
}

/* Column caption plus @p n buttons of equal height down to GRL_BTN_END. */
static void grl_build_col(const char *cap, int x, int n, const char *const *labels,
                          lv_obj_t **out, lv_event_cb_t cb)
{
    lv_obj_t *c = nina_land_label(controls_cont, &lv_font_montserrat_20, cap,
                                  x - GRL_PTS_X, 0, GRL_COL_W, GRL_COL_CAP_H,
                                  LV_TEXT_ALIGN_CENTER);
    nina_land_set_color(c, nina_land_tone(LAND_TONE_LABEL, app_config_get()->color_brightness));

    const int span = GRL_BTN_END - GRL_BTN_Y + GRL_BTN_GAP;
    for (int i = 0; i < n; i++) {
        const int y0 = i * span / n;
        const int y1 = (i + 1) * span / n - GRL_BTN_GAP;
        out[i] = make_pill_btn(controls_cont, labels[i], false, cb, i);
        lv_obj_set_pos(out[i], x - GRL_PTS_X, GRL_BTN_Y - GRL_CARD_Y + y0);
        lv_obj_set_size(out[i], GRL_COL_W, y1 - y0);
        lv_obj_set_style_radius(out[i], GRL_BTN_R, 0);
        lv_obj_set_style_text_font(lv_obj_get_child(out[i], 0), &lv_font_montserrat_22, 0);
        lv_obj_add_event_cb(out[i], grl_btn_restyle_cb, LV_EVENT_CLICKED, NULL);
    }
}

void graph_landscape_rebuild_controls(void)
{
    if (!overlay) return;

    if (controls_cont) {
        lv_obj_delete(controls_cont);
        controls_cont = NULL;
    }

    const bool rms = (current_type == GRAPH_TYPE_RMS);
    scale_btn_count = rms ? RMS_SCALE_COUNT : HFR_SCALE_COUNT;
    if (selected_scale_idx >= scale_btn_count) selected_scale_idx = 0;
    for (int i = 0; i < RMS_SCALE_COUNT; i++) btn_scale[i] = NULL;

    controls_cont = nina_land_area(overlay, GRL_PTS_X, GRL_CARD_Y,
                                   GRL_BACK_W, GRL_BTN_END - GRL_CARD_Y);

    char pts[POINT_OPT_COUNT][12];
    const char *pts_labels[POINT_OPT_COUNT];
    for (int i = 0; i < POINT_OPT_COUNT; i++) {
        snprintf(pts[i], sizeof(pts[i]), "%d", point_options[i]);
        pts_labels[i] = pts[i];
    }
    grl_build_col("Pts", GRL_PTS_X, POINT_OPT_COUNT, pts_labels, btn_points, point_btn_cb);
    grl_build_col("Y", GRL_SCALE_X, scale_btn_count, rms ? rms_scale_labels : hfr_scale_labels,
                  btn_scale, scale_btn_cb);
    grl_style_btns();
}

void graph_landscape_fit(void)
{
    if (!overlay || !chart_area || !chart) return;

    lv_obj_set_layout(overlay, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(overlay, 0, 0);

    /* The card */
    lv_obj_align(chart_area, LV_ALIGN_TOP_LEFT, GRL_CARD_X, GRL_CARD_Y);
    lv_obj_set_size(chart_area, GRL_CARD_W, GRL_CARD_H);
    lv_obj_set_style_radius(chart_area, 24, 0);
    lv_obj_set_style_bg_opa(chart_area, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chart_area, 1, 0);

    /* The plot. No border: GR_CHART_PAD alone then separates object and data. */
    lv_obj_align(chart, LV_ALIGN_TOP_LEFT, GRL_CHART_X - GRL_IN, GRL_CHART_Y - GRL_IN);
    lv_obj_set_size(chart, GRL_CHART_W, GRL_CHART_H);
    lv_obj_set_style_radius(chart, 0, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_line_width(chart, 3, LV_PART_ITEMS);
    lv_chart_set_div_line_count(chart, GRL_ROWS, 0);

    for (int i = 0; i < MAX_THRESH_LINES; i++) {
        lv_obj_set_style_line_width(thresh_lines[i], 2, 0);
        lv_obj_set_style_line_dash_width(thresh_lines[i], 10, 0);
        lv_obj_set_style_line_dash_gap(thresh_lines[i], 7, 0);
        lv_obj_set_style_line_opa(thresh_lines[i], LV_OPA_80, 0);
    }

    /* Scale labels: one fixed row each, left of the plot. */
    lv_obj_set_parent(y_label_col, chart_area);
    lv_obj_set_layout(y_label_col, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(y_label_col, 0, 0);
    lv_obj_align(y_label_col, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_size(y_label_col, GRL_YLBL_R - GRL_IN, GRL_FOOT_Y - GRL_IN);
    lv_obj_t *const rows[GRL_ROWS] = { lbl_y_top, lbl_y_q1, lbl_y_mid, lbl_y_q3, lbl_y_bot };
    for (int i = 0; i < GRL_ROWS; i++) {
        lv_obj_set_style_text_font(rows[i], &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_align(rows[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_width(rows[i], GRL_YLBL_R - GRL_IN);
        lv_obj_set_pos(rows[i], 0, GRL_ROW_Y0 + i * GRL_ROW_STEP - GRL_IN
                                   - lv_font_get_line_height(&lv_font_montserrat_22) / 2);
    }

    grl_place_label(lbl_title, chart_area, &lv_font_montserrat_28,
                    GRL_TITLE_X - GRL_IN, GRL_TITLE_Y - GRL_IN, GRL_TITLE_H);
    grl_place_label(lbl_summary, chart_area, &lv_font_montserrat_22,
                    GRL_TITLE_X - GRL_IN, GRL_FOOT_Y - GRL_IN, GRL_FOOT_H);

    lv_obj_set_parent(lbl_x_title, chart_area);
    lv_obj_set_style_text_font(lbl_x_title, &lv_font_montserrat_18, 0);
    lv_obj_align(lbl_x_title, LV_ALIGN_TOP_RIGHT,
                 GRL_SAMPLES_R - (GRL_CARD_X + GRL_CARD_W - 1), GRL_SAMPLES_Y - GRL_IN);

    /* Series buttons: rebuild_legend() sizes and places them (GR_LEGEND_*). */
    lv_obj_set_parent(legend_cont, chart_area);
    lv_obj_set_style_pad_all(legend_cont, 0, 0);
    lv_obj_set_style_pad_column(legend_cont, GR_LEGEND_GAP, 0);
    lv_obj_set_style_bg_opa(legend_cont, LV_OPA_TRANSP, 0);

    lv_obj_align(btn_back, LV_ALIGN_TOP_LEFT, GRL_PTS_X, GRL_BACK_Y);
    lv_obj_set_size(btn_back, GRL_BACK_W, GRL_BACK_H);
    lv_obj_set_style_text_font(btn_back_lbl, &lv_font_montserrat_28, 0);

    graph_landscape_restyle();

    /* Last: rebuild_controls() delegates to the landscape builder from here on. */
    graph_controls_builder = graph_landscape_rebuild_controls;
}
