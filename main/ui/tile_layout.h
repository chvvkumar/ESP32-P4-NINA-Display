/* Pure helpers for tile pages, no LVGL: rearranges rows of tiles for a wide
 * panel, picks label sizes, makes a unit text drawable. */
#pragma once

#define TILE_ROW_CAP 5
#define TILE_LANDSCAPE_ROWS 3

/* Writes the tile count of each row to out and returns the number of rows.
 * Up to max_rows rows are kept as they are. More rows are merged: all tiles
 * are spread evenly over as few rows as hold them, longer rows first, so the
 * flat tile order is unchanged. The total must fit max_rows * max_per_row. */
static inline int tile_reflow(const int *in, int rows, int max_rows,
                              int max_per_row, int *out)
{
    if (rows <= max_rows) {
        for (int i = 0; i < rows; i++) {
            out[i] = in[i];
        }
        return rows;
    }

    int total = 0;
    for (int i = 0; i < rows; i++) {
        total += in[i];
    }

    int n = (total + max_per_row - 1) / max_per_row;
    if (n > max_rows) {
        n = max_rows;
    }
    for (int i = 0; i < n; i++) {
        out[i] = total / n + (i < total % n ? 1 : 0);
    }
    return n;
}

/* Label font size in pixels for a tile arrangement. */
static inline int tile_label_px(int rows, int tile_w)
{
    if (rows == 1 && tile_w >= 280) {
        return 28;
    }
    return tile_w >= 240 ? 22 : 18;
}

/* Replaces the micro sign (U+00B5) and the Greek mu (U+03BC) with "u", in
 * place. No installed font holds either glyph. */
static inline void tile_unit_replace_micro(char *s)
{
    char *out = s;
    while (*s) {
        if ((s[0] == '\xC2' && s[1] == '\xB5') || (s[0] == '\xCE' && s[1] == '\xBC')) {
            *out++ = 'u';
            s += 2;
        } else {
            *out++ = *s++;
        }
    }
    *out = '\0';
}
