/* Host test for main/tonight_zones.h: zone limits and zone colours. */
#include <math.h>
#include <stdio.h>

#include "../../main/tonight_zones.h"

static int s_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail++; } } while (0)

int main(void)
{
    const tonight_limits_t d = tonight_limits_default();
    const tonight_limits_t *L = &d;

    /* cloud: <=30 good, <=70 fair, else poor */
    CHECK(tonight_zone_cloud(L, 30.0f) == TONIGHT_ZONE_GOOD);
    CHECK(tonight_zone_cloud(L, 30.1f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_cloud(L, 70.0f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_cloud(L, 70.1f) == TONIGHT_ZONE_POOR);
    CHECK(tonight_zone_cloud(L, NAN) == TONIGHT_ZONE_NONE);

    /* seeing: >=3 good, >=1.5 fair, else poor */
    CHECK(tonight_zone_seeing(L, 3.0f) == TONIGHT_ZONE_GOOD);
    CHECK(tonight_zone_seeing(L, 2.99f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_seeing(L, 1.5f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_seeing(L, 1.49f) == TONIGHT_ZONE_POOR);
    CHECK(tonight_zone_seeing(L, NAN) == TONIGHT_ZONE_NONE);

    /* transparency: <=15 good, <=22 fair, else poor */
    CHECK(tonight_zone_transp(L, 15.0f) == TONIGHT_ZONE_GOOD);
    CHECK(tonight_zone_transp(L, 15.1f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_transp(L, 22.0f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_transp(L, 22.1f) == TONIGHT_ZONE_POOR);
    CHECK(tonight_zone_transp(L, NAN) == TONIGHT_ZONE_NONE);

    /* wind: <16 good, <25 fair, else poor */
    CHECK(tonight_zone_wind_mph(L, 15.9f) == TONIGHT_ZONE_GOOD);
    CHECK(tonight_zone_wind_mph(L, 16.0f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_wind_mph(L, 24.9f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_wind_mph(L, 25.0f) == TONIGHT_ZONE_POOR);
    CHECK(tonight_zone_wind_mph(L, NAN) == TONIGHT_ZONE_NONE);

    /* custom limits are honoured */
    tonight_limits_t c = tonight_limits_default();
    c.cloud_good = 10; c.cloud_fair = 20;
    c.seeing_good = 4; c.seeing_fair = 2;
    c.transp_good = 5; c.transp_fair = 8;
    c.wind_good_mph = 5; c.wind_fair_mph = 10;
    CHECK(tonight_zone_cloud(&c, 25.0f) == TONIGHT_ZONE_POOR);
    CHECK(tonight_zone_cloud(&c, 10.0f) == TONIGHT_ZONE_GOOD);
    CHECK(tonight_zone_seeing(&c, 3.0f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_transp(&c, 6.0f) == TONIGHT_ZONE_FAIR);
    CHECK(tonight_zone_wind_mph(&c, 12.0f) == TONIGHT_ZONE_POOR);

    /* colours */
    CHECK(tonight_zone_cell_rgb(TONIGHT_ZONE_GOOD) == 0x16803cu);
    CHECK(tonight_zone_cell_rgb(TONIGHT_ZONE_FAIR) == 0xb45309u);
    CHECK(tonight_zone_cell_rgb(TONIGHT_ZONE_POOR) == 0xb91c1cu);
    CHECK(tonight_zone_cell_rgb(TONIGHT_ZONE_NONE) == 0x404040u);
    CHECK(tonight_zone_word_rgb(TONIGHT_ZONE_GOOD) == 0x4ade80u);
    CHECK(tonight_zone_word_rgb(TONIGHT_ZONE_FAIR) == 0xfbbf24u);
    CHECK(tonight_zone_word_rgb(TONIGHT_ZONE_POOR) == 0xf87171u);
    CHECK(tonight_zone_word_rgb(TONIGHT_ZONE_NONE) == 0xa3a3a3u);
    CHECK(tonight_zone_tint_rgb(TONIGHT_ZONE_GOOD) == 0x123a22u);
    CHECK(tonight_zone_tint_rgb(TONIGHT_ZONE_FAIR) == 0x3a2708u);
    CHECK(tonight_zone_tint_rgb(TONIGHT_ZONE_POOR) == 0x3a1020u);
    CHECK(tonight_zone_tint_rgb(TONIGHT_ZONE_NONE) == 0x0a0a0au);

    if (s_fail) { printf("%d failure(s)\n", s_fail); return 1; }
    printf("test_tonight_zones: all passed\n");
    return 0;
}
