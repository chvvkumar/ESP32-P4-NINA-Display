/**
 * @file octoprint_layout_letterbox_landscape.c
 * @brief OctoPrint "Letterbox" on the 1024x600 panel. Geometry only; see
 *        nina_octoprint_internal.h for the contract.
 *
 * The picture has the left 800 px to itself; every reading is in a 224 px band
 * at the right. As on square, the band is built twice: painted on the page, and
 * a see-through twin on the overlay layer that holds the readings. Hiding the
 * layer then leaves an empty band instead of a hole.
 */

#include "nina_octoprint_internal.h"
#include "ui_text_fit.h"

#define LL_PIC_W     800
#define LL_BAND_W    224
#define LL_TEXT_W    190   /* 224 less 18 left and 16 right */
#define LL_TEMP_GAP  12

static void caption_dress(lv_obj_t *cap)
{
    lv_obj_set_style_text_font(cap, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_letter_space(cap, 1, 0);
}

static lv_obj_t *group(lv_obj_t *band, bool horizontal, int gap)
{
    lv_obj_t *g = octo_w_row(band, horizontal, gap);
    lv_obj_set_size(g, LL_TEXT_W, LV_SIZE_CONTENT);
    return g;
}

static void rule(lv_obj_t *band)
{
    lv_obj_t *r = octo_w_row(band, false, 0);
    lv_obj_set_size(r, LL_TEXT_W, 1);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(octo_color(OCTO_COL_BORDER)), 0);
}

/* The two fitters below run when a label's size changes, which is how a layout
 * learns about new text without reading live data. They only change the font,
 * and pick the same one again for the same text, so they settle at once. */

/** Finish time: 44 px, smaller only when the text is wider than the band. */
static void finish_fit_cb(lv_event_t *e)
{
    static const lv_font_t *const ladder[] = {
        &lv_font_montserrat_44, &lv_font_montserrat_40, &lv_font_montserrat_36,
        &lv_font_montserrat_32, &lv_font_montserrat_28, &lv_font_montserrat_24,
        &lv_font_montserrat_20,
    };
    ui_fit_label_font(lv_event_get_target_obj(e), ladder,
                      (int)(sizeof(ladder) / sizeof(ladder[0])), LL_TEXT_W);
}

/** Both temperatures: 28 px, or 22 px when the pair does not fit side by side. */
static void temps_fit_cb(lv_event_t *e)
{
    lv_obj_t *row = lv_event_get_user_data(e);
    lv_obj_t *nozzle = lv_obj_get_child(lv_obj_get_child(row, 0), 1);
    lv_obj_t *bed = lv_obj_get_child(lv_obj_get_child(row, 1), 1);

    int32_t pair = octo_text_width(&lv_font_montserrat_bold_28, lv_label_get_text(nozzle)) +
                   octo_text_width(&lv_font_montserrat_bold_28, lv_label_get_text(bed)) +
                   LL_TEMP_GAP;
    const lv_font_t *now = lv_obj_get_style_text_font(nozzle, LV_PART_MAIN);
    /* Growing back needs 16 px to spare, or a reading that wavers by a tenth of
     * a degree would change the size on every update. */
    int32_t limit = (now == &lv_font_montserrat_bold_22) ? LL_TEXT_W - 16 : LL_TEXT_W;
    const lv_font_t *pick = (pair > limit) ? &lv_font_montserrat_bold_22
                                           : &lv_font_montserrat_bold_28;
    if (pick != now) {
        lv_obj_set_style_text_font(nozzle, pick, 0);
        lv_obj_set_style_text_font(bed, pick, 0);
    }
}

static void temp_cell(lv_obj_t *row, const char *name, bool hot, octo_temp_el_t *t)
{
    octo_w_temp(row, name, OCTO_TEMP_COMPACT, hot, t);
    caption_dress(t->lbl_name);
    lv_obj_set_style_text_font(t->lbl_value, &lv_font_montserrat_bold_28, 0);
}

static void build_readings(lv_obj_t *band, octoprint_widgets_t *w)
{
    lv_obj_t *status = group(band, false, 2);
    caption_dress(octo_w_caption(status, "STATUS"));
    octo_w_state_line(status, w);
    lv_obj_add_flag(w->state_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(w->lbl_state, &lv_font_montserrat_bold_22, 0);
    lv_obj_set_style_text_letter_space(w->lbl_state, 0, 0);
    lv_obj_set_size(w->lbl_state, LL_TEXT_W,
                    lv_font_get_line_height(&lv_font_montserrat_bold_22));
    lv_label_set_long_mode(w->lbl_state, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *progress = group(band, false, 6);
    lv_obj_t *pct = group(progress, true, 8);
    lv_obj_set_flex_align(pct, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    w->lbl_pct = octo_w_label(pct, "--", &lv_font_montserrat_bold_56, &octo_style_value);
    w->lbl_pct_unit = octo_w_label(pct, "%", &lv_font_montserrat_bold_28,
                                   &octo_style_accent);
    lv_obj_set_style_margin_bottom(w->lbl_pct_unit,
                                   lv_font_montserrat_bold_56.base_line -
                                   lv_font_montserrat_bold_28.base_line, 0);
    octo_w_progress_bar(progress, w);
    lv_obj_set_height(w->bar_progress, 16);
    lv_obj_set_style_radius(w->bar_progress, 8, 0);
    lv_obj_set_style_radius(w->bar_progress, 8, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(w->bar_progress, 0, 0);
    lv_obj_set_style_bg_opa(w->bar_progress, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(w->bar_progress,
                              lv_color_hex(octo_color(OCTO_COL_BORDER)), 0);

    w->finish_cell = octo_w_time_tile(band, "ETA", &lv_font_montserrat_44, &w->lbl_finish);
    lv_obj_set_width(w->finish_cell, LL_TEXT_W);
    caption_dress(lv_obj_get_child(w->finish_cell, 0));
    lv_obj_set_style_text_color(w->lbl_finish, lv_color_hex(octo_color(OCTO_COL_ACCENT)), 0);
    lv_obj_add_event_cb(w->lbl_finish, finish_fit_cb, LV_EVENT_SIZE_CHANGED, NULL);

    rule(band);
    lv_obj_t *elapsed = octo_w_time_tile(band, "TIME ELAPSED", &lv_font_montserrat_28,
                                         &w->lbl_elapsed);
    lv_obj_set_width(elapsed, LL_TEXT_W);
    caption_dress(lv_obj_get_child(elapsed, 0));

    w->layer_cell = group(band, false, 2);
    caption_dress(octo_w_caption(w->layer_cell, "LAYER"));
    lv_obj_t *nums = group(w->layer_cell, true, 7);
    w->lbl_layer_cur = octo_w_label(nums, "--", &lv_font_montserrat_28, &octo_style_value);
    w->lbl_layer_total = octo_w_label(nums, "/ --", &lv_font_montserrat_28,
                                      &octo_style_value);

    rule(band);
    lv_obj_t *temps = group(band, true, 0);
    lv_obj_set_flex_align(temps, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    temp_cell(temps, "NOZZLE", true, &w->nozzle);
    temp_cell(temps, "BED", false, &w->bed);
    lv_obj_add_event_cb(w->nozzle.lbl_value, temps_fit_cb, LV_EVENT_SIZE_CHANGED, temps);
    lv_obj_add_event_cb(w->bed.lbl_value, temps_fit_cb, LV_EVENT_SIZE_CHANGED, temps);
}

static void build(lv_obj_t *page, octoprint_widgets_t *w)
{
    lv_obj_set_layout(page, LV_LAYOUT_NONE);

    lv_obj_t *host = octo_w_image_hero(page, w);
    lv_obj_set_pos(host, 0, 0);
    lv_obj_set_size(host, LL_PIC_W, 600);
    lv_obj_set_style_radius(host, 0, 0);
    lv_obj_set_style_border_width(host, 0, 0);
    lv_obj_set_style_bg_color(host, lv_color_hex(octo_color(OCTO_COL_BG)), 0);
    lv_obj_set_style_text_font(w->img_placeholder, &lv_font_montserrat_24, 0);

    lv_obj_t *painted = octo_w_row(page, false, 0);
    lv_obj_set_pos(painted, LL_PIC_W, 0);
    lv_obj_set_size(painted, LL_BAND_W, 600);
    lv_obj_set_style_bg_opa(painted, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(painted, lv_color_hex(octo_color(OCTO_COL_CARDBG)), 0);
    lv_obj_set_style_border_width(painted, 1, 0);
    lv_obj_set_style_border_side(painted, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_color(painted, lv_color_hex(octo_color(OCTO_COL_BORDER)), 0);

    lv_obj_t *layer = octo_w_overlay_layer(page, w);
    lv_obj_t *band = octo_w_row(layer, false, 0);
    lv_obj_set_pos(band, LL_PIC_W, 0);
    lv_obj_set_size(band, LL_BAND_W, 600);
    lv_obj_set_style_pad_ver(band, 20, 0);
    lv_obj_set_style_pad_left(band, 18, 0);
    lv_obj_set_style_pad_right(band, 16, 0);
    lv_obj_set_flex_align(band, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    build_readings(band, w);

    /* Fault strip along the bottom of the picture box, never over the band. */
    octo_w_status_strip(layer, w);
    lv_obj_set_width(w->error_strip, LL_PIC_W);
    lv_obj_align(w->error_strip, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_pad_ver(w->error_strip, 12, 0);
    lv_obj_set_style_pad_hor(w->error_strip, 20, 0);
    lv_obj_set_style_border_width(w->error_strip, 0, 0);
    lv_obj_set_style_radius(w->error_strip, 0, 0);
    lv_obj_add_flag(w->error_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(w->lbl_error, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_letter_space(w->lbl_error, 0, 0);
    lv_label_set_long_mode(w->lbl_error, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(w->lbl_error, LL_PIC_W - 2 * 20);
    w->strip_shows_stale = true;   /* no connection chip on this layout */
}

const octoprint_layout_ops_t octoprint_layout_letterbox_landscape = {
    .name        = "Letterbox",
    .full_bleed  = true,
    .image_cover = false,
    .build       = build,
};
