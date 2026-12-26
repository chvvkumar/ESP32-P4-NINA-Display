/* Arithmetic for the Moon page side panel: the next four phases and the path
 * across the sky. Pure and header-only, host-tested by
 * test/host/test_moon_panel.c. */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define MOON_PATH_N       41
#define MOON_SYNODIC_DAYS 29.530589f

/* quarter: 0 New, 1 First, 2 Full, 3 Last */
typedef struct {
    uint8_t quarter;
    float   days;
} moon_next_t;

/* alt[] is sampled evenly from rise to set */
typedef struct {
    bool    valid;
    int64_t rise, set;
    float   alt[MOON_PATH_N];
} moon_path_t;

/* cycle is 0..1, 0 = new Moon. Fills the four phases soonest first. */
static inline void moon_next_quarters(float cycle, moon_next_t out[4])
{
    float days[4];
    int first = 0;
    for (int q = 0; q < 4; q++) {
        days[q] = fmodf((float)q * 0.25f - cycle + 1.0f, 1.0f) * MOON_SYNODIC_DAYS;
        /* Already there: report the next one, as moon_overlay_info() does */
        if (days[q] < 0.01f)
            days[q] = MOON_SYNODIC_DAYS;
        if (days[q] < days[first])
            first = q;
    }
    /* The quarters keep their cyclic order after the soonest one */
    for (int i = 0; i < 4; i++) {
        out[i].quarter = (uint8_t)((first + i) % 4);
        out[i].days = days[out[i].quarter];
    }
}

/* "5d", or "<1d" under one day. */
static inline void moon_next_text(float days, char *out, size_t sz)
{
    if (!(days >= 1.0f)) {
        snprintf(out, sz, "<1d");
        return;
    }
    /* Bounded to two digits (a phase is never more than 30 days away), clamped
     * on the int so the compiler can size the text */
    int d = (int)(fminf(days, 99.0f) + 0.5f);
    if (d < 1 || d > 99)
        d = 99;
    snprintf(out, sz, "%dd", d);
}

/* x of path sample i, in the path box */
static inline float moon_path_px(int i)
{
    return 22.0f + 11.5f * (float)i;
}

/* y of an altitude, scaled so this pass's own highest point reaches the top */
static inline float moon_path_py(float alt, float peak)
{
    if (!(peak > 0.0f))
        return 176.0f;
    float y = 176.0f - 135.0f * alt / peak;
    if (!(y < 176.0f))
        return 176.0f;
    return y < 41.0f ? 41.0f : y;
}

/* How far along the pass "now" is, 0..1 */
static inline float moon_path_pos(const moon_path_t *p, int64_t now)
{
    if (!p->valid || p->set <= p->rise || now <= p->rise)
        return 0.0f;
    if (now >= p->set)
        return 1.0f;
    return (float)(now - p->rise) / (float)(p->set - p->rise);
}
