/* Host test for main/ui/ui_text_subset.h: can a text be drawn with a font that
 * holds only a few characters. Header-only; assert-style like
 * test/host/test_image_fit.c. */
#include "ui_text_subset.h"
#include <stdio.h>

static int fails = 0;

static void check_bool(const char *label, bool got, bool expect) {
    printf("%-64s got=%-6s expect=%-6s %s\n", label,
           got ? "true" : "false", expect ? "true" : "false",
           got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

int main(void) {
    check_bool("num84: 21.42",  ui_text_in_subset("21.42", UI_NUM84_SUBSET), true);
    check_bool("num84: -28.3",  ui_text_in_subset("-28.3", UI_NUM84_SUBSET), true);
    check_bool("num84: --",     ui_text_in_subset("--", UI_NUM84_SUBSET), true);
    check_bool("num84: 100",    ui_text_in_subset("100", UI_NUM84_SUBSET), true);
    check_bool("num84: Closed", ui_text_in_subset("Closed", UI_NUM84_SUBSET), false);
    check_bool("num84: 12 deg", ui_text_in_subset("12\xC2\xB0", UI_NUM84_SUBSET), false);
    check_bool("num84: empty",  ui_text_in_subset("", UI_NUM84_SUBSET), false);
    check_bool("num84: NULL",   ui_text_in_subset(NULL, UI_NUM84_SUBSET), false);
    check_bool("num96: CLEAR SKY", ui_text_in_subset("CLEAR SKY", UI_NUM96_SUBSET), true);
    check_bool("any font: Closed", ui_text_in_subset("Closed", NULL), true);

    printf("\n%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
