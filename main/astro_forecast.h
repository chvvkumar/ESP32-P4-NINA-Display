#pragma once

/*
 * astro_forecast.h - Astrospheric v2 forecast: response parsing and the
 * "is tonight worth it" analysis.
 *
 * Pure logic: cJSON, libm and sun_pos.h only. No ESP-IDF, FreeRTOS or LVGL, so
 * the host test suite (test/host/test_astro_forecast.c) compiles it unmodified.
 * Fetching belongs to the client task and drawing to the page.
 *
 * Shape of a live v2 response (checked 2026-12-19). It does NOT match the
 * example in the published docs, which shows one top-level array per variable:
 *
 *   { "HourlyForecast": [
 *       { "UTCForecastHour": "2026-12-19T03:00:00Z", "HourOffset": 0,
 *         "Cloud": { "ValueColor": "#003E7E", "ActualValue": 1.17 }, ... } ] }
 *
 *   - HourOffset restarts part way through the list. Use UTCForecastHour only.
 *   - Entries past roughly 82 h carry only long-range cloud models, without the
 *     variables used here. They are skipped.
 *   - A location outside the model domain returns HTTP 200 with
 *     {"ErrorInfo":"No Data"}, so an HTTP status check alone misses it.
 */

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ASTRO_MAX_HOURS     96
#define ASTRO_MODELS        3             /* cloud models besides Astrospheric's */
#define ASTRO_COLOR_NONE    0xFFFFFFFFu   /* no usable ValueColor */

/* Sun altitude for full darkness, and for nights that never reach it. */
#define ASTRO_DARK_DEG      (-18.0f)
#define ASTRO_NAUT_DARK_DEG (-12.0f)

/* An hour counts as imageable at or below this cloud cover, percent. */
#define ASTRO_CLOUD_OK_PCT  30.0f
/* Average seeing at or below this is flagged as poor. */
#define ASTRO_SEEING_POOR   1.5f
/* Gap between air temperature and dew point, C. Dew is likely under the first
 * value. A night is called heavy when the gap stays at or under the second for
 * ASTRO_DEW_HEAVY_HOURS in a row. */
#define ASTRO_DEW_LIKELY_C    3.0f
#define ASTRO_DEW_HEAVY_C     1.0f
#define ASTRO_DEW_HEAVY_HOURS 2

/* Numeric fields are NAN when the response had no value for that hour. */
typedef struct {
    uint32_t utc;            /* start of the hour, Unix seconds */
    float    cloud;          /* Astrospheric's own cloud cover, percent 0..100 */
    float    models[ASTRO_MODELS];   /* the other models; only in a full download */
    float    cloud_plan;     /* cautious cover across all models; drives the verdict */
    float    cloud_min;      /* most and least optimistic model */
    float    cloud_max;
    float    transparency;   /* 0..27+, LOWER is better */
    float    seeing;         /* 0..5, HIGHER is better */
    float    temp_c;
    float    dew_c;
    float    wind_ms;
    uint32_t cloud_color;    /* 0xRRGGBB as supplied, or ASTRO_COLOR_NONE */
    uint32_t transparency_color;
    uint32_t seeing_color;
} astro_hour_t;

typedef struct {
    int          count;
    astro_hour_t hours[ASTRO_MAX_HOURS];   /* strictly increasing utc */
} astro_forecast_t;

typedef enum {
    ASTRO_PARSE_OK = 0,
    ASTRO_PARSE_NO_COVERAGE,   /* location outside the forecast domain */
    ASTRO_PARSE_API_ERROR,     /* any other ErrorInfo */
    ASTRO_PARSE_BAD_DATA,      /* not the expected shape, or no usable hours */
} astro_parse_result_t;

typedef enum {
    ASTRO_VERDICT_NO_DATA = 0, /* no upcoming dark hours in the forecast */
    ASTRO_VERDICT_NO_GO,
    ASTRO_VERDICT_MAYBE,
    ASTRO_VERDICT_GO,
} astro_verdict_t;

/* How closely the cloud models agree over the analyzed span. */
typedef enum {
    ASTRO_CONFIDENCE_LOW = 0,
    ASTRO_CONFIDENCE_MEDIUM,
    ASTRO_CONFIDENCE_HIGH,
} astro_confidence_t;

typedef struct {
    astro_verdict_t verdict;
    astro_confidence_t confidence;
    bool  twilight_only;       /* never reaches -18 deg; nautical dark used */
    int   night_start;         /* index into hours[]; -1 when there is no night */
    int   night_count;
    int   best_start;          /* longest clear run; -1 when there is none */
    int   best_count;
    int   score;               /* 0..100, mean over the best run, else the night */
    float cloud_avg;           /* of cloud_plan; the rest cover the same span */
    float seeing_avg;
    float transparency_avg;
    float wind_max_ms;
    float temp_min_c;
    bool  poor_seeing;         /* shown beside the verdict, does not change it */
} astro_night_t;

typedef enum {
    ASTRO_DEW_UNKNOWN = 0,     /* no temperature or no dew point */
    ASTRO_DEW_NONE,
    ASTRO_DEW_LIKELY,
    ASTRO_DEW_HEAVY,
} astro_dew_level_t;

typedef struct {
    astro_dew_level_t level;
    int   start;               /* longest run at that level; -1 when dry */
    int   count;
    int   closest;             /* hour with the smallest gap; -1 when unknown */
    float gap_min_c;           /* NAN when unknown */
    bool  frost;               /* the air is at or below freezing at that hour */
} astro_dew_t;

/* Parse "YYYY-MM-DDTHH:MM:SSZ". Returns 0 on failure. */
uint32_t astro_parse_utc(const char *s);

/* Fill @p out from a parsed response. @p out->count is 0 unless the result is
 * ASTRO_PARSE_OK. */
astro_parse_result_t astro_forecast_parse(const cJSON *root, astro_forecast_t *out);

/* Give the hours of @p fc that came without the other cloud models those of the
 * same hours in @p old. */
void astro_reuse_models(astro_forecast_t *fc, const astro_forecast_t *old);

/* Should the next download be a full one? Once a day, the first after local
 * noon, so the cloud models are fresh for the evening. @p last_utc is the last
 * full download; 0 = never. */
bool astro_full_due(uint32_t last_utc, uint32_t now_utc);

/* 0..100 imaging quality of one hour. Cloud dominates: overcast scores 0
 * whatever the seeing. */
int astro_hour_score(const astro_hour_t *h);

/* Analyze the night in progress at @p now_utc, or the next one. Hours already
 * over are ignored. @p lat / @p lon are degrees north / east. */
void astro_analyze_night(const astro_forecast_t *fc, float lat, float lon,
                         uint32_t now_utc, astro_night_t *out);

/* Temperature minus dew point in C, to 0.1. NAN when either is missing. */
float astro_dew_gap(const astro_hour_t *h);

/* Dew level of a single hour. */
astro_dew_level_t astro_dew_level(const astro_hour_t *h);

/* Dew summary of hours [start, start + count). */
void astro_analyze_dew(const astro_forecast_t *fc, int start, int count, astro_dew_t *out);

#ifdef __cplusplus
}
#endif
