/* Host test for main/astro_forecast.c. All forecast values here are synthetic;
 * the layout mirrors a live v2 response. Site: 39.03 N, 110.32 W, where on
 * 2026-12-19 the sun is below -18 deg from about 01:35Z to 12:50Z. */
#include "astro_forecast.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LAT 39.03f
#define LON (-110.32f)
#define T0  1797638400u   /* 2026-12-19T00:00:00Z: day 20806 since 1970 */

static int fails = 0;

static void check_int(const char *label, long got, long expect)
{
    printf("%-58s got=%-11ld expect=%-11ld %s\n", label, got, expect,
           got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

static astro_forecast_t fc;
static astro_night_t night;

static void set_cloud(int i, float plan, float low, float high)
{
    fc.hours[i].cloud = fc.hours[i].cloud_plan = plan;
    fc.hours[i].cloud_min = low;
    fc.hours[i].cloud_max = high;
}

static void fill(float cloud)
{
    memset(&fc, 0, sizeof(fc));
    fc.count = 48;
    for (int i = 0; i < fc.count; i++) {
        fc.hours[i] = (astro_hour_t){ .utc = T0 + (uint32_t)i * 3600u, .cloud = cloud,
            .transparency = 10.0f, .seeing = 3.0f, .temp_c = 0.0f, .dew_c = -8.0f,
            .wind_ms = 3.0f };
        set_cloud(i, cloud, cloud, cloud);
    }
}

static astro_parse_result_t parse(const char *text)
{
    cJSON *root = cJSON_Parse(text);
    astro_parse_result_t r = astro_forecast_parse(root, &fc);
    cJSON_Delete(root);
    return r;
}

int main(void)
{
    check_int("utc: date", astro_parse_utc("2026-12-19T00:00:00Z"), T0);
    check_int("utc: leap day", astro_parse_utc("2024-02-29T12:00:00Z"), 1709208000L);
    check_int("utc: malformed", astro_parse_utc("2026-12-19"), 0);
    check_int("utc: bad month", astro_parse_utc("2026-13-19T00:00:00Z"), 0);
    check_int("utc: NULL", astro_parse_utc(NULL), 0);

    check_int("parse: outside domain", parse("{\"ErrorInfo\":\"No Data\"}"), ASTRO_PARSE_NO_COVERAGE);
    check_int("parse: other error", parse("{\"ErrorInfo\":\"Nope\"}"), ASTRO_PARSE_API_ERROR);
    check_int("parse: unparseable", parse("<html>"), ASTRO_PARSE_BAD_DATA);
    check_int("parse: empty list", parse("{\"HourlyForecast\":[]}"), ASTRO_PARSE_BAD_DATA);

    check_int("parse: ok", parse(
        "{\"HourlyForecast\":["
        "{\"UTCForecastHour\":\"2026-12-19T00:00:00Z\",\"HourOffset\":0,"
        " \"Cloud\":{\"ValueColor\":\"#003E7E\",\"ActualValue\":1.5},"
        " \"Seeing\":{\"ValueColor\":\"oops\",\"ActualValue\":2},"
        " \"Temperature\":{\"ValueColor\":\"#F0FFF2\",\"ActualValue\":274.15}},"
        "{\"UTCForecastHour\":\"2026-12-19T00:00:00Z\",\"Cloud\":{\"ActualValue\":99}},"
        "{\"UTCForecastHour\":\"2026-12-19T01:00:00Z\",\"HourOffset\":0,"
        " \"Cloud\":{\"ActualValue\":40},\"Seeing\":null},"
        "{\"UTCForecastHour\":\"2026-12-28T12:00:00Z\",\"HourOffset\":47,"
        " \"GDPSExtended\":{\"ValueColor\":\"#125292\",\"ActualValue\":11}}]}"), ASTRO_PARSE_OK);
    check_int("parse: duplicate and long-range entries skipped", fc.count, 2);
    check_int("parse: cloud color", fc.hours[0].cloud_color, 0x003E7E);
    check_int("parse: bad color", fc.hours[0].seeing_color == ASTRO_COLOR_NONE, 1);
    check_int("parse: kelvin to C (x10)", lroundf(fc.hours[0].temp_c * 10.0f), 10);
    check_int("parse: missing value is NAN", isnan(fc.hours[0].wind_ms) != 0, 1);
    check_int("parse: null variable is NAN", isnan(fc.hours[1].seeing) != 0, 1);

    astro_hour_t h = { .cloud_plan = 100.0f, .seeing = 5.0f, .transparency = 0.0f };
    check_int("score: overcast", astro_hour_score(&h), 0);
    h.cloud_plan = 0.0f;
    check_int("score: perfect", astro_hour_score(&h), 100);

    /* Daytime now: the night ahead, all clear. */
    fill(0.0f);
    astro_analyze_night(&fc, LAT, LON, T0 - 3600u, &night);
    check_int("clear: verdict", night.verdict, ASTRO_VERDICT_GO);
    check_int("clear: night length is 10 to 12 h", night.night_count >= 10 && night.night_count <= 12, 1);
    check_int("clear: best run is the night", night.best_count, night.night_count);
    check_int("clear: not twilight", night.twilight_only, 0);

    /* Mid-night: the hour in progress counts, finished ones do not. */
    astro_analyze_night(&fc, LAT, LON, T0 + 6u * 3600u + 1800u, &night);
    check_int("mid-night: starts at the current hour", night.night_start, 6);

    fill(90.0f);
    astro_analyze_night(&fc, LAT, LON, T0, &night);
    check_int("overcast: verdict", night.verdict, ASTRO_VERDICT_NO_GO);
    check_int("overcast: no window", night.best_start, -1);

    /* Two gaps: the longer wins. */
    set_cloud(4, 5.0f, 5.0f, 5.0f);
    for (int i = 7; i <= 10; i++) set_cloud(i, 5.0f, 5.0f, 5.0f);
    astro_analyze_night(&fc, LAT, LON, T0, &night);
    check_int("gaps: window start", night.best_start, 7);
    check_int("gaps: window length", night.best_count, 4);
    check_int("gaps: verdict", night.verdict, ASTRO_VERDICT_GO);

    fill(90.0f);
    set_cloud(5, 5.0f, 5.0f, 5.0f);
    astro_analyze_night(&fc, LAT, LON, T0, &night);
    check_int("one clear hour: verdict", night.verdict, ASTRO_VERDICT_MAYBE);

    /* Cloud models: plan is the mean of the two cloudiest. */
    parse("{\"HourlyForecast\":[{\"UTCForecastHour\":\"2026-12-19T03:00:00Z\","
          "\"Cloud\":{\"ActualValue\":1},\"NBMCloud\":{\"ActualValue\":24},"
          "\"ICONCloud\":{\"ActualValue\":42},\"GFSCloud\":{\"ActualValue\":7}},"
          "{\"UTCForecastHour\":\"2026-12-19T04:00:00Z\",\"Cloud\":{\"ActualValue\":12}},"
          "{\"UTCForecastHour\":\"2026-12-19T05:00:00Z\",\"Cloud\":{\"ActualValue\":60},"
          "\"GFSCloud\":{\"ActualValue\":10}}]}");
    check_int("models: plan", lroundf(fc.hours[0].cloud_plan), 33);
    check_int("models: min", lroundf(fc.hours[0].cloud_min), 1);
    check_int("models: max", lroundf(fc.hours[0].cloud_max), 42);
    check_int("models: only one", lroundf(fc.hours[1].cloud_plan), 12);
    check_int("models: main is cloudiest", lroundf(fc.hours[2].cloud_plan), 35);

    fill(10.0f);
    astro_analyze_night(&fc, LAT, LON, T0, &night);
    check_int("agreeing models: confidence", night.confidence, ASTRO_CONFIDENCE_HIGH);
    check_int("average seeing is not flagged", night.poor_seeing, 0);
    for (int i = 0; i < fc.count; i++) { set_cloud(i, 10.0f, 0.0f, 80.0f); fc.hours[i].seeing = 1.0f; }
    astro_analyze_night(&fc, LAT, LON, T0, &night);
    check_int("disagreeing models: confidence", night.confidence, ASTRO_CONFIDENCE_LOW);
    check_int("poor seeing is flagged", night.poor_seeing, 1);
    check_int("poor seeing keeps the verdict", night.verdict, ASTRO_VERDICT_GO);

    /* Dew over hours 0..9. fill() leaves 0 C air and a gap of 8. */
    astro_dew_t dew;
    fill(0.0f);
    astro_analyze_dew(&fc, 0, 10, &dew);
    check_int("dew: dry", dew.level, ASTRO_DEW_NONE);
    check_int("dew: dry has no run", dew.start, -1);
    check_int("dew: dry is not frost", dew.frost, 0);
    fc.hours[2].dew_c = -3.0f;
    astro_analyze_dew(&fc, 0, 10, &dew);
    check_int("dew: a gap of exactly 3 is dry", dew.level, ASTRO_DEW_NONE);
    fc.hours[3].dew_c = -2.0f;
    fc.hours[4].dew_c = -1.0f;
    fc.hours[5].dew_c = -2.9f;
    astro_analyze_dew(&fc, 0, 10, &dew);
    check_int("dew: one close hour is only likely", dew.level, ASTRO_DEW_LIKELY);
    check_int("dew: likely run start", dew.start, 3);
    check_int("dew: likely run length", dew.count, 3);
    check_int("dew: closest hour", dew.closest, 4);
    check_int("dew: freezing air means frost", dew.frost, 1);
    fc.hours[7].temp_c = fc.hours[8].temp_c = 284.15f - 273.15f;   /* inexact on purpose */
    fc.hours[7].dew_c = fc.hours[8].dew_c = 283.15f - 273.15f;
    astro_analyze_dew(&fc, 0, 10, &dew);
    check_int("dew: two hours within 1 C is heavy", dew.level, ASTRO_DEW_HEAVY);
    check_int("dew: heavy run start", dew.start, 7);
    check_int("dew: heavy run length", dew.count, 2);
    fc.hours[8].dew_c = NAN;
    check_int("dew: missing value", astro_dew_level(&fc.hours[8]), ASTRO_DEW_UNKNOWN);
    astro_analyze_dew(&fc, 8, 1, &dew);
    check_int("dew: no data", dew.level, ASTRO_DEW_UNKNOWN);

    /* A small download borrows the models of the last full one. */
    static astro_forecast_t full;
    parse("{\"HourlyForecast\":[{\"UTCForecastHour\":\"2026-12-19T03:00:00Z\","
          "\"Cloud\":{\"ActualValue\":1},\"GFSCloud\":{\"ActualValue\":40}},"
          "{\"UTCForecastHour\":\"2026-12-19T05:00:00Z\",\"Cloud\":{\"ActualValue\":1},"
          "\"NBMCloud\":{\"ActualValue\":60},\"GFSCloud\":{\"ActualValue\":40}}]}");
    full = fc;
    parse("{\"HourlyForecast\":[{\"UTCForecastHour\":\"2026-12-19T04:00:00Z\","
          "\"Cloud\":{\"ActualValue\":20}},"
          "{\"UTCForecastHour\":\"2026-12-19T05:00:00Z\",\"Cloud\":{\"ActualValue\":80}},"
          "{\"UTCForecastHour\":\"2026-12-19T06:00:00Z\",\"Cloud\":{\"ActualValue\":30}}]}");
    astro_reuse_models(&fc, &full);
    check_int("reuse: no match keeps the new cloud", lroundf(fc.hours[0].cloud_plan), 20);
    check_int("reuse: new cloud with old models", lroundf(fc.hours[1].cloud_plan), 70);
    check_int("reuse: range", lroundf(fc.hours[1].cloud_max - fc.hours[1].cloud_min), 40);
    check_int("reuse: past the old forecast", lroundf(fc.hours[2].cloud_plan), 30);
    astro_reuse_models(&full, &fc);
    check_int("reuse: own models win", lroundf(full.hours[1].cloud_plan), 50);

    /* Noon in New York is 17:00Z on these dates; T0 is 19:00 the day before. */
    setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
    tzset();
    const uint32_t noon = T0 + 17u * 3600u;
    check_int("full: never done", astro_full_due(0, noon), 1);
    check_int("full: clock went back", astro_full_due(noon + 1u, noon), 1);
    check_int("full: morning, done last evening", astro_full_due(T0, noon - 3600u), 0);
    check_int("full: after noon, done in the morning", astro_full_due(noon - 3600u, noon + 60u), 1);
    check_int("full: done after noon", astro_full_due(noon + 60u, noon + 6u * 3600u), 0);
    check_int("full: after midnight, done after noon", astro_full_due(noon + 60u, noon + 13u * 3600u), 0);
    check_int("full: same time next day", astro_full_due(noon + 60u, noon + 60u + 86400u), 1);

    /* Nothing left to analyze. */
    astro_analyze_night(&fc, LAT, LON, T0 + 100u * 3600u, &night);
    check_int("stale: verdict", night.verdict, ASTRO_VERDICT_NO_DATA);
    check_int("stale: no night", night.night_start, -1);

    /* The canned forecast the Tonight page shows in demo mode. Only 82 of the
     * fixture's entries carry the variables the parser needs. */
    {
        static char demo[64 * 1024];
        FILE *f = fopen(NINA_DEMO_JSON, "rb");
        size_t n = f ? fread(demo, 1, sizeof(demo) - 1, f) : 0;
        if (f) fclose(f);
        demo[n] = '\0';
        check_int("demo: file read", n > 0, 1);
        check_int("demo: parses", parse(demo), ASTRO_PARSE_OK);
        check_int("demo: hours", fc.count, 82);
        check_int("demo: first hour", fc.hours[0].utc, astro_parse_utc("2026-12-20T21:00:00Z"));
    }

    printf("\n%s (%d failures)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails);
    return fails == 0 ? 0 : 1;
}
