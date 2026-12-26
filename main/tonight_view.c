/* tonight_view.c - see tonight_view.h. */

#include "tonight_view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "moon_ephemeris.h"
#include "sun_pos.h"

#define MPH_PER_MS    2.23694f
#define KMH_PER_MS    3.6f
#define KMH_PER_MPH   1.609344f
#define DEGREE        "\xC2\xB0"

/* ---- Small helpers ----------------------------------------------------- */

/* Copy @p src only when it fits whole; false leaves @p dst untouched. */
static bool put(char *dst, size_t size, const char *src)
{
    const size_t n = strlen(src);
    if (n >= size) {
        return false;
    }
    memcpy(dst, src, n + 1);
    return true;
}

/* Rounded and clamped, so a printed number has a known width. Not for NAN. */
static int iround(float v, int lo, int hi)
{
    const float r = roundf(v);
    return r < (float)lo ? lo : r > (float)hi ? hi : (int)r;
}

/* Copy a scratch text into a caller-sized buffer whole, or leave it empty.
 * Every printf goes into a scratch buffer first: the device compiler cannot
 * prove the width of a number printed straight into a small field. */
static void put_or_empty(char *dst, size_t size, const char *src)
{
    if (!put(dst, size, src) && size > 0) {
        dst[0] = '\0';
    }
}

static struct tm local_tm(uint32_t utc)
{
    const time_t t = (time_t)utc;
    struct tm tm;
    localtime_r(&t, &tm);
    return tm;
}

void tonight_format_hour(char *out, size_t size, uint32_t utc, const tonight_units_t *units)
{
    char text[32];
    const struct tm tm = local_tm(utc + 30u);       /* to the nearest minute */
    const int h = tm.tm_hour < 0 ? 0 : tm.tm_hour > 23 ? 23 : tm.tm_hour;
    const int m = tm.tm_min < 0 ? 0 : tm.tm_min > 59 ? 59 : tm.tm_min;
    if (units->clock_24h) {
        snprintf(text, sizeof(text), "%02d:%02d", h, m);
    } else if (m == 0) {
        snprintf(text, sizeof(text), "%d %s", h % 12 == 0 ? 12 : h % 12, h < 12 ? "AM" : "PM");
    } else {
        snprintf(text, sizeof(text), "%d:%02d %s", h % 12 == 0 ? 12 : h % 12, m, h < 12 ? "AM" : "PM");
    }
    put_or_empty(out, size, text);
}

void tonight_format_age(char *out, size_t size, uint32_t fetched_utc, uint32_t now_utc)
{
    char text[48];
    const unsigned long min = now_utc > fetched_utc ? (unsigned long)(now_utc - fetched_utc) / 60u : 0u;
    if (min < 2u) {
        snprintf(text, sizeof(text), "Updated just now");
    } else if (min < 120u) {
        snprintf(text, sizeof(text), "Updated %lu min ago", min);
    } else {
        snprintf(text, sizeof(text), "Updated %lu h ago", min / 60u);
    }
    put_or_empty(out, size, text);
}

/* Did any cloud model besides Astrospheric's report this hour? Without one the
 * parser sets cloud_min = cloud_max = cloud, which is no spread at all. */
static bool has_models(const astro_hour_t *h)
{
    for (int k = 0; k < ASTRO_MODELS; k++) {
        if (!isnan(h->models[k])) {
            return true;
        }
    }
    return false;
}

static bool night_ok(const astro_forecast_t *fc, const astro_night_t *n)
{
    return n->night_start >= 0 && n->night_count > 0 && n->night_start + n->night_count <= fc->count;
}

/* The hours the analysis averaged over: the best run, else the whole night. */
static void analysis_span(const astro_forecast_t *fc, const astro_night_t *n, int *start, int *count)
{
    if (n->best_count > 0 && n->best_start >= 0 && n->best_start + n->best_count <= fc->count) {
        *start = n->best_start;
        *count = n->best_count;
    } else {
        *start = n->night_start;
        *count = n->night_count;
    }
}

static float hour_raw(const astro_hour_t *h, tonight_metric_t metric)
{
    switch (metric) {
    case TONIGHT_CLOUD:        return h->cloud;
    case TONIGHT_SEEING:       return h->seeing;
    case TONIGHT_TRANSPARENCY: return h->transparency;
    case TONIGHT_WIND:         return h->wind_ms;
    default:                   return h->temp_c;
    }
}

/* Night hour with the highest (@p sign 1) or lowest (-1) value; -1 when none. */
static int night_extreme(const astro_forecast_t *fc, const astro_night_t *n, tonight_metric_t metric,
                         float sign)
{
    int best = -1;
    for (int i = n->night_start; i < n->night_start + n->night_count; i++) {
        const float v = hour_raw(&fc->hours[i], metric);
        if (!isnan(v) && (best < 0 || (v - hour_raw(&fc->hours[best], metric)) * sign > 0.0f)) {
            best = i;
        }
    }
    return best;
}

/* "19:00 to 05:00". */
static void span_text(char *out, size_t size, uint32_t from, uint32_t to, const tonight_units_t *u)
{
    char a[16], b[16];
    tonight_format_hour(a, sizeof(a), from, u);
    tonight_format_hour(b, sizeof(b), to, u);
    snprintf(out, size, "%s to %s", a, b);
}

/* ---- Words ------------------------------------------------------------- */

static const char *zone_word(tonight_metric_t metric, tonight_zone_t z)
{
    static const char *const words[TONIGHT_TEMP][3] = {
        { "Usable", "Partly", "Cloudy" },
        { "Good", "Fair", "Poor" },
        { "Good", "Fair", "Hazy" },
        { "Calm", "Caution", "Bad" },
    };
    if (z == TONIGHT_ZONE_NONE || metric >= TONIGHT_TEMP) {
        return "--";
    }
    return words[metric][z - TONIGHT_ZONE_GOOD];
}

static tonight_zone_t dew_zone(astro_dew_level_t level)
{
    return level == ASTRO_DEW_HEAVY  ? TONIGHT_ZONE_POOR
         : level == ASTRO_DEW_LIKELY ? TONIGHT_ZONE_FAIR
         : level == ASTRO_DEW_NONE   ? TONIGHT_ZONE_GOOD : TONIGHT_ZONE_NONE;
}

/* "Frost from 21:00" (compact: "Frost 21:00"), "Dew from 21:00", "Dry". */
static void dew_note(char *dst, size_t size, const astro_forecast_t *fc, const astro_dew_t *dew,
                     const tonight_units_t *u, bool compact)
{
    char t[16], text[64];
    dst[0] = '\0';
    if (dew->level >= ASTRO_DEW_LIKELY && dew->start >= 0 && dew->start < fc->count) {
        const char *word = dew->frost ? "Frost" : "Dew";
        tonight_format_hour(t, sizeof(t), fc->hours[dew->start].utc, u);
        snprintf(text, sizeof(text), compact ? "%s %s" : "%s from %s", word, t);
        if (!put(dst, size, text)) {
            put(dst, size, word);
        }
    } else if (dew->level == ASTRO_DEW_NONE) {
        put(dst, size, "Dry");
    }
}

static void format_tenths(char *out, size_t size, float v, const char *suffix)
{
    const int t = iround(v * 10.0f, 0, 99);
    char text[40];
    /* Via a scratch buffer: the device compiler cannot prove the width in out. */
    snprintf(text, sizeof(text), "%d.%d%s", t / 10, t % 10, suffix);
    if (!put(out, size, text)) {
        out[0] = '\0';
    }
}

static float speed(float ms, bool metric)
{
    return ms * (metric ? KMH_PER_MS : MPH_PER_MS);
}

static float temp(float c, bool metric)
{
    return metric ? c : c * 1.8f + 32.0f;
}

/* ---- Main view --------------------------------------------------------- */

static void set_reading(tonight_reading_t *r, const char *label, const char *value, const char *note,
                        tonight_zone_t zone)
{
    put(r->label, sizeof(r->label), label);
    put(r->value, sizeof(r->value), value);
    put(r->note, sizeof(r->note), note);     /* dropped when it would not fit */
    r->zone = zone;
}

static void build_readings(tonight_view_t *out, const astro_forecast_t *fc, const astro_night_t *n,
                           const astro_dew_t *dew, const tonight_units_t *u, const tonight_limits_t *lim)
{
    char v[64], note[64];
    int start, count;
    analysis_span(fc, n, &start, &count);

    /* Cloud: Astrospheric's own value, the same one the hour cells use. */
    float sum = 0.0f, lo = NAN, hi = NAN;
    int used = 0;
    for (int i = start; i < start + count; i++) {
        const astro_hour_t *h = &fc->hours[i];
        if (!isnan(h->cloud)) {
            sum += h->cloud;
            used++;
        }
        if (has_models(h)) {
            lo = fminf(lo, h->cloud_min);   /* these skip NAN */
            hi = fmaxf(hi, h->cloud_max);
        }
    }
    const float cloud = used > 0 ? sum / (float)used : NAN;
    note[0] = '\0';
    if (!isnan(lo) && !isnan(hi)) {
        const int a = iround(lo, 0, 100), b = iround(hi, 0, 100);
        if (a == b) {
            snprintf(note, sizeof(note), "Models agree");
        } else {
            snprintf(note, sizeof(note), "Models %d to %d", a, b);
        }
    }
    if (isnan(cloud)) {
        set_reading(&out->reading[TONIGHT_CLOUD], "Cloud", "--", note, TONIGHT_ZONE_NONE);
    } else {
        snprintf(v, sizeof(v), "%d%%", iround(cloud, 0, 100));
        set_reading(&out->reading[TONIGHT_CLOUD], "Cloud", v, note, tonight_zone_cloud(lim, cloud));
    }

    tonight_zone_t z = tonight_zone_seeing(lim, n->seeing_avg);
    if (isnan(n->seeing_avg)) {
        snprintf(v, sizeof(v), "--");
    } else {
        format_tenths(v, sizeof(v), n->seeing_avg, "/5");
    }
    set_reading(&out->reading[TONIGHT_SEEING], "Seeing", v,
                z == TONIGHT_ZONE_NONE ? "" : zone_word(TONIGHT_SEEING, z), z);

    z = tonight_zone_transp(lim, n->transparency_avg);
    if (isnan(n->transparency_avg)) {
        snprintf(v, sizeof(v), "--");
    } else {
        snprintf(v, sizeof(v), "%d", iround(n->transparency_avg, 0, 99));
    }
    set_reading(&out->reading[TONIGHT_TRANSPARENCY], "Transparency", v,
                z == TONIGHT_ZONE_NONE ? "" : zone_word(TONIGHT_TRANSPARENCY, z), z);

    z = tonight_zone_wind_mph(lim, n->wind_max_ms * MPH_PER_MS);
    if (isnan(n->wind_max_ms)) {
        snprintf(v, sizeof(v), "--");
    } else {
        snprintf(v, sizeof(v), "%d %s", iround(speed(n->wind_max_ms, u->metric), 0, 999),
                 u->metric ? "km/h" : "mph");
    }
    set_reading(&out->reading[TONIGHT_WIND], "Wind", v,
                z == TONIGHT_ZONE_NONE ? "" : zone_word(TONIGHT_WIND, z), z);

    if (isnan(n->temp_min_c)) {
        snprintf(v, sizeof(v), "--");
    } else {
        snprintf(v, sizeof(v), "%d" DEGREE "%s", iround(temp(n->temp_min_c, u->metric), -99, 199),
                 u->metric ? "C" : "F");
    }
    dew_note(note, sizeof(note), fc, dew, u, u->compact);
    set_reading(&out->reading[TONIGHT_TEMP], "Low", v, note, dew_zone(dew->level));
}

/* Moon reading, headline, hourly lane, darkness and moonless span. */
static void build_moon(tonight_view_t *out, const astro_night_t *n, float moon_lit_pct,
                       const moon_night_t *moon, const tonight_units_t *u)
{
    char note[64], head[64], t[16];
    if (!moon || moon->count <= 0 || moon->count > MOON_NIGHT_MAX) {
        set_reading(&out->reading[TONIGHT_MOON], "Moon", "--", "", TONIGHT_ZONE_NONE);
        return;                 /* lanes stay NONE, darkness stays to the hour */
    }
    const float dark = tonight_dark_deg(n);

    /* Darkness to the sample, and how much of it has the Moon up. */
    int first = -1, last = -1, dark_n = 0, up_n = 0;
    for (int i = 0; i < moon->count; i++) {
        if (moon->sun[i] < dark) {
            first = first < 0 ? i : first;
            last = i;
            dark_n++;
            up_n += moon->alt[i] > 0.0f;
        }
    }
    if (first >= 0) {
        out->dark_start_utc = moon->start + (uint32_t)first * MOON_NIGHT_STEP_S;
        out->dark_end_utc = moon->start + (uint32_t)last * MOON_NIGHT_STEP_S;
    }
    out->moonless_start_utc = moon->free_start;
    out->moonless_end_utc = moon->free_end;

    /* Moon at the middle of each night hour. */
    for (int i = 0; i < out->night_hours; i++) {
        const long long d = (long long)out->hour_utc[i] + 1800 - (long long)moon->start;
        const long long k = (d + MOON_NIGHT_STEP_S / 2) / MOON_NIGHT_STEP_S;
        if (d >= 0 && k < moon->count) {
            out->moon[i] = moon->alt[k] > 0.0f ? TONIGHT_ZONE_POOR : TONIGHT_ZONE_GOOD;
        }
    }

    /* Words: up at dusk, rising later, or down all night. */
    if (moon->up_at_start && moon->set == 0) {
        snprintf(note, sizeof(note), "Up all night");
        snprintf(head, sizeof(head), "Moon up all night");
    } else if (moon->up_at_start) {
        tonight_format_hour(t, sizeof(t), moon->set, u);
        snprintf(note, sizeof(note), "Sets %s", t);
        snprintf(head, sizeof(head), "Moon up until %s", t);
    } else if (moon->rise != 0) {
        tonight_format_hour(t, sizeof(t), moon->rise, u);
        snprintf(note, sizeof(note), "Rises %s", t);
        if (moon->set > moon->rise) {
            tonight_format_hour(t, sizeof(t), moon->set, u);
            snprintf(head, sizeof(head), "Moon sets %s", t);
        } else {
            snprintf(head, sizeof(head), "Moon rises %s", t);
        }
    } else {
        snprintf(note, sizeof(note), "Down all night");
        snprintf(head, sizeof(head), "No moon tonight");
    }
    put(out->moon_headline, sizeof(out->moon_headline), head);

    if (isnan(moon_lit_pct)) {
        set_reading(&out->reading[TONIGHT_MOON], "Moon", "--", note, TONIGHT_ZONE_NONE);
        return;
    }
    /* ponytail: light share = illumination times the dark time the Moon is up;
     * fixed cuts at 0.15 and 0.5, a setting if owners want to tune it. */
    const int lit = iround(moon_lit_pct, 0, 100);
    const float share = dark_n > 0 ? (float)lit / 100.0f * (float)up_n / (float)dark_n : 0.0f;
    const tonight_zone_t z = up_n == 0 || share < 0.15f ? TONIGHT_ZONE_GOOD
                           : share < 0.5f ? TONIGHT_ZONE_FAIR : TONIGHT_ZONE_POOR;
    snprintf(head, sizeof(head), "%d%%", lit);
    set_reading(&out->reading[TONIGHT_MOON], "Moon", head, note, z);
}

void tonight_view_build(const astro_forecast_t *fc, const astro_night_t *night, const astro_dew_t *dew,
                        float moon_lit_pct, const moon_night_t *moon,
                        const tonight_units_t *units, const tonight_limits_t *lim,
                        uint32_t now_utc, tonight_view_t *out)
{
    static const char *const days[7] = {
        "SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY"
    };
    char text[64];

    memset(out, 0, sizeof(*out));
    out->best_first = -1;
    out->verdict = night->verdict;
    if (!night_ok(fc, night)) {
        return;
    }
    out->valid = true;
    out->twilight_only = night->twilight_only;

    put(out->verdict_word, sizeof(out->verdict_word),
        night->verdict == ASTRO_VERDICT_GO ? "GO" : night->verdict == ASTRO_VERDICT_NO_GO ? "NO GO" : "MAYBE");
    put(out->confidence, sizeof(out->confidence),
        night->confidence == ASTRO_CONFIDENCE_HIGH   ? "High confidence"
      : night->confidence == ASTRO_CONFIDENCE_MEDIUM ? "Medium confidence" : "Low confidence");

    /* A night belongs to the date of its evening (its start, 12 hours back, so
     * a night that only gets dark after midnight still counts as the evening
     * before). It is TONIGHT unless that evening is after today's date. */
    const uint32_t first = fc->hours[night->night_start].utc;
    const struct tm eve = local_tm(first > 43200u ? first - 43200u : 0u);
    const struct tm today = local_tm(now_utc);
    const bool later = eve.tm_year != today.tm_year ? eve.tm_year > today.tm_year
                                                    : eve.tm_yday > today.tm_yday;
    put(out->night_label, sizeof(out->night_label),
        later && eve.tm_wday >= 0 && eve.tm_wday < 7 ? days[eve.tm_wday] : "TONIGHT");

    const int last = night->night_start + night->night_count - 1;
    out->dark_start_utc = first;
    out->dark_end_utc = fc->hours[last].utc + 3600u;

    out->night_hours = night->night_count < TONIGHT_MAX_NIGHT_HOURS ? night->night_count
                                                                    : TONIGHT_MAX_NIGHT_HOURS;
    for (int i = 0; i < out->night_hours; i++) {
        const astro_hour_t *hr = &fc->hours[night->night_start + i];
        out->hour_utc[i] = hr->utc;
        out->cloud[i] = tonight_zone_cloud(lim, hr->cloud);
        out->seeing[i] = tonight_zone_seeing(lim, hr->seeing);
        out->transp[i] = tonight_zone_transp(lim, hr->transparency);
        out->wind[i] = tonight_zone_wind_mph(lim, hr->wind_ms * MPH_PER_MS);
        out->frost[i] = dew_zone(astro_dew_level(hr));  /* one grading everywhere */
    }

    const bool best = night->best_count > 0 && night->best_start >= night->night_start &&
                      night->best_start + night->best_count <= night->night_start + night->night_count;
    if (best) {
        out->best_start_utc = fc->hours[night->best_start].utc;
        out->best_end_utc = fc->hours[night->best_start + night->best_count - 1].utc + 3600u;
        const int b = night->best_start - night->night_start;
        if (b < out->night_hours) {
            out->best_first = b;
            out->best_count = night->best_count < out->night_hours - b ? night->best_count
                                                                       : out->night_hours - b;
        }
        char span[48];
        span_text(span, sizeof(span), out->best_start_utc, out->best_end_utc, units);
        snprintf(text, sizeof(text), "Clear %s", span);
        if (!put(out->headline, sizeof(out->headline), text)) {
            put(out->headline, sizeof(out->headline), "Clear window");
        }
    } else {
        put(out->headline, sizeof(out->headline), "No clear window");
    }

    build_readings(out, fc, night, dew, units, lim);
    build_moon(out, night, moon_lit_pct, moon, units);

    /* Darkness bar label, whole or not at all. */
    if (out->dark_start_utc != 0 && out->dark_end_utc != 0) {
        char span[48];
        span_text(span, sizeof(span), out->dark_start_utc, out->dark_end_utc, units);
        snprintf(text, sizeof(text), "Dark %s", span);
        put(out->dark_label, sizeof(out->dark_label), text);
    }

    /* Beside the confidence words: the confidence rule that also gives the
     * "Models disagree tonight" headline; nothing when no other model reported. */
    int start, count;
    bool models = false;
    analysis_span(fc, night, &start, &count);
    for (int i = start; i < start + count && !models; i++) {
        models = has_models(&fc->hours[i]);
    }
    if (models) {
        put(out->models, sizeof(out->models),
            night->confidence == ASTRO_CONFIDENCE_LOW ? "Models disagree" : "Models agree");
    }
}

/* ---- Twenty hour axis -------------------------------------------------- */

#define AXIS_STEP_S   ((uint32_t)TONIGHT_AXIS_HOURS * 3600u / (TONIGHT_AXIS_SAMPLES - 1u))
#define AXIS_LEAD_S   (9u * 3600u)      /* from the axis start to mid-night */

uint32_t tonight_axis_start(const astro_forecast_t *fc, const astro_night_t *night)
{
    if (!night_ok(fc, night)) {
        return 0;
    }
    const uint32_t first = fc->hours[night->night_start].utc;
    const uint32_t end = fc->hours[night->night_start + night->night_count - 1].utc + 3600u;
    uint32_t start = first;
    if (end - first <= 2u * AXIS_LEAD_S) {
        start = first + (end - first) / 2u - AXIS_LEAD_S;
    }
    return start - start % 3600u;
}

void tonight_axis_sky(uint32_t start_utc, float lat, float lon, tonight_axis_t *out)
{
    out->start_utc = start_utc;
    for (uint32_t i = 0; i < TONIGHT_AXIS_SAMPLES; i++) {
        const uint32_t t = start_utc + i * AXIS_STEP_S;
        out->moon_alt[i] = moon_altitude_deg((time_t)t, (double)lat, (double)lon);
        out->sun_alt[i] = sun_elevation_deg(lat, lon, t);
    }
}

void tonight_axis_lanes(const astro_forecast_t *fc, const tonight_limits_t *lim, tonight_axis_t *out)
{
    memset(out->lane, 0, sizeof(out->lane));        /* TONIGHT_ZONE_NONE */
    for (int i = 0; i < fc->count; i++) {
        const astro_hour_t *h = &fc->hours[i];
        if (h->utc < out->start_utc) {
            continue;
        }
        const uint32_t k = (h->utc - out->start_utc) / 3600u;
        if (k >= TONIGHT_AXIS_HOURS) {
            break;                                  /* utc only goes up */
        }
        out->lane[0][k] = tonight_zone_cloud(lim, h->cloud);
        out->lane[1][k] = tonight_zone_seeing(lim, h->seeing);
        out->lane[2][k] = tonight_zone_transp(lim, h->transparency);
        out->lane[3][k] = tonight_zone_wind_mph(lim, h->wind_ms * MPH_PER_MS);
        out->lane[4][k] = dew_zone(astro_dew_level(h));
    }
}

/* ---- Graphs ------------------------------------------------------------ */

static void graph_headline(tonight_graph_t *out, const astro_forecast_t *fc, const astro_night_t *n,
                           const astro_dew_t *dew, tonight_metric_t metric, const tonight_units_t *u,
                           const tonight_limits_t *lim)
{
    char text[96], span[48], t[16];
    text[0] = '\0';
    if (!night_ok(fc, n)) {
        put(out->headline, sizeof(out->headline), "No dark hours");
        return;
    }
    switch (metric) {
    case TONIGHT_CLOUD: {
        if (n->confidence == ASTRO_CONFIDENCE_LOW) {
            put(out->headline, sizeof(out->headline), "Models disagree tonight");
            out->headline_zone = TONIGHT_ZONE_FAIR;
        } else if (n->best_count > 0 && n->best_start >= 0 && n->best_start + n->best_count <= fc->count) {
            out->headline_zone = TONIGHT_ZONE_GOOD;
            span_text(span, sizeof(span), fc->hours[n->best_start].utc,
                      fc->hours[n->best_start + n->best_count - 1].utc + 3600u, u);
            snprintf(text, sizeof(text), "Clear %s", span);
            if (!put(out->headline, sizeof(out->headline), text)) {
                put(out->headline, sizeof(out->headline), "Clear window");
            }
        } else {
            put(out->headline, sizeof(out->headline), "No clear window");
            out->headline_zone = TONIGHT_ZONE_POOR;
        }
        int start, count, used = 0;
        float sum = 0.0f, hi = NAN;
        analysis_span(fc, n, &start, &count);
        for (int i = start; i < start + count; i++) {
            if (!isnan(fc->hours[i].cloud)) {
                sum += fc->hours[i].cloud;
                used++;
            }
            for (int k = 0; k < ASTRO_MODELS; k++) {
                hi = fmaxf(hi, fc->hours[i].models[k]);     /* skips NAN */
            }
        }
        if (used > 0 && !isnan(hi)) {
            snprintf(text, sizeof(text), "Astrospheric %d%%, others up to %d%%",
                     iround(sum / (float)used, 0, 100), iround(hi, 0, 100));
        } else if (used > 0) {
            snprintf(text, sizeof(text), "Astrospheric %d%%", iround(sum / (float)used, 0, 100));
        }
        break;
    }
    case TONIGHT_SEEING: {
        const tonight_zone_t z = tonight_zone_seeing(lim, n->seeing_avg);
        const int at = night_extreme(fc, n, metric, 1.0f);
        snprintf(text, sizeof(text), "%s seeing tonight", zone_word(metric, z));
        put(out->headline, sizeof(out->headline), z == TONIGHT_ZONE_NONE ? "No seeing forecast" : text);
        out->headline_zone = z;
        text[0] = '\0';
        if (z != TONIGHT_ZONE_NONE && at >= 0) {
            char avg[16], top[16];
            format_tenths(avg, sizeof(avg), n->seeing_avg, "");
            format_tenths(top, sizeof(top), fc->hours[at].seeing, "");
            tonight_format_hour(t, sizeof(t), fc->hours[at].utc, u);
            snprintf(text, sizeof(text), "Average %s, best %s at %s", avg, top, t);
        }
        break;
    }
    case TONIGHT_TRANSPARENCY: {
        const tonight_zone_t z = tonight_zone_transp(lim, n->transparency_avg);
        const int at = night_extreme(fc, n, metric, -1.0f);
        snprintf(text, sizeof(text), "%s skies tonight", zone_word(metric, z));
        put(out->headline, sizeof(out->headline), z == TONIGHT_ZONE_NONE ? "No transparency forecast" : text);
        out->headline_zone = z;
        text[0] = '\0';
        if (z != TONIGHT_ZONE_NONE && at >= 0) {
            tonight_format_hour(t, sizeof(t), fc->hours[at].utc, u);
            snprintf(text, sizeof(text), "Average %d, best %d at %s", iround(n->transparency_avg, 0, 99),
                     iround(fc->hours[at].transparency, 0, 99), t);
        }
        break;
    }
    case TONIGHT_WIND: {
        const int at = night_extreme(fc, n, metric, 1.0f);
        if (at < 0) {
            put(out->headline, sizeof(out->headline), "No wind forecast");
            break;
        }
        const float ms = fc->hours[at].wind_ms;
        out->headline_zone = tonight_zone_wind_mph(lim, ms * MPH_PER_MS);
        snprintf(text, sizeof(text), "Wind: %s", zone_word(metric, out->headline_zone));
        put(out->headline, sizeof(out->headline), text);
        tonight_format_hour(t, sizeof(t), fc->hours[at].utc, u);
        snprintf(text, sizeof(text), "Strongest %d %s at %s", iround(speed(ms, u->metric), 0, 999),
                 u->metric ? "km/h" : "mph", t);
        break;
    }
    default: {
        out->headline_zone = dew_zone(dew->level);
        if (dew->level >= ASTRO_DEW_LIKELY && dew->start >= 0 && dew->start + dew->count <= fc->count &&
            dew->count > 0) {
            const char *head = dew->level == ASTRO_DEW_HEAVY ? (dew->frost ? "Heavy frost" : "Heavy dew")
                                                             : (dew->frost ? "Frost likely" : "Dew likely");
            /* One span for the headline and the lane label. */
            out->frost_start_utc = fc->hours[dew->start].utc;
            out->frost_end_utc = fc->hours[dew->start + dew->count - 1].utc + 3600u;
            span_text(span, sizeof(span), out->frost_start_utc, out->frost_end_utc, u);
            snprintf(text, sizeof(text), "%s %s", dew->frost ? "Frost" : "Dew", span);
            put(out->frost_label, sizeof(out->frost_label), text);
            snprintf(text, sizeof(text), "%s %s", head, span);
            if (!put(out->headline, sizeof(out->headline), text)) {
                put(out->headline, sizeof(out->headline), head);
            }
        } else {
            put(out->headline, sizeof(out->headline),
                dew->level == ASTRO_DEW_NONE ? "Dew unlikely" : "No dew forecast");
        }
        text[0] = '\0';
        const int at = night_extreme(fc, n, metric, -1.0f);
        if (at >= 0) {
            tonight_format_hour(t, sizeof(t), fc->hours[at].utc, u);
            snprintf(text, sizeof(text), "Low %d" DEGREE "%s at %s",
                     iround(temp(fc->hours[at].temp_c, u->metric), -99, 199), u->metric ? "C" : "F", t);
        }
        break;
    }
    }
    put(out->support, sizeof(out->support), text);
}

static void graph_now_value(char *out, size_t size, tonight_metric_t metric, float x, bool metric_units)
{
    char text[40];
    if (isnan(x)) {
        snprintf(text, sizeof(text), "--");
    } else if (metric == TONIGHT_CLOUD) {
        snprintf(text, sizeof(text), "%d%%", iround(x, 0, 100));
    } else if (metric == TONIGHT_SEEING) {
        format_tenths(text, sizeof(text), x, " of 5");
    } else if (metric == TONIGHT_TRANSPARENCY) {
        snprintf(text, sizeof(text), "%d", iround(x, 0, 99));
    } else if (metric == TONIGHT_WIND) {
        snprintf(text, sizeof(text), "%d %s", iround(x, 0, 999), metric_units ? "km/h" : "mph");
    } else {
        snprintf(text, sizeof(text), "%d" DEGREE "%s", iround(x, -99, 199), metric_units ? "C" : "F");
    }
    put_or_empty(out, size, text);
}

void tonight_graph_build(const astro_forecast_t *fc, const astro_night_t *night, const astro_dew_t *dew,
                         tonight_metric_t metric, const tonight_units_t *units,
                         const tonight_limits_t *lim, uint32_t now_utc, tonight_graph_t *out)
{
    static const char *const names[TONIGHT_TEMP + 1] = {
        "CLOUD", "SEEING", "TRANSPARENCY", "WIND", "TEMPERATURE"
    };
    const bool metric_units = units->metric;
    if (metric > TONIGHT_TEMP) {
        metric = TONIGHT_TEMP;      /* the Moon has its own screen */
    }

    memset(out, 0, sizeof(*out));
    out->now_index = -1;
    out->limit[0] = out->limit[1] = NAN;
    out->inverted = metric == TONIGHT_TRANSPARENCY;
    out->higher_better = metric == TONIGHT_SEEING;
    if (metric != TONIGHT_TEMP) {
        for (int z = 0; z < 3; z++) {
            put(out->band_word[z], sizeof(out->band_word[z]),
                zone_word(metric, (tonight_zone_t)(TONIGHT_ZONE_GOOD + z)));
        }
    }
    put(out->name, sizeof(out->name), names[metric]);

    float lo = NAN, hi = NAN;
    for (int i = 0; i < fc->count && out->count < TONIGHT_GRAPH_HOURS; i++) {
        const astro_hour_t *h = &fc->hours[i];
        if (h->utc + 3600u <= now_utc) {
            continue;
        }
        const int k = out->count++;
        float v = hour_raw(h, metric), v2 = NAN, v3 = NAN;
        tonight_zone_t z;
        switch (metric) {
        case TONIGHT_CLOUD:
            if (has_models(h)) {    /* no band where Astrospheric is the only model */
                v2 = h->cloud_min;
                v3 = h->cloud_max;
            }
            if (v3 < v2) {          /* false when either is NAN */
                const float s = v2;
                v2 = v3;
                v3 = s;
            }
            z = tonight_zone_cloud(lim, v);
            break;
        case TONIGHT_SEEING:
            z = tonight_zone_seeing(lim, v);
            break;
        case TONIGHT_TRANSPARENCY:
            z = tonight_zone_transp(lim, v);
            break;
        case TONIGHT_WIND:
            z = tonight_zone_wind_mph(lim, v * MPH_PER_MS);
            v = speed(v, metric_units);
            break;
        default:
            z = dew_zone(astro_dew_level(h));
            v = temp(v, metric_units);
            v2 = temp(h->dew_c, metric_units);
            lo = fminf(lo, fminf(v, v2));       /* these skip NAN */
            hi = fmaxf(hi, fmaxf(v, v2));
            break;
        }
        out->utc[k] = h->utc;
        out->v[k] = v;
        out->v2[k] = v2;
        out->v3[k] = v3;
        out->zone[k] = z;
        if (h->utc <= now_utc && now_utc < h->utc + 3600u) {
            out->now_index = k;
        }
    }

    const float kmh = metric_units ? KMH_PER_MPH : 1.0f;
    switch (metric) {
    case TONIGHT_CLOUD:
        out->vmin = 0.0f;
        out->vmax = 100.0f;
        out->limit[0] = lim->cloud_good;
        out->limit[1] = lim->cloud_fair;
        break;
    case TONIGHT_SEEING:
        out->vmin = 0.0f;
        out->vmax = 5.0f;
        out->limit[0] = lim->seeing_fair;
        out->limit[1] = lim->seeing_good;
        break;
    case TONIGHT_TRANSPARENCY:
        out->vmin = 0.0f;
        out->vmax = 35.0f;
        out->limit[0] = lim->transp_good;
        out->limit[1] = lim->transp_fair;
        break;
    case TONIGHT_WIND:
        out->vmin = 0.0f;
        out->vmax = metric_units ? 50.0f : 30.0f;
        out->limit[0] = lim->wind_good_mph * kmh;
        out->limit[1] = lim->wind_fair_mph * kmh;
        break;
    default:
        if (isnan(lo)) {
            lo = 0.0f;
            hi = 10.0f;
        }
        out->vmin = floorf(lo / 10.0f) * 10.0f;
        out->vmax = ceilf(hi / 10.0f) * 10.0f;
        if (out->vmax <= out->vmin) {
            out->vmax = out->vmin + 10.0f;
        }
        break;
    }

    const float x = out->now_index >= 0 ? out->v[out->now_index] : NAN;
    graph_now_value(out->now_value, sizeof(out->now_value), metric, x, metric_units);
    if (metric == TONIGHT_TEMP) {
        dew_note(out->now_word, sizeof(out->now_word), fc, dew, units, false);
        if (out->now_word[0] == '\0') {
            put(out->now_word, sizeof(out->now_word), "--");
        }
        out->now_zone = dew_zone(dew->level);
    } else {
        out->now_zone = out->now_index >= 0 ? out->zone[out->now_index] : TONIGHT_ZONE_NONE;
        put(out->now_word, sizeof(out->now_word), zone_word(metric, out->now_zone));
    }
    graph_headline(out, fc, night, dew, metric, units, lim);
}
