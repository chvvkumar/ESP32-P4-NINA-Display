#pragma once

/**
 * @file nina_tonight_graph.h
 * @brief Graph screen opened from the Tonight page's tiles. One screen serves
 *        every tile. It lives inside that page rather than in the page
 *        registry. All calls need the display lock.
 */

#include <stdbool.h>
#include <stdint.h>

#include "astro_forecast.h"
#include "lvgl.h"
#include "tonight_view.h"       /* tonight_metric_t */

/** Build the hidden view, @p view_w square with the graph in a centred square of
 *  @p w. The two differ on round panels. @p closed runs each time it closes.
 *  False when out of memory. */
bool nina_tonight_graph_create(lv_obj_t *parent, int view_w, int w, void (*closed)(void));

/** Open also freezes automatic page changes; close releases them. Needs an
 *  update first. */
void nina_tonight_graph_open(tonight_metric_t metric);
void nina_tonight_graph_close(void);
bool nina_tonight_graph_visible(void);

/** Delete the view (closing it first). Create may be called again after. */
void nina_tonight_graph_destroy(void);

/** Take new data. @p fc and @p moon must stay valid until the next update or
 *  close. @p moon is the night's Moon from moon_night_compute() with the dark
 *  limit tonight_dark_deg(night), computed once by the page. */
void nina_tonight_graph_update(const astro_forecast_t *fc, const astro_night_t *night,
                               const moon_night_t *moon, float lat, float lon, uint32_t now);

void nina_tonight_graph_apply_theme(void);
