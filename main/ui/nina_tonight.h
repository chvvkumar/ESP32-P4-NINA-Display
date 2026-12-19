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

/** Repaint after a unit or time format change. */
void nina_tonight_config_changed(void);
