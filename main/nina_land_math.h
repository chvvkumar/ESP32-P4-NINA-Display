#pragma once

/* Trend graph and power cell arithmetic of the landscape NINA layouts.
 * Pure C, no LVGL or ESP-IDF dependency.
 * Host-tested by test/host/test_nina_land_math.c. */

#define NINA_LAND_TREND_TOP     125   /* chart range: percent of the ok limit */
#define NINA_LAND_TREND_POINTS  60

/* @p value as a percentage of @p ok_max, 0 to NINA_LAND_TREND_TOP, or -1 when
 * there is no reading. An unset ok_max uses @p fallback_max. */
static inline int nina_land_trend_pct(float value, float ok_max, float fallback_max)
{
    if (!(value > 0.0f)) return -1;       /* also catches NaN */
    const float lim = (ok_max > 0.01f) ? ok_max : fallback_max;
    const float pct = value * 100.0f / lim;
    if (!(pct < (float)NINA_LAND_TREND_TOP)) return NINA_LAND_TREND_TOP;
    return (int)(pct + 0.5f);
}

/* Row of @p pct from the top of a plot @p h px high, rounded to nearest. */
static inline int nina_land_trend_y(int pct, int h)
{
    if (pct < 0) pct = 0;
    if (pct > NINA_LAND_TREND_TOP) pct = NINA_LAND_TREND_TOP;
    return ((h - 1) * (NINA_LAND_TREND_TOP - pct) + NINA_LAND_TREND_TOP / 2)
           / NINA_LAND_TREND_TOP;
}

/* Left edge of equal cell @p i of @p n across @p total_w px. Cell n is the
 * right end, so the last cell always ends at total_w. */
static inline int nina_land_cell_x(int i, int n, int total_w)
{
    return (n > 0) ? total_w * i / n : 0;
}
