/* Host test for main/moon_panel.h, the arithmetic behind the Moon side panel:
 * next four phases and the path across the sky. Header-only, no ESP-IDF
 * dependency; assert-style like test/host/test_image_fit.c. */
#include "moon_panel.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check_f(const char *label, float got, float expect, float tol) {
    int ok = fabsf(got - expect) <= tol;
    printf("%-40s got=%-10.3f expect=%-10.3f %s\n", label, got, expect, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_str(const char *label, const char *got, const char *expect) {
    int ok = strcmp(got, expect) == 0;
    printf("%-40s got=%-10s expect=%-10s %s\n", label, got, expect, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_next(float cycle, const uint8_t q[4], const float days[4],
                       const char *const text[4]) {
    moon_next_t n[4];
    moon_next_quarters(cycle, n);
    for (int i = 0; i < 4; i++) {
        char label[64], buf[8];
        snprintf(label, sizeof(label), "cycle %.3f [%d] quarter", cycle, i);
        check_f(label, (float)n[i].quarter, (float)q[i], 0.0f);
        snprintf(label, sizeof(label), "cycle %.3f [%d] days", cycle, i);
        check_f(label, n[i].days, days[i], 0.02f);
        if (text) {
            moon_next_text(n[i].days, buf, sizeof(buf));
            snprintf(label, sizeof(label), "cycle %.3f [%d] text", cycle, i);
            check_str(label, buf, text[i]);
        }
    }
}

int main(void) {
    /* Age 17.6 days */
    check_next(0.595992f, (const uint8_t[]){3, 0, 1, 2},
               (const float[]){4.55f, 11.93f, 19.31f, 26.70f},
               (const char *const[]){"5d", "12d", "19d", "27d"});
    /* Exactly new: New is a full cycle away, not zero */
    check_next(0.0f, (const uint8_t[]){1, 2, 3, 0},
               (const float[]){7.38f, 14.77f, 22.15f, 29.53f}, NULL);

    char buf[8];
    moon_next_text(0.4f, buf, sizeof(buf));
    check_str("text 0.4", buf, "<1d");

    check_f("px 0", moon_path_px(0), 22.0f, 0.001f);
    check_f("px 5", moon_path_px(5), 79.5f, 0.001f);
    check_f("px 40", moon_path_px(MOON_PATH_N - 1), 482.0f, 0.001f);
    check_f("py peak", moon_path_py(60.0f, 60.0f), 41.0f, 0.001f);
    check_f("py horizon", moon_path_py(0.0f, 60.0f), 176.0f, 0.001f);
    check_f("py below", moon_path_py(-3.0f, 60.0f), 176.0f, 0.001f);
    check_f("py above peak", moon_path_py(70.0f, 60.0f), 41.0f, 0.001f);
    check_f("py flat peak", moon_path_py(10.0f, 0.0f), 176.0f, 0.001f);
    check_f("py negative peak", moon_path_py(-10.0f, -5.0f), 176.0f, 0.001f);

    moon_path_t p = { .valid = true, .rise = 1800000000, .set = 1800036000 };
    check_f("pos before rise", moon_path_pos(&p, p.rise - 100), 0.0f, 0.0f);
    check_f("pos half way", moon_path_pos(&p, p.rise + 18000), 0.5f, 0.001f);
    check_f("pos after set", moon_path_pos(&p, p.set + 100), 1.0f, 0.0f);
    p.valid = false;
    check_f("pos no pass", moon_path_pos(&p, p.rise + 18000), 0.0f, 0.0f);

    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
