#pragma once

/*
 * tonight_view.h - the Astrospheric page's view model.
 *
 * Turns the forecast and the contributor's night analysis (astro_forecast.h)
 * into the strings, zones and series every screen layout draws. Pure C: no
 * ESP-IDF, FreeRTOS or LVGL, so the host suite (test/host/test_tonight_view.c)
 * compiles it unmodified.
 *
 * On-screen text is ASCII plus the degree sign: values, short labels, times
 * and one short headline. Every string fits its array; a text that would not
 * fit is dropped (or a shorter fixed form is used), never cut mid-word.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "astro_forecast.h"
#include "moon_night.h"
#include "tonight_zones.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TONIGHT_MAX_NIGHT_HOURS 16
#define TONIGHT_GRAPH_HOURS     48

/** Readings in tile order. */
typedef enum {
    TONIGHT_CLOUD = 0,
    TONIGHT_SEEING,
    TONIGHT_TRANSPARENCY,
    TONIGHT_WIND,
    TONIGHT_TEMP,
    TONIGHT_MOON,
    TONIGHT_METRICS,
} tonight_metric_t;

/* Local times come from localtime_r(), so the TZ setting (and its
 * daylight-saving rules) applies hour by hour. */
typedef struct {
    bool metric;            /* C and km/h; else F and mph */
    bool clock_24h;         /* "23:00"; else "11 PM" */
    bool compact;           /* short notes for narrow spots: "Frost 21:00" */
} tonight_units_t;

typedef struct {
    char label[16];            /* "Cloud" */
    char value[16];            /* "18%", "2.0/5", "15", "8 mph", "12°F", "62%" */
    char note[24];             /* "Models 8 to 100", "Fair", "Frost 21:00", "Sets 05:02" */
    tonight_zone_t zone;       /* status colour of the reading */
} tonight_reading_t;

typedef struct {
    bool          valid;                 /* false: show a message, draw nothing else */
    astro_verdict_t verdict;
    char          verdict_word[8];       /* "GO", "MAYBE", "NO GO" */
    char          headline[32];          /* "Clear 19:00 to 05:00", "No clear window" */
    char          confidence[20];        /* "Low confidence" */
    char          night_label[12];       /* "TONIGHT", "MONDAY" */
    char          moon_headline[32];     /* "Moon up until 02:10", "Moon sets 04:30", "Moon rises 01:10",
                                            "Moon up all night", "No moon tonight"; "" without Moon data */
    int           night_hours;           /* 0..TONIGHT_MAX_NIGHT_HOURS */
    uint32_t      hour_utc[TONIGHT_MAX_NIGHT_HOURS];
    /* Hourly lanes over the night hours. */
    tonight_zone_t cloud[TONIGHT_MAX_NIGHT_HOURS], seeing[TONIGHT_MAX_NIGHT_HOURS], transp[TONIGHT_MAX_NIGHT_HOURS];
    tonight_zone_t wind[TONIGHT_MAX_NIGHT_HOURS];
    tonight_zone_t frost[TONIGHT_MAX_NIGHT_HOURS];  /* dry good, dew or frost likely fair, heavy poor */
    tonight_zone_t moon[TONIGHT_MAX_NIGHT_HOURS];   /* Moon up at mid-hour poor, down good, no data NONE */
    int           best_first, best_count;          /* into the night hours; -1, 0 when none */
    uint32_t      best_start_utc, best_end_utc;    /* whole best window; 0, 0 when none */
    uint32_t      dark_start_utc, dark_end_utc;    /* Sun below the dark limit, to the 10 min Moon
                                                      sample; to the hour without Moon data */
    uint32_t      moonless_start_utc, moonless_end_utc;   /* longest dark span without the Moon; 0, 0 when none */
    bool          twilight_only;                   /* never fully dark: nautical limit used */
    tonight_reading_t reading[TONIGHT_METRICS];    /* order of tonight_metric_t */
    char          dark_label[32];        /* "Dark 18:40 to 06:00"; "" when the times are unknown */
    char          models[20];            /* "Models agree", "Models disagree"; "" without other models */
} tonight_view_t;

typedef struct {
    int      count;                       /* hours with data, up to TONIGHT_GRAPH_HOURS */
    uint32_t utc[TONIGHT_GRAPH_HOURS];
    float    v[TONIGHT_GRAPH_HOURS];      /* display units; NAN = gap */
    float    v2[TONIGHT_GRAPH_HOURS];     /* dew point, or model-spread low; NAN when unused */
    float    v3[TONIGHT_GRAPH_HOURS];     /* model-spread high; NAN when unused */
    tonight_zone_t zone[TONIGHT_GRAPH_HOURS];   /* hourly lane colour; temperature: dew level */
    float    vmin, vmax;                  /* axis range */
    float    limit[2];                    /* zone limits in display units, ascending; NAN when none */
    bool     inverted;                    /* true: lower is better (transparency) */
    int      now_index;                   /* -1 when now is outside the series */
    char     name[16];                    /* "CLOUD" */
    char     now_value[16];               /* "14%", "2.0 of 5", "7 mph", "21°F" */
    char     now_word[20];                /* "Usable", "Fair", "Caution", "Frost from 21:00" */
    tonight_zone_t now_zone;
    char     headline[32];                /* "Models disagree tonight" */
    char     support[40];                 /* "Astrospheric 18%, others up to 100%" */
    char     band_word[3][12];            /* judging words, good, fair, poor; "" on temperature */
    /* true when a higher value is the good side (seeing only). `inverted` keeps
     * its meaning (lower is better, transparency); layouts decide which side
     * of a limit is good from higher_better. */
    bool     higher_better;
    uint32_t frost_start_utc, frost_end_utc;   /* temperature: the dew or frost span the
                                                  headline names; 0, 0 when none and on
                                                  the other graphs */
    char     frost_label[32];             /* "Frost 21:00 to 05:00", "Dew 21:00 to 05:00"; "" when none */
    tonight_zone_t headline_zone;         /* colour class of the headline; NONE when unknown */
} tonight_graph_t;

/** Main screen. @p night and @p dew come from astro_analyze_night() and
 *  astro_analyze_dew() over the night hours. @p moon_lit_pct is 0..100 (NAN
 *  when unknown). @p moon comes from moon_night_compute() with the dark limit
 *  tonight_dark_deg(night); NULL or count 0 means no Moon data. */
void tonight_view_build(const astro_forecast_t *fc, const astro_night_t *night, const astro_dew_t *dew,
                        float moon_lit_pct, const moon_night_t *moon,
                        const tonight_units_t *units, const tonight_limits_t *lim,
                        uint32_t now_utc, tonight_view_t *out);

/** Sun altitude that counts as dark for @p night: -18, or -12 on a night that
 *  never gets fully dark. The same limit the contributor's graph passes to
 *  moon_night_compute(). */
static inline float tonight_dark_deg(const astro_night_t *night)
{
    return night->twilight_only ? ASTRO_NAUT_DARK_DEG : ASTRO_DARK_DEG;
}

/** One 48 hour graph, from the hour in progress on. @p metric != TONIGHT_MOON. */
void tonight_graph_build(const astro_forecast_t *fc, const astro_night_t *night, const astro_dew_t *dew,
                         tonight_metric_t metric, const tonight_units_t *units,
                         const tonight_limits_t *lim, uint32_t now_utc, tonight_graph_t *out);

/* ---- Twenty hours on one axis: afternoon, night and morning ------------ */

#define TONIGHT_AXIS_HOURS   20
#define TONIGHT_AXIS_SAMPLES 121          /* every 10 minutes, both ends */
#define TONIGHT_AXIS_LANES   5            /* cloud, seeing, transparency, wind, dew and frost */

typedef struct {
    uint32_t start_utc;                   /* whole hour */
    tonight_zone_t lane[TONIGHT_AXIS_LANES][TONIGHT_AXIS_HOURS];   /* NONE: no forecast for that hour */
    float    moon_alt[TONIGHT_AXIS_SAMPLES];
    float    sun_alt[TONIGHT_AXIS_SAMPLES];
} tonight_axis_t;

/** First hour of the axis: 9 hours before the middle of the night hours, or the
 *  first night hour when the night is over 18 hours long. 0 without a night. */
uint32_t tonight_axis_start(const astro_forecast_t *fc, const astro_night_t *night);

/** Set start_utc and fill both altitude series; the lanes are left alone. Slow
 *  (121 double precision Moon positions): only the Astrospheric poll task calls
 *  it, with neither the client mutex nor the display lock held. */
void tonight_axis_sky(uint32_t start_utc, float lat, float lon, tonight_axis_t *out);

/** Fill the lanes for the hours from @p out->start_utc on, which the caller sets
 *  first. Hours are matched by time, not by index. The altitudes are left alone. */
void tonight_axis_lanes(const astro_forecast_t *fc, const tonight_limits_t *lim, tonight_axis_t *out);

/** Local time: "23:00" or "05:02"; on the 12 hour clock "11 PM" on the hour,
 *  else "5:02 AM". Rounded to the minute. */
void tonight_format_hour(char *out, size_t size, uint32_t utc, const tonight_units_t *units);

/** "Updated just now", "Updated 12 min ago", "Updated 3 h ago". */
void tonight_format_age(char *out, size_t size, uint32_t fetched_utc, uint32_t now_utc);

#ifdef __cplusplus
}
#endif
