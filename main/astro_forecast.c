/* astro_forecast.c - see astro_forecast.h. */

#include "astro_forecast.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sun_pos.h"

#define HOUR_S              3600u
#define NIGHT_SEARCH_S      (24u * HOUR_S)

/* GO needs a clear run this long, or the whole night when it is shorter. */
#define GO_MIN_HOURS        3
#define GO_MIN_SCORE        60

/* Mean gap between the most and least cloudy model, percentage points. */
#define SPREAD_HIGH_CONF    20.0f
#define SPREAD_MEDIUM_CONF  45.0f

static int two_digits(const char *p)
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') {
        return -1;
    }
    return (p[0] - '0') * 10 + (p[1] - '0');
}

uint32_t astro_parse_utc(const char *s)
{
    if (s == NULL || strlen(s) < 19 || s[4] != '-' || s[7] != '-' ||
        s[10] != 'T' || s[13] != ':' || s[16] != ':') {
        return 0;
    }
    const int c = two_digits(s), yy = two_digits(s + 2);
    const int mo = two_digits(s + 5), d = two_digits(s + 8);
    const int hh = two_digits(s + 11), mi = two_digits(s + 14), ss = two_digits(s + 17);
    if (c < 20 || yy < 0 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
        hh < 0 || hh > 23 || mi < 0 || mi > 59 || ss < 0 || ss > 60) {
        return 0;
    }
    /* days-from-civil (Howard Hinnant); the year is always positive here. */
    const int y = c * 100 + yy - (mo <= 2 ? 1 : 0);
    const int era = y / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = (int64_t)era * 146097 + doe - 719468;
    const int64_t t = days * 86400 + hh * 3600 + mi * 60 + ss;
    return (t > 0 && t <= (int64_t)UINT32_MAX) ? (uint32_t)t : 0;
}

static float read_value(const cJSON *hour, const char *name)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(hour, name), "ActualValue");
    return cJSON_IsNumber(v) ? (float)v->valuedouble : NAN;
}

static uint32_t read_color(const cJSON *hour, const char *name)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(hour, name), "ValueColor");
    if (!cJSON_IsString(v) || v->valuestring[0] != '#' || strlen(v->valuestring) != 7) {
        return ASTRO_COLOR_NONE;
    }
    char *end = NULL;
    const unsigned long rgb = strtoul(v->valuestring + 1, &end, 16);
    return (*end == '\0') ? (uint32_t)rgb : ASTRO_COLOR_NONE;
}

/* Range over all cloud models, and the cautious value: the mean of the two
 * cloudiest. Missing models are ignored. */
static void combine_clouds(astro_hour_t *h)
{
    float top = h->cloud, second = NAN, low = h->cloud;
    for (int i = 0; i < ASTRO_MODELS; i++) {
        const float v = h->models[i];
        if (isnan(v)) {
            continue;
        }
        if (v > top) {
            second = top;
            top = v;
        } else {
            second = fmaxf(second, v);   /* ignores a NAN second */
        }
        low = fminf(low, v);
    }
    h->cloud_max  = top;
    h->cloud_min  = low;
    h->cloud_plan = isnan(second) ? top : (top + second) / 2.0f;
}

static void read_cloud_models(const cJSON *item, astro_hour_t *h)
{
    static const char *const names[ASTRO_MODELS] = { "NBMCloud", "ICONCloud", "GFSCloud" };
    for (int i = 0; i < ASTRO_MODELS; i++) {
        h->models[i] = read_value(item, names[i]);
    }
    combine_clouds(h);
}

static bool has_models(const astro_hour_t *h)
{
    for (int i = 0; i < ASTRO_MODELS; i++) {
        if (!isnan(h->models[i])) {
            return true;
        }
    }
    return false;
}

void astro_reuse_models(astro_forecast_t *fc, const astro_forecast_t *old)
{
    int j = 0;
    for (int i = 0; i < fc->count; i++) {
        astro_hour_t *h = &fc->hours[i];
        while (j < old->count && old->hours[j].utc < h->utc) {
            j++;                        /* both lists are in time order */
        }
        if (j < old->count && old->hours[j].utc == h->utc && !has_models(h)) {
            memcpy(h->models, old->hours[j].models, sizeof(h->models));
            combine_clouds(h);
        }
    }
}

bool astro_full_due(uint32_t last_utc, uint32_t now_utc)
{
    if (last_utc == 0 || last_utc > now_utc) {
        return true;
    }
    const time_t now = (time_t)now_utc;
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_hour < 12) {
        tm.tm_mday--;                   /* mktime() sorts out month ends */
    }
    tm.tm_hour = 12;
    tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return (time_t)last_utc < mktime(&tm);
}

astro_parse_result_t astro_forecast_parse(const cJSON *root, astro_forecast_t *out)
{
    memset(out, 0, sizeof(*out));

    const cJSON *err = cJSON_GetObjectItemCaseSensitive(root, "ErrorInfo");
    if (cJSON_IsString(err) && err->valuestring[0] != '\0') {
        return strcmp(err->valuestring, "No Data") == 0 ? ASTRO_PARSE_NO_COVERAGE
                                                        : ASTRO_PARSE_API_ERROR;
    }

    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "HourlyForecast");
    if (!cJSON_IsArray(list)) {
        return ASTRO_PARSE_BAD_DATA;
    }

    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        if (out->count >= ASTRO_MAX_HOURS) {
            break;
        }
        const cJSON *when = cJSON_GetObjectItemCaseSensitive(item, "UTCForecastHour");
        const uint32_t utc = cJSON_IsString(when) ? astro_parse_utc(when->valuestring) : 0;
        const float cloud = read_value(item, "Cloud");
        if (utc == 0 || isnan(cloud)) {
            continue;   /* long-range tail, or unusable */
        }
        if (out->count > 0 && utc <= out->hours[out->count - 1].utc) {
            continue;   /* keep utc strictly increasing */
        }
        astro_hour_t *h = &out->hours[out->count++];
        h->utc                = utc;
        h->cloud              = cloud;
        read_cloud_models(item, h);
        h->transparency       = read_value(item, "Transparency");
        h->seeing             = read_value(item, "Seeing");
        h->temp_c             = read_value(item, "Temperature") - 273.15f;   /* kelvin */
        h->dew_c              = read_value(item, "DewPoint") - 273.15f;
        h->wind_ms            = read_value(item, "Wind");
        h->cloud_color        = read_color(item, "Cloud");
        h->transparency_color = read_color(item, "Transparency");
        h->seeing_color       = read_color(item, "Seeing");
    }
    return out->count > 0 ? ASTRO_PARSE_OK : ASTRO_PARSE_BAD_DATA;
}

static float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

int astro_hour_score(const astro_hour_t *h)
{
    if (isnan(h->cloud_plan)) {
        return 0;
    }
    const float clear = clamp01(1.0f - h->cloud_plan / 100.0f);
    /* Missing seeing or transparency counts as middling, not as bad. */
    const float see = isnan(h->seeing) ? 0.5f : clamp01(h->seeing / 5.0f);
    const float trn = isnan(h->transparency) ? 0.5f
                                             : clamp01((27.0f - h->transparency) / 22.0f);
    return (int)lroundf(clear * clear * (60.0f + 20.0f * see + 20.0f * trn));
}

/* First run of consecutive hours, not yet over and starting within a day of
 * now, with the sun below @p limit_deg at mid-hour. */
static bool find_night(const astro_forecast_t *fc, float lat, float lon,
                       uint32_t now_utc, float limit_deg, int *start, int *count)
{
    *start = -1;
    *count = 0;
    for (int i = 0; i < fc->count; i++) {
        const uint32_t t = fc->hours[i].utc;
        if (t + HOUR_S <= now_utc) {
            continue;
        }
        const bool dark = sun_elevation_deg(lat, lon, t + HOUR_S / 2u) < limit_deg;
        if (*start < 0) {
            if (t > now_utc + NIGHT_SEARCH_S) {
                break;
            }
            if (dark) {
                *start = i;
                *count = 1;
            }
        } else if (dark && t == fc->hours[i - 1].utc + HOUR_S) {
            (*count)++;
        } else {
            break;
        }
    }
    return *start >= 0;
}

/* Running mean that ignores NAN. */
typedef struct { float sum; int n; } mean_t;

static void mean_add(mean_t *m, float v)
{
    if (!isnan(v)) {
        m->sum += v;
        m->n++;
    }
}

static float mean_get(const mean_t *m)
{
    return m->n > 0 ? m->sum / (float)m->n : NAN;
}

static int span_score(const astro_forecast_t *fc, int start, int count)
{
    int sum = 0;
    for (int i = start; i < start + count; i++) {
        sum += astro_hour_score(&fc->hours[i]);
    }
    return count > 0 ? (sum + count / 2) / count : 0;
}

void astro_analyze_night(const astro_forecast_t *fc, float lat, float lon,
                         uint32_t now_utc, astro_night_t *out)
{
    memset(out, 0, sizeof(*out));
    out->best_start = -1;
    out->cloud_avg = out->seeing_avg = out->transparency_avg = NAN;
    out->wind_max_ms = out->temp_min_c = NAN;

    if (!find_night(fc, lat, lon, now_utc, ASTRO_DARK_DEG,
                    &out->night_start, &out->night_count)) {
        if (!find_night(fc, lat, lon, now_utc, ASTRO_NAUT_DARK_DEG,
                        &out->night_start, &out->night_count)) {
            return;   /* verdict stays ASTRO_VERDICT_NO_DATA */
        }
        out->twilight_only = true;
    }

    /* Longest clear run; the better score wins a tie. */
    const int night_end = out->night_start + out->night_count;
    for (int i = out->night_start; i < night_end; ) {
        int j = i;
        while (j < night_end && fc->hours[j].cloud_plan <= ASTRO_CLOUD_OK_PCT) {
            j++;
        }
        const int n = j - i;
        if (n > 0 && (n > out->best_count ||
                      (n == out->best_count &&
                       span_score(fc, i, n) > span_score(fc, out->best_start, n)))) {
            out->best_start = i;
            out->best_count = n;
        }
        i = j + 1;
    }

    const int start = out->best_count > 0 ? out->best_start : out->night_start;
    const int count = out->best_count > 0 ? out->best_count : out->night_count;
    mean_t cloud = {0}, spread = {0}, seeing = {0}, transparency = {0};
    for (int i = start; i < start + count; i++) {
        const astro_hour_t *h = &fc->hours[i];
        mean_add(&cloud, h->cloud_plan);
        mean_add(&spread, h->cloud_max - h->cloud_min);
        mean_add(&seeing, h->seeing);
        mean_add(&transparency, h->transparency);
        /* fmaxf/fminf return the other operand when one is NAN. */
        out->wind_max_ms      = fmaxf(out->wind_max_ms, h->wind_ms);
        out->temp_min_c       = fminf(out->temp_min_c, h->temp_c);
    }
    out->cloud_avg        = mean_get(&cloud);
    out->seeing_avg       = mean_get(&seeing);
    out->transparency_avg = mean_get(&transparency);
    out->poor_seeing      = out->seeing_avg <= ASTRO_SEEING_POOR;
    const float gap       = mean_get(&spread);
    out->confidence       = gap <= SPREAD_HIGH_CONF   ? ASTRO_CONFIDENCE_HIGH
                          : gap <= SPREAD_MEDIUM_CONF ? ASTRO_CONFIDENCE_MEDIUM
                                                      : ASTRO_CONFIDENCE_LOW;
    out->score            = span_score(fc, start, count);

    const int need = out->night_count < GO_MIN_HOURS ? out->night_count : GO_MIN_HOURS;
    if (out->best_count == 0) {
        out->verdict = ASTRO_VERDICT_NO_GO;
    } else if (out->best_count >= need && out->score >= GO_MIN_SCORE) {
        out->verdict = ASTRO_VERDICT_GO;
    } else {
        out->verdict = ASTRO_VERDICT_MAYBE;
    }
}

float astro_dew_gap(const astro_hour_t *h)
{
    /* Rounding removes the kelvin conversion error, which would otherwise move
     * whole-degree gaps across a limit. NAN stays NAN. */
    return roundf((h->temp_c - h->dew_c) * 10.0f) / 10.0f;
}

astro_dew_level_t astro_dew_level(const astro_hour_t *h)
{
    const float gap = astro_dew_gap(h);
    if (isnan(gap)) {
        return ASTRO_DEW_UNKNOWN;
    }
    return gap <= ASTRO_DEW_HEAVY_C ? ASTRO_DEW_HEAVY
         : gap < ASTRO_DEW_LIKELY_C ? ASTRO_DEW_LIKELY
                                    : ASTRO_DEW_NONE;
}

/* Longest run of consecutive hours at @p level or worse; the first wins a tie. */
static int longest_dew_run(const astro_forecast_t *fc, int start, int count,
                           astro_dew_level_t level, int *run_start)
{
    int best = 0, run = 0;
    *run_start = -1;
    for (int i = start; i < start + count; i++) {
        run = astro_dew_level(&fc->hours[i]) >= level ? run + 1 : 0;
        if (run > best) {
            best = run;
            *run_start = i - run + 1;
        }
    }
    return best;
}

void astro_analyze_dew(const astro_forecast_t *fc, int start, int count, astro_dew_t *out)
{
    memset(out, 0, sizeof(*out));
    out->start = out->closest = -1;
    out->gap_min_c = NAN;

    for (int i = start; i < start + count; i++) {
        const float gap = astro_dew_gap(&fc->hours[i]);
        if (!isnan(gap) && (out->closest < 0 || gap < out->gap_min_c)) {
            out->gap_min_c = gap;
            out->closest = i;
        }
    }
    if (out->closest < 0) {
        return;   /* level stays ASTRO_DEW_UNKNOWN */
    }
    out->frost = out->gap_min_c < ASTRO_DEW_LIKELY_C && fc->hours[out->closest].temp_c <= 0.05f;

    out->count = longest_dew_run(fc, start, count, ASTRO_DEW_HEAVY, &out->start);
    if (out->count >= ASTRO_DEW_HEAVY_HOURS) {
        out->level = ASTRO_DEW_HEAVY;
        return;
    }
    out->count = longest_dew_run(fc, start, count, ASTRO_DEW_LIKELY, &out->start);
    out->level = out->count > 0 ? ASTRO_DEW_LIKELY : ASTRO_DEW_NONE;
}
