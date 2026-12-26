/* Host test for main/tonight_view.c over the demo forecast (main/astro_demo.json,
 * site 39.03 N, 110.32 W, first hour 2026-12-20T21:00Z). */
#include "tonight_view.h"
#include "moon_ephemeris.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LAT 39.03f
#define LON (-110.32f)
#define DEG "\xC2\xB0"

static int fails = 0;

static void check(const char *label, int ok)
{
    printf("%-64s %s\n", label, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_str(const char *label, const char *got, const char *expect)
{
    const int ok = strcmp(got, expect) == 0;
    printf("%-64s got=\"%s\" expect=\"%s\" %s\n", label, got, expect, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static bool ends_with(const char *s, const char *tail)
{
    const size_t n = strlen(s), t = strlen(tail);
    return n >= t && strcmp(s + n - t, tail) == 0;
}

/* NUL inside the array, ASCII except the degree sign, no "if" or "because". */
static bool text_ok(const char *s, size_t size, bool need_text)
{
    if (!memchr(s, '\0', size)) return false;
    if (need_text && s[0] == '\0') return false;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p >= 0x80) {
            if (p[0] != 0xC2 || p[1] != 0xB0) return false;
            p++;
        } else if (*p < 0x20) {
            return false;
        }
    }
    char word[64];
    size_t w = 0;
    for (const char *p = s;; p++) {
        if (isalpha((unsigned char)*p)) {
            if (w + 1 < sizeof(word)) word[w++] = (char)tolower((unsigned char)*p);
            continue;
        }
        word[w] = '\0';
        if (strcmp(word, "if") == 0 || strcmp(word, "because") == 0) return false;
        w = 0;
        if (!*p) break;
    }
    return true;
}

#define TEXT_OK(s, need) text_ok((s), sizeof(s), (need))

static bool view_text_ok(const tonight_view_t *v)
{
    bool ok = TEXT_OK(v->verdict_word, true) && TEXT_OK(v->headline, true) &&
              TEXT_OK(v->confidence, true) && TEXT_OK(v->night_label, true) &&
              TEXT_OK(v->moon_headline, false);
    for (int i = 0; i < TONIGHT_METRICS; i++) {
        ok = ok && TEXT_OK(v->reading[i].label, true) && TEXT_OK(v->reading[i].value, true) &&
             TEXT_OK(v->reading[i].note, false);
    }
    return ok;
}

static bool graph_text_ok(const tonight_graph_t *g)
{
    return TEXT_OK(g->name, true) && TEXT_OK(g->now_value, true) && TEXT_OK(g->now_word, true) &&
           TEXT_OK(g->headline, true) && TEXT_OK(g->support, false);
}

static astro_forecast_t demo, fc;
static astro_night_t night;
static astro_dew_t dew;
static tonight_view_t view;
static tonight_graph_t graph;

static moon_night_t moon;

static void build(const tonight_units_t *u, const tonight_limits_t *lim, uint32_t now)
{
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, u, lim, now, &view);
}

static void set_tz(const char *tz)
{
    setenv("TZ", tz, 1);
    tzset();
}

/* A hand-made Moon night: samples every 10 min from @p start, dark (Sun -20)
 * in [dark_from, dark_to), Moon up in [up_from, up_to). */
static void make_moon(uint32_t start, int count, uint32_t dark_from, uint32_t dark_to,
                      uint32_t up_from, uint32_t up_to)
{
    memset(&moon, 0, sizeof(moon));
    moon.start = start;
    moon.count = count;
    for (int i = 0; i < count; i++) {
        const uint32_t t = start + (uint32_t)i * MOON_NIGHT_STEP_S;
        moon.sun[i] = t >= dark_from && t < dark_to ? -20.0f : -5.0f;
        moon.alt[i] = t >= up_from && t < up_to ? 20.0f : -10.0f;
        if (i > 0 && moon.alt[i] > 0.0f && moon.alt[i - 1] <= 0.0f && moon.rise == 0) moon.rise = t;
        if (i > 0 && moon.alt[i] <= 0.0f && moon.alt[i - 1] > 0.0f && moon.set == 0) moon.set = t;
    }
    moon.up_at_start = moon.alt[0] > 0.0f;
}

int main(void)
{
    static char text[64 * 1024];
    FILE *f = fopen(NINA_DEMO_JSON, "rb");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    text[n] = '\0';
    cJSON *root = cJSON_Parse(text);
    check("demo: parses", astro_forecast_parse(root, &demo) == ASTRO_PARSE_OK);
    cJSON_Delete(root);
    fc = demo;

    const tonight_limits_t lim = tonight_limits_default();
    const tonight_units_t us = { .metric = false, .clock_24h = true };
    const uint32_t now = fc.hours[0].utc + 1800u;
    char t[16], expect[48];

    /* ---- Time format ---- */
    set_tz("UTC0");
    const tonight_units_t utc24 = { .clock_24h = true }, utc12 = { .clock_24h = false };
    tonight_format_hour(t, sizeof(t), 0, &utc24);
    check_str("hour: midnight 24h", t, "00:00");
    tonight_format_hour(t, sizeof(t), 0, &utc12);
    check_str("hour: midnight 12h", t, "12 AM");
    tonight_format_hour(t, sizeof(t), 13u * 3600u + 5u * 60u, &utc12);
    check_str("hour: minutes 12h", t, "1:05 PM");
    tonight_format_hour(t, sizeof(t), 13u * 3600u + 5u * 60u + 40u, &utc24);
    check_str("hour: rounds to the minute", t, "13:06");
    tonight_format_hour(t, sizeof(t), 23u * 3600u + 59u * 60u, &utc12);
    check_str("hour: widest 12h form", t, "11:59 PM");

    /* Daylight saving ends 2026-11-01 at 02:00 EDT (06:00Z): 05:00Z is 01:00
     * EDT, 07:00Z is 02:00 EST. One fixed offset would give 03:00. */
    set_tz("EST5EDT,M3.2.0,M11.1.0");
    const uint32_t nov1 = 1793491200u;      /* 2026-11-01T00:00:00Z */
    tonight_format_hour(t, sizeof(t), nov1 + 5u * 3600u, &utc24);
    check_str("dst: before the change", t, "01:00");
    tonight_format_hour(t, sizeof(t), nov1 + 7u * 3600u, &utc24);
    check_str("dst: after the change", t, "02:00");

    /* West of UTC, the night crosses the UTC day: 06:00Z Dec 21 is 23:00 MST
     * Dec 20, 07:00Z is 00:00. */
    set_tz("MST7MDT,M3.2.0,M11.1.0");
    const uint32_t dec21 = 1797638400u + 2u * 86400u;      /* 2026-12-21T00:00:00Z */
    tonight_format_hour(t, sizeof(t), dec21 + 6u * 3600u, &utc24);
    check_str("west: before local midnight", t, "23:00");
    tonight_format_hour(t, sizeof(t), dec21 + 7u * 3600u, &utc12);
    check_str("west: local midnight 12h", t, "12 AM");

    tonight_format_age(text, 64, 1000u, 1030u);
    check_str("age: just now", text, "Updated just now");
    tonight_format_age(text, 64, 1000u, 1000u + 600u);
    check_str("age: minutes", text, "Updated 10 min ago");
    tonight_format_age(text, 64, 1000u, 1000u + 3u * 3600u);
    check_str("age: hours", text, "Updated 3 h ago");
    tonight_format_age(text, 64, 5000u, 1000u);
    check_str("age: clock went back", text, "Updated just now");

    /* ---- Main view over the demo ---- */
    astro_analyze_night(&fc, LAT, LON, now, &night);
    astro_analyze_dew(&fc, night.night_start, night.night_count, &dew);
    build(&us, &lim, now);
    check("view: valid", view.valid);
    check("view: 1 to 16 night hours", view.night_hours >= 1 && view.night_hours <= TONIGHT_MAX_NIGHT_HOURS);
    bool increasing = true;
    for (int i = 1; i < view.night_hours; i++) increasing = increasing && view.hour_utc[i] > view.hour_utc[i - 1];
    check("view: hour_utc strictly increasing", increasing);
    check("view: texts ok", view_text_ok(&view));
    check_str("view: verdict word matches",
              view.verdict_word, view.verdict == ASTRO_VERDICT_GO ? "GO"
                               : view.verdict == ASTRO_VERDICT_NO_GO ? "NO GO" : "MAYBE");
    check("view: verdict is the analysis'", view.verdict == night.verdict);
    check_str("view: night label", view.night_label, "TONIGHT");
    check("view: dark span is the night",
          view.dark_start_utc == fc.hours[night.night_start].utc &&
          view.dark_end_utc == fc.hours[night.night_start + night.night_count - 1].utc + 3600u);
    if (night.best_count > 0) {
        char a[16], b[16];
        tonight_format_hour(a, sizeof(a), fc.hours[night.best_start].utc, &us);
        tonight_format_hour(b, sizeof(b), fc.hours[night.best_start + night.best_count - 1].utc + 3600u, &us);
        snprintf(expect, sizeof(expect), "Clear %s to %s", a, b);
        check_str("view: headline is the best window", view.headline, expect);
        check("view: best window indices", view.best_first == night.best_start - night.night_start &&
              view.best_count == night.best_count);
        check("view: best window times", view.best_start_utc == fc.hours[night.best_start].utc);
    } else {
        check_str("view: headline without window", view.headline, "No clear window");
    }
    check_str("no moon data: value", view.reading[TONIGHT_MOON].value, "--");
    check("no moon data: zone none", view.reading[TONIGHT_MOON].zone == TONIGHT_ZONE_NONE);
    check_str("no moon data: no headline", view.moon_headline, "");
    bool zones = true;
    for (int i = 0; i < view.night_hours; i++) {
        const astro_hour_t *h = &fc.hours[night.night_start + i];
        const astro_dew_level_t level = astro_dew_level(h);
        const tonight_zone_t frost = level == ASTRO_DEW_UNKNOWN ? TONIGHT_ZONE_NONE
                                   : level == ASTRO_DEW_NONE ? TONIGHT_ZONE_GOOD
                                   : level == ASTRO_DEW_HEAVY ? TONIGHT_ZONE_POOR
                                   : TONIGHT_ZONE_FAIR;
        zones = zones && view.cloud[i] == tonight_zone_cloud(&lim, h->cloud) &&
                view.seeing[i] == tonight_zone_seeing(&lim, h->seeing) &&
                view.transp[i] == tonight_zone_transp(&lim, h->transparency) &&
                view.wind[i] == tonight_zone_wind_mph(&lim, h->wind_ms * 2.23694f) &&
                view.frost[i] == frost && view.moon[i] == TONIGHT_ZONE_NONE;
    }
    check("view: hour lanes follow the limits", zones);

    /* Darkness label and the models text. */
    {
        char a[16], b[16];
        tonight_format_hour(a, sizeof(a), view.dark_start_utc, &us);
        tonight_format_hour(b, sizeof(b), view.dark_end_utc, &us);
        snprintf(expect, sizeof(expect), "Dark %s to %s", a, b);
        check_str("dark label: 24h", view.dark_label, expect);
        const tonight_units_t h12 = { .clock_24h = false };
        tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &h12, &lim, now, &view);
        tonight_format_hour(a, sizeof(a), view.dark_start_utc, &h12);
        tonight_format_hour(b, sizeof(b), view.dark_end_utc, &h12);
        snprintf(expect, sizeof(expect), "Dark %s to %s", a, b);
        check_str("dark label: 12h", view.dark_label, expect);
        check("dark label: 12h form", strstr(view.dark_label, "M to ") != NULL);
        check_str("models: demo", view.models,
                  night.confidence == ASTRO_CONFIDENCE_LOW ? "Models disagree" : "Models agree");
        build(&us, &lim, now);
        check_str("models: demo 24h same", view.models,
                  night.confidence == ASTRO_CONFIDENCE_LOW ? "Models disagree" : "Models agree");

        astro_night_t none2 = night;
        none2.night_start = -1;
        tonight_view_build(&fc, &none2, &dew, 62.0f, NULL, &us, &lim, now, &view);
        check_str("dark label: no dark data", view.dark_label, "");
        check_str("models: no night", view.models, "");

        for (int i = 0; i < fc.count; i++) {
            for (int k = 0; k < ASTRO_MODELS; k++) fc.hours[i].models[k] = NAN;
            fc.hours[i].cloud_min = fc.hours[i].cloud_max = fc.hours[i].cloud;
        }
        build(&us, &lim, now);
        check_str("models: no other models", view.models, "");

        astro_night_t wide;
        for (int i = 0; i < fc.count; i++) {
            fc.hours[i].cloud = fc.hours[i].cloud_plan = 10.0f;
            fc.hours[i].cloud_min = 0.0f;
            fc.hours[i].cloud_max = fc.hours[i].models[0] = 80.0f;
        }
        astro_analyze_night(&fc, LAT, LON, now, &wide);
        tonight_view_build(&fc, &wide, &dew, 62.0f, NULL, &us, &lim, now, &view);
        check_str("models: wide spread", view.models, "Models disagree");
        fc = demo;
        build(&us, &lim, now);
    }

    /* Lanes with known values. */
    {
        const int s0 = night.night_start;
        fc.hours[s0].wind_ms = 1.0f;                                    /* 2 mph */
        fc.hours[s0 + 1].wind_ms = 9.0f;                                /* 20 mph */
        fc.hours[s0 + 2].wind_ms = 13.0f;                               /* 29 mph */
        fc.hours[s0].temp_c = 5.0f;  fc.hours[s0].dew_c = -5.0f;        /* dry */
        fc.hours[s0 + 1].temp_c = 5.0f;  fc.hours[s0 + 1].dew_c = 3.0f; /* dew likely */
        fc.hours[s0 + 2].temp_c = -1.0f; fc.hours[s0 + 2].dew_c = -3.0f;/* frost */
        fc.hours[s0 + 3].temp_c = 5.0f;  fc.hours[s0 + 3].dew_c = 4.5f; /* heavy dew */
        fc.hours[s0 + 4].dew_c = NAN;
        build(&us, &lim, now);
        check("lanes: wind good, fair, poor", view.wind[0] == TONIGHT_ZONE_GOOD &&
              view.wind[1] == TONIGHT_ZONE_FAIR && view.wind[2] == TONIGHT_ZONE_POOR);
        check("lanes: frost dry, dew likely, frost likely, heavy, missing",
              view.frost[0] == TONIGHT_ZONE_GOOD && view.frost[1] == TONIGHT_ZONE_FAIR &&
              view.frost[2] == TONIGHT_ZONE_FAIR && view.frost[3] == TONIGHT_ZONE_POOR &&
              view.frost[4] == TONIGHT_ZONE_NONE);
        fc = demo;
    }
    check("view: wind in mph", ends_with(view.reading[TONIGHT_WIND].value, " mph"));
    check("view: temperature in F", ends_with(view.reading[TONIGHT_TEMP].value, DEG "F"));

    /* Changed limits move the cells. */
    tonight_limits_t strict = lim;
    strict.cloud_good = 1.0f;
    strict.cloud_fair = 2.0f;
    build(&us, &strict, now);
    zones = true;
    for (int i = 0; i < view.night_hours; i++) {
        zones = zones && view.cloud[i] == tonight_zone_cloud(&strict, fc.hours[night.night_start + i].cloud);
    }
    check("view: strict limits follow too", zones);

    /* ---- Moon (hand-made nights, samples every 10 min from an hour before
     * the first night hour; dark from 20 min after it to the night's end) ---- */
    {
        const uint32_t n0 = fc.hours[night.night_start].utc;
        const uint32_t m0 = n0 - 3600u;
        const uint32_t n_end = n0 + (uint32_t)night.night_count * 3600u;
        const int cnt = (night.night_count + 2) * 6;
        const uint32_t far = m0 + (uint32_t)cnt * 600u + 600u;

        /* Up all night. */
        make_moon(m0, cnt, n0 + 1200u, n_end, 0u, far);
        moon.free_start = moon.free_end = 0;
        tonight_view_build(&fc, &night, &dew, 95.0f, &moon, &us, &lim, now, &view);
        check_str("moon all night: headline", view.moon_headline, "Moon up all night");
        check_str("moon all night: note", view.reading[TONIGHT_MOON].note, "Up all night");
        check_str("moon all night: value", view.reading[TONIGHT_MOON].value, "95%");
        check("moon all night: zone poor", view.reading[TONIGHT_MOON].zone == TONIGHT_ZONE_POOR);
        bool all_up = true;
        for (int i = 0; i < view.night_hours; i++) all_up = all_up && view.moon[i] == TONIGHT_ZONE_POOR;
        check("moon all night: lane all up", all_up);
        check("moon: dark start to the sample", view.dark_start_utc == n0 + 1200u);
        check("moon: dark end to the sample", view.dark_end_utc == n_end - 600u);
        {
            char a[16], b[16];
            tonight_format_hour(a, sizeof(a), n0 + 1200u, &us);
            tonight_format_hour(b, sizeof(b), n_end - 600u, &us);
            snprintf(expect, sizeof(expect), "Dark %s to %s", a, b);
            check_str("dark label: to the minute with Moon data", view.dark_label, expect);
        }
        check("moon: no moonless span", view.moonless_start_utc == 0 && view.moonless_end_utc == 0);

        /* Up at dusk, sets 3 h into the night. */
        make_moon(m0, cnt, n0 + 1200u, n_end, 0u, n0 + 3u * 3600u);
        moon.free_start = n0 + 3u * 3600u;
        moon.free_end = n_end - 600u;
        tonight_view_build(&fc, &night, &dew, 95.0f, &moon, &us, &lim, now, &view);
        tonight_format_hour(t, sizeof(t), n0 + 3u * 3600u, &us);
        snprintf(expect, sizeof(expect), "Moon up until %s", t);
        check_str("moon up until: headline", view.moon_headline, expect);
        snprintf(expect, sizeof(expect), "Sets %s", t);
        check_str("moon up until: note", view.reading[TONIGHT_MOON].note, expect);
        check("moon up until: lane", view.moon[2] == TONIGHT_ZONE_POOR && view.moon[3] == TONIGHT_ZONE_GOOD);
        check("moon up until: moonless span copied",
              view.moonless_start_utc == n0 + 3u * 3600u && view.moonless_end_utc == n_end - 600u);

        /* Rises 6 h into the night and stays up (a waning Moon). */
        make_moon(m0, cnt, n0 + 1200u, n_end, n0 + 6u * 3600u, far);
        tonight_view_build(&fc, &night, &dew, 70.0f, &moon, &us, &lim, now, &view);
        tonight_format_hour(t, sizeof(t), n0 + 6u * 3600u, &us);
        snprintf(expect, sizeof(expect), "Rises %s", t);
        check_str("moon rises: note", view.reading[TONIGHT_MOON].note, expect);
        snprintf(expect, sizeof(expect), "Moon rises %s", t);
        check_str("moon rises: headline", view.moon_headline, expect);
        check("moon rises: bright rising Moon is not good", view.reading[TONIGHT_MOON].zone != TONIGHT_ZONE_GOOD);
        check("moon rises: lane", view.moon[5] == TONIGHT_ZONE_GOOD && view.moon[6] == TONIGHT_ZONE_POOR);

        /* Rises and sets inside the night. */
        make_moon(m0, cnt, n0 + 1200u, n_end, n0 + 2u * 3600u, n0 + 5u * 3600u);
        tonight_view_build(&fc, &night, &dew, 30.0f, &moon, &us, &lim, now, &view);
        tonight_format_hour(t, sizeof(t), n0 + 5u * 3600u, &us);
        snprintf(expect, sizeof(expect), "Moon sets %s", t);
        check_str("moon rises and sets: headline", view.moon_headline, expect);

        /* Down all night. */
        make_moon(m0, cnt, n0 + 1200u, n_end, 0u, 0u);
        tonight_view_build(&fc, &night, &dew, 95.0f, &moon, &us, &lim, now, &view);
        check_str("moon down: headline", view.moon_headline, "No moon tonight");
        check_str("moon down: note", view.reading[TONIGHT_MOON].note, "Down all night");
        check("moon down: zone good", view.reading[TONIGHT_MOON].zone == TONIGHT_ZONE_GOOD);
        check("moon down: texts ok", view_text_ok(&view));

        /* Unknown illumination, empty Moon night. */
        tonight_view_build(&fc, &night, &dew, NAN, &moon, &us, &lim, now, &view);
        check("moon lit unknown", strcmp(view.reading[TONIGHT_MOON].value, "--") == 0 &&
              view.reading[TONIGHT_MOON].zone == TONIGHT_ZONE_NONE);
        moon.count = 0;
        tonight_view_build(&fc, &night, &dew, 95.0f, &moon, &us, &lim, now, &view);
        check("moon count 0: no data", strcmp(view.reading[TONIGHT_MOON].value, "--") == 0 &&
              view.moon[0] == TONIGHT_ZONE_NONE &&
              view.dark_start_utc == fc.hours[night.night_start].utc);
    }

    /* Night label: 09:00 MST on the day the night starts is TONIGHT; so is
     * after midnight inside the night. Demo night starts on the evening of
     * 2026-12-20 MST. */
    {
        const uint32_t morning = 1797638400u + 86400u + 16u * 3600u;   /* 2026-12-20T16:00Z, 09:00 MST */
        tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, morning, &view);
        check_str("label: morning of the night", view.night_label, "TONIGHT");
        const uint32_t late = fc.hours[night.night_start].utc + 8u * 3600u;
        tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, late, &view);
        check_str("label: after midnight", view.night_label, "TONIGHT");
        tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, morning - 86400u, &view);
        check_str("label: the day before", view.night_label, "SUNDAY");
    }

    /* 12 hour clock with metric units. */
    const tonight_units_t m12 = { .metric = true, .clock_24h = false };
    build(&m12, &lim, now);
    check("12h metric: headline under 32", strlen(view.headline) < 32 && view.headline[0]);
    check("12h metric: temperature in C", ends_with(view.reading[TONIGHT_TEMP].value, DEG "C"));
    check("12h metric: wind in km/h", ends_with(view.reading[TONIGHT_WIND].value, "km/h"));
    check("12h metric: texts ok", view_text_ok(&view));

    /* A clear night: the demo itself has no clear window. */
    for (int i = 0; i < fc.count; i++) {
        fc.hours[i].cloud = fc.hours[i].cloud_plan = fc.hours[i].cloud_min = fc.hours[i].cloud_max = 5.0f;
        for (int k = 0; k < ASTRO_MODELS; k++) fc.hours[i].models[k] = 5.0f;
    }
    astro_night_t clear;
    astro_analyze_night(&fc, LAT, LON, now, &clear);
    tonight_view_build(&fc, &clear, &dew, 62.0f, NULL, &m12, &lim, now, &view);
    {
        char a[16], b[16];
        tonight_format_hour(a, sizeof(a), fc.hours[clear.best_start].utc, &m12);
        tonight_format_hour(b, sizeof(b), fc.hours[clear.best_start + clear.best_count - 1].utc + 3600u, &m12);
        snprintf(expect, sizeof(expect), "Clear %s to %s", a, b);
    }
    check_str("clear 12h: headline", view.headline, expect);
    check_str("clear 12h: verdict", view.verdict_word, "GO");
    check("clear 12h: best window covers the night", view.best_first == 0 && view.best_count == view.night_hours);
    check_str("clear 12h: models agree", view.reading[TONIGHT_CLOUD].note, "Models agree");
    tonight_graph_build(&fc, &clear, &dew, TONIGHT_CLOUD, &m12, &lim, now, &graph);
    check_str("clear 12h: cloud graph headline", graph.headline, expect);
    check_str("clear 12h: cloud graph support", graph.support, "Astrospheric 5%, others up to 5%");
    check_str("clear 12h: cloud graph word", graph.now_word, "Usable");

    /* Half-hour zone, 12 hour clock: the widest real times ("11:30 PM"). */
    set_tz("IST-5:30");
    tonight_view_build(&fc, &clear, &dew, 62.0f, NULL, &m12, &lim, now, &view);
    check("half-hour zone: clear headline fits",
          strncmp(view.headline, "Clear ", 6) == 0 && strchr(view.headline, ':') && view_text_ok(&view));
    for (int i = clear.night_start; i < clear.night_start + clear.night_count; i++) {
        fc.hours[i].temp_c = -2.0f;
        fc.hours[i].dew_c = -3.5f;
    }
    astro_dew_t frosty;
    astro_analyze_dew(&fc, clear.night_start, clear.night_count, &frosty);
    tonight_graph_build(&fc, &clear, &frosty, TONIGHT_TEMP, &m12, &lim, now, &graph);
    check("half-hour zone: frost headline whole or short form",
          strncmp(graph.headline, "Frost likely", 12) == 0 && graph_text_ok(&graph));
    printf("    (frost headline: \"%s\")\n", graph.headline);
    set_tz("MST7MDT,M3.2.0,M11.1.0");
    fc = demo;

    /* I1: Astrospheric is the only cloud model. The parser then sets
     * cloud_min = cloud_max = cloud. */
    for (int i = 0; i < fc.count; i++) {
        for (int k = 0; k < ASTRO_MODELS; k++) fc.hours[i].models[k] = NAN;
        fc.hours[i].cloud_min = fc.hours[i].cloud_max = fc.hours[i].cloud;
    }
    build(&us, &lim, now);
    check_str("one model: no model note", view.reading[TONIGHT_CLOUD].note, "");
    tonight_graph_build(&fc, &night, &dew, TONIGHT_CLOUD, &us, &lim, now, &graph);
    bool no_band = true;
    for (int i = 0; i < graph.count; i++) no_band = no_band && isnan(graph.v2[i]) && isnan(graph.v3[i]);
    check("one model: no band", no_band);
    check("one model: support has no others",
          strncmp(graph.support, "Astrospheric ", 13) == 0 && strstr(graph.support, "others") == NULL);
    fc = demo;

    /* No night: night_start -1 alone, then with a zero count too. */
    astro_night_t none = night;
    none.night_start = -1;
    tonight_view_build(&fc, &none, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("night_start -1: not valid", !view.valid && view.night_hours == 0);
    tonight_graph_build(&fc, &none, &dew, TONIGHT_TEMP, &us, &lim, now, &graph);
    check("night_start -1: graph texts ok", graph_text_ok(&graph));
    none.night_count = 0;
    tonight_view_build(&fc, &none, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("no night: not valid", !view.valid);
    check("no night: no hours", view.night_hours == 0);
    tonight_graph_build(&fc, &none, &dew, TONIGHT_CLOUD, &us, &lim, now, &graph);
    check("no night: graph still built", graph.count == TONIGHT_GRAPH_HOURS && graph_text_ok(&graph));

    /* Missing cloud. */
    for (int i = 0; i < fc.count; i++) fc.hours[i].cloud = NAN;
    build(&us, &lim, now);
    bool all_none = true;
    for (int i = 0; i < view.night_hours; i++) all_none = all_none && view.cloud[i] == TONIGHT_ZONE_NONE;
    check("NAN cloud: cells have no zone", all_none);
    check_str("NAN cloud: reading", view.reading[TONIGHT_CLOUD].value, "--");
    check("NAN cloud: reading zone", view.reading[TONIGHT_CLOUD].zone == TONIGHT_ZONE_NONE);
    fc = demo;

    /* Missing averages. */
    astro_night_t gaps = night;
    gaps.seeing_avg = gaps.transparency_avg = gaps.wind_max_ms = gaps.temp_min_c = NAN;
    tonight_view_build(&fc, &gaps, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check_str("NAN: seeing", view.reading[TONIGHT_SEEING].value, "--");
    check_str("NAN: transparency", view.reading[TONIGHT_TRANSPARENCY].value, "--");
    check_str("NAN: wind", view.reading[TONIGHT_WIND].value, "--");
    check_str("NAN: temperature", view.reading[TONIGHT_TEMP].value, "--");
    check("NAN: zones none", view.reading[TONIGHT_SEEING].zone == TONIGHT_ZONE_NONE &&
          view.reading[TONIGHT_WIND].zone == TONIGHT_ZONE_NONE);
    check("NAN: texts ok", view_text_ok(&view));

    /* Long and short nights. */
    astro_night_t lng = night;
    lng.night_start = 2;
    lng.night_count = 20;
    lng.best_start = 10;
    lng.best_count = 12;
    tonight_view_build(&fc, &lng, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("20 h night: capped at 16", view.night_hours == TONIGHT_MAX_NIGHT_HOURS);
    check("20 h night: best clipped", view.best_first == 8 && view.best_count == 8);
    check("20 h night: whole window time kept",
          view.best_end_utc == fc.hours[21].utc + 3600u && view.dark_end_utc == fc.hours[21].utc + 3600u);
    lng.best_start = 19;
    lng.best_count = 3;
    tonight_view_build(&fc, &lng, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("20 h night: best past the cut", view.best_first == -1 && view.best_count == 0);
    astro_night_t shrt = night;
    shrt.night_count = 5;
    shrt.best_start = shrt.night_start + 1;
    shrt.best_count = 2;
    tonight_view_build(&fc, &shrt, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("5 h night", view.night_hours == 5 && view.best_first == 1 && view.best_count == 2);
    astro_night_t later = night;
    later.night_start = night.night_start + 48;
    later.night_count = 4;
    later.best_start = -1;
    later.best_count = 0;
    tonight_view_build(&fc, &later, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check("later night: weekday label", strcmp(view.night_label, "TONIGHT") != 0 &&
          isupper((unsigned char)view.night_label[0]));
    check_str("later night: no window", view.headline, "No clear window");

    /* Frost and dew notes. */
    const int s = night.night_start;
    for (int i = s; i < s + night.night_count; i++) { fc.hours[i].temp_c = -2.0f; fc.hours[i].dew_c = -3.5f; }
    astro_analyze_dew(&fc, s, night.night_count, &dew);
    tonight_format_hour(t, sizeof(t), fc.hours[s].utc, &us);
    const tonight_units_t compact = { .metric = false, .clock_24h = true, .compact = true };
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &compact, &lim, now, &view);
    snprintf(expect, sizeof(expect), "Frost %s", t);
    check_str("frost: compact note", view.reading[TONIGHT_TEMP].note, expect);
    check("frost: zone fair", view.reading[TONIGHT_TEMP].zone == TONIGHT_ZONE_FAIR);
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, now, &view);
    snprintf(expect, sizeof(expect), "Frost from %s", t);
    check_str("frost: long note", view.reading[TONIGHT_TEMP].note, expect);
    tonight_graph_build(&fc, &night, &dew, TONIGHT_TEMP, &compact, &lim, now, &graph);
    check_str("frost: graph word is always long", graph.now_word, expect);
    {
        /* A likely-frost hour is FAIR in all four places. */
        int k = -1;
        for (int i = 0; i < graph.count; i++) if (graph.utc[i] == fc.hours[s].utc) k = i;
        check("frost likely: FAIR in lane, graph lane, Low reading and graph now",
              dew.level == ASTRO_DEW_LIKELY && dew.frost && view.frost[0] == TONIGHT_ZONE_FAIR &&
              k >= 0 && graph.zone[k] == TONIGHT_ZONE_FAIR &&
              view.reading[TONIGHT_TEMP].zone == TONIGHT_ZONE_FAIR && graph.now_zone == TONIGHT_ZONE_FAIR);
    }
    for (int i = s; i < s + night.night_count; i++) { fc.hours[i].temp_c = 5.0f; fc.hours[i].dew_c = 3.5f; }
    astro_analyze_dew(&fc, s, night.night_count, &dew);
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &compact, &lim, now, &view);
    snprintf(expect, sizeof(expect), "Dew %s", t);
    check_str("dew: compact note", view.reading[TONIGHT_TEMP].note, expect);
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, now, &view);
    snprintf(expect, sizeof(expect), "Dew from %s", t);
    check_str("dew: long note", view.reading[TONIGHT_TEMP].note, expect);
    for (int i = s; i < s + night.night_count; i++) { fc.hours[i].temp_c = 5.0f; fc.hours[i].dew_c = -5.0f; }
    astro_analyze_dew(&fc, s, night.night_count, &dew);
    tonight_view_build(&fc, &night, &dew, 62.0f, NULL, &us, &lim, now, &view);
    check_str("dry: note", view.reading[TONIGHT_TEMP].note, "Dry");
    check("dry: zone good", view.reading[TONIGHT_TEMP].zone == TONIGHT_ZONE_GOOD);
    fc = demo;
    astro_analyze_dew(&fc, night.night_start, night.night_count, &dew);

    /* ---- Graphs ---- */
    static const float limits[TONIGHT_TEMP][2] = {
        { 30.0f, 70.0f }, { 1.5f, 3.0f }, { 15.0f, 22.0f }, { 16.0f, 25.0f },
    };
    for (int m = TONIGHT_CLOUD; m <= TONIGHT_TEMP; m++) {
        char label[64];
        tonight_graph_build(&fc, &night, &dew, (tonight_metric_t)m, &us, &lim, now, &graph);
        snprintf(label, sizeof(label), "graph %d: 48 hours", m);
        check(label, graph.count == TONIGHT_GRAPH_HOURS);
        snprintf(label, sizeof(label), "graph %d: now is the first hour", m);
        check(label, graph.now_index == 0);
        snprintf(label, sizeof(label), "graph %d: inverted only for transparency", m);
        check(label, graph.inverted == (m == TONIGHT_TRANSPARENCY));
        snprintf(label, sizeof(label), "graph %d: texts ok", m);
        check(label, graph_text_ok(&graph));
        snprintf(label, sizeof(label), "graph %d: axis", m);
        check(label, isfinite(graph.vmin) && isfinite(graph.vmax) && graph.vmax > graph.vmin);
        snprintf(label, sizeof(label), "graph %d: limits", m);
        if (m == TONIGHT_TEMP) {
            check(label, isnan(graph.limit[0]) && isnan(graph.limit[1]));
        } else {
            check(label, fabsf(graph.limit[0] - limits[m][0]) < 0.01f &&
                         fabsf(graph.limit[1] - limits[m][1]) < 0.01f);
        }
        bool inc = true;
        for (int i = 1; i < graph.count; i++) inc = inc && graph.utc[i] > graph.utc[i - 1];
        snprintf(label, sizeof(label), "graph %d: utc increasing", m);
        check(label, inc);
    }
    tonight_graph_build(&fc, &night, &dew, TONIGHT_CLOUD, &us, &lim, now, &graph);
    bool spread = true;
    int both = 0;
    for (int i = 0; i < graph.count; i++) {
        if (!isnan(graph.v2[i]) && !isnan(graph.v3[i])) {
            both++;
            spread = spread && graph.v3[i] >= graph.v2[i];
        }
    }
    check("cloud graph: spread high >= low", spread && both > 0);

    /* ---- Follow-up 3: band words, sides, frost span, headline colour ---- */
    {
        static const char *const bands[TONIGHT_TEMP + 1][3] = {
            { "Usable", "Partly", "Cloudy" }, { "Good", "Fair", "Poor" }, { "Good", "Fair", "Hazy" },
            { "Calm", "Caution", "Bad" }, { "", "", "" },
        };
        for (int m = TONIGHT_CLOUD; m <= TONIGHT_TEMP; m++) {
            char label[64];
            tonight_graph_build(&fc, &night, &dew, (tonight_metric_t)m, &us, &lim, now, &graph);
            snprintf(label, sizeof(label), "graph %d: band words", m);
            check(label, strcmp(graph.band_word[0], bands[m][0]) == 0 &&
                         strcmp(graph.band_word[1], bands[m][1]) == 0 &&
                         strcmp(graph.band_word[2], bands[m][2]) == 0);
            snprintf(label, sizeof(label), "graph %d: higher_better only for seeing", m);
            check(label, graph.higher_better == (m == TONIGHT_SEEING));
            if (m != TONIGHT_TEMP) {
                snprintf(label, sizeof(label), "graph %d: no frost span", m);
                check(label, graph.frost_start_utc == 0 && graph.frost_end_utc == 0 && graph.frost_label[0] == '\0');
            }
        }

        /* Headline colour per metric on the demo. */
        tonight_graph_build(&fc, &night, &dew, TONIGHT_CLOUD, &us, &lim, now, &graph);
        check("headline zone: cloud",
              graph.headline_zone == (night.confidence == ASTRO_CONFIDENCE_LOW ? TONIGHT_ZONE_FAIR
                                      : night.best_count > 0 ? TONIGHT_ZONE_GOOD : TONIGHT_ZONE_POOR));
        tonight_graph_build(&fc, &night, &dew, TONIGHT_SEEING, &us, &lim, now, &graph);
        check("headline zone: seeing", graph.headline_zone == tonight_zone_seeing(&lim, night.seeing_avg));
        tonight_graph_build(&fc, &night, &dew, TONIGHT_TRANSPARENCY, &us, &lim, now, &graph);
        check("headline zone: transparency",
              graph.headline_zone == tonight_zone_transp(&lim, night.transparency_avg));
        tonight_graph_build(&fc, &night, &dew, TONIGHT_WIND, &us, &lim, now, &graph);
        float wmax = NAN;
        for (int i = night.night_start; i < night.night_start + night.night_count; i++) wmax = fmaxf(wmax, fc.hours[i].wind_ms);
        check("headline zone: wind", graph.headline_zone == tonight_zone_wind_mph(&lim, wmax * 2.23694f));
        check("headline zone: wind word matches",
              strcmp(graph.headline + 6, graph.band_word[graph.headline_zone - TONIGHT_ZONE_GOOD]) == 0);
        tonight_graph_build(&fc, &night, &dew, TONIGHT_TEMP, &us, &lim, now, &graph);
        check("headline zone: temperature",
              graph.headline_zone == (dew.level == ASTRO_DEW_HEAVY ? TONIGHT_ZONE_POOR
                                      : dew.level == ASTRO_DEW_LIKELY ? TONIGHT_ZONE_FAIR
                                      : dew.level == ASTRO_DEW_NONE ? TONIGHT_ZONE_GOOD : TONIGHT_ZONE_NONE));
        printf("    (demo dew level %d, headline \"%s\", label \"%s\")\n", dew.level, graph.headline, graph.frost_label);

        /* Frost span: the demo, then a forced frost night, 24 and 12 hour. */
        const tonight_units_t h12 = { .clock_24h = false };
        for (int pass = 0; pass < 2; pass++) {
            astro_dew_t d = dew;
            if (pass == 1) {
                for (int i = night.night_start + 2; i < night.night_start + 6; i++) {
                    fc.hours[i].temp_c = -2.0f;
                    fc.hours[i].dew_c = -3.5f;
                }
                astro_analyze_dew(&fc, night.night_start, night.night_count, &d);
            }
            for (int clock = 0; clock < 2; clock++) {
                const tonight_units_t *uu = clock ? &h12 : &us;
                char label[64], a[16], b[16];
                tonight_graph_build(&fc, &night, &d, TONIGHT_TEMP, uu, &lim, now, &graph);
                if (d.level < ASTRO_DEW_LIKELY) {
                    snprintf(label, sizeof(label), "frost span %d/%d: none on a dry night", pass, clock);
                    check(label, graph.frost_start_utc == 0 && graph.frost_end_utc == 0 && graph.frost_label[0] == '\0');
                    continue;
                }
                snprintf(label, sizeof(label), "frost span %d/%d: the headline's hours", pass, clock);
                check(label, graph.frost_start_utc == fc.hours[d.start].utc &&
                             graph.frost_end_utc == fc.hours[d.start + d.count - 1].utc + 3600u);
                tonight_format_hour(a, sizeof(a), graph.frost_start_utc, uu);
                tonight_format_hour(b, sizeof(b), graph.frost_end_utc, uu);
                snprintf(expect, sizeof(expect), "%s %s to %s", d.frost ? "Frost" : "Dew", a, b);
                snprintf(label, sizeof(label), "frost span %d/%d: label", pass, clock);
                check_str(label, graph.frost_label, expect);
                snprintf(expect, sizeof(expect), "%s to %s", a, b);
                snprintf(label, sizeof(label), "frost span %d/%d: same times as the headline", pass, clock);
                check(label, ends_with(graph.headline, expect));
            }
            fc = demo;
        }

        /* A dry night. */
        for (int i = 0; i < fc.count; i++) { fc.hours[i].temp_c = 10.0f; fc.hours[i].dew_c = 0.0f; }
        astro_dew_t dry;
        astro_analyze_dew(&fc, night.night_start, night.night_count, &dry);
        tonight_graph_build(&fc, &night, &dry, TONIGHT_TEMP, &us, &lim, now, &graph);
        check("dry night: no frost span", graph.frost_start_utc == 0 && graph.frost_end_utc == 0 &&
              graph.frost_label[0] == '\0');
        check("dry night: headline zone good", graph.headline_zone == TONIGHT_ZONE_GOOD);
        fc = demo;
        tonight_graph_build(&fc, &night, &dew, TONIGHT_CLOUD, &us, &lim, now, &graph);   /* for the checks below */
    }
    check("cloud graph: axis 0..100", graph.vmin == 0.0f && graph.vmax == 100.0f);
    check("cloud graph: zone follows v", graph.zone[0] == tonight_zone_cloud(&lim, graph.v[0]));
    tonight_graph_build(&fc, &night, &dew, TONIGHT_SEEING, &us, &lim, now, &graph);
    check("seeing graph: value form", ends_with(graph.now_value, " of 5") && graph.now_value[1] == '.');
    tonight_graph_build(&fc, &night, &dew, TONIGHT_TRANSPARENCY, &us, &lim, now, &graph);
    check("transparency graph: axis 0..35", graph.vmin == 0.0f && graph.vmax == 35.0f);
    tonight_graph_build(&fc, &night, &dew, TONIGHT_WIND, &us, &lim, now, &graph);
    check("wind graph: axis 0..30 mph", graph.vmin == 0.0f && graph.vmax == 30.0f);
    check("wind graph: spec words", (strcmp(graph.headline, "Wind: Calm") == 0 ||
          strcmp(graph.headline, "Wind: Caution") == 0 || strcmp(graph.headline, "Wind: Bad") == 0) &&
          (strcmp(graph.now_word, "Calm") == 0 || strcmp(graph.now_word, "Caution") == 0 ||
           strcmp(graph.now_word, "Bad") == 0));
    tonight_graph_build(&fc, &night, &dew, TONIGHT_WIND, &m12, &lim, now, &graph);
    check("wind graph: axis 0..50 km/h", graph.vmax == 50.0f);
    check("wind graph: limits in km/h", fabsf(graph.limit[0] - 16.0f * 1.609344f) < 0.05f &&
          fabsf(graph.limit[1] - 25.0f * 1.609344f) < 0.05f);
    check("wind graph: km/h value", ends_with(graph.now_value, "km/h"));
    tonight_graph_build(&fc, &night, &dew, TONIGHT_TEMP, &us, &lim, now, &graph);
    float lo = INFINITY, hi = -INFINITY;
    for (int i = 0; i < graph.count; i++) {
        if (!isnan(graph.v[i])) { lo = fminf(lo, graph.v[i]); hi = fmaxf(hi, graph.v[i]); }
        if (!isnan(graph.v2[i])) { lo = fminf(lo, graph.v2[i]); hi = fmaxf(hi, graph.v2[i]); }
    }
    check("temp graph: axis rounded outward to 10",
          graph.vmin <= lo && graph.vmax >= hi && fmodf(graph.vmin, 10.0f) == 0.0f &&
          fmodf(graph.vmax, 10.0f) == 0.0f);
    check("temp graph: dew point series", !isnan(graph.v2[0]) && isnan(graph.v3[0]));
    check("temp graph: F", ends_with(graph.now_value, DEG "F"));

    /* Changed limits reach the graph. */
    tonight_graph_build(&fc, &night, &dew, TONIGHT_CLOUD, &us, &strict, now, &graph);
    check("strict limits: graph", graph.limit[0] == 1.0f && graph.limit[1] == 2.0f);

    /* Now before the series: every hour shown, no now marker. */
    tonight_graph_build(&fc, &night, &dew, TONIGHT_SEEING, &us, &lim, fc.hours[0].utc - 7200u, &graph);
    check("early now: no marker", graph.now_index == -1 && graph.utc[0] == fc.hours[0].utc);
    check_str("early now: value", graph.now_value, "--");

    /* All values missing. */
    for (int i = 0; i < fc.count; i++) fc.hours[i].temp_c = fc.hours[i].dew_c = NAN;
    tonight_graph_build(&fc, &night, &dew, TONIGHT_TEMP, &us, &lim, now, &graph);
    check("NAN temp graph: axis finite", isfinite(graph.vmin) && isfinite(graph.vmax) && graph.vmax > graph.vmin);
    check_str("NAN temp graph: value", graph.now_value, "--");
    check("NAN temp graph: texts ok", graph_text_ok(&graph));
    fc = demo;

    /* ---- Twenty hour axis ---- */
    {
        static tonight_axis_t axis;
        const uint32_t start = tonight_axis_start(&fc, &night);
        check("axis: start on a whole hour", start != 0 && start % 3600u == 0);
        const uint32_t axis_end = start + TONIGHT_AXIS_HOURS * 3600u;
        bool inside = night.night_count > 0;
        for (int i = night.night_start; i < night.night_start + night.night_count; i++) {
            inside = inside && fc.hours[i].utc >= start && fc.hours[i].utc + 3600u <= axis_end;
        }
        check("axis: every night hour inside the axis", inside);

        astro_night_t odd = night;
        odd.night_start = 2;
        odd.night_count = 20;
        check("axis: 20 h night starts at the first night hour",
              tonight_axis_start(&fc, &odd) == fc.hours[2].utc);
        odd.night_count = 18;
        check("axis: 18 h night starts at the first night hour",
              tonight_axis_start(&fc, &odd) == fc.hours[2].utc);
        odd.night_count = 17;
        check("axis: 17 h night starts an hour before it",
              tonight_axis_start(&fc, &odd) == fc.hours[2].utc - 3600u);
        odd.night_start = -1;
        check("axis: no night, no start", tonight_axis_start(&fc, &odd) == 0);

        build(&us, &lim, now);
        axis.start_utc = start;
        tonight_axis_lanes(&fc, &lim, &axis);
        bool same = view.night_hours > 0;
        for (int i = 0; i < view.night_hours; i++) {
            const uint32_t k = (view.hour_utc[i] - start) / 3600u;
            same = same && k < TONIGHT_AXIS_HOURS && axis.lane[0][k] == view.cloud[i] &&
                   axis.lane[1][k] == view.seeing[i] && axis.lane[2][k] == view.transp[i] &&
                   axis.lane[3][k] == view.wind[i] && axis.lane[4][k] == view.frost[i];
        }
        check("axis: lanes equal the view's lanes on the shared night hours", same);

        /* The first 4 forecast hours removed: every index moves, no time does. */
        static tonight_axis_t cut;
        memmove(&fc.hours[0], &fc.hours[4], (size_t)(fc.count - 4) * sizeof(fc.hours[0]));
        fc.count -= 4;
        cut.start_utc = start;
        tonight_axis_lanes(&fc, &lim, &cut);
        bool none = true, kept = true;
        int before = 0;
        for (int k = 0; k < TONIGHT_AXIS_HOURS; k++) {
            const bool early = start + (uint32_t)k * 3600u < fc.hours[0].utc;
            before += early;
            for (int l = 0; l < TONIGHT_AXIS_LANES; l++) {
                if (early) none = none && cut.lane[l][k] == TONIGHT_ZONE_NONE;
                else       kept = kept && cut.lane[l][k] == axis.lane[l][k];
            }
        }
        check("axis: hours before the first forecast hour are NONE", before > 0 && none);
        check("axis: the other hours keep their place", kept);
        fc = demo;

        fc.hours[night.night_start].cloud = NAN;
        const uint32_t gap = (fc.hours[night.night_start].utc - start) / 3600u;
        tonight_axis_lanes(&fc, &lim, &axis);       /* over the earlier result */
        check("axis: a NAN cloud hour is NONE", axis.lane[0][gap] == TONIGHT_ZONE_NONE &&
              axis.lane[1][gap] == view.seeing[0]);
        fc = demo;

        tonight_axis_sky(start, LAT, LON, &axis);
        check("axis sky: start kept, lanes untouched", axis.start_utc == start &&
              axis.lane[1][gap] == view.seeing[0]);
        check("axis sky: sun below -18 at the middle sample, above the horizon at the last",
              axis.sun_alt[TONIGHT_AXIS_SAMPLES / 2] < -18.0f &&
              axis.sun_alt[TONIGHT_AXIS_SAMPLES - 1] > 0.0f);
        bool alt = true;
        for (int i = 0; i < TONIGHT_AXIS_SAMPLES; i += 60) {
            const float want = moon_altitude_deg((time_t)(start + (uint32_t)i * 600u),
                                                 (double)LAT, (double)LON);
            alt = alt && fabsf(axis.moon_alt[i] - want) < 0.001f;
        }
        check("axis sky: moon altitude equals moon_altitude_deg() at samples 0, 60 and 120", alt);
    }

    printf("\n%s (%d failures)\n", fails == 0 ? "ALL PASSED" : "FAILED", fails);
    return fails == 0 ? 0 : 1;
}
