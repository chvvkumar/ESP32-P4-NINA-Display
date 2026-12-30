#pragma once
/*
 * Geometry helpers for the Astrospheric Tonight page: dial rings for the round
 * panels and the time axis for the square one. Angles are degrees clockwise
 * from twelve o'clock, y grows downward. Header only, single precision only.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#define TG_PI_F 3.14159265f
#define TG_DEG2RAD (TG_PI_F / 180.0f)
#define TG_RAD2DEG (180.0f / TG_PI_F)

typedef struct { float x, y; } tg_pt_t;

static inline float tg_scale(int screen_px)
{
    return (float)screen_px / 800.0f;
}

static inline tg_pt_t tg_polar(float cx, float cy, float r, float deg)
{
    tg_pt_t p;
    float a = deg * TG_DEG2RAD;
    p.x = cx + r * sinf(a);
    p.y = cy - r * cosf(a);
    return p;
}

/* Angle where the circle of radius r meets the level line y_cut. */
static inline float tg_cut_angle(float r, float cy, float y_cut)
{
    float s = (y_cut - cy) / r;
    if (s > 1.0f) s = 1.0f;
    if (s < -1.0f) s = -1.0f;
    return 90.0f + asinf(s) * TG_RAD2DEG;
}

/* `cells` cells and `cells - 1` gaps span exactly -end_deg..+end_deg. */
static inline float tg_cell_sweep(float end_deg, int cells, float gap_deg)
{
    if (cells <= 0) return 0.0f;
    return (2.0f * end_deg - (float)(cells - 1) * gap_deg) / (float)cells;
}

static inline float tg_cell_start(float end_deg, int cells, float gap_deg, int i)
{
    if (cells <= 0) return 0.0f;
    return -end_deg + (float)i * (tg_cell_sweep(end_deg, cells, gap_deg) + gap_deg);
}

static inline float tg_dial_angle_f(float start_deg, float sweep_deg, float t01)
{
    return start_deg + sweep_deg * t01;
}

static inline float tg_dial_angle(float start_deg, float sweep_deg, int i, int n)
{
    if (n <= 1) return start_deg;
    return tg_dial_angle_f(start_deg, sweep_deg, (float)i / (float)(n - 1));
}

static inline float tg_dial_radius(float r_in, float r_out, float vmin, float vmax,
                                   float v, bool inverted)
{
    float t;
    if (vmax <= vmin) return r_in;
    t = (v - vmin) / (vmax - vmin);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    if (inverted) t = 1.0f - t;
    return r_in + (r_out - r_in) * t;
}

/* Half width of a circle of radius R centred at cy, at height y; 0 outside. */
static inline float tg_chord_half(float R, float cy, float y)
{
    float d = y - cy;
    float q = R * R - d * d;
    return q > 0.0f ? sqrtf(q) : 0.0f;
}

/*
 * Free half width inside the bottom gap of a dial (centred on six o'clock,
 * half angle gap_half_deg) at height y. 0 at or above the centre and while
 * still inside the centre disc of radius r_min.
 */
static inline float tg_gap_half(float gap_half_deg, float cy, float y, float r_min)
{
    float d = y - cy;
    if (d <= 0.0f || d < r_min) return 0.0f;
    return d * tanf(gap_half_deg * TG_DEG2RAD);
}

/* Square time axis, clamped to x0..x1. */
static inline float tg_lane_x(float x0, float x1, uint32_t t0_utc, uint32_t t1_utc,
                              uint32_t utc)
{
    if (t1_utc <= t0_utc || utc <= t0_utc) return x0;
    if (utc >= t1_utc) return x1;
    return x0 + (x1 - x0) * (float)(utc - t0_utc) / (float)(t1_utc - t0_utc);
}

/* Font size table; at 800 px the size is kept, below it steps one entry down. */
static inline int tg_font_step(int px_at_800, int screen_px)
{
    static const int tbl[] = { 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 48, 56, 64, 96 };
    const int n = (int)(sizeof(tbl) / sizeof(tbl[0]));
    int k = -1;
    int i;
    if (screen_px >= 800) return px_at_800;
    for (i = 0; i < n; i++) {
        if (tbl[i] <= px_at_800) k = i;
    }
    if (k <= 0) return tbl[0];
    if (tbl[k] == px_at_800) return tbl[k - 1];
    return tbl[k];
}
