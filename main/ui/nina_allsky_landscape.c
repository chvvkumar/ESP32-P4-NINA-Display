/**
 * @file nina_allsky_landscape.c
 * @brief One quadrant of the AllSky page on the 1024x600 landscape panel.
 *        Compiled for the landscape family only.
 */

#include "nina_allsky_internal.h"

#include <string.h>

#include "nina_dashboard_internal.h"
#include "themes.h"
#include "ui_helpers.h"
#include "ui_landscape.h"
#include "ui_text_subset.h"

LV_FONT_DECLARE(lv_font_montserrat_num_84);
LV_FONT_DECLARE(lv_font_montserrat_64);

/* Numbers are pixels from the outer edge of a box. */
#define BOX_W         490
#define BOX_H         268
#define BOX_GAP       12
#define SIDE          22
#define INNER_W       (BOX_W - 2 * SIDE)            /* 446 */
#define SUB_GAP       10
#define SUB_W         ((INNER_W - SUB_GAP) / 2)     /* 218 */
#define VALUE_BASE    135                           /* baseline of the 86 px line at y 62 */
#define UNIT_GAP      12
#define UNIT_MAX_W    (INNER_W / 2)

/* Children of a box count from inside its border, whose width depends on the
 * chosen widget style. */
static int box_edge(const lv_obj_t *lbl)
{
    return lv_obj_get_style_border_width(lv_obj_get_parent(lbl), LV_PART_MAIN);
}

/* Put a one-line label into a row of height @p row_h at @p y. @p w 0 means
 * content width. A text wider than @p w ends in dots. */
static void place_row(lv_obj_t *lbl, int x, int y, int row_h, int w)
{
    int edge = box_edge(lbl);
    int line_h = lv_obj_get_style_text_font(lbl, LV_PART_MAIN)->line_height;

    lv_obj_set_pos(lbl, x - edge, y - edge + (row_h - line_h) / 2);
    if (w > 0) {
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(lbl, w, line_h);
    }
}

static lv_obj_t *corner_symbol(lv_obj_t *box, const char *symbol)
{
    lv_obj_t *lbl = ui_label(box, symbol, &lv_font_montserrat_32, UI_THEME_COLOR(bento_border));
    int edge = box_edge(lbl);
    lv_obj_align(lbl, LV_ALIGN_TOP_RIGHT, -(SIDE - edge),
                 14 - edge + (34 - lv_font_montserrat_32.line_height) / 2);
    return lbl;
}

/* Name on its own line (hidden when the user gave none) with the value below. */
static lv_obj_t *create_sub(lv_obj_t *box, const char *name, bool right, lv_obj_t **name_out)
{
    int x = right ? BOX_W - SIDE - SUB_W : SIDE;
    lv_text_align_t align = right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT;

    lv_obj_t *lbl_name = ui_label(box, name, &lv_font_montserrat_20, UI_THEME_COLOR(label_color));
    lv_obj_set_style_text_align(lbl_name, align, 0);
    place_row(lbl_name, x, 190, 26, SUB_W);
    if (name[0] == '\0') {
        lv_obj_add_flag(lbl_name, LV_OBJ_FLAG_HIDDEN);
    }
    *name_out = lbl_name;

    lv_obj_t *lbl_value = ui_label(box, "--", &lv_font_montserrat_30, UI_THEME_COLOR(text_color));
    lv_obj_set_style_text_align(lbl_value, align, 0);
    place_row(lbl_value, x, 216, 38, SUB_W);
    return lbl_value;
}

void allsky_landscape_create_quadrant(allsky_quadrant_t *qd, lv_obj_t *page, int quad_index,
                                      const quadrant_config_t *cfg, const lv_font_t *unit_font)
{
    memset(qd, 0, sizeof(*qd));

    ui_land_rect_t r = ui_land_grid_cell(quad_index, 2, 0, 0, BOX_W, BOX_H, BOX_GAP, BOX_GAP);
    qd->box = create_bento_box(page);
    lv_obj_set_pos(qd->box, r.x, r.y);
    lv_obj_set_size(qd->box, r.w, r.h);
    lv_obj_set_style_pad_all(qd->box, 0, 0);
    lv_obj_remove_flag(qd->box, LV_OBJ_FLAG_SCROLLABLE);
    int edge = lv_obj_get_style_border_width(qd->box, LV_PART_MAIN);

    qd->lbl_title = ui_label(qd->box, "", &lv_font_montserrat_24, UI_THEME_COLOR(label_color));
    lv_obj_set_style_text_letter_space(qd->lbl_title, 2, 0);
    place_row(qd->lbl_title, SIDE, 14, 34, 0);

    switch (quad_index) {
    case 0:
        qd->dot1 = corner_symbol(qd->box, LV_SYMBOL_REFRESH);
        break;
    case 1:
        allsky_attach_moon(qd->box, 18 - edge, 12 - edge);
        break;
    case 2:
        qd->dot2 = corner_symbol(qd->box, LV_SYMBOL_CHARGE);
        break;
    default:
        qd->dot1 = corner_symbol(qd->box, LV_SYMBOL_GPS);
        break;
    }

    qd->lbl_main_value = ui_label(qd->box, "--", &lv_font_montserrat_48, UI_THEME_COLOR(text_color));
    lv_label_set_long_mode(qd->lbl_main_value, LV_LABEL_LONG_MODE_DOTS);
    /* Clipped, not dotted: dots would replace the stored text that the fit reads. */
    qd->lbl_unit = ui_label(qd->box, cfg->unit, unit_font, UI_THEME_COLOR(label_color));
    lv_label_set_long_mode(qd->lbl_unit, LV_LABEL_LONG_MODE_CLIP);
    allsky_landscape_fit_value(qd);

    qd->bar = ui_land_bar(qd->box, SIDE - edge, 169 - edge, INNER_W, 14);
    lv_bar_set_range(qd->bar, 0, 1000);
    lv_obj_set_style_bg_opa(qd->bar, LV_OPA_70, LV_PART_MAIN);

    qd->lbl_sub1 = create_sub(qd->box, cfg->sub1_label, false, &qd->lbl_sub1_name);
    qd->lbl_sub2 = create_sub(qd->box, cfg->sub2_label, true, &qd->lbl_sub2_name);
}

static int text_width(const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)size.x;
}

void allsky_landscape_fit_value(allsky_quadrant_t *qd)
{
    lv_obj_t *lbl = qd->lbl_main_value;
    int edge = box_edge(lbl);

    const char *unit = lv_label_get_text(qd->lbl_unit);
    int unit_w = 0;
    int room = INNER_W;
    if (unit[0] != '\0') {
        unit_w = text_width(unit, lv_obj_get_style_text_font(qd->lbl_unit, LV_PART_MAIN));
        unit_w = LV_MIN(unit_w, UNIT_MAX_W);
        room -= UNIT_GAP + unit_w;
    }

    /* NULL puts back the characters an earlier shortening replaced with dots. */
    lv_label_set_text(lbl, NULL);
    const char *text = lv_label_get_text(lbl);

    /* The 84 px face has digits only, and a missing letter measures zero: ask
     * what it can draw before asking how wide the text is. */
    const lv_font_t *font = &lv_font_montserrat_num_84;
    int value_w = text_width(text, font);
    if (!ui_text_in_subset(text, UI_NUM84_SUBSET) || value_w > room) {
        font = &lv_font_montserrat_64;
        value_w = text_width(text, font);
    }
    if (value_w > room) {
        font = &lv_font_montserrat_48;
        value_w = LV_MIN(text_width(text, font), room);
    }

    lv_obj_set_style_text_font(lbl, font, 0);
    /* 2 px spare, so a text that fits exactly is never taken for one that wraps. */
    ui_land_text_place(lbl, SIDE - edge, VALUE_BASE - edge, value_w + 2, LAND_L);
    lv_obj_set_height(lbl, font->line_height);

    if (unit_w > 0) {
        ui_land_text_place(qd->lbl_unit, SIDE - edge + value_w + UNIT_GAP, VALUE_BASE - edge,
                           unit_w, LAND_L);
    }
}
