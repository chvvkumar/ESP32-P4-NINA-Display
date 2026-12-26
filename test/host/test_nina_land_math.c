/* Host test for main/nina_land_math.h: trend graph and power cell arithmetic
 * of the landscape NINA layouts. Header-only. */
#include "nina_land_math.h"
#include <math.h>
#include <stdio.h>

static int fails = 0;

static void check(const char *label, int got, int expect)
{
    printf("%-36s got=%d expect=%d %s\n", label, got, expect,
           got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

int main(void)
{
    check("pct half of the limit", nina_land_trend_pct(0.5f, 1.0f, 1.0f), 50);
    check("pct at the limit", nina_land_trend_pct(1.0f, 1.0f, 1.0f), 100);
    check("pct above the range", nina_land_trend_pct(9.0f, 1.0f, 1.0f), 125);
    check("pct no reading", nina_land_trend_pct(0.0f, 1.0f, 1.0f), -1);
    check("pct fallback limit", nina_land_trend_pct(1.75f, 0.0f, 3.5f), 50);
    check("pct not a number", nina_land_trend_pct(NAN, 1.0f, 1.0f), -1);
    check("pct infinite", nina_land_trend_pct(INFINITY, 1.0f, 1.0f), 125);

    check("y zero, h 92", nina_land_trend_y(0, 92), 91);
    check("y top, h 92", nina_land_trend_y(125, 92), 0);
    check("y limit, h 60", nina_land_trend_y(100, 60), 12);
    check("y below range, h 60", nina_land_trend_y(-1, 60), 59);

    check("cell 0 of 6", nina_land_cell_x(0, 6, 960), 0);
    check("cell 3 of 6", nina_land_cell_x(3, 6, 960), 480);
    check("cell end of 7", nina_land_cell_x(7, 7, 960), 960);
    check("cell of none", nina_land_cell_x(1, 0, 960), 0);

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
