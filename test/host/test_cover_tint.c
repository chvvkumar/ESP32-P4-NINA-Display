/* Host test for main/cover_tint.c: the album cover background colour and its
 * dithered vertical gradient. Pure integer code, no ESP-IDF dependency. */
#include "cover_tint.h"
#include <stdio.h>

#define N 16384

static int fails = 0;
static uint16_t s_px[64 * 600];

static void check(const char *label, uint32_t got, uint32_t expect) {
    printf("%-32s got=0x%06X expect=0x%06X %s\n", label, (unsigned)got,
           (unsigned)expect, got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

static void fill(size_t from, size_t to, uint16_t c) {
    for (size_t i = from; i < to; i++) s_px[i] = c;
}

/* Returns the picked colour, or 0xFFFFFFFF when the pick was refused. */
static uint32_t pick(size_t count) {
    uint32_t rgb = 0;
    return cover_tint_pick(s_px, count, &rgb) ? rgb : 0xFFFFFFFFu;
}

/* Mean 8-bit red over `rows` rows of a 64 px wide strip. */
static unsigned mean_red(int first_row, int rows) {
    unsigned sum = 0;
    for (int i = first_row * 64; i < (first_row + rows) * 64; i++) {
        unsigned r5 = s_px[i] >> 11;
        sum += (r5 * 255u + 15u) / 31u;
    }
    return sum / (unsigned)(rows * 64);
}

int main(void) {
    fill(0, 4096, 0xF800);
    check("solid_red", pick(4096), 0xFF0000);

    fill(0, 2560, 0x001F);
    fill(2560, 4096, 0xF800);
    check("majority_wins", pick(4096), 0x0000FF);

    fill(0, 4096, 0x8410);
    check("all_grey", pick(4096), 0xFFFFFFFFu);

    fill(0, 4096, 0);
    check("all_black", pick(4096), 0xFFFFFFFFu);

    uint32_t rgb = 0;
    check("empty_null", cover_tint_pick(NULL, 4096, &rgb), 0);
    check("empty_count", cover_tint_pick(s_px, 0, &rgb), 0);

    for (size_t i = 0; i < 4096; i++) s_px[i] = (i % 8 == 0) ? 0x07E0 : 0xF800;
    check("samples_every_eighth", pick(4096), 0x00FF00);

    fill(0, 16000, 0x8410);
    for (size_t i = 0; i < 10; i++) s_px[i * 8] = 0xF800;
    check("noise_ignored", pick(16000), 0xFFFFFFFFu);

    for (size_t i = 0; i < 40; i++) s_px[i * 8] = 0xF800;
    check("small_colour_counts", pick(16000), 0xFF0000);

    fill(0, 2048, 0x001F);
    fill(2048, 4096, 0xF800);
    check("tie_takes_first_bucket", pick(4096), 0xFF0000);

    check("darken_red", cover_tint_darken(0xFF0000), 0x330000);
    check("darken_orange", cover_tint_darken(0xC86432), 0x331A0D);
    check("darken_already_dark", cover_tint_darken(0x101010), 0x101010);
    check("floor", cover_tint_floor(0x331A0D), 0x0A0502);

    fill(0, 4096, 0xF800);
    check("backdrop_red", cover_tint_backdrop(s_px, 4096), 0x330000);
    fill(0, 4096, 0);
    check("backdrop_black_is_neutral", cover_tint_backdrop(s_px, 4096), COVER_TINT_NEUTRAL);
    /* A night satellite or radar picture: 2 % colour on black. */
    for (size_t i = 0; i < 88; i++) s_px[i] = 0x001F;
    check("backdrop_mostly_black", cover_tint_backdrop(s_px, 4096), 0x000033);

    cover_tint_gradient(s_px, 64, 600, 0x331A0D);
    unsigned top = mean_red(0, 4);
    unsigned bot = mean_red(596, 4);
    printf("strip_ends top=%u bottom=%u\n", top, bot);
    check("strip_top", top >= 47 && top <= 55, 1);
    check("strip_bottom", bot >= 6 && bot <= 14, 1);

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
