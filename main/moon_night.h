#pragma once

/*
 * moon_night.h - the Moon's path across one night, sunset to sunrise.
 *
 * Pure logic: moon_ephemeris and sun_pos only, so the host test suite
 * (test/host/test_moon_night.c) compiles it unmodified.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOON_NIGHT_STEP_S   600
#define MOON_NIGHT_MAX      145         /* 24 h: polar night is cut off there */

typedef struct {
    uint32_t start;                     /* time of the first sample */
    int      count;                     /* 0 when the sun is up at mid-night */
    float    alt[MOON_NIGHT_MAX];       /* apparent Moon altitude, degrees */
    float    sun[MOON_NIGHT_MAX];       /* Sun altitude, degrees */
    int      peak;                      /* sample where the Moon is highest */
    bool     up_at_start;
    uint32_t rise, set;                 /* first of each in the night; 0 = none */
    uint32_t free_start, free_end;      /* longest dark span without the Moon;
                                           both 0 when there is none */
} moon_night_t;

/* @p mid_utc is any time in the night. The sky counts as dark with the Sun
 * below @p dark_deg. */
void moon_night_compute(uint32_t mid_utc, float lat, float lon, float dark_deg,
                        moon_night_t *out);

/* Is sample @p i both dark and without the Moon? */
bool moon_night_is_free(const moon_night_t *n, int i, float dark_deg);

#ifdef __cplusplus
}
#endif
