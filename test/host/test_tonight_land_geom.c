/* Host test for main/ui/tonight_land_geom.h: the axis start kept for a night
 * and the pieces of the sky map. */
#include <math.h>
#include <stdio.h>

#include "tonight_land_geom.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b) CHECK(fabsf((a) - (b)) <= 0.01f)

#define H     3600u
#define T0    1800000000u           /* axis start of the first night */
#define NEND  (T0 + 15u * H)        /* that night's end */
#define FRESH (T0 + 2u * H)         /* the start the hours still to come would give */

static void latch(void)
{
    /* First call: no start kept yet. */
    tl_axis_latch_t l = { 0, 0 };
    CHECK(tl_axis_latch(&l, T0, NEND, T0 + H) == T0);
    CHECK(l.start_utc == T0 && l.night_end_utc == NEND);

    /* Inside the axis, to its last second: the kept start wins. */
    CHECK(tl_axis_latch(&l, FRESH, NEND, T0) == T0);
    CHECK(tl_axis_latch(&l, FRESH, NEND, T0 + 9u * H) == T0);
    CHECK(tl_axis_latch(&l, FRESH, NEND, T0 + 20u * H - 1u) == T0);

    /* Before it and after it: a new start. */
    CHECK(tl_axis_latch(&l, FRESH, NEND, T0 - 1u) == FRESH);
    l = (tl_axis_latch_t){ T0, NEND };
    CHECK(tl_axis_latch(&l, FRESH, NEND, T0 + 20u * H) == FRESH);

    /* New night, the time still inside the old axis. */
    l = (tl_axis_latch_t){ T0, NEND };
    CHECK(tl_axis_latch(&l, T0 + 24u * H, NEND + 24u * H, T0 + 16u * H) == T0 + 24u * H);
    CHECK(l.night_end_utc == NEND + 24u * H);
    /* Daytime before that night's axis: the same start each time. */
    CHECK(tl_axis_latch(&l, T0 + 24u * H, NEND + 24u * H, T0 + 21u * H) == T0 + 24u * H);

    /* No night: nothing to draw, nothing kept. */
    CHECK(tl_axis_latch(&l, 0u, 0u, T0) == 0u);
    CHECK(l.start_utc == 0u);
}

static void above(void)
{
    static const float a[] = { 10.0f, 5.0f, -5.0f, -15.0f, -25.0f, -15.0f, 5.0f, 5.0f };
    const int n = (int)(sizeof(a) / sizeof(a[0]));
    int at = 0;
    float x0 = -1.0f, x1 = -1.0f;
    CHECK(tl_above(a, n, 0.0f, &at, &x0, &x1));
    NEAR(x0, 0.0f);
    NEAR(x1, 1.5f);
    CHECK(tl_above(a, n, 0.0f, &at, &x0, &x1));
    NEAR(x0, 5.75f);
    NEAR(x1, 7.0f);
    CHECK(!tl_above(a, n, 0.0f, &at, &x0, &x1));

    at = 0;
    CHECK(tl_above(a, n, -90.0f, &at, &x0, &x1));       /* one span over everything */
    NEAR(x0, 0.0f);
    NEAR(x1, 7.0f);
    CHECK(!tl_above(a, n, -90.0f, &at, &x0, &x1));

    at = 0;
    CHECK(!tl_above(a, n, 50.0f, &at, &x0, &x1));       /* never above */
}

static void centre(void)
{
    CHECK(tl_centre(600, 160, 352, 1008) == 600);
    CHECK(tl_centre(352, 160, 352, 1008) == 432);
    CHECK(tl_centre(1008, 56, 352, 1008) == 980);
}

int main(void)
{
    latch();
    above();
    centre();
    printf(fails ? "%d FAILED\n" : "ALL PASSED (%d failures)\n", fails);
    return fails ? 1 : 0;
}
