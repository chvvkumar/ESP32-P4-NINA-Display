/* Host test: main/ui/ui_land_geom.h (landscape placement math). Header-only. */
#include "../../main/ui/ui_land_geom.h"

#include <stdio.h>

static int fails = 0;

#define CHECK(cond, fmt, ...) \
    do { \
        int _ok = (cond); \
        printf("  %s: " fmt "\n", _ok ? "OK  " : "FAIL", ##__VA_ARGS__); \
        if (!_ok) fails++; \
    } while (0)

int main(void)
{
    printf("1. Label y from baseline\n");
    int y = ui_land_label_y(48, 30, 6);
    CHECK(y == 24, "baseline 48, line 30, base 6 gives %d (want 24)", y);

    printf("2. Grid cell\n");
    ui_land_rect_t c = ui_land_grid_cell(6, 3, 320, 16, 221, 181, 12, 12);
    CHECK(c.x == 320 && c.y == 402 && c.w == 221 && c.h == 181,
          "cell 6 is (%d, %d, %d, %d) (want 320, 402, 221, 181)", c.x, c.y, c.w, c.h);

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
