#pragma once

/**
 * @file tonight_land_geom.h
 * @brief Pure logic of the landscape Tonight page's twenty hour axis.
 *
 * No LVGL or ESP-IDF include; host-tested by test/host/test_tonight_land_geom.c.
 */

#include <stdbool.h>
#include <stdint.h>

#include "tonight_view.h"

/** The axis start in use and the night it was taken for. */
typedef struct {
    uint32_t start_utc;             /* 0: none kept */
    uint32_t night_end_utc;
} tl_axis_latch_t;

/**
 * Axis start to draw with. tonight_axis_start() centres on the night hours
 * still to come, so its answer (@p fresh, 0 without a night) moves on as the
 * night passes. The start kept in @p l stays while @p now is on its axis and
 * the night is the same one, told by its end, which does not move.
 */
static inline uint32_t tl_axis_latch(tl_axis_latch_t *l, uint32_t fresh, uint32_t night_end_utc,
                                     uint32_t now)
{
    const bool keep = fresh != 0 && l->start_utc != 0 && l->night_end_utc == night_end_utc &&
                      now >= l->start_utc && now - l->start_utc < TONIGHT_AXIS_HOURS * 3600u;
    if (!keep) {
        l->start_utc = fresh;
        l->night_end_utc = night_end_utc;
    }
    return l->start_utc;
}

/** Next span of @p v above @p limit, searched from sample *@p at, which moves
 *  past it. @p from and @p to are in samples, between them where the series
 *  crosses the limit. False when there is none left. */
static inline bool tl_above(const float *v, int n, float limit, int *at, float *from, float *to)
{
    int i = *at;
    while (i < n && !(v[i] > limit)) {
        i++;
    }
    if (i >= n) {
        *at = n;
        return false;
    }
    *from = i == 0 ? 0.0f : (float)(i - 1) + (limit - v[i - 1]) / (v[i] - v[i - 1]);
    while (i < n && v[i] > limit) {
        i++;
    }
    *to = i == n ? (float)(n - 1) : (float)(i - 1) + (v[i - 1] - limit) / (v[i - 1] - v[i]);
    *at = i;
    return true;
}

/** Centre @p x of a box @p w wide, moved so the box stays inside x0..x1. */
static inline int tl_centre(int x, int w, int x0, int x1)
{
    if (x < x0 + w / 2) {
        return x0 + w / 2;
    }
    return x > x1 - w / 2 ? x1 - w / 2 : x;
}
