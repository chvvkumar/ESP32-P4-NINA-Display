/* moon_night.c - see moon_night.h. */

#include "moon_night.h"

#include <math.h>
#include <string.h>

#include "moon_ephemeris.h"
#include "sun_pos.h"

#define SUN_SET_DEG   (-0.833f)         /* upper limb, with refraction */
#define MOON_SET_DEG  (-0.825f)         /* matches moon_rise_set() */
#define HALF_STEPS    (MOON_NIGHT_MAX / 2)

/* Above zero while the Moon is up or the sky is not dark. */
static float blocked(const moon_night_t *n, int i, float dark_deg)
{
    return fmaxf(n->alt[i] - MOON_SET_DEG, n->sun[i] - dark_deg);
}

bool moon_night_is_free(const moon_night_t *n, int i, float dark_deg)
{
    return blocked(n, i, dark_deg) < 0.0f;
}

/* Time of the zero crossing between samples i - 1 and i. */
static uint32_t crossing(const moon_night_t *n, int i, float before, float after)
{
    const float f = before / (before - after);
    return n->start + (uint32_t)(((float)(i - 1) + f) * (float)MOON_NIGHT_STEP_S);
}

/* Steps from @p t in direction @p dir until the sun is up. */
static int steps_to_sun(uint32_t t, float lat, float lon, int dir)
{
    int n = 0;
    while (n < HALF_STEPS &&
           sun_elevation_deg(lat, lon, t + (uint32_t)(dir * n * MOON_NIGHT_STEP_S)) < SUN_SET_DEG) {
        n++;
    }
    return n;
}

void moon_night_compute(uint32_t mid_utc, float lat, float lon, float dark_deg,
                        moon_night_t *out)
{
    memset(out, 0, sizeof(*out));
    mid_utc -= mid_utc % MOON_NIGHT_STEP_S;
    const int before = steps_to_sun(mid_utc, lat, lon, -1);
    if (before == 0) {
        return;                         /* the sun is up */
    }
    out->start = mid_utc - (uint32_t)before * MOON_NIGHT_STEP_S;
    out->count = before + steps_to_sun(mid_utc, lat, lon, 1) + 1;

    for (int i = 0; i < out->count; i++) {
        const uint32_t t = out->start + (uint32_t)i * MOON_NIGHT_STEP_S;
        out->alt[i] = moon_altitude_deg((time_t)t, (double)lat, (double)lon);
        out->sun[i] = sun_elevation_deg(lat, lon, t);
        if (out->alt[i] > out->alt[out->peak]) {
            out->peak = i;
        }
    }
    out->up_at_start = out->alt[0] >= MOON_SET_DEG;

    uint32_t run = out->start;          /* start of the current free span */
    for (int i = 1; i < out->count; i++) {
        const float m0 = out->alt[i - 1] - MOON_SET_DEG, m1 = out->alt[i] - MOON_SET_DEG;
        if (m0 < 0.0f && m1 >= 0.0f && !out->rise) {
            out->rise = crossing(out, i, m0, m1);
        } else if (m0 >= 0.0f && m1 < 0.0f && !out->set) {
            out->set = crossing(out, i, m0, m1);
        }

        const float b0 = blocked(out, i - 1, dark_deg), b1 = blocked(out, i, dark_deg);
        if (b0 >= 0.0f && b1 < 0.0f) {
            run = crossing(out, i, b0, b1);
        }
        uint32_t end = 0;
        if (b0 < 0.0f && b1 >= 0.0f) {
            end = crossing(out, i, b0, b1);
        } else if (b1 < 0.0f && i == out->count - 1) {
            end = out->start + (uint32_t)i * MOON_NIGHT_STEP_S;
        }
        if (end && end - run > out->free_end - out->free_start) {
            out->free_start = run;
            out->free_end = end;
        }
    }
}
