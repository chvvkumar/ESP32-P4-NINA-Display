/* Host test for main/moon_night.c: the Moon's path over one night, checked
 * against moon_rise_set() and against its own samples. */
#include "moon_ephemeris.h"
#include "moon_night.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define LAT 39.03f
#define LON (-110.32f)
#define DARK (-18.0f)
#define MID 1797664200u     /* 2026-12-19T07:10:00Z, near local midnight */

static int fails = 0;

static void check(const char *label, int ok)
{
    printf("%-58s %s\n", label, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    static moon_night_t n;
    moon_night_compute(MID, LAT, LON, DARK, &n);
    check("december night lasts 14 to 15 h", n.count >= 14 * 6 && n.count <= 15 * 6 + 2);
    check("sun is up at both ends", n.sun[0] > -0.84f && n.sun[n.count - 1] > -0.84f);

    /* A month of nights covers every phase. */
    int rises = 0, sets = 0, agree = 1, free_ok = 1, peak_ok = 1, long_full = 0, saw_free = 0;
    for (int d = 0; d < 30; d++) {
        const uint32_t mid = MID + (uint32_t)d * 86400u;
        moon_night_compute(mid, LAT, LON, DARK, &n);
        time_t rise, set;
        bool rise_ok, set_ok;
        moon_rise_set((time_t)n.start, LAT, LON, &rise, &rise_ok, &set, &set_ok);
        if (n.set) {
            sets++;
            agree &= set_ok && llabs((long long)set - (long long)n.set) < 400;
        }
        if (n.rise && !n.up_at_start) {
            rises++;
            agree &= rise_ok && llabs((long long)rise - (long long)n.rise) < 400;
        }
        for (int i = 0; i < n.count; i++) {
            peak_ok &= n.alt[i] <= n.alt[n.peak];
            const uint32_t t = n.start + (uint32_t)i * MOON_NIGHT_STEP_S;
            if (n.free_end && t > n.free_start + 1 && t + 1 < n.free_end) {
                free_ok &= moon_night_is_free(&n, i, DARK);
            }
        }
        saw_free += n.free_end > n.free_start;
        moon_state_t m;
        moon_compute((time_t)mid, LAT, LON, &m);
        if (m.illum > 0.995f) {
            long_full += n.free_end - n.free_start > 2u * 3600u;
        }
    }
    check("moonrise and moonset occur during some nights", rises > 5 && sets > 5);
    check("they agree with moon_rise_set()", agree);
    check("peak is the highest sample", peak_ok);
    check("moon-free span contains only free samples", free_ok);
    check("most nights of a month have a moon-free span", saw_free > 15);
    check("a full moon leaves almost none", long_full == 0);

    moon_night_compute(MID + 12u * 3600u, LAT, LON, DARK, &n);
    check("daytime gives no night", n.count == 0);
    moon_night_compute(MID, 80.0f, 20.0f, DARK, &n);
    check("polar night stays inside the buffer", n.count > 0 && n.count <= MOON_NIGHT_MAX);

    printf("\n%s (%d failures)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails);
    return fails == 0 ? 0 : 1;
}
