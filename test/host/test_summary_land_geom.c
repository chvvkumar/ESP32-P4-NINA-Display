/* Host test for main/ui/summary_land_geom.h: row placement on the landscape
 * Summary page. Header-only, pure C. */
#include "summary_land_geom.h"

#include <stdio.h>

static int fails = 0;

static void check_int(const char *label, int got, int expect)
{
    printf("%-48s got=%-5d expect=%-5d %s\n", label, got, expect,
           got == expect ? "OK" : "FAIL");
    if (got != expect) {
        fails++;
    }
}

static void check_row(const char *label, const sum_land_row_t *r,
                      sum_land_style_t style, int y, int h)
{
    printf("%s\n", label);
    check_int("  style", r->style, style);
    check_int("  y", r->y, y);
    check_int("  h", r->h, h);
}

static void check_shot(const char *label, const sum_land_row_t *r,
                       int x, int y, int w, int h)
{
    printf("%s\n", label);
    check_int("  shot.x", r->shot.x, x);
    check_int("  shot.y", r->shot.y, y);
    check_int("  shot.w", r->shot.w, w);
    check_int("  shot.h", r->shot.h, h);
}

int main(void)
{
    const bool all[3] = { true, true, true };
    sum_land_row_t r[3];

    {
        const bool on[3] = { true, true, true };
        check_int("3 online: count", summary_land_layout(all, on, 3, r), 3);
        check_row("3 online: row 0", &r[0], SUM_LAND_COMPACT, 12, 184);
        check_row("3 online: row 1", &r[1], SUM_LAND_COMPACT, 208, 184);
        check_row("3 online: row 2", &r[2], SUM_LAND_COMPACT, 404, 184);
        check_shot("3 online: compact shot", &r[1], 29, 219, 240, 162);
    }
    {
        const bool av[3] = { true, false, true };
        const bool on[3] = { true, false, true };
        check_int("2 online: count", summary_land_layout(av, on, 3, r), 2);
        check_row("2 online: slot 0", &r[0], SUM_LAND_LARGE, 12, 282);
        check_row("2 online: unused slot 1", &r[1], SUM_LAND_HIDDEN, 0, 0);
        check_row("2 online: slot 2", &r[2], SUM_LAND_LARGE, 306, 282);
        check_shot("2 online: large shot", &r[2], 27, 317, 388, 260);
    }
    {
        const bool on[3] = { true, true, false };
        check_int("2 online 1 offline: count", summary_land_layout(all, on, 3, r), 2);
        check_row("  row 0", &r[0], SUM_LAND_COMPACT, 12, 201);
        check_row("  row 1", &r[1], SUM_LAND_COMPACT, 225, 201);
        check_row("  row 2", &r[2], SUM_LAND_OFFLINE, 438, 150);
    }
    {
        const bool av[2] = { true, true };
        const bool on[2] = { true, false };
        check_int("1 online 1 offline: count", summary_land_layout(av, on, 2, r), 1);
        check_row("  row 0", &r[0], SUM_LAND_LARGE, 12, 414);
        check_row("  row 1", &r[1], SUM_LAND_OFFLINE, 438, 150);
    }
    {
        const bool on[3] = { false, true, false };
        check_int("1 online 2 offline: count", summary_land_layout(all, on, 3, r), 1);
        check_row("  row 0", &r[0], SUM_LAND_OFFLINE, 12, 150);
        check_row("  row 1", &r[1], SUM_LAND_COMPACT, 174, 252);
        check_row("  row 2", &r[2], SUM_LAND_OFFLINE, 438, 150);
    }
    {
        const bool av[3] = { false, true, false };
        const bool on[3] = { false, true, false };
        check_int("single: count", summary_land_layout(av, on, 3, r), 1);
        check_row("  slot 1", &r[1], SUM_LAND_SINGLE, 12, 576);
        check_shot("  single shot", &r[1], 16, 14, 642, 428);
    }
    {
        const bool on[3] = { false, false, false };
        check_int("none online: count", summary_land_layout(all, on, 3, r), 0);
        check_int("none online: slot 0 hidden", r[0].style, SUM_LAND_HIDDEN);
        check_int("none online: slot 2 hidden", r[2].style, SUM_LAND_HIDDEN);
    }

    printf("\n%s (%d failures)\n", fails ? "TESTS FAILED" : "ALL TESTS PASSED", fails);
    return fails ? 1 : 0;
}
