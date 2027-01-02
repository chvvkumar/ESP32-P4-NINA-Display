#pragma once

/**
 * @file tonight_layout.h
 * @brief Layout seam of the Tonight (Astrospheric) page.
 *
 * nina_tonight.c owns the page: its root object, the 1 s timer, the status and
 * message choice and the view model. A layout owns everything drawn under the
 * root. Every op runs with the LVGL display lock held by the caller.
 */

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "astro_client.h"
#include "astro_forecast.h"
#include "lvgl.h"
#include "moon_night.h"
#include "tonight_view.h"
#include "tonight_zones.h"

typedef struct {
    /** Build the widgets under @p root, @p root_w square or, on landscape, the
     *  whole panel. NULL when out of memory. */
    lv_obj_t *(*create)(lv_obj_t *root, int root_w);
    /** Delete every widget create() made. */
    void (*destroy)(void);
    /** Draw a night. @p moon is moon_night_compute() over the night with the
     *  dark limit tonight_dark_deg(night); @p fc stays valid until the next call. */
    void (*update)(const tonight_view_t *view, const astro_forecast_t *fc, const astro_night_t *night,
                   const astro_dew_t *dew, const moon_night_t *moon, const astro_status_t *st,
                   uint32_t now_utc);
    /** Show @p text instead of the night: loading, no key, paused, ... @p st is
     *  NULL before the first status is known. */
    void (*show_message)(const char *text, const astro_status_t *st);
    void (*apply_theme)(void);
    void (*close_graph)(void);
    bool (*graph_visible)(void);
    /** Open that reading's graph over the main screen, through the same path
     *  as a tap; a graph already open is closed first. No effect when there is
     *  no forecast on screen. */
    void (*open_graph)(tonight_metric_t metric);
} tonight_layout_ops_t;

const tonight_layout_ops_t *tonight_layout_classic(void);   /* layout 0 */
const tonight_layout_ops_t *tonight_layout_new(void);       /* layout 1: one per family */

/* Defined in nina_tonight.c. */

/** The zone limits from the settings; seeing is stored in tenths. */
void tonight_limits_from_config(const app_config_t *cfg, tonight_limits_t *out);

/** Whether the page's refresh button may be offered for this status. */
bool nina_tonight_can_refresh(const astro_status_t *st);
