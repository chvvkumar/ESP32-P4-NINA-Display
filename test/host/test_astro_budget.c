/* Host test for main/astro_budget.h: the Astrospheric low-credit guard. */
#include "astro_budget.h"

#include <stdio.h>

#define DEC31_2026_235959 1798761599u   /* 2026-12-31T23:59:59Z */
#define JAN01_2027        1798761600u   /* 2027-01-01T00:00:00Z */
#define FEB28_2028_235959 1835395199u   /* 2028-02-28T23:59:59Z (leap year) */
#define FEB29_2028        1835395200u   /* 2028-02-29T00:00:00Z */
#define MAR01_2028        1835481600u   /* 2028-03-01T00:00:00Z */
#define DEC19_2026        1797638400u   /* 2026-12-19T00:00:00Z */
#define JAN01_2026        1767225600u   /* 2026-01-01T00:00:00Z */

static int fails = 0;

static void check(const char *label, long got, long expect)
{
    printf("%-52s got=%-11ld expect=%-11ld %s\n", label, got, expect,
           got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

int main(void)
{
    const uint32_t now = DEC19_2026 + 3600u;

    /* Thresholds: slow below 20000, stop below 5000. */
    check("normal at slow boundary", astro_guard_eval(20000, now, now, 20000, 5000), ASTRO_GUARD_NORMAL);
    check("slowed just under slow", astro_guard_eval(19999, now, now, 20000, 5000), ASTRO_GUARD_SLOWED);
    check("slowed at stop boundary", astro_guard_eval(5000, now, now, 20000, 5000), ASTRO_GUARD_SLOWED);
    check("stopped just under stop", astro_guard_eval(4999, now, now, 20000, 5000), ASTRO_GUARD_STOPPED);
    check("stopped at zero", astro_guard_eval(0, now, now, 20000, 5000), ASTRO_GUARD_STOPPED);
    check("unknown balance is normal", astro_guard_eval(-1, 0, now, 20000, 5000), ASTRO_GUARD_NORMAL);
    check("thresholds 0 never guard", astro_guard_eval(0, now, now, 0, 0), ASTRO_GUARD_NORMAL);
    check("stop = slow skips slowed", astro_guard_eval(9999, now, now, 10000, 10000), ASTRO_GUARD_STOPPED);

    /* A balance from an earlier month is stale. */
    check("same month stays guarded",
          astro_guard_eval(100, DEC31_2026_235959 - 86400u, DEC31_2026_235959, 20000, 5000),
          ASTRO_GUARD_STOPPED);
    check("balance from last second of Dec at 23:59:59",
          astro_guard_eval(100, DEC31_2026_235959, DEC31_2026_235959, 20000, 5000),
          ASTRO_GUARD_STOPPED);
    check("balance from Dec seen on 1 Jan is stale",
          astro_guard_eval(100, DEC31_2026_235959, JAN01_2027, 20000, 5000), ASTRO_GUARD_NORMAL);

    /* Refresh interval. */
    check("normal keeps configured", astro_guard_refresh_h(ASTRO_GUARD_NORMAL, 6), 6);
    check("slowed raises 6 to 24", astro_guard_refresh_h(ASTRO_GUARD_SLOWED, 6), 24);
    check("slowed keeps 24", astro_guard_refresh_h(ASTRO_GUARD_SLOWED, 24), 24);
    check("stopped is zero", astro_guard_refresh_h(ASTRO_GUARD_STOPPED, 6), 0);

    /* Month ids. */
    check("month id Jan 2026", astro_month_id(JAN01_2026), 2026 * 12 + 0);
    check("month id Dec 2026", astro_month_id(DEC31_2026_235959), 2026 * 12 + 11);
    check("month id 1 Jan 2027", astro_month_id(JAN01_2027), 2027 * 12 + 0);
    check("month id leap 28 Feb", astro_month_id(FEB28_2028_235959), 2028 * 12 + 1);
    check("month id leap 29 Feb", astro_month_id(FEB29_2028), 2028 * 12 + 1);
    check("month id 1 Mar after leap", astro_month_id(MAR01_2028), 2028 * 12 + 2);

    /* Next refill. */
    check("refill from mid December", astro_next_refill_utc(DEC19_2026), JAN01_2027);
    check("refill from last second of Dec", astro_next_refill_utc(DEC31_2026_235959), JAN01_2027);
    check("refill on 1 Jan itself is next month", astro_next_refill_utc(JAN01_2027), 1801440000L);
    check("refill from 28 Feb leap year", astro_next_refill_utc(FEB28_2028_235959), MAR01_2028);
    check("refill from 29 Feb leap year", astro_next_refill_utc(FEB29_2028), MAR01_2028);

    printf("%s\n", fails ? "FAILED" : "ALL PASSED");
    return fails ? 1 : 0;
}
