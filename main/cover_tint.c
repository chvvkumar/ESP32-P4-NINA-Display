#include "cover_tint.h"

#define SAMPLE_STEP 8
#define HUE_BUCKETS 12

bool cover_tint_pick(const uint16_t *px, size_t count, uint32_t *out_rgb)
{
    uint32_t sum_r[HUE_BUCKETS] = {0};
    uint32_t sum_g[HUE_BUCKETS] = {0};
    uint32_t sum_b[HUE_BUCKETS] = {0};
    uint32_t n[HUE_BUCKETS] = {0};
    uint32_t samples = 0;
    uint32_t coloured = 0;

    if (!px || !out_rgb) {
        return false;
    }
    for (size_t i = 0; i < count; i += SAMPLE_STEP) {
        int r = ((px[i] >> 11) * 255 + 15) / 31;
        int g = (((px[i] >> 5) & 0x3F) * 255 + 31) / 63;
        int b = ((px[i] & 0x1F) * 255 + 15) / 31;
        int max = r > g ? r : g;
        int min = r < g ? r : g;
        max = b > max ? b : max;
        min = b < min ? b : min;
        int d = max - min;

        samples++;
        if (d < COVER_TINT_MIN_CHROMA || max < COVER_TINT_MIN_VALUE) {
            continue;
        }
        int hue;
        if (max == r) {
            hue = 60 * (g - b) / d;
        } else if (max == g) {
            hue = 120 + 60 * (b - r) / d;
        } else {
            hue = 240 + 60 * (r - g) / d;
        }
        if (hue < 0) {
            hue += 360;
        }
        int k = hue / (360 / HUE_BUCKETS);
        sum_r[k] += (uint32_t)r;
        sum_g[k] += (uint32_t)g;
        sum_b[k] += (uint32_t)b;
        n[k]++;
        coloured++;
    }
    if (coloured == 0 || coloured * 1000u < samples * COVER_TINT_MIN_PERMILLE) {
        return false;
    }
    int best = 0;
    for (int k = 1; k < HUE_BUCKETS; k++) {
        if (n[k] > n[best]) {
            best = k;
        }
    }
    uint32_t half = n[best] / 2;
    *out_rgb = (((sum_r[best] + half) / n[best]) << 16) |
               (((sum_g[best] + half) / n[best]) << 8) |
               ((sum_b[best] + half) / n[best]);
    return true;
}

uint32_t cover_tint_darken(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    uint32_t max = r > g ? r : g;
    max = b > max ? b : max;

    if (max <= 51) {
        return rgb;
    }
    r = (r * 51 + max / 2) / max;
    g = (g * 51 + max / 2) / max;
    b = (b * 51 + max / 2) / max;
    return (r << 16) | (g << 8) | b;
}

uint32_t cover_tint_floor(uint32_t rgb)
{
    return ((((rgb >> 16) & 0xFF) / 5) << 16) |
           ((((rgb >> 8) & 0xFF) / 5) << 8) |
           ((rgb & 0xFF) / 5);
}

uint32_t cover_tint_backdrop(const uint16_t *px, size_t count)
{
    uint32_t rgb;
    return cover_tint_pick(px, count, &rgb) ? cover_tint_darken(rgb) : COVER_TINT_NEUTRAL;
}

/* One 8-bit channel of row y, in sixteenths of an RGB565 step (0 to steps*16). */
static int32_t row_level(uint32_t top, uint32_t bottom, int shift, int y, int span, int steps)
{
    int32_t a = (int32_t)((top >> shift) & 0xFF) * 256;
    int32_t z = (int32_t)((bottom >> shift) & 0xFF) * 256;
    int32_t v = a + (z - a) * y / span;
    return v * steps * 16 / (255 * 256);
}

void cover_tint_strip(uint16_t *dst, int w, int h, uint32_t top, uint32_t bottom)
{
    static const uint8_t bayer[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5},
    };

    if (!dst || w <= 0 || h <= 0) {
        return;
    }
    int span = h > 1 ? h - 1 : 1;
    for (int y = 0; y < h; y++) {
        int32_t r = row_level(top, bottom, 16, y, span, 31);
        int32_t g = row_level(top, bottom, 8, y, span, 63);
        int32_t b = row_level(top, bottom, 0, y, span, 31);
        for (int x = 0; x < w; x++) {
            int d = bayer[y & 3][x & 3];
            *dst++ = (uint16_t)((((r + d) >> 4) << 11) | (((g + d) >> 4) << 5) | ((b + d) >> 4));
        }
    }
}

void cover_tint_gradient(uint16_t *dst, int w, int h, uint32_t top)
{
    cover_tint_strip(dst, w, h, top, cover_tint_floor(top));
}
