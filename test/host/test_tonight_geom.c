/* Host test for main/tonight_geom.h: dial and timeline geometry. */
#include <stdio.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include "tonight_geom.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b, e) CHECK(fabsf((a) - (b)) <= (e))

static void cells_span(float end, int n, float gap)
{
    float sweep = tg_cell_sweep(end, n, gap);
    NEAR(tg_cell_start(end, n, gap, 0), -end, 0.001f);
    NEAR(tg_cell_start(end, n, gap, n - 1) + sweep, end, 0.001f);
    NEAR(tg_cell_start(end, n, gap, 1) - tg_cell_start(end, n, gap, 0) - sweep, gap, 0.001f);
}

int main(void)
{
    NEAR(tg_cut_angle(377, 400, 382), 87.3f, 0.2f);
    NEAR(tg_cut_angle(327, 400, 398), 89.6f, 0.2f);
    NEAR(tg_cut_angle(277, 400, 414), 92.9f, 0.2f);
    NEAR(tg_cut_angle(236, 400, 430), 97.3f, 0.2f);

    NEAR(tg_chord_half(400, 400, 400), 400.0f, 0.01f);
    NEAR(tg_chord_half(400, 400, 0), 0.0f, 0.01f);
    NEAR(tg_chord_half(400, 400, 640), 320.0f, 0.01f);
    NEAR(tg_chord_half(400, 400, 900), 0.0f, 0.01f);

    NEAR(tg_dial_radius(100, 200, 0, 10, -5, false), 100.0f, 0.001f);
    NEAR(tg_dial_radius(100, 200, 0, 10, 15, false), 200.0f, 0.001f);
    NEAR(tg_dial_radius(100, 200, 0, 10, 5, false), 150.0f, 0.001f);
    NEAR(tg_dial_radius(100, 200, 0, 10, 0, true), 200.0f, 0.001f);
    NEAR(tg_dial_radius(100, 200, 0, 10, 10, true), 100.0f, 0.001f);

    cells_span(87.3f, 12, 1.3f);
    cells_span(87.3f, 6, 1.3f);
    cells_span(87.3f, 16, 1.3f);
    NEAR(tg_cell_sweep(90.0f, 0, 1.0f), 0.0f, 0.001f);

    NEAR(tg_lane_x(10, 110, 1000, 2000, 500), 10.0f, 0.001f);
    NEAR(tg_lane_x(10, 110, 1000, 2000, 2500), 110.0f, 0.001f);
    NEAR(tg_lane_x(10, 110, 1000, 2000, 1500), 60.0f, 0.001f);

    NEAR(tg_scale(720), 0.9f, 0.0001f);
    CHECK(tg_font_step(16, 720) == 14);
    CHECK(tg_font_step(96, 720) == 64);
    CHECK(tg_font_step(18, 800) == 18);
    CHECK(tg_font_step(12, 720) == 12);

    NEAR(tg_dial_angle(-120, 240, 0, 5), -120.0f, 0.001f);
    NEAR(tg_dial_angle(-120, 240, 4, 5), 120.0f, 0.001f);
    NEAR(tg_dial_angle_f(-120, 240, 0.5f), 0.0f, 0.001f);

    tg_pt_t p = tg_polar(400, 400, 100, 90);
    NEAR(p.x, 500.0f, 0.01f);
    NEAR(p.y, 400.0f, 0.01f);
    p = tg_polar(400, 400, 100, 0);
    NEAR(p.y, 300.0f, 0.01f);

    NEAR(tg_gap_half(20, 400, 300, 50), 0.0f, 0.001f);
    NEAR(tg_gap_half(20, 400, 420, 50), 0.0f, 0.001f);
    NEAR(tg_gap_half(20, 400, 500, 50), 100.0f * tanf(20.0f * 3.14159265f / 180.0f), 0.01f);

    if (fails == 0) printf("test_tonight_geom: all passed\n");
    return fails ? 1 : 0;
}
