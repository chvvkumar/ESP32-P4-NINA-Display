#pragma once

/**
 * @file nina_tonight.h
 * @brief Tonight page: is tonight worth imaging, from the Astrospheric forecast.
 *
 * All functions need the LVGL display lock held by the caller. The page
 * refreshes itself from an LVGL timer that runs only while it is visible.
 */

#include "page_registry.h"

const page_ops_t *nina_tonight_page_ops(void);

/* Shared with the tiles' graphs, which are part of this page. */

/** "11 PM" or "23:00", local time, per the time format setting. */
void nina_tonight_format_hour(char *out, size_t size, uint32_t utc);

/** Raw colour to screen colour: red night, then the brightness setting. */
lv_color_t nina_tonight_color(uint32_t rgb);

/** Size a button and put it in the cap below the body of a round panel. */
void nina_tonight_place_round_button(lv_obj_t *btn);

/** Repaint after a unit, time format or zone limit change. */
void nina_tonight_config_changed(void);

/** Switch to layout @p layout (astro_layout: 0 Classic, 1 Timeline or Dial):
 *  delete the current layout's widgets, build the other's and repaint. Does
 *  nothing before the page exists; its create reads the setting. */
void nina_tonight_set_layout(uint8_t layout);

/** Open or close a graph screen without a tap (web API). @p metric < 0 closes
 *  any open graph. 0 to TONIGHT_METRICS - 1 opens that reading's graph: at
 *  once when the page is on screen with a night drawn, else held until the
 *  page is shown (navigation is applied later by the data task) and dropped
 *  if that takes more than about 10 s or the page is hidden first. No effect
 *  while a message is shown instead of a night. False when the page has not
 *  been created or @p metric is out of range. Caller holds the display lock. */
bool nina_tonight_show_graph(int metric);
