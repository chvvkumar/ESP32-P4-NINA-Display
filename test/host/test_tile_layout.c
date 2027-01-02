/* Host test for main/ui/tile_layout.h: how rows of tiles are rearranged for a
 * wide panel and which label size each arrangement gets. Header-only and
 * integer-only; assert-style like test/host/test_image_fit.c. */
#include "tile_layout.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check_int(const char *label, int got, int expect) {
    if (got != expect) {
        printf("%s: got=%d expect=%d FAIL\n", label, got, expect);
        fails++;
    }
}

static void check_reflow(const char *label, const int *in, int rows,
                         const int *expect, int expect_rows) {
    int out[8] = {0};
    int n = tile_reflow(in, rows, TILE_LANDSCAPE_ROWS, TILE_ROW_CAP, out);
    check_int(label, n, expect_rows);
    for (int i = 0; i < expect_rows && i < n; i++) {
        check_int(label, out[i], expect[i]);
    }
}

#define CHECK_REFLOW(label, in, expect) \
    check_reflow(label, in, (int)(sizeof(in) / sizeof((in)[0])), \
                 expect, (int)(sizeof(expect) / sizeof((expect)[0])))

/* Every mix of 1 to 6 rows of 0 to 5 tiles with 1 to 15 tiles in all. */
static void sum_preserved(void) {
    int mixes = 1;
    for (int rows = 1; rows <= 6; rows++) {
        mixes *= TILE_ROW_CAP + 1;
        for (int m = 0; m < mixes; m++) {
            int in[6];
            int sum = 0;
            for (int i = 0, v = m; i < rows; i++, v /= TILE_ROW_CAP + 1) {
                in[i] = v % (TILE_ROW_CAP + 1);
                sum += in[i];
            }
            if (sum < 1 || sum > 15) {
                continue;
            }
            int out[6] = {0};
            int n = tile_reflow(in, rows, TILE_LANDSCAPE_ROWS, TILE_ROW_CAP, out);
            if (n < 1 || n > TILE_LANDSCAPE_ROWS) {
                check_int("sum_preserved: row count in range", n, TILE_LANDSCAPE_ROWS);
                return;
            }
            int got = 0;
            for (int i = 0; i < n; i++) {
                if (out[i] < 0 || out[i] > TILE_ROW_CAP) {
                    check_int("sum_preserved: row within cap", out[i], TILE_ROW_CAP);
                    return;
                }
                got += out[i];
            }
            if (got != sum) {
                check_int("sum_preserved: sum", got, sum);
                return;
            }
        }
    }
}

static void check_unit(const char *in, const char *want) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%s", in);
    tile_unit_replace_micro(buf);
    if (strcmp(buf, want) != 0) {
        printf("FAIL unit_micro: \"%s\" gave \"%s\", want \"%s\"\n", in, buf, want);
        fails++;
    }
}

int main(void) {
    const int in_three[] = {3, 5, 3};
    CHECK_REFLOW("three_rows_kept", in_three, in_three);

    const int in_twos[] = {2, 2, 2, 2, 2, 2};
    const int out_twos[] = {4, 4, 4};
    CHECK_REFLOW("six_rows_of_two", in_twos, out_twos);

    const int in_fifteen[] = {4, 4, 4, 3};
    const int out_fifteen[] = {5, 5, 5};
    CHECK_REFLOW("fifteen_in_four_rows", in_fifteen, out_fifteen);

    const int in_seven[] = {2, 2, 2, 1};
    const int out_seven[] = {4, 3};
    CHECK_REFLOW("seven_in_four_rows", in_seven, out_seven);

    const int in_singles[] = {1, 1, 1, 1};
    const int out_singles[] = {4};
    CHECK_REFLOW("four_single_tiles", in_singles, out_singles);

    sum_preserved();

    check_int("label_sizes: 1 row at 320", tile_label_px(1, 320), 28);
    check_int("label_sizes: 3 rows at 320", tile_label_px(3, 320), 22);
    check_int("label_sizes: 3 rows at 186", tile_label_px(3, 186), 18);

    check_unit("\xC2\xB5g/m\xC2\xB3", "ug/m\xC2\xB3");   /* micro sign, superscript kept */
    check_unit("\xCE\xBCm", "um");                      /* Greek mu */
    check_unit("k\xC2\xB5\xCE\xBC", "kuu");
    check_unit("\xC2\xB0""C", "\xC2\xB0""C");
    check_unit("\xC2", "\xC2");                        /* cut in the middle of a sign */
    check_unit("", "");

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
