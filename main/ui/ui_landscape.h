#pragma once

/**
 * @file ui_landscape.h
 * @brief Placement spine of the landscape (1024x600) pages: mockup rectangles
 *        and text baselines turned into LVGL objects. Coordinates are absolute
 *        panel pixels inside a ui_land_root(). Landscape build only.
 */

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "ui_land_geom.h"

typedef enum { LAND_L, LAND_R, LAND_C } ui_land_align_t;

/** Transparent full-panel page root, offset to cancel the parent's padding. */
lv_obj_t *ui_land_root(lv_obj_t *parent);

/** Card: panel fill, 1 px border. Radius 24 for page cards, 14 for rows. */
lv_obj_t *ui_land_box(lv_obj_t *parent, int x, int y, int w, int h, int radius);

/**
 * Themed label placed by baseline. @p x is the left edge, right edge or centre
 * named by @p align. @p w 0 means content width (LAND_L only); a label with a
 * width wraps and the baseline is that of its first line.
 */
lv_obj_t *ui_land_text(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       uint32_t theme_color, int x, int baseline, int w,
                       ui_land_align_t align);

/** Re-place a label. Reads its current font: call again after a font change. */
void ui_land_text_place(lv_obj_t *lbl, int x, int baseline, int w, ui_land_align_t align);

/** Key at the left edge, value ending at x + w. Returns the value label. */
lv_obj_t *ui_land_kv(lv_obj_t *parent, const char *key, const lv_font_t *key_font,
                     const lv_font_t *val_font, int x, int baseline, int w);

/** Progress bar (range 0 to 100). */
lv_obj_t *ui_land_bar(lv_obj_t *parent, int x, int y, int w, int h);

/** Button with a centred label. @p cb (may be NULL) fires on click. */
lv_obj_t *ui_land_button(lv_obj_t *parent, const char *text, const lv_font_t *font,
                         int x, int y, int w, int h, lv_event_cb_t cb, void *user_data);

/** Tint fill plus a 3 px inner accent border while @p on. */
void ui_land_set_selected(lv_obj_t *obj, bool on);

/** @p pct percent of @p accent mixed into the theme background. */
lv_color_t ui_land_tint(uint32_t accent, int pct);

/** Glyph bitmap getter for compressed faces: lv_font_get_bitmap_fmt_txt under
 *  a lock, because LVGL's compressed decoder is not safe on two draw threads.
 *  Named as get_glyph_bitmap by every compressed lv_font_*.c. */
const void *ui_font_get_bitmap_locked(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf);
