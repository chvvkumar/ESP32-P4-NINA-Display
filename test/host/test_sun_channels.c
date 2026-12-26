/* Host test for main/sun_channels.h: the Sun page channel table, arc row
 * layout, touch hit area and chooser idle timer. Header-only, no ESP-IDF
 * dependency; assert-style like test/host/test_image_fit.c. */
#include "sun_channels.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check(const char *label, bool ok) {
    if (!ok) {
        printf("%s FAIL\n", label);
        fails++;
    }
}

typedef struct { const char *name; int yc; float x; } exp_row_t;

/* Instrument name rows are matched on the instrument name, channel rows on
 * the channel text of their band. */
static void check_layout(uint8_t band, int height, int top,
                         const exp_row_t *exp, int count) {
    char label[96];
    sun_arc_t a;
    sun_arc_layout(band, &a);
    printf("band %u: height=%d top=%d rows=%u\n", band, a.height, a.top, a.count);
    snprintf(label, sizeof(label), "band %u: height, top, row count", band);
    check(label, a.height == height && a.top == top && a.count == count);
    for (int i = 0; i < count && i < a.count; i++) {
        const sun_arc_row_t *r = &a.row[i];
        const char *name = r->band < 0 ? sun_inst_name(r->inst)
                                       : sun_channel((uint8_t)r->band)->chan;
        float dx = r->x - exp[i].x;
        snprintf(label, sizeof(label), "band %u row %d: want %s:%d@%.1f got %s:%d@%.2f",
                 band, i, exp[i].name, exp[i].yc, (double)exp[i].x, name, r->yc, (double)r->x);
        check(label, strcmp(name, exp[i].name) == 0 && r->yc == exp[i].yc &&
                     dx <= 0.1f && dx >= -0.1f);
        snprintf(label, sizeof(label), "band %u row %d: open flag", band, i);
        check(label, r->open == (r->band < 0 && r->inst == sun_channel(band)->inst));
    }
}

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

int main(void) {
    static const exp_row_t b8[] = {
        {"AIA",38,658.1f},{"94",72,707.0f},{"131",106,740.8f},{"171",140,765.8f},
        {"193",174,784.3f},{"211",208,797.5f},{"304",242,806.3f},{"335",276,811.0f},
        {"1600",310,811.8f},{"1700",344,808.8f},{"4500",378,801.7f},{"SUVI",418,787.8f},
        {"EIT",464,763.2f},{"LASCO",510,726.2f},{"HMI",556,668.4f}};
    static const exp_row_t b18[] = {
        {"AIA",112,745.8f},{"SUVI",152,773.0f},{"94",186,789.5f},{"131",220,801.1f},
        {"171",254,808.5f},{"195",288,811.8f},{"284",322,811.2f},{"304",356,806.7f},
        {"EIT",396,796.2f},{"LASCO",442,776.3f},{"HMI",488,745.8f}};
    static const exp_row_t b12[] = {
        {"AIA",146,769.5f},{"SUVI",192,791.9f},{"EIT",232,804.2f},{"171",266,810.1f},
        {"195",300,812.0f},{"284",334,810.1f},{"304",368,804.2f},{"LASCO",408,791.9f},
        {"HMI",454,769.5f}};
    static const exp_row_t b10[] = {
        {"AIA",180,787.0f},{"SUVI",226,802.7f},{"EIT",272,810.7f},{"LASCO",312,811.8f},
        {"C2",346,808.5f},{"C3",380,801.1f},{"HMI",420,787.0f}};
    static const exp_row_t b17[] = {
        {"AIA",180,787.0f},{"SUVI",226,802.7f},{"EIT",272,810.7f},{"LASCO",318,811.5f},
        {"HMI",358,806.3f},{"Continuum",392,797.5f},{"Magnetogram",426,784.3f}};
    check_layout(8, 558, 21, b8, N(b8));
    check_layout(18, 422, 89, b18, N(b18));
    check_layout(12, 354, 123, b12, N(b12));
    check_layout(10, 286, 157, b10, N(b10));
    check_layout(17, 286, 157, b17, N(b17));

    for (int band = 0; band < SUN_BAND_COUNT; band++) {
        sun_arc_t a;
        sun_arc_layout((uint8_t)band, &a);
        int n = 0;
        bool match = true;
        for (int i = 0; i < a.count; i++) {
            if (a.row[i].current) {
                n++;
                match = match && a.row[i].band == band;
            }
        }
        char label[64];
        snprintf(label, sizeof(label), "band %d: exactly one current row", band);
        check(label, n == 1 && match && a.count <= SUN_ARC_ROWS_MAX);
    }

    check("band 8 is AIA", sun_channel(8)->inst == SUN_AIA);
    check("band 8 is 1700", strcmp(sun_channel(8)->chan, "1700") == 0);
    check("band 8 detail", strcmp(sun_channel(8)->detail, "continuum") == 0);
    check("band 200 is band 0", sun_channel(200) == sun_channel(0));
    check("EIT title", strcmp(sun_inst_title(SUN_EIT), "SOHO EIT") == 0);
    check("EIT name", strcmp(sun_inst_name(SUN_EIT), "EIT") == 0);
    check("AIA title", strcmp(sun_inst_title(SUN_AIA), "AIA") == 0);

    sun_arc_t a;
    sun_arc_layout(8, &a);
    check("hit 812,300", sun_arc_hit(&a, 812, 300));
    check("hit 781,300", sun_arc_hit(&a, 781, 300));
    check("miss 770,300", !sun_arc_hit(&a, 770, 300));
    check("hit 1000,300", sun_arc_hit(&a, 1000, 300));
    check("miss 200,300", !sun_arc_hit(&a, 200, 300));
    sun_arc_layout(17, &a);
    check("miss 900,100", !sun_arc_hit(&a, 900, 100));
    check("hit 900,157", sun_arc_hit(&a, 900, 157));

    check("closed never expires", !sun_chooser_expired(false, 100000, 0));
    check("5999 ms stays open", !sun_chooser_expired(true, 6999, 1000));
    check("6000 ms expires", sun_chooser_expired(true, 7000, 1000));
    check("touch later than now", !sun_chooser_expired(true, 1000, 2000));

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
