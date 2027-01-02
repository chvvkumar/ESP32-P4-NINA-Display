/* Host test: main/ui/sysinfo_history.h (System page history ring). Header-only. */
#include "../../main/ui/sysinfo_history.h"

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
    printf("1. Empty and partly filled\n");
    sysinfo_hist_t h = {0};
    CHECK(sysinfo_hist_at(&h, 0) == -1 && sysinfo_hist_at(&h, SYSINFO_HIST_N - 1) == -1,
          "an empty ring has no samples");
    sysinfo_hist_push(&h, 42);
    CHECK(sysinfo_hist_at(&h, 0) == 42, "first sample is shown first (got %d)", sysinfo_hist_at(&h, 0));
    CHECK(sysinfo_hist_at(&h, 1) == -1, "the slot after it is empty (got %d)", sysinfo_hist_at(&h, 1));

    printf("2. Clamp\n");
    sysinfo_hist_push(&h, -5);
    sysinfo_hist_push(&h, 140);
    CHECK(sysinfo_hist_at(&h, 1) == 0, "-5 clamps to %d (want 0)", sysinfo_hist_at(&h, 1));
    CHECK(sysinfo_hist_at(&h, 2) == 100, "140 clamps to %d (want 100)", sysinfo_hist_at(&h, 2));

    printf("3. Overflow keeps the newest %d in order\n", SYSINFO_HIST_N);
    h = (sysinfo_hist_t){0};
    for (int i = 0; i < 30; i++) {
        sysinfo_hist_push(&h, i);
    }
    int bad = 0;
    for (int i = 0; i < SYSINFO_HIST_N; i++) {
        bad += sysinfo_hist_at(&h, i) != i + 30 - SYSINFO_HIST_N;
    }
    CHECK(bad == 0, "%d slots out of order", bad);

    printf("4. Out of range index\n");
    CHECK(sysinfo_hist_at(&h, -1) == -1 && sysinfo_hist_at(&h, SYSINFO_HIST_N) == -1,
          "an index outside the ring is empty");

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
