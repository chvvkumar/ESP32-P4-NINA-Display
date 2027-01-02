#pragma once

/* Background colour taken from a picture (album cover, image pages), and the
 * vertical gradient drawn with it. Integer only, no ESP-IDF or LVGL dependency. None of this takes the
 * display lock: call it outside the lock. Colours are 0xRRGGBB, pixels RGB565. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define COVER_TINT_MIN_CHROMA   32 /* max - min below this counts as grey */
#define COVER_TINT_MIN_VALUE    40 /* max below this counts as black */
#define COVER_TINT_MIN_PERMILLE 10 /* coloured samples needed to tint at all */
#define COVER_TINT_NEUTRAL 0x262626u /* top colour for a picture without a colour */

/* Dominant colour of a tightly packed buffer of `count` pixels. False when the
 * caller must fall back to the theme panel colour. */
bool cover_tint_pick(const uint16_t *px, size_t count, uint32_t *out_rgb);

/* Scale so the largest channel is 51 (20 percent). Darker colours unchanged. */
uint32_t cover_tint_darken(uint32_t rgb);

/* The near-black bottom of the gradient: each channel divided by 5. */
uint32_t cover_tint_floor(uint32_t rgb);

/* Top colour of the background behind a picture that leaves bars: its dominant
 * colour, darkened, or COVER_TINT_NEUTRAL for a grey or black picture, so the
 * bars never come out black. */
uint32_t cover_tint_backdrop(const uint16_t *px, size_t count);

/* Fill w x h pixels with a dithered gradient from `top` to `bottom`. */
void cover_tint_strip(uint16_t *dst, int w, int h, uint32_t top, uint32_t bottom);

/* The background gradient itself: from `top` to cover_tint_floor(top). */
void cover_tint_gradient(uint16_t *dst, int w, int h, uint32_t top);
