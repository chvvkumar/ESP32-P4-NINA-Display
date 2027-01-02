/**
 * @file ui_landscape.c
 * @brief Placement spine of the landscape (1024x600) pages.
 */

#include "ui_landscape.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "app_config.h"
#include "screen_geom.h"
#include "ui_helpers.h"

/* Accent colour dimmed by the configured colour brightness. Panel fills and
 * borders stay undimmed, as in style_bento_box. */
static uint32_t land_dim(uint32_t color)
{
    return app_config_apply_brightness(color, app_config_get()->color_brightness);
}

lv_obj_t *ui_land_root(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(root, screen_w(), screen_h());
    lv_obj_set_pos(root, -lv_obj_get_style_pad_left(parent, LV_PART_MAIN),
                   -lv_obj_get_style_pad_top(parent, LV_PART_MAIN));
    return root;
}

lv_obj_t *ui_land_box(lv_obj_t *parent, int x, int y, int w, int h, int radius)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_radius(box, radius, 0);
    if (current_theme) {
        lv_obj_set_style_bg_color(box, lv_color_hex(current_theme->bento_bg), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_border_width(box, 1, 0);
    }
    return box;
}

void ui_land_text_place(lv_obj_t *lbl, int x, int baseline, int w, ui_land_align_t align)
{
    const lv_font_t *font = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    int left = x;

    if (w > 0) {
        if (align == LAND_R) {
            left = x - w;
        } else if (align == LAND_C) {
            left = x - w / 2;
        }
        lv_obj_set_width(lbl, w);
        lv_obj_set_style_text_align(lbl, align == LAND_R ? LV_TEXT_ALIGN_RIGHT
                                         : align == LAND_C ? LV_TEXT_ALIGN_CENTER
                                                           : LV_TEXT_ALIGN_LEFT, 0);
    } else {
        lv_obj_set_width(lbl, LV_SIZE_CONTENT);
    }
    lv_obj_set_pos(lbl, left, ui_land_label_y(baseline, font->line_height, font->base_line));
}

lv_obj_t *ui_land_text(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       uint32_t theme_color, int x, int baseline, int w,
                       ui_land_align_t align)
{
    lv_obj_t *lbl = ui_label(parent, text, font, theme_color);
    ui_land_text_place(lbl, x, baseline, w, align);
    return lbl;
}

lv_obj_t *ui_land_kv(lv_obj_t *parent, const char *key, const lv_font_t *key_font,
                     const lv_font_t *val_font, int x, int baseline, int w)
{
    ui_land_text(parent, key, key_font, UI_THEME_COLOR(label_color), x, baseline, 0, LAND_L);
    return ui_land_text(parent, "--", val_font, UI_THEME_COLOR(text_color),
                        x + w, baseline, w, LAND_R);
}

lv_obj_t *ui_land_bar(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, x, y);
    lv_obj_set_size(bar, w, h);
    lv_obj_set_style_radius(bar, h / 2, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, h / 2, LV_PART_INDICATOR);
    if (current_theme) {
        lv_obj_set_style_bg_color(bar, lv_color_hex(current_theme->bento_border), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_hex(land_dim(current_theme->progress_color)),
                                  LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    }
    return bar;
}

lv_obj_t *ui_land_button(lv_obj_t *parent, const char *text, const lv_font_t *font,
                         int x, int y, int w, int h, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_set_style_opa(btn, LV_OPA_COVER * 45 / 100, LV_STATE_DISABLED);
    if (current_theme) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(land_dim(current_theme->progress_color)),
                                  LV_STATE_PRESSED);
    }
    lv_obj_center(ui_label(btn, text, font, UI_THEME_COLOR(text_color)));
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    }
    return btn;
}

lv_color_t ui_land_tint(uint32_t accent, int pct)
{
    uint32_t bg = current_theme ? current_theme->bg_main : 0x000000;
    return lv_color_mix(lv_color_hex(accent), lv_color_hex(bg), (uint8_t)(pct * 255 / 100));
}

void ui_land_set_selected(lv_obj_t *obj, bool on)
{
    /* The look lives in LV_STATE_CHECKED styles, so clearing the state brings
     * back whatever the box or button looked like before. */
    if (on && current_theme) {
        uint32_t accent = land_dim(current_theme->progress_color);
        lv_obj_set_style_bg_color(obj, ui_land_tint(accent, 32), LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_border_color(obj, lv_color_hex(accent), LV_STATE_CHECKED);
        lv_obj_set_style_border_width(obj, 3, LV_STATE_CHECKED);
    }
    if (on) {
        lv_obj_add_state(obj, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(obj, LV_STATE_CHECKED);
    }
}

/* ── Compressed glyph decode, one thread at a time ──
 * LVGL splits a full refresh into one horizontal tile per software draw unit
 * (two here), each drawn by its own thread. A glyph that crosses the tile
 * boundary is decoded by both threads at once, and LVGL's compressed-glyph
 * decoder keeps its run-length state in one shared global. The second decode
 * then goes wrong partway down and every row below it is noise (seen on the 7B
 * idle icon, 2027-01-01). Plain glyphs have no shared state.
 * Every compressed face (bitmap_format = 1) must name this function as its
 * get_glyph_bitmap, in place of lv_font_get_bitmap_fmt_txt. */
static SemaphoreHandle_t s_glyph_mux;
static StaticSemaphore_t s_glyph_mux_buf;

static void __attribute__((constructor)) ui_font_lock_init(void)
{
    s_glyph_mux = xSemaphoreCreateMutexStatic(&s_glyph_mux_buf);
}

const void *ui_font_get_bitmap_locked(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf)
{
    xSemaphoreTake(s_glyph_mux, portMAX_DELAY);
    const void *bitmap = lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);
    xSemaphoreGive(s_glyph_mux);
    return bitmap;
}
