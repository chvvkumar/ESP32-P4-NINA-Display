#pragma once

/**
 * @file nina_allsky_internal.h
 * @brief Seam between the AllSky page and its landscape builder.
 *
 * nina_allsky.c owns the data, the connection states, the colours that follow a
 * value and the theme. nina_allsky_landscape.c creates and places the widgets of
 * one quadrant and picks the size of its main value. Everything here runs with
 * the display lock held by the caller.
 */

#include <stdint.h>

#include "lvgl.h"

/* ── Quadrant widget storage ─────────────────────────────────────────── */

typedef struct {
    lv_obj_t *box;
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_main_value;
    lv_obj_t *lbl_unit;
    lv_obj_t *bar;
    lv_obj_t *lbl_sub1;
    lv_obj_t *lbl_sub2;
    lv_obj_t *lbl_sub1_name;   /* landscape only, NULL elsewhere */
    lv_obj_t *lbl_sub2_name;   /* landscape only, NULL elsewhere */
    lv_obj_t *dot1;   /* THERMAL: fan symbol (LV_SYMBOL_REFRESH), POWER: LV_SYMBOL_GPS */
    lv_obj_t *dot2;   /* AMBIENT only: heater symbol (LV_SYMBOL_CHARGE) */
    /* Cached style values: only call lv_obj_set_style_* when changed to avoid
     * unnecessary LVGL invalidations that trigger expensive full redraws. */
    uint32_t cached_main_color;
    uint32_t cached_sub1_color;
    uint32_t cached_sub2_color;
    uint32_t cached_dot1_color;
    uint32_t cached_dot2_color;
    uint32_t cached_bar_color;
    int      cached_bar_value;
} allsky_quadrant_t;

/* ── Per-quadrant config parsed from JSON ────────────────────────────── */

typedef struct {
    char unit[32];
    char sub1_label[16];
    char sub1_suffix[16];
    char sub2_label[16];
    char sub2_suffix[16];
    char dot1_on_value[16];
    char dot2_on_value[16];
} quadrant_config_t;

/**
 * Create the moon picture in the top right corner of @p box. The insets count
 * from the inner edge of the box, after its border and padding.
 */
void allsky_attach_moon(lv_obj_t *box, int x_inset, int y_inset);

/* ── Landscape builder (nina_allsky_landscape.c) ─────────────────────── */

/**
 * Create one quadrant on the landscape page root. The title label is left empty
 * for the caller. @p unit_font is the 24 px face with superscripts.
 */
void allsky_landscape_create_quadrant(allsky_quadrant_t *qd, lv_obj_t *page, int quad_index,
                                      const quadrant_config_t *cfg, const lv_font_t *unit_font);

/**
 * Pick the largest main value size that can draw the text and leaves room for
 * the unit, then place both. Call after the value or the unit text changed.
 */
void allsky_landscape_fit_value(allsky_quadrant_t *qd);
