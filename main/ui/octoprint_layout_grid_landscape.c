/**
 * @file octoprint_layout_grid_landscape.c
 * @brief OctoPrint "Grid" on the 1024x600 panel. Geometry only; see
 *        nina_octoprint_internal.h for the contract.
 *
 * Left column (640 wide, 16 px gaps): picture card, fault card, file card. The
 * picture card takes what the other two leave, so hiding either one makes the
 * picture bigger without any code here: 480 high while printing, 376 with a
 * fault, 568 with no job. Right column (336 wide): progress, times,
 * temperatures.
 */

#include "nina_octoprint_internal.h"

LV_FONT_DECLARE(lv_font_montserrat_num_84);

#define GL_LEFT_W    640
#define GL_RIGHT_X   672
#define GL_RIGHT_W   336
#define GL_INNER_W   294   /* right card: 336 less 2 x 20 padding, 2 x 1 border */

/** One line, @p width wide, ending in dots. The height is explicit because
 *  LVGL only adds dots to a label of bounded height. */
static void one_line(lv_obj_t *lbl, const lv_font_t *font, int32_t width,
                     lv_text_align_t align)
{
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_size(lbl, width, lv_font_get_line_height(font));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(lbl, align, 0);
}

/** Raise @p lbl so its baseline meets a @p big label in the same END-aligned row. */
static void share_baseline(lv_obj_t *lbl, const lv_font_t *font, const lv_font_t *big)
{
    lv_obj_set_style_margin_bottom(lbl, big->base_line - font->base_line, 0);
}

static lv_obj_t *right_card(lv_obj_t *page, int y, int h)
{
    lv_obj_t *card = octo_w_card(page);
    lv_obj_set_pos(card, GL_RIGHT_X, y);
    lv_obj_set_size(card, GL_RIGHT_W, h);
    lv_obj_set_style_pad_ver(card, 14, 0);
    lv_obj_set_style_pad_hor(card, 20, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    return card;
}

/** Full-width row: @p name at the left on the baseline of a @p val_font value. */
static lv_obj_t *named_row(lv_obj_t *card, const char *name, const lv_font_t *val_font)
{
    lv_obj_t *row = octo_w_row(card, true, 0);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_END);
    lv_obj_t *lbl = octo_w_label(row, name, &lv_font_montserrat_18, &octo_style_label);
    lv_obj_set_style_text_letter_space(lbl, 0, 0);
    share_baseline(lbl, &lv_font_montserrat_18, val_font);
    return row;
}

static lv_obj_t *time_row(lv_obj_t *card, const char *name, lv_obj_t **value)
{
    lv_obj_t *row = named_row(card, name, &lv_font_montserrat_32);
    *value = octo_w_label(row, "--", &lv_font_montserrat_32, &octo_style_value);
    one_line(*value, &lv_font_montserrat_32,
             GL_INNER_W - 12 - octo_text_width(&lv_font_montserrat_18, name),
             LV_TEXT_ALIGN_RIGHT);
    return row;
}

static void temp_row(lv_obj_t *card, const char *name, bool hot, octo_temp_el_t *t)
{
    lv_obj_t *root = octo_w_temp(card, name, OCTO_TEMP_BAR_GRADIENT, hot, t);
    lv_obj_set_size(root, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(root, 8, 0);

    lv_obj_set_style_text_font(t->lbl_name, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_letter_space(t->lbl_name, 1, 0);
    share_baseline(t->lbl_name, &lv_font_montserrat_16, &lv_font_montserrat_26);
    lv_obj_set_style_text_font(t->lbl_value, &lv_font_montserrat_26, 0);

    lv_obj_set_height(t->bar, 16);
    lv_obj_set_style_radius(t->bar, 8, 0);
    lv_obj_set_style_radius(t->bar, 8, LV_PART_INDICATOR);
    lv_obj_set_width(t->tick, 3);
    lv_obj_set_style_bg_opa(t->tick, LV_OPA_COVER, 0);
}

static void build_left(lv_obj_t *page, octoprint_widgets_t *w)
{
    lv_obj_t *col = octo_w_row(page, false, 16);
    lv_obj_set_pos(col, 16, 16);
    lv_obj_set_size(col, GL_LEFT_W, 568);

    /* 12 px padding keeps the picture clear of the rounded corners. */
    lv_obj_t *host = octo_w_image_hero(col, w);
    lv_obj_set_width(host, LV_PCT(100));
    lv_obj_set_flex_grow(host, 1);
    lv_obj_set_style_pad_all(host, 12, 0);
    lv_obj_set_style_text_font(w->img_placeholder, &lv_font_montserrat_24, 0);

    /* Fault card: the shared strip in card dress, two lines of text. */
    octo_w_status_strip(col, w);
    lv_obj_set_size(w->error_strip, LV_PCT(100), 88);
    lv_obj_set_style_radius(w->error_strip, OCTO_CARD_RADIUS, 0);
    lv_obj_set_style_pad_hor(w->error_strip, 20, 0);
    lv_obj_add_flag(w->error_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(w->lbl_error, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_letter_space(w->lbl_error, 0, 0);
    lv_obj_set_style_text_line_space(w->lbl_error, 4, 0);
    lv_label_set_long_mode(w->lbl_error, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(w->lbl_error, GL_LEFT_W - 2 * 21);
    w->strip_shows_stale = true;   /* no connection chip on this layout */

    /* Born hidden like the fault card: no job is known yet. */
    w->file_cell = octo_w_card(col);
    lv_obj_set_size(w->file_cell, LV_PCT(100), 72);
    lv_obj_add_flag(w->file_cell, LV_OBJ_FLAG_HIDDEN);
    w->lbl_file = octo_w_label(w->file_cell, "", NULL, &octo_style_value);
    one_line(w->lbl_file, &lv_font_montserrat_22, GL_LEFT_W - 2 * 17,
             LV_TEXT_ALIGN_CENTER);
    lv_obj_center(w->lbl_file);
}

static void build_progress(lv_obj_t *page, octoprint_widgets_t *w)
{
    lv_obj_t *card = right_card(page, 16, 204);

    lv_obj_t *line = octo_w_state_line(card, w);
    lv_obj_set_style_pad_column(line, 10, 0);
    lv_obj_set_size(w->state_dot, 12, 12);
    one_line(w->lbl_state, &lv_font_montserrat_22, GL_INNER_W - 12 - 10,
             LV_TEXT_ALIGN_LEFT);

    /* Digit face: the update path writes digits, "." and "--" here only. */
    lv_obj_t *pct = octo_w_row(card, true, 9);
    lv_obj_set_size(pct, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(pct, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_END);
    w->lbl_pct = octo_w_label(pct, "--", &lv_font_montserrat_num_84, &octo_style_value);
    w->lbl_pct_unit = octo_w_label(pct, "%", &lv_font_montserrat_36, &octo_style_label);
    lv_obj_set_style_text_letter_space(w->lbl_pct_unit, 0, 0);
    share_baseline(w->lbl_pct_unit, &lv_font_montserrat_36, &lv_font_montserrat_num_84);

    octo_w_progress_bar(card, w);
    lv_obj_set_height(w->bar_progress, 12);
    lv_obj_set_style_radius(w->bar_progress, 6, 0);
    lv_obj_set_style_radius(w->bar_progress, 6, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(w->bar_progress, 0, 0);
    lv_obj_set_style_bg_opa(w->bar_progress, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(w->bar_progress,
                              lv_color_hex(octo_color(OCTO_COL_BORDER)), 0);

    w->layer_cell = named_row(card, "Layer", &lv_font_montserrat_22);
    lv_obj_t *nums = octo_w_row(w->layer_cell, true, 6);
    lv_obj_set_size(nums, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    w->lbl_layer_cur = octo_w_label(nums, "--", &lv_font_montserrat_22, &octo_style_value);
    w->lbl_layer_total = octo_w_label(nums, "/ --", &lv_font_montserrat_22,
                                      &octo_style_value);
}

static void build(lv_obj_t *page, octoprint_widgets_t *w)
{
    lv_obj_set_layout(page, LV_LAYOUT_NONE);

    build_left(page, w);
    build_progress(page, w);

    lv_obj_t *times = right_card(page, 236, 152);
    time_row(times, "Elapsed", &w->lbl_elapsed);
    time_row(times, "Remaining", &w->lbl_remaining);
    w->finish_cell = time_row(times, "Finish at", &w->lbl_finish);

    lv_obj_t *temps = right_card(page, 404, 180);
    temp_row(temps, "NOZZLE", true, &w->nozzle);
    temp_row(temps, "BED", false, &w->bed);
}

const octoprint_layout_ops_t octoprint_layout_grid_landscape = {
    .name        = "Grid",
    .full_bleed  = true,
    .image_cover = false,
    .build       = build,
};
