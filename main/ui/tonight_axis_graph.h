#pragma once

/**
 * @file tonight_axis_graph.h
 * @brief The Tonight page's graph and Moon screens on a time axis (square and
 *        landscape), and the small draw helpers they share with the layouts
 *        that open them. Every function runs with the LVGL display lock held.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "astro_forecast.h"
#include "lvgl.h"
#include "moon_night.h"
#include "tonight_view.h"
#include "tonight_zones.h"

typedef struct {
    const tonight_view_t   *view;     /* copied */
    const astro_forecast_t *fc;       /* valid until the next update */
    const astro_night_t    *night;    /* copied */
    const astro_dew_t      *dew;      /* copied */
    const moon_night_t     *moon;     /* copied; NULL or count 0: no Moon data */
    uint32_t                now_utc;
} tonight_axis_graph_in_t;

/** Build the hidden graph screen over @p root (@p w by @p h). @p on_change is
 *  told when a screen opens or closes. False when out of memory. */
bool tonight_axis_graph_create(lv_obj_t *root, int w, int h, void (*on_change)(bool open));
/** Close and delete it. Call before cleaning @p root. */
void tonight_axis_graph_destroy(void);
void tonight_axis_graph_update(const tonight_axis_graph_in_t *in);
void tonight_axis_graph_clear(void);          /* no night: closes the graph */
void tonight_axis_graph_open(tonight_metric_t metric);
void tonight_axis_graph_close(void);
bool tonight_axis_graph_visible(void);
void tonight_axis_graph_apply_theme(void);

/* ---- Shared helpers ----------------------------------------------------- */

/* Theme roles: a colour word above 24 bits names a field of the current
 * theme, read when painting, so a theme change repaints from the same word. */
#define T_LABEL     0x01000000u             /* dim text: label_color */
#define T_TEXT      0x02000000u             /* text and values: text_color */
#define T_BG        0x03000000u             /* page background: bg_main */
#define T_BOX       0x04000000u             /* box fill: bento_bg */
#define T_LINE      0x05000000u             /* box border, grid: bento_border */
#define T_ACCENT    0x06000000u             /* pressed: progress_color */

/* Mockup colours (gen.py). Every one goes through col(). */
#define C_MUTED     T_LABEL
#define C_BODY      T_LABEL
#define C_BRIGHT    T_TEXT
#define C_VALUE     T_TEXT
#define C_LINE      0xf5f5f5u               /* the forecast line and its dots */
#define C_BTN_LINE  T_LINE
#define C_BTN_DOWN  T_ACCENT
#define C_GRID      T_LINE
#define C_DARK_TXT  0x052e16u
#define C_NOW_TXT   T_BG
#define C_MOON_LINE 0xfef3c7u
#define C_GO        0x22c55eu
#define C_MAYBE     0xf59e0bu
#define C_NO_GO     0xef4444u

lv_color_t col(uint32_t rgb);
void set_color(lv_obj_t *label, uint32_t rgb);
lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, int x, int y);
lv_obj_t *plain_box(lv_obj_t *parent, int w, int h);
void paint_labels(lv_obj_t *obj);
void paint_button(lv_obj_t *b);
void bento(lv_obj_t *o);
tonight_units_t units_now(void);
void fill(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int radius);
void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int width);

static inline void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden != lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static inline uint32_t axis_t0(const tonight_view_t *v)
{
    return v->hour_utc[0];
}

static inline uint32_t axis_t1(const tonight_view_t *v)
{
    return v->hour_utc[v->night_hours - 1] + 3600u;
}

static inline int ipx(float f)
{
    return (int)floorf(f + 0.5f);
}

static inline uint32_t clamp_u(uint32_t t, uint32_t lo, uint32_t hi)
{
    return t < lo ? lo : t > hi ? hi : t;
}
