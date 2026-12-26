/**
 * @file nina_info_landscape.c
 * @brief Card placement helpers of the detail overlays on the landscape panel.
 *
 * Every detail overlay places its cards in the 992 x 494 content area by
 * rectangle. The bottom row keeps one place on all of them, beside the Back
 * button. Captions carry LV_OBJ_FLAG_USER_1, so a theme change knows a caption
 * from a value without looking at the font. Landscape build only.
 */

#include "nina_info_internal.h"

#define LAND_CARD_PAD_H        18
#define LAND_CARD_PAD_V        14
#define LAND_CARD_PAD_V_SHORT  10
#define LAND_CARD_SHORT_H     200   /* cards below this height use the short padding */
#define LAND_CARD_TIGHT_H     108   /* cards up to this height use the 4 px row gap */
#define LAND_KV_GAP            12
#define LAND_COL_GAP           16

void info_land_frame(lv_obj_t *content) {
    /* Drops the flex layout and the padding; the overlay column still sizes it. */
    lv_obj_remove_style_all(content);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
}

/* Transparent container without padding. */
static lv_obj_t *plain_box(lv_obj_t *parent) {
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

static lv_obj_t *section(lv_obj_t *parent, const char *title) {
    lv_obj_t *lbl = info_land_caption(ui_section_label(parent, title));
    lv_obj_set_style_text_letter_space(lbl, 1, 0);
    return lbl;
}

lv_obj_t *info_land_caption(lv_obj_t *lbl) {
    lv_obj_add_flag(lbl, LV_OBJ_FLAG_USER_1);
    return lbl;
}

void info_land_one_line(lv_obj_t *lbl) {
    /* A label only writes dots when its height is fixed. */
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_height(lbl, lv_font_get_line_height(lv_obj_get_style_text_font(lbl, 0)));
}

lv_obj_t *info_land_card(lv_obj_t *content, int x, int y, int w, int h, const char *title) {
    lv_obj_t *card = ui_card(content, 0, h <= LAND_CARD_TIGHT_H ? 4 : INFO_CARD_ROW_GAP);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_pad_hor(card, LAND_CARD_PAD_H, 0);
    lv_obj_set_style_pad_ver(card, h < LAND_CARD_SHORT_H ? LAND_CARD_PAD_V_SHORT
                                                         : LAND_CARD_PAD_V, 0);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    if (title) section(card, title);
    return card;
}

lv_obj_t *info_land_foot(lv_obj_t *content, const char *title) {
    lv_obj_t *card = info_land_card(content, 0, INFO_LAND_FOOT_Y, INFO_LAND_FOOT_W,
                                    INFO_LAND_FOOT_H, title);
    if (title) return info_land_row(card);

    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    return card;
}

lv_obj_t *info_land_row(lv_obj_t *card) {
    lv_obj_t *row = plain_box(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    return row;
}

lv_obj_t *info_land_cell(lv_obj_t *row, const char *title, const lv_font_t *font) {
    lv_obj_t *cell = plain_box(row);
    lv_obj_set_height(cell, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(cell, 1);
    lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cell, 4, 0);
    lv_obj_set_style_pad_hor(cell, 4, 0);

    section(cell, title);

    lv_obj_t *val = ui_label(cell, "--", font, UI_THEME_COLOR(text_color));
    lv_obj_set_width(val, LV_PCT(100));
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_CENTER, 0);
    info_land_one_line(val);
    return val;
}

lv_obj_t *info_land_divider(lv_obj_t *row) {
    lv_obj_t *div = plain_box(row);
    lv_obj_set_size(div, 1, 48);
    lv_obj_set_style_margin_top(div, 7, 0);   /* centred beside an 18 + 4 + 40 px cell */
    if (current_theme) {
        lv_obj_set_style_bg_color(div, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    }
    return div;
}

lv_obj_t *info_land_kv(lv_obj_t *card, const char *key, const lv_font_t *val_font) {
    lv_obj_t *val = ui_kv(card, key, &lv_font_montserrat_22, val_font);
    lv_obj_t *row = lv_obj_get_parent(val);
    info_land_caption(lv_obj_get_child(row, 0));
    lv_obj_set_style_pad_column(row, LAND_KV_GAP, 0);

    /* The value takes the rest of the row and ends in dots when it is too long. */
    lv_obj_set_flex_grow(val, 1);
    lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
    info_land_one_line(val);
    return val;
}

lv_obj_t *info_land_grid(lv_obj_t *card, int pitch, int item_h) {
    lv_obj_t *grid = plain_box(card);
    lv_obj_set_size(grid, LV_PCT(100), pitch * (INFO_LAND_GRID_ROWS - 1) + item_h);
    return grid;
}

void info_land_grid_place(lv_obj_t *item, int index, int grid_w, int pitch, int item_h) {
    int w = (grid_w - LAND_COL_GAP) / 2;
    lv_obj_set_size(item, w, item_h);
    lv_obj_set_pos(item, (index / INFO_LAND_GRID_ROWS) * (w + LAND_COL_GAP),
                   (index % INFO_LAND_GRID_ROWS) * pitch);
}

void info_land_apply_theme(lv_obj_t *obj) {
    if (!current_theme) return;
    uint32_t cnt = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < cnt; i++) {
        lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            ui_set_theme_text_color(child, lv_obj_has_flag(child, LV_OBJ_FLAG_USER_1)
                                               ? current_theme->label_color
                                               : current_theme->text_color);
        }
        info_land_apply_theme(child);
    }
}
