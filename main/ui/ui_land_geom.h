#pragma once

/* Shared landscape geometry types. Pure C, no LVGL or ESP-IDF dependency.
 * Host-tested by test/host/test_ui_land_geom.c. */

typedef struct { int x, y, w, h; } ui_land_rect_t;

/* Top edge of a label whose first baseline must sit at @p baseline. */
static inline int ui_land_label_y(int baseline, int line_height, int base_line)
{
    return baseline - (line_height - base_line);
}

/* Cell @p i (row-major) of a grid of @p cols columns of @p w x @p h cells. */
static inline ui_land_rect_t ui_land_grid_cell(int i, int cols, int x0, int y0,
                                               int w, int h, int gap_x, int gap_y)
{
    return (ui_land_rect_t){ x0 + (i % cols) * (w + gap_x),
                             y0 + (i / cols) * (h + gap_y), w, h };
}
