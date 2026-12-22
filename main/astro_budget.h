#pragma once

/*
 * astro_budget.h - Pure decisions for the Astrospheric credit guard.
 *
 * The account balance is shared with other displays and tools, so it can fall
 * without this display spending anything. When it gets low, automatic downloads
 * slow down and then stop. No ESP-IDF includes: the host test suite
 * (test/host/test_astro_budget.c) compiles it unmodified. Integer math only.
 * Calendar math is by hand and valid for 2024 to 2099.
 */

#include <stdint.h>

typedef enum {
    ASTRO_GUARD_NORMAL = 0,
    ASTRO_GUARD_SLOWED,        /* at most one automatic download a day */
    ASTRO_GUARD_STOPPED,       /* no automatic downloads */
} astro_guard_t;

/* Civil date of a day count since 1970-01-01 (Hinnant's algorithm). */
static inline void astro_civil_from_days(int32_t z, int32_t *y_out, int32_t *m_out)
{
    z += 719468;
    const int32_t era = z / 146097;                     /* z is positive here */
    const int32_t doe = z - era * 146097;
    const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int32_t mp = (5 * doy + 2) / 153;
    const int32_t m = mp < 10 ? mp + 3 : mp - 9;
    *y_out = yoe + era * 400 + (m <= 2 ? 1 : 0);
    *m_out = m;
}

/* Day count since 1970-01-01 of the first day of month @p m (1..12). */
static inline int32_t astro_days_from_civil_first(int32_t y, int32_t m)
{
    y -= m <= 2 ? 1 : 0;
    const int32_t era = y / 400;                        /* y is positive here */
    const int32_t yoe = y - era * 400;
    const int32_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5;    /* day 1: d - 1 = 0 */
    const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* Month index (year * 12 + month - 1) of a UTC time, for "same month" tests. */
static inline uint32_t astro_month_id(uint32_t utc)
{
    int32_t y, m;
    astro_civil_from_days((int32_t)(utc / 86400u), &y, &m);
    return (uint32_t)y * 12u + (uint32_t)(m - 1);
}

/* Unix time of 00:00 UTC on the first of the month after @p utc. */
static inline uint32_t astro_next_refill_utc(uint32_t utc)
{
    int32_t y, m;
    astro_civil_from_days((int32_t)(utc / 86400u), &y, &m);
    if (++m > 12) {
        m = 1;
        y++;
    }
    return (uint32_t)astro_days_from_civil_first(y, m) * 86400u;
}

/* credits_left < 0 means unknown. credits_utc is when that balance was reported.
 * A balance from an earlier UTC month is treated as unknown: the account has
 * refilled since. */
static inline astro_guard_t astro_guard_eval(int credits_left, uint32_t credits_utc,
                                             uint32_t now_utc, uint32_t slow_below,
                                             uint32_t stop_below)
{
    if (credits_left < 0 || astro_month_id(credits_utc) != astro_month_id(now_utc)) {
        return ASTRO_GUARD_NORMAL;
    }
    if ((uint32_t)credits_left < stop_below) {
        return ASTRO_GUARD_STOPPED;
    }
    if ((uint32_t)credits_left < slow_below) {
        return ASTRO_GUARD_SLOWED;
    }
    return ASTRO_GUARD_NORMAL;
}

/* Hours between automatic downloads under a guard state; 0 means none. */
static inline uint32_t astro_guard_refresh_h(astro_guard_t g, uint32_t configured_h)
{
    if (g == ASTRO_GUARD_STOPPED) {
        return 0;
    }
    if (g == ASTRO_GUARD_SLOWED) {
        return configured_h > 24u ? configured_h : 24u;
    }
    return configured_h;
}
