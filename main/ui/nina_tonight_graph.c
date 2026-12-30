/* nina_tonight_graph.c - see nina_tonight_graph.h. */

#include "nina_tonight_graph.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "moon_ephemeris.h"
#include "moon_night.h"
#include "nina_nav_arbiter.h"
#include "nina_tonight.h"
#include "screen_geom.h"
#include "sun_pos.h"
#include "ui_helpers.h"
#include "ui_round.h"

#define HOURS         48            /* forecast graphs: two nights */
#define MAX_POINTS    MOON_NIGHT_MAX
#define Y_INTERVALS   5             /* at most */
#define X_LABELS      13
#define X_LABEL_W     64
#define KEYS          3

#define PLOT_LEFT     58            /* room for the Y labels */
#define PLOT_TOP      (SCREEN_ROUND ? 106 : 178)
#define PLOT_BOTTOM   72            /* room for the X labels and the key */
#define DARK_STRIP_H  8
#define BACK_W        84
#define BACK_H        60

#define COLOR_AIR     0xffb74du
#define COLOR_DEW     0x42a5f5u
#define COLOR_LINE    0x4dd0e1u
#define COLOR_MOON    0xfff3b0u
#define COLOR_RANGE   0x9ca3afu
#define COLOR_AMBER   0xf59e0bu
#define COLOR_RED     0xef4444u
#define COLOR_GREEN   0x22c55eu
#define COLOR_DARK    0x6366f1u
#define COLOR_NOW     0xffffffu
#define COLOR_PLAIN   0xFFFFFFFFu   /* the theme's text colour */

/* Band limits: amber past the first value, red past the second. The key texts
 * for cloud, seeing and transparency repeat them. */
#define CLOUD_AMBER   ASTRO_CLOUD_OK_PCT
#define CLOUD_RED     60.0f
#define SEEING_AMBER  2.5f          /* at or below: higher is better */
#define SEEING_RED    ASTRO_SEEING_POOR
#define TRANS_AMBER   13.0f         /* above: lower is better */
#define TRANS_RED     20.0f
#define WIND_AMBER    7.0f          /* m/s, at or above */
#define WIND_RED      11.0f

typedef enum { BAND_NONE = 0, BAND_AMBER, BAND_RED, BAND_GREEN } band_t;

typedef struct {
    uint8_t pos;                    /* steps after the first point */
    uint8_t band;
    bool    dark;
    float   a, b;                   /* the two lines; NAN where not drawn */
    float   lo, hi;                 /* shaded range behind them; NAN for none */
} point_t;

/* Everything the draw callback and the colouring need. */
typedef struct {
    point_t  pt[MAX_POINTS];
    int      count;
    uint32_t first;                 /* time of the first point */
    int      step_s;
    int      steps;                 /* width of the X axis */
    int      y_min, y_step, y_count;
    uint32_t color_a, color_fill;
    uint32_t headline_color;
    uint32_t value_color[2];
    uint32_t key_color[KEYS];
    lv_opa_t key_opa[KEYS];
    uint32_t now;                   /* marker; 0 = none */
} graph_t;

static lv_obj_t *s_view, *s_title, *s_headline, *s_detail, *s_value[2];
static lv_obj_t *s_back, *s_back_label, *s_plot;
static lv_obj_t *s_y_label[Y_INTERVALS + 1], *s_x_label[X_LABELS];
static lv_obj_t *s_key_swatch[KEYS], *s_key_label[KEYS];
static void    (*s_closed)(void);
static int       s_size;
static graph_t  *g;                 /* PSRAM */

static tonight_metric_t s_metric;
static const astro_forecast_t *s_fc;    /* owned by the page; NULL = no data */
static astro_night_t s_night;
static const moon_night_t *s_moon;      /* owned by the page; NULL = no data */
static float     s_lat, s_lon;
static uint32_t  s_now;

/* ---- Drawing ----------------------------------------------------------- */

static uint32_t band_color(int band)
{
    return band == BAND_RED ? COLOR_RED : band == BAND_AMBER ? COLOR_AMBER : COLOR_GREEN;
}

static lv_opa_t band_opa(int band)
{
    if (theme_is_red_night(current_theme)) {    /* only brightness tells them apart */
        return band == BAND_RED ? LV_OPA_70 : LV_OPA_20;
    }
    return band == BAND_RED ? LV_OPA_60 : band == BAND_AMBER ? LV_OPA_50 : LV_OPA_30;
}

static int plot_x(const lv_area_t *a, float step)
{
    return a->x1 + (int)lroundf(step * (float)lv_area_get_width(a) / (float)g->steps);
}

static int plot_y(const lv_area_t *a, float v)
{
    const float f = (v - (float)g->y_min) / (float)(g->y_step * g->y_count);
    return a->y2 - (int)lroundf(f * (float)(lv_area_get_height(a) - 1));
}

static void fill(lv_layer_t *layer, int x1, int y1, int x2, int y2, lv_color_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color;
    d.bg_opa   = opa;
    const lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

static void draw_line(lv_layer_t *layer, const lv_area_t *a, bool second)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = nina_tonight_color(second ? COLOR_DEW : g->color_a);
    d.width = second ? 3 : 4;
    d.round_start = d.round_end = 1;
    for (int i = 1; i < g->count; i++) {
        const point_t *p = &g->pt[i - 1], *q = &g->pt[i];
        const float v0 = second ? p->b : p->a, v1 = second ? q->b : q->a;
        if (isnan(v0) || isnan(v1)) {
            continue;
        }
        d.p1 = (lv_point_precise_t){ plot_x(a, p->pos + 0.5f), plot_y(a, v0) };
        d.p2 = (lv_point_precise_t){ plot_x(a, q->pos + 0.5f), plot_y(a, v1) };
        lv_draw_line(layer, &d);
    }
}

/* Shade between lo and hi in narrow columns. Translucent triangles would show
 * a seam at every joint. */
static void draw_range(lv_layer_t *layer, const lv_area_t *a)
{
    const lv_color_t color = nina_tonight_color(g->color_fill);
    for (int i = 1; i < g->count; i++) {
        const point_t *p = &g->pt[i - 1], *q = &g->pt[i];
        if (isnan(p->lo) || isnan(q->lo) || isnan(p->hi) || isnan(q->hi)) {
            continue;
        }
        const int x1 = plot_x(a, p->pos + 0.5f), x2 = plot_x(a, q->pos + 0.5f);
        for (int x = x1; x < x2; x += 2) {
            const float f = (float)(x - x1) / (float)(x2 - x1);
            const int top = plot_y(a, p->hi + f * (q->hi - p->hi));
            const int bottom = plot_y(a, p->lo + f * (q->lo - p->lo));
            if (bottom > top) {
                fill(layer, x, top, x + 1 < x2 ? x + 1 : x, bottom, color, LV_OPA_30);
            }
        }
    }
}

static void plot_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(s_plot, &a);
    a.y2 -= DARK_STRIP_H;           /* the strip sits under the graph */
    if (g->count == 0) {
        return;
    }
    for (int i = 0; i < g->count; i++) {
        const point_t *p = &g->pt[i];
        const int x1 = plot_x(&a, p->pos), x2 = plot_x(&a, p->pos + 1) - 1;
        if (p->band != BAND_NONE) {
            fill(layer, x1, a.y1, x2, a.y2, nina_tonight_color(band_color(p->band)),
                 band_opa(p->band));
        }
        if (p->dark) {
            fill(layer, x1, a.y2 + 3, x2, a.y2 + DARK_STRIP_H,
                 nina_tonight_color(COLOR_DARK), LV_OPA_COVER);
        }
    }
    const uint32_t grid = UI_THEME_COLOR(label_color);
    for (int i = 0; i <= g->y_count; i++) {
        const int y = plot_y(&a, (float)(g->y_min + i * g->y_step));
        fill(layer, a.x1, y, a.x2, y,
             nina_tonight_color(grid == UI_COLOR_NONE ? 0x6b7280u : grid), LV_OPA_40);
    }
    draw_range(layer, &a);
    if (g->now) {
        const int x = plot_x(&a, (float)(g->now - g->first) / (float)g->step_s + 0.5f);
        fill(layer, x - 1, a.y1, x, a.y2, nina_tonight_color(COLOR_NOW), LV_OPA_70);
    }
    draw_line(layer, &a, true);
    draw_line(layer, &a, false);
}

/* ---- Units and text ---------------------------------------------------- */

static bool imperial(void)
{
    return app_config_get()->weather_units == 0;
}

static float to_temp(float c)
{
    return imperial() ? c * 1.8f + 32.0f : c;
}

static const char *temp_unit(void)
{
    return imperial() ? "\xC2\xB0""F" : "\xC2\xB0""C";
}

static float to_speed(float ms)
{
    return ms * (imperial() ? 2.23694f : 3.6f);
}

static const char *speed_unit(void)
{
    return imperial() ? "mph" : "km/h";
}

/* "2:05 AM" or "02:05", local time. */
static void format_minute(char *out, size_t size, uint32_t utc)
{
    const time_t t = (time_t)(utc + 30u);
    struct tm tm;
    localtime_r(&t, &tm);
    if (app_config_get()->weather_time_format == 1) {
        strftime(out, size, "%H:%M", &tm);
    } else {
        strftime(out, size, tm.tm_hour < 12 ? "%I:%M AM" : "%I:%M PM", &tm);
        if (out[0] == '0') {
            memmove(out, out + 1, strlen(out));
        }
    }
}

static void set_headline(const char *text, uint32_t color)
{
    lv_label_set_text(s_headline, text);
    g->headline_color = color;
}

static void set_value(int i, uint32_t color, const char *text)
{
    lv_label_set_text(s_value[i], text);
    g->value_color[i] = color;
}

/* "Now 12 mph" from the first point, with @p decimals digits. */
static void set_now_value(const char *name, int i, uint32_t color, float v, int decimals,
                          const char *suffix)
{
    char text[48];
    if (isnan(v)) {
        snprintf(text, sizeof(text), "%s --", name);
    } else {
        snprintf(text, sizeof(text), "%s %.*f%s", name, decimals, (double)v, suffix);
    }
    set_value(i, color, text);
}

static void set_key(int i, uint32_t color, lv_opa_t opa, const char *text)
{
    lv_label_set_text(s_key_label[i], text);
    g->key_color[i] = color;
    g->key_opa[i] = text[0] ? opa : LV_OPA_TRANSP;
}

static void set_band_keys(const char *amber, const char *red)
{
    set_key(0, COLOR_AMBER, band_opa(BAND_AMBER), amber);
    set_key(1, COLOR_RED, band_opa(BAND_RED), red);
    set_key(2, COLOR_DARK, LV_OPA_COVER, "Dark sky");
}

static void set_y_axis(int min, int step, int count)
{
    g->y_min = min;
    g->y_step = step;
    g->y_count = count;
}

/* Round limits that contain every value. @p from_zero pins the bottom to 0. */
static void fit_y_axis(bool from_zero)
{
    float lo = NAN, hi = NAN;
    for (int i = 0; i < g->count; i++) {
        lo = fminf(lo, fminf(g->pt[i].a, g->pt[i].b));      /* these skip NAN */
        hi = fmaxf(hi, fmaxf(g->pt[i].a, g->pt[i].b));
    }
    if (isnan(lo)) {
        lo = hi = 0.0f;
    }
    static const int steps[] = { 2, 5, 10, 20, 50, 100 };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        const int first = from_zero ? 0 : (int)floorf((lo - 0.5f) / (float)steps[i]);
        const int count = (int)ceilf((hi + 0.5f) / (float)steps[i]) - first;
        set_y_axis(first * steps[i], steps[i], count < Y_INTERVALS ? count : Y_INTERVALS);
        if (count <= Y_INTERVALS) {
            return;
        }
    }
}

/* ---- Content ----------------------------------------------------------- */

static float hour_value(const astro_hour_t *h)
{
    switch (s_metric) {
    case TONIGHT_CLOUD:        return h->cloud_plan;
    case TONIGHT_SEEING:       return h->seeing;
    case TONIGHT_TRANSPARENCY: return h->transparency;
    case TONIGHT_WIND:         return h->wind_ms;
    default:                   return h->temp_c;
    }
}

/* Hour of the night with the highest (@p sign 1) or lowest (-1) value of the
 * open graph; -1 when all are missing. */
static int night_extreme(float sign)
{
    int best = -1;
    for (int i = s_night.night_start; i < s_night.night_start + s_night.night_count; i++) {
        const float v = hour_value(&s_fc->hours[i]);
        if (!isnan(v) && (best < 0 || (v - hour_value(&s_fc->hours[best])) * sign > 0.0f)) {
            best = i;
        }
    }
    return best;
}

static band_t band_for(const astro_hour_t *h)
{
    const float v = hour_value(h);          /* comparisons are false for NAN */
    switch (s_metric) {
    case TONIGHT_CLOUD:
        return v > CLOUD_RED ? BAND_RED : v > CLOUD_AMBER ? BAND_AMBER : BAND_NONE;
    case TONIGHT_SEEING:
        return v <= SEEING_RED ? BAND_RED : v <= SEEING_AMBER ? BAND_AMBER : BAND_NONE;
    case TONIGHT_TRANSPARENCY:
        return v > TRANS_RED ? BAND_RED : v > TRANS_AMBER ? BAND_AMBER : BAND_NONE;
    case TONIGHT_WIND:
        return v >= WIND_RED ? BAND_RED : v >= WIND_AMBER ? BAND_AMBER : BAND_NONE;
    default: {
        const astro_dew_level_t level = astro_dew_level(h);
        return level == ASTRO_DEW_HEAVY ? BAND_RED : level == ASTRO_DEW_LIKELY ? BAND_AMBER : BAND_NONE;
    }
    }
}

static void hour_text(char *out, size_t size, int hour)
{
    nina_tonight_format_hour(out, size, s_fc->hours[hour].utc);
}

/* From the start of hour @p start to the end of the last hour of the run. */
static void run_text(char *out, size_t size, int start, int count)
{
    char from[16], to[16];
    hour_text(from, sizeof(from), start);
    nina_tonight_format_hour(to, sizeof(to), s_fc->hours[start + count - 1].utc + 3600u);
    snprintf(out, size, "%s to %s", from, to);
}

static void fill_cloud(void)
{
    char text[80], run[40];
    lv_label_set_text(s_title, "CLOUD COVER");
    set_y_axis(0, 25, 4);
    if (s_night.best_count > 0) {
        run_text(run, sizeof(run), s_night.best_start, s_night.best_count);
        snprintf(text, sizeof(text), "Clear %s", run);
        set_headline(text, COLOR_GREEN);
    } else {
        set_headline("No clear window tonight", COLOR_RED);
    }
    snprintf(text, sizeof(text), "Average %d%%, %s", (int)lroundf(s_night.cloud_avg),
             s_night.confidence == ASTRO_CONFIDENCE_HIGH     ? "models agree"
             : s_night.confidence == ASTRO_CONFIDENCE_MEDIUM ? "models differ a little"
                                                             : "models disagree");
    lv_label_set_text(s_detail, text);

    const point_t *p = &g->pt[0];
    set_now_value("Now", 0, COLOR_LINE, p->a, 0, "%");
    if (!isnan(p->lo) && !isnan(p->hi)) {
        snprintf(text, sizeof(text), "Models %d to %d%%", (int)lroundf(p->lo), (int)lroundf(p->hi));
        set_value(1, COLOR_RANGE, text);
    }
    set_band_keys("Over 30%", "Over 60%");
}

static void fill_seeing(void)
{
    char text[80], at[16];
    lv_label_set_text(s_title, "SEEING");
    set_y_axis(0, 1, 5);
    const int best = night_extreme(1.0f);
    if (best < 0 || isnan(s_night.seeing_avg)) {
        set_headline("No seeing forecast", COLOR_PLAIN);
        lv_label_set_text(s_detail, "");
    } else {
        if (s_night.poor_seeing) {
            set_headline("Poor seeing tonight", COLOR_RED);
        } else if (s_night.seeing_avg < 3.5f) {
            set_headline("Average seeing tonight", COLOR_AMBER);
        } else {
            set_headline("Good seeing tonight", COLOR_GREEN);
        }
        hour_text(at, sizeof(at), best);
        snprintf(text, sizeof(text), "Average %.1f, best %.1f at %s. Higher is better.",
                 (double)s_night.seeing_avg, (double)s_fc->hours[best].seeing, at);
        lv_label_set_text(s_detail, text);
    }
    set_now_value("Now", 0, COLOR_LINE, g->pt[0].a, 1, " of 5");
    set_band_keys("2.5 or less", "1.5 or less");
}

static void fill_transparency(void)
{
    char text[80], at[16];
    lv_label_set_text(s_title, "TRANSPARENCY");
    fit_y_axis(true);
    if (g->y_step * g->y_count < 30) {
        set_y_axis(0, 10, 3);           /* the usual scale runs to about 27 */
    }
    const int best = night_extreme(-1.0f);
    if (best < 0 || isnan(s_night.transparency_avg)) {
        set_headline("No transparency forecast", COLOR_PLAIN);
        lv_label_set_text(s_detail, "");
    } else {
        if (s_night.transparency_avg > TRANS_RED) {
            set_headline("Poor transparency tonight", COLOR_RED);
        } else if (s_night.transparency_avg > TRANS_AMBER) {
            set_headline("Fair transparency tonight", COLOR_AMBER);
        } else {
            set_headline("Good transparency tonight", COLOR_GREEN);
        }
        hour_text(at, sizeof(at), best);
        snprintf(text, sizeof(text), "Average %d, best %d at %s. Lower is better.",
                 (int)lroundf(s_night.transparency_avg),
                 (int)lroundf(s_fc->hours[best].transparency), at);
        lv_label_set_text(s_detail, text);
    }
    set_now_value("Now", 0, COLOR_LINE, g->pt[0].a, 0, "");
    set_band_keys("Over 13", "Over 20");
}

static void fill_wind(void)
{
    char text[80], red[32], at[16];
    lv_label_set_text(s_title, "WIND");
    fit_y_axis(true);
    const int top = night_extreme(1.0f);
    if (top < 0) {
        set_headline("No wind forecast", COLOR_PLAIN);
        lv_label_set_text(s_detail, "");
    } else {
        const float v = s_fc->hours[top].wind_ms;
        if (v >= WIND_RED) {
            set_headline("Strong wind tonight", COLOR_RED);
        } else if (v >= WIND_AMBER) {
            set_headline("Breezy tonight", COLOR_AMBER);
        } else {
            set_headline("Light wind tonight", COLOR_GREEN);
        }
        hour_text(at, sizeof(at), top);
        snprintf(text, sizeof(text), "Strongest %d %s at %s", (int)lroundf(to_speed(v)),
                 speed_unit(), at);
        lv_label_set_text(s_detail, text);
    }
    set_now_value("Now", 0, COLOR_LINE, g->pt[0].a, 0, imperial() ? " mph" : " km/h");
    snprintf(text, sizeof(text), "%d %s or more", (int)lroundf(to_speed(WIND_AMBER)), speed_unit());
    snprintf(red, sizeof(red), "%d %s or more", (int)lroundf(to_speed(WIND_RED)), speed_unit());
    set_band_keys(text, red);
}

static void fill_temp(void)
{
    char text[96], run[40], at[16], red[32];
    const float k = imperial() ? 1.8f : 1.0f;
    lv_label_set_text(s_title, "TEMPERATURE AND DEW POINT");
    fit_y_axis(false);

    astro_dew_t dew;
    astro_analyze_dew(s_fc, s_night.night_start, s_night.night_count, &dew);
    switch (dew.level) {
    case ASTRO_DEW_HEAVY:
        set_headline(dew.frost ? "Heavy frost tonight" : "Heavy dew tonight", COLOR_RED);
        break;
    case ASTRO_DEW_LIKELY:
        set_headline(dew.frost ? "Frost likely tonight" : "Dew likely tonight", COLOR_AMBER);
        break;
    case ASTRO_DEW_NONE:
        set_headline("Dew unlikely tonight", COLOR_GREEN);
        break;
    default:
        set_headline("No dew forecast", COLOR_PLAIN);
        break;
    }
    if (dew.closest < 0) {
        lv_label_set_text(s_detail, "");
    } else {
        const int gap = (int)lroundf(dew.gap_min_c * k);
        hour_text(at, sizeof(at), dew.closest);
        if (dew.count > 0) {
            run_text(run, sizeof(run), dew.start, dew.count);
            snprintf(text, sizeof(text), "%s, closest %d%s at %s", run, gap, temp_unit(), at);
        } else {
            snprintf(text, sizeof(text), "Closest %d%s at %s", gap, temp_unit(), at);
        }
        lv_label_set_text(s_detail, text);
    }
    set_now_value("Air", 0, COLOR_AIR, g->pt[0].a, 0, temp_unit());
    set_now_value("Dew point", 1, COLOR_DEW, g->pt[0].b, 0, temp_unit());
    snprintf(text, sizeof(text), "Under %d%s apart", (int)lroundf(ASTRO_DEW_LIKELY_C * k), temp_unit());
    snprintf(red, sizeof(red), "Within %d%s", (int)lroundf(ASTRO_DEW_HEAVY_C * k), temp_unit());
    set_band_keys(text, red);
}

static float dark_limit(void)
{
    return s_night.twilight_only ? ASTRO_NAUT_DARK_DEG : ASTRO_DARK_DEG;
}

/* The forecast hours from now on, for every tile except the Moon. */
static void load_hours(void)
{
    g->step_s = 3600;
    g->steps = HOURS;
    g->color_a = s_metric == TONIGHT_TEMP ? COLOR_AIR : COLOR_LINE;
    g->color_fill = COLOR_RANGE;

    for (int i = 0; i < s_fc->count && g->count < HOURS; i++) {
        const astro_hour_t *h = &s_fc->hours[i];
        if (h->utc + 3600u <= s_now) {
            continue;
        }
        if (g->count == 0) {
            g->first = h->utc;
        }
        const uint32_t pos = (h->utc - g->first) / 3600u;
        if (pos >= HOURS) {
            break;
        }
        point_t p = { .pos = (uint8_t)pos, .band = (uint8_t)band_for(h),
                      .dark = sun_elevation_deg(s_lat, s_lon, h->utc + 1800u) < dark_limit(),
                      .a = hour_value(h), .b = NAN, .lo = NAN, .hi = NAN };
        if (s_metric == TONIGHT_CLOUD) {
            p.lo = h->cloud_min;
            p.hi = h->cloud_max;
        } else if (s_metric == TONIGHT_WIND) {
            p.a = to_speed(h->wind_ms);
        } else if (s_metric == TONIGHT_TEMP) {
            p.a = to_temp(h->temp_c);
            p.b = to_temp(h->dew_c);
        }
        g->pt[g->count++] = p;
    }
}

/* Points and texts for the Moon, sunset to sunrise. */
static void load_moon(void)
{
    char text[96], t1[16], t2[16];
    const moon_night_t *m = s_moon;     /* the page computed it with dark_limit() */
    const uint32_t mid = s_fc->hours[s_night.night_start].utc + (uint32_t)s_night.night_count * 1800u;
    if (!m || m->count == 0) {
        return;
    }

    g->step_s = MOON_NIGHT_STEP_S;
    g->steps = g->count = m->count;
    g->first = m->start;
    g->color_a = g->color_fill = COLOR_MOON;
    for (int i = 0; i < m->count; i++) {
        /* Draw down to the horizon, then stop. */
        const bool drawn = m->alt[i] > 0.0f || (i > 0 && m->alt[i - 1] > 0.0f) ||
                           (i + 1 < m->count && m->alt[i + 1] > 0.0f);
        const float alt = drawn ? fmaxf(m->alt[i], 0.0f) : NAN;
        g->pt[i] = (point_t){ .pos = (uint8_t)i,
                              .band = moon_night_is_free(m, i, dark_limit()) ? BAND_GREEN : BAND_NONE,
                              .dark = m->sun[i] < dark_limit(),
                              .a = alt, .b = NAN, .lo = drawn ? 0.0f : NAN, .hi = alt };
    }
    set_y_axis(0, 30, 3);
    const uint32_t end = m->start + (uint32_t)(m->count - 1) * MOON_NIGHT_STEP_S;
    g->now = s_now >= m->start && s_now <= end ? s_now : 0;

    lv_label_set_text(s_title, "MOON ALTITUDE");
    format_minute(t1, sizeof(t1), m->rise);
    format_minute(t2, sizeof(t2), m->set);
    if (m->rise && m->set) {
        if (m->rise < m->set) {
            snprintf(text, sizeof(text), "Moon up %s to %s", t1, t2);
        } else {
            snprintf(text, sizeof(text), "Moon down %s to %s", t2, t1);
        }
    } else if (m->rise) {
        snprintf(text, sizeof(text), "Moonrise %s", t1);
    } else if (m->set) {
        snprintf(text, sizeof(text), "Moonset %s", t2);
    } else {
        snprintf(text, sizeof(text), "%s", m->up_at_start ? "Moon up all night" : "No moon tonight");
    }
    set_headline(text, COLOR_PLAIN);

    if (m->free_end > m->free_start) {
        format_minute(t1, sizeof(t1), m->free_start);
        format_minute(t2, sizeof(t2), m->free_end);
        snprintf(text, sizeof(text), "Dark with no moon %s to %s", t1, t2);
        lv_label_set_text(s_detail, text);
    } else {
        lv_label_set_text(s_detail, "No dark hours without the moon");
    }

    moon_state_t phase;
    moon_compute((time_t)mid, (double)s_lat, (double)s_lon, &phase);
    snprintf(text, sizeof(text), "%d%% %s", (int)lroundf(phase.illum * 100.0f),
             phase.phase_name ? phase.phase_name : "");
    set_value(0, COLOR_MOON, text);
    if (m->alt[m->peak] > 0.0f) {
        /* The half hour rounds to the nearest hour. */
        nina_tonight_format_hour(t1, sizeof(t1),
                                 m->start + (uint32_t)m->peak * MOON_NIGHT_STEP_S + 1800u);
        snprintf(text, sizeof(text), "Highest %d\xC2\xB0, %s", (int)lroundf(m->alt[m->peak]), t1);
        set_value(1, COLOR_PLAIN, text);
    }
    set_key(0, COLOR_GREEN, band_opa(BAND_GREEN), "Dark, no moon");
    set_key(1, COLOR_DARK, LV_OPA_COVER, "Dark sky");
    set_key(2, COLOR_NOW, LV_OPA_70, g->now ? "Now" : "");
}

/* ---- Layout ------------------------------------------------------------ */

static void place_axis_labels(void)
{
    const lv_area_t a = {               /* plot area in view coordinates */
        PLOT_LEFT, PLOT_TOP, s_size - 1, s_size - PLOT_BOTTOM - 1
    };
    const char *suffix = s_metric == TONIGHT_CLOUD ? "%"
                       : s_metric == TONIGHT_TEMP || s_metric == TONIGHT_MOON ? "\xC2\xB0" : "";
    for (int i = 0; i <= Y_INTERVALS; i++) {
        if (i > g->y_count) {
            lv_label_set_text(s_y_label[i], "");
            continue;
        }
        const int v = g->y_min + i * g->y_step;
        lv_label_set_text_fmt(s_y_label[i], "%d%s", v, suffix);
        lv_obj_set_y(s_y_label[i], plot_y(&a, (float)v) - 11);
    }

    const int span_h = g->steps * g->step_s / 3600;
    const int every = span_h > 24 ? 6 : span_h > 15 ? 3 : 2;
    const uint32_t end = g->first + (uint32_t)(g->steps * g->step_s);
    int used = 0;
    /* Local hours can start on any quarter hour of UTC. */
    for (uint32_t t = (g->first + 899u) / 900u * 900u; t < end && used < X_LABELS; t += 900u) {
        const time_t tt = (time_t)t;
        struct tm tm;
        localtime_r(&tt, &tm);
        if (tm.tm_min != 0 || tm.tm_hour % every != 0) {
            continue;
        }
        char text[16];
        if (tm.tm_hour == 0 && span_h > 24) {
            strftime(text, sizeof(text), "%a", &tm);    /* the day starting here */
        } else {
            nina_tonight_format_hour(text, sizeof(text), t);
        }
        const float step = (float)(t - g->first) / (float)g->step_s + 0.5f;
        const int x = plot_x(&a, step) - X_LABEL_W / 2;
        lv_label_set_text(s_x_label[used], text);
        lv_obj_set_x(s_x_label[used], x + X_LABEL_W > s_size ? s_size - X_LABEL_W : x);
        used++;
    }
    for (; used < X_LABELS; used++) {
        lv_label_set_text(s_x_label[used], "");
    }
}

static void color_label(lv_obj_t *label, uint32_t color)
{
    if (color == COLOR_PLAIN) {
        ui_set_theme_text_color(label, UI_THEME_COLOR(text_color));
    } else {
        lv_obj_set_style_text_color(label, nina_tonight_color(color), 0);
    }
}

static void apply_colors(void)
{
    /* Red night would turn a red warning into the dimmest text. */
    color_label(s_headline, theme_is_red_night(current_theme) ? COLOR_PLAIN : g->headline_color);
    color_label(s_value[0], g->value_color[0]);
    color_label(s_value[1], g->value_color[1]);
    for (int i = 0; i < KEYS; i++) {
        lv_obj_set_style_bg_color(s_key_swatch[i], nina_tonight_color(g->key_color[i]), 0);
        lv_obj_set_style_bg_opa(s_key_swatch[i], g->key_opa[i], 0);
    }
}

static void refresh(void)
{
    g->count = 0;
    g->now = 0;
    set_value(0, COLOR_PLAIN, "");
    set_value(1, COLOR_PLAIN, "");
    if (s_metric == TONIGHT_MOON) {
        load_moon();
    } else {
        load_hours();
    }
    if (g->count == 0) {
        nina_tonight_graph_close();
        return;
    }
    switch (s_metric) {
    case TONIGHT_CLOUD:        fill_cloud(); break;
    case TONIGHT_SEEING:       fill_seeing(); break;
    case TONIGHT_TRANSPARENCY: fill_transparency(); break;
    case TONIGHT_WIND:         fill_wind(); break;
    case TONIGHT_TEMP:         fill_temp(); break;
    default:                   break;       /* load_moon() did it all */
    }
    place_axis_labels();
    apply_colors();
    lv_obj_invalidate(s_plot);
}

/* ---- Public ------------------------------------------------------------ */

static lv_obj_t *label_at(lv_obj_t *parent, const lv_font_t *font, int x, int y)
{
    lv_obj_t *l = ui_label(parent, "", font, UI_THEME_COLOR(text_color));
    lv_obj_set_pos(l, x, y);
    return l;
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    nina_tonight_graph_close();
}

bool nina_tonight_graph_create(lv_obj_t *parent, int view_w, int w, void (*closed)(void))
{
    if (!g) {
        g = heap_caps_calloc(1, sizeof(*g), MALLOC_CAP_SPIRAM);
        if (!g) {
            return false;
        }
    }
    g->count = 0;
    s_fc = NULL;
    s_closed = closed;
    s_size = w;

    s_view = lv_obj_create(parent);
    lv_obj_remove_style_all(s_view);
    lv_obj_set_size(s_view, view_w, view_w);
    lv_obj_remove_flag(s_view, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_view, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *inner = s_view;       /* holds everything but the title and button */
    if (SCREEN_ROUND) {
        inner = lv_obj_create(s_view);
        lv_obj_remove_style_all(inner);
        lv_obj_set_size(inner, w, w);
        lv_obj_center(inner);
        lv_obj_remove_flag(inner, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        s_title    = label_at(s_view, &lv_font_montserrat_18, 0, 0);
        lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, ui_page_inset() - 38);
        s_headline = label_at(inner, &lv_font_montserrat_28, 0, 0);
        s_detail   = label_at(inner, &lv_font_montserrat_18, 0, 38);
        s_value[0] = label_at(inner, &lv_font_montserrat_20, 0, 70);
        s_value[1] = label_at(inner, &lv_font_montserrat_20, w / 2, 70);
    } else {
        s_title    = label_at(inner, &lv_font_montserrat_20, 0, 0);
        s_headline = label_at(inner, &lv_font_montserrat_32, 0, 34);
        s_detail   = label_at(inner, &lv_font_montserrat_20, 0, 80);
        s_value[0] = label_at(inner, &lv_font_montserrat_24, 0, 126);
        s_value[1] = label_at(inner, &lv_font_montserrat_24, w / 2, 126);
    }

    s_back = lv_button_create(s_view);
    lv_obj_remove_style_all(s_back);
    if (SCREEN_ROUND) {
        nina_tonight_place_round_button(s_back);
    } else {
        lv_obj_set_size(s_back, BACK_W, BACK_H);
        lv_obj_align(s_back, LV_ALIGN_TOP_RIGHT, 0, 0);
    }
    lv_obj_set_style_radius(s_back, 14, 0);
    lv_obj_set_style_bg_opa(s_back, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_back, back_cb, LV_EVENT_CLICKED, NULL);
    s_back_label = ui_label(s_back, LV_SYMBOL_LEFT, &lv_font_montserrat_24,
                            UI_THEME_COLOR(text_color));
    lv_obj_center(s_back_label);

    s_plot = lv_obj_create(inner);
    lv_obj_remove_style_all(s_plot);
    lv_obj_set_pos(s_plot, PLOT_LEFT, PLOT_TOP);
    lv_obj_set_size(s_plot, w - PLOT_LEFT, w - PLOT_TOP - PLOT_BOTTOM + DARK_STRIP_H);
    lv_obj_remove_flag(s_plot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_plot, plot_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    for (int i = 0; i <= Y_INTERVALS; i++) {
        s_y_label[i] = label_at(inner, &lv_font_montserrat_18, 0, 0);
        lv_obj_set_width(s_y_label[i], PLOT_LEFT - 8);
        lv_obj_set_style_text_align(s_y_label[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    for (int i = 0; i < X_LABELS; i++) {
        s_x_label[i] = label_at(inner, SCREEN_ROUND ? &lv_font_montserrat_14 : &lv_font_montserrat_16,
                                0, w - PLOT_BOTTOM + 14);
        lv_obj_set_width(s_x_label[i], X_LABEL_W);
        lv_obj_set_style_text_align(s_x_label[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    for (int i = 0; i < KEYS; i++) {
        const int x = i * w / KEYS;
        s_key_swatch[i] = lv_obj_create(inner);
        lv_obj_remove_style_all(s_key_swatch[i]);
        lv_obj_set_size(s_key_swatch[i], 16, 16);
        lv_obj_set_pos(s_key_swatch[i], x, w - 20);
        lv_obj_remove_flag(s_key_swatch[i], LV_OBJ_FLAG_CLICKABLE);
        s_key_label[i] = label_at(inner, &lv_font_montserrat_16, x + 22, w - 21);
    }
    return true;
}

bool nina_tonight_graph_visible(void)
{
    return s_view && !lv_obj_has_flag(s_view, LV_OBJ_FLAG_HIDDEN);
}

void nina_tonight_graph_open(tonight_metric_t metric)
{
    if (s_view && s_fc && !nina_tonight_graph_visible()) {
        lv_obj_remove_flag(s_view, LV_OBJ_FLAG_HIDDEN);
        nav_arbiter_notify_modal_open();
        s_metric = metric;
        refresh();
    }
}

void nina_tonight_graph_close(void)
{
    if (nina_tonight_graph_visible()) {
        lv_obj_add_flag(s_view, LV_OBJ_FLAG_HIDDEN);
        nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
        if (s_closed) {
            s_closed();
        }
    }
}

void nina_tonight_graph_destroy(void)
{
    nina_tonight_graph_close();
    if (s_view) {
        lv_obj_delete(s_view);
        s_view = NULL;
    }
    s_fc = NULL;
    s_moon = NULL;
}

void nina_tonight_graph_update(const astro_forecast_t *fc, const astro_night_t *night,
                               const moon_night_t *moon, float lat, float lon, uint32_t now)
{
    s_fc = fc;
    s_night = *night;
    s_moon = moon;
    s_lat = lat;
    s_lon = lon;
    s_now = now;
    if (nina_tonight_graph_visible()) {
        refresh();
    }
}

void nina_tonight_graph_apply_theme(void)
{
    if (!s_view) {
        return;
    }
    ui_set_theme_text_color(s_title, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(s_detail, UI_THEME_COLOR(text_color));
    ui_set_theme_text_color(s_back_label, UI_THEME_COLOR(text_color));
    if (current_theme) {
        lv_obj_set_style_bg_color(s_back, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_color(s_back, lv_color_hex(current_theme->progress_color), LV_STATE_PRESSED);
    }
    if (nina_tonight_graph_visible()) {
        refresh();                      /* band strength depends on the theme */
    }
}
