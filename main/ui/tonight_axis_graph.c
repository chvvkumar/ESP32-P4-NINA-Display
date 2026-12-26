/* tonight_axis_graph.c - the graph screens of the Tonight page (cloud, seeing,
 * transparency, wind, temperature) and the Moon screen, on a time axis. Shared
 * by the square and landscape layouts; positions in tonight_axis_geom.h.
 *
 * Each screen is one object drawn from an LV_EVENT_DRAW_MAIN_END callback out
 * of a PSRAM copy of the data, invalidated only when that copy or the theme
 * changes. */

#include "tonight_axis_graph.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nina_nav_arbiter.h"
#include "nina_tonight.h"
#include "screen_geom.h"
#include "tonight_axis_geom.h"
#include "tonight_geom.h"
#include "tonight_layout.h"                  /* tonight_limits_from_config() */
#include "ui_helpers.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_montserrat_bold_22);
LV_FONT_DECLARE(lv_font_montserrat_bold_28);

#define NO_GRAPH TONIGHT_METRICS
#define TL_DEG "\xC2\xB0"

/* sq_graph and sq_moon (gen.py) colours. */
#define C_GGRID     T_LINE
#define C_LIMIT     0x94a3b8u
#define C_LIMIT_TXT T_TEXT
#define C_BAND      0x64748bu
#define C_DEW       0x38bdf8u
#define C_ICE       0x7dd3fcu
#define C_FROST_OFF 0x1f2937u
#define C_NIGHT     0x0c1426u
#define C_SHADE     0x000000u
#define C_TAG       T_TEXT
#define C_MOONC     0xfde68au
#define C_MOON_FILL 0x2a2410u
#define C_MOON_DOWN 0x6b6b6bu
#define C_MGRID     T_LINE
#define C_BRACKET   0x16a34au
#define C_BRACKET_TXT 0x4ade80u

#define F16  0
#define FB28 1
#define FB22 2
#define F20  3
#define F18  4
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define F44  5
#define F36  6
static const lv_font_t *const k_ghead_ladder[] = {
    &lv_font_montserrat_36, &lv_font_montserrat_32, &lv_font_montserrat_bold_28,
};
static const lv_font_t *const k_gsub_ladder[] = {
    &lv_font_montserrat_22, &lv_font_montserrat_20, &lv_font_montserrat_18,
};
static const lv_font_t *const k_gfont[] = {
    &lv_font_montserrat_16, &lv_font_montserrat_bold_28, &lv_font_montserrat_bold_22,
    &lv_font_montserrat_20, &lv_font_montserrat_18, &lv_font_montserrat_44,
    &lv_font_montserrat_36,
};
/* Moon tile values: 44 stepping down to fit the tile. */
static const int k_tile_ladder[] = { F44, F36, FB28, FB22, F20 };
#else
static const lv_font_t *const k_ghead_ladder[] = {
    &lv_font_montserrat_bold_28, &lv_font_montserrat_bold_22, &lv_font_montserrat_20,
};
static const lv_font_t *const k_gsub_ladder[] = {
    &lv_font_montserrat_18, &lv_font_montserrat_16, &lv_font_montserrat_14,
};
static const lv_font_t *const k_gfont[] = {
    &lv_font_montserrat_16, &lv_font_montserrat_bold_28, &lv_font_montserrat_bold_22,
    &lv_font_montserrat_20, &lv_font_montserrat_18,
};
/* Moon tile values: bold 28 stepping down to fit the tile. */
static const int k_tile_ladder[] = { FB28, FB22, F20, F18, F16 };
#endif
#define TILE_ROOM (MT_W - 2 * MT_PAD)

/* Moon tiles, design coordinates. */
static const struct {
    int x, y;
} k_mtile[3] = MT_POS;

/* Tonight's sunset, dark span and sunrise, ordered. */
typedef struct {
    bool     ok;
    uint32_t set, ds, de, rise;
} tl_night_t;

/* A time axis: t0..t1 onto design x0..x1. */
typedef struct {
    float    x0, x1;
    uint32_t t0, t1;
} tl_axis_t;

/* One word on a graph screen, formatted before the draw. */
typedef struct {
    int      x1, y, x2;
    int      font;                                  /* index into k_gfont */
    int      align;                                 /* lv_text_align_t */
    uint32_t rgb;
    char     s[48];
} tg_text_t;

/* What a graph or the Moon screen is drawn from; compared like tl_data_t. */
typedef struct {
    int      metric;                                /* tonight_metric_t */
    uint32_t now;                                   /* whole minutes, in seconds */
    bool     now_on;
    int      pill_x, pill_w;                        /* Now pill, design x */
    float    freeze;                                /* freezing line; NAN off the temperature graph */
    tl_night_t nt;
    tonight_graph_t g;
    bool     moon_ok;
    uint32_t t0, t1;                                /* Moon axis */
    uint32_t ms, me;                                /* moonless span; 0, 0 when none */
    float    now_alt;
    moon_night_t moon;
    int      ntext;
    tg_text_t text[G_TEXTS];
} tg_data_t;

typedef struct {
    /* update()'s inputs. */
    tonight_view_t view;
    const astro_forecast_t *fc;                     /* valid until the next update */
    astro_night_t night;
    astro_dew_t   dew;
    moon_night_t  moon;
    bool          have_moon;
    bool          have;                             /* a night is shown */
    uint32_t      now_utc;
    tg_data_t     gcur, gnext;
} tl_block_t;

static tl_block_t *s_blk;                           /* PSRAM */
static int         s_off;                           /* design origin to root origin */
static int         s_root_w;
static tonight_metric_t s_graph = NO_GRAPH;         /* the open graph, NO_GRAPH when none */
static void      (*s_on_change)(bool open);

static lv_obj_t *s_gview, *s_gdraw, *s_gback, *s_gname, *s_ghead, *s_gsub;
static lv_obj_t *s_mtile[3];                        /* Moon screen tiles, under the drawing */

static int R(int v)
{
    return v - s_off;
}

/* The one colour helper. A data colour takes the Red Night remap, then the
 * colour brightness setting. A theme role takes the theme's own colour: text
 * with the colour brightness setting, surfaces as they are (as the shared box
 * style and the classic layout's buttons do). Before any theme, the mockup's. */
lv_color_t col(uint32_t rgb)
{
    static const uint32_t k_mockup[] = { 0, 0x8b93a1u, 0xe5e5e5u, 0x050505u, 0x0a0a0au, 0x222222u, 0x222222u };
    const uint32_t role = rgb >> 24;
    if (role == 0 || role >= sizeof(k_mockup) / sizeof(k_mockup[0])) {
        return nina_tonight_color(rgb & 0xFFFFFFu);
    }
    const theme_t *t = current_theme;
    if (!t) {
        return nina_tonight_color(k_mockup[role]);
    }
    const int gb = app_config_get()->color_brightness;
    switch (rgb) {
    case T_LABEL: return lv_color_hex(app_config_apply_brightness(t->label_color, gb));
    case T_TEXT:  return lv_color_hex(app_config_apply_brightness(t->text_color, gb));
    case T_BG:    return lv_color_hex(t->bg_main);
    case T_BOX:   return lv_color_hex(t->bento_bg);
    case T_LINE:  return lv_color_hex(t->bento_border);
    default:      return lv_color_hex(t->progress_color);
    }
}

/* A label remembers its raw colour in its user data, so a theme change can
 * repaint every label from one walk. */
void set_color(lv_obj_t *label, uint32_t rgb)
{
    lv_obj_set_user_data(label, (void *)(uintptr_t)rgb);
    lv_obj_set_style_text_color(label, col(rgb), 0);
}

lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    set_color(l, rgb);
    lv_obj_set_pos(l, x, y);
    return l;
}

lv_obj_t *plain_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

void paint_labels(lv_obj_t *obj)
{
    const uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            lv_obj_set_style_text_color(child, col((uint32_t)(uintptr_t)lv_obj_get_user_data(child)), 0);
        } else {
            paint_labels(child);
        }
    }
}

/* Pressed colour of a tappable box; the box itself wears the shared style. */
void paint_button(lv_obj_t *b)
{
    lv_obj_set_style_bg_color(b, col(C_BTN_DOWN), LV_STATE_PRESSED);
}

/* The shared widget look (the widget panel style setting), no padding so the
 * children keep their design positions. */
void bento(lv_obj_t *o)
{
    lv_obj_add_style(o, &style_bento_box, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    ui_styles_set_widget_draw_cbs(o);
}

tonight_units_t units_now(void)
{
    const app_config_t *cfg = app_config_get();
    const tonight_units_t u = {
        .metric    = cfg->weather_units != 0,
        .clock_24h = cfg->weather_time_format == 1,
        .compact   = false,
    };
    return u;
}

void fill(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int radius)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = col(rgb);
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    const lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int width)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = col(rgb);
    d.width = width;
    d.opa = LV_OPA_COVER;
    d.p1 = (lv_point_precise_t){ x1, y1 };
    d.p2 = (lv_point_precise_t){ x2, y2 };
    lv_draw_line(layer, &d);
}

/* Back looks like the classic graph screen's: border colour, accent pressed. */
static void paint_back(void)
{
    lv_obj_set_style_bg_color(s_gback, col(C_BTN_LINE), 0);
    paint_button(s_gback);
}

/* ---- Graph screens: shared helpers ------------------------------------- */

static const char *const k_lane_name[TONIGHT_TEMP + 1] = { "Cloud", "Seeing", "Clarity", "Wind", "Frost" };
/* Band word placement per graph (SQG zx, zfrac). */
static const int   k_zone_x[TONIGHT_TEMP] = { G_ZX, G_ZX_SEEING, G_ZX, G_ZX };
static const float k_zone_f[TONIGHT_TEMP] = { 0.5f, 0.6f, 0.25f, 0.5f };
static const char *const k_wday[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void copy_text(char *out, size_t size, const char *s)
{
    size_t n = strlen(s);
    if (n >= size) {
        n = size - 1;
    }
    memcpy(out, s, n);
    out[n] = '\0';
}

static int text_w(int font, const char *s)
{
    lv_point_t p;
    lv_text_get_size(&p, s, k_gfont[font], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)p.x;
}

/* "30", "1.5", "-4": whole numbers plain, else one decimal. */
static void fmt_num(char *out, size_t size, float v, const char *suffix)
{
    char text[32];
    const int t = (int)floorf(v * 10.0f + 0.5f);
    const int a = abs(t);
    if (a % 10 == 0) {
        snprintf(text, sizeof(text), "%s%d%s", t < 0 ? "-" : "", a / 10, suffix);
    } else {
        snprintf(text, sizeof(text), "%s%d.%d%s", t < 0 ? "-" : "", a / 10, a % 10, suffix);
    }
    copy_text(out, size, text);
}

static void add_text(tg_data_t *d, int x, int y, lv_text_align_t align, int font, uint32_t rgb, const char *s)
{
    if (d->ntext >= G_TEXTS || !s || s[0] == '\0') {
        return;
    }
    tg_text_t *t = &d->text[d->ntext++];
    t->x1 = align == LV_TEXT_ALIGN_LEFT ? x : align == LV_TEXT_ALIGN_RIGHT ? x - 400 : x - 200;
    t->x2 = t->x1 + 400;
    t->y = y;
    t->font = font;
    t->align = (int)align;
    t->rgb = rgb;
    copy_text(t->s, sizeof(t->s), s);
}

static float axx(const tl_axis_t *a, uint32_t utc)
{
    return tg_lane_x(a->x0, a->x1, a->t0, a->t1, utc);
}

/* 48 hourly points: utc[0] at G_X0, each hour G_PX on, half an hour of
 * margin either side for the cells and the darkness bar. */
static tl_axis_t graph_axis(const tonight_graph_t *g)
{
    const tl_axis_t a = {
        (float)G_X0 - G_PX * 0.5f, (float)G_X1 + G_PX * 0.5f,
        g->utc[0] - 1800u, g->utc[0] + 47u * 3600u + 1800u,
    };
    return a;
}

static float yv(const tonight_graph_t *g, float v)
{
    if (!(g->vmax > g->vmin)) {
        return (float)G_YB;
    }
    const float t = (clampf(v, g->vmin, g->vmax) - g->vmin) / (g->vmax - g->vmin);
    return (float)G_YB - t * (float)(G_YB - G_YT);
}

static float ya(float alt)
{
    return (float)M_YH - clampf(alt, -30.0f, 80.0f) * M_KD;
}

static uint32_t shift_day(uint32_t t, int k)
{
    return k < 0 ? t - 86400u : t + (uint32_t)k * 86400u;
}

/* Tonight from the view and the Moon samples (sunset and sunrise), as on the
 * main screen. Fields only: the padding stays as memset left it. */
static void night_times(tl_night_t *nt, const tonight_view_t *v, const moon_night_t *m)
{
    const bool dark = v->dark_end_utc > v->dark_start_utc;
    uint32_t set = 0, rise = 0;
    if (m && m->count > 0) {
        set = m->start;
        rise = m->start + (uint32_t)(m->count - 1) * MOON_NIGHT_STEP_S;
    } else if (dark) {
        set = v->dark_start_utc;
        rise = v->dark_end_utc;
    }
    nt->ok = rise > set;
    if (!nt->ok) {
        return;
    }
    nt->set = set;
    nt->rise = rise;
    nt->ds = dark ? clamp_u(v->dark_start_utc, set, rise) : set;
    nt->de = dark ? clamp_u(v->dark_end_utc, nt->ds, rise) : set;
}

static void fill_opa(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int radius, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = col(rgb);
    d.bg_opa = opa;
    d.radius = radius;
    const lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

static void seg(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t rgb, int width, int dash)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = col(rgb);
    d.width = width;
    d.opa = LV_OPA_COVER;
    d.round_start = dash == 0 && width > 2;
    d.round_end = d.round_start;
    d.dash_width = dash;
    d.dash_gap = dash;
    d.p1 = (lv_point_precise_t){ x1, y1 };
    d.p2 = (lv_point_precise_t){ x2, y2 };
    lv_draw_line(layer, &d);
}

static void tri(lv_layer_t *layer, int dx, int dy, float ax_, float ay, float bx, float by, float cx, float cy,
                uint32_t rgb, lv_opa_t opa)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = col(rgb);
    d.opa = opa;
    d.p[0] = (lv_point_precise_t){ dx + ipx(ax_), dy + ipx(ay) };
    d.p[1] = (lv_point_precise_t){ dx + ipx(bx), dy + ipx(by) };
    d.p[2] = (lv_point_precise_t){ dx + ipx(cx), dy + ipx(cy) };
    lv_draw_triangle(layer, &d);
}

static void dot(lv_layer_t *layer, int x, int y, uint32_t rgb)
{
    fill(layer, x - 7, y - 7, x + 7, y + 7, rgb, LV_RADIUS_CIRCLE);
}

/* One darkness bar run, 1 px clear of its neighbours (as dark_run). */
static void bar_run(lv_layer_t *layer, int dx, int dy, const tl_axis_t *a, int y, int h,
                    uint32_t ta, uint32_t tb, tonight_zone_t zone)
{
    ta = clamp_u(ta, a->t0, a->t1);
    tb = clamp_u(tb, a->t0, a->t1);
    if (tb <= ta) {
        return;
    }
    const int x1 = ipx(axx(a, ta)) + 1, x2 = ipx(axx(a, tb)) - 2;
    if (x2 > x1) {
        fill(layer, dx + x1, dy + y, dx + x2, dy + y + h - 1, tonight_zone_cell_rgb(zone), 4);
    }
}

/* Day poor, twilight fair, dark good; nights kmin..kmax are tonight shifted
 * by whole days (the 48 hour graphs repeat tonight's times). */
static void dark_bar(lv_layer_t *layer, int dx, int dy, const tl_axis_t *a, int y, int h,
                     const tl_night_t *nt, int kmin, int kmax)
{
    uint32_t t = a->t0;
    for (int k = kmin; k <= kmax; k++) {
        const uint32_t s = shift_day(nt->set, k), ds = shift_day(nt->ds, k);
        const uint32_t de = shift_day(nt->de, k), r = shift_day(nt->rise, k);
        bar_run(layer, dx, dy, a, y, h, t, s, TONIGHT_ZONE_POOR);
        bar_run(layer, dx, dy, a, y, h, s, ds, TONIGHT_ZONE_FAIR);
        bar_run(layer, dx, dy, a, y, h, ds, de, TONIGHT_ZONE_GOOD);
        bar_run(layer, dx, dy, a, y, h, de, r, TONIGHT_ZONE_FAIR);
        if (r > t) {
            t = r;
        }
    }
    bar_run(layer, dx, dy, a, y, h, t, a->t1, TONIGHT_ZONE_POOR);
}

/* The darkness bar's label centred in tonight's dark run, when it fits. */
static void dark_label(tg_data_t *d, const tl_axis_t *a, int y, const char *label)
{
    if (!d->nt.ok || d->nt.de <= d->nt.ds || label[0] == '\0') {
        return;
    }
    const float x1 = axx(a, d->nt.ds), x2 = axx(a, d->nt.de);
    if (x2 - x1 >= (float)(text_w(F16, label) + 8)) {
        add_text(d, ipx((x1 + x2) * 0.5f), y, LV_TEXT_ALIGN_CENTER, F16, C_DARK_TXT, label);
    }
}

static void head_set(const char *name, const char *head, uint32_t rgb, const char *sub)
{
    /* Name and headline stop 12 px short of the Back button top right; the
     * line under them is below the button and takes the full width. */
    const int w_top = s_off + s_root_w - BACK_W + BACK_DX - 12 - HEAD_X;
    const int w = s_root_w - R(HEAD_X) - 8;
    ui_label_set_text(s_gname, name);       /* one short word */
    ui_label_set_text(s_ghead, head);
    if ((uint32_t)(uintptr_t)lv_obj_get_user_data(s_ghead) != rgb) {
        set_color(s_ghead, rgb);
    }
    ui_fit_label(s_ghead, k_ghead_ladder, 3, w_top);
    ui_label_set_text(s_gsub, sub);
    ui_fit_label(s_gsub, k_gsub_ladder, 3, w);
    set_hidden(s_gsub, sub[0] == '\0');
}

/* Now pill after the line, or before it where it would leave the panel. */
static void now_pill(tg_data_t *d, int xn, int y, const char *s, bool left_first, int xmin)
{
    const int w = text_w(F16, s) + 20;
    const int right = s_off + s_root_w - 4;
    int x = left_first ? xn - 6 - w : xn + 6;
    if (left_first && x < xmin) {
        x = xn + 6;
    } else if (!left_first && x + w > right) {
        x = xn - 6 - w;
    }
    d->pill_x = x;
    d->pill_w = w;
    add_text(d, x + 10, y + 2, LV_TEXT_ALIGN_LEFT, F16, C_NOW_TXT, s);
}

/* ---- Graph screens: the five metrics ------------------------------------ */

/* Bands bottom up: poor at the bottom when higher is better, else good. */
static tonight_zone_t band_zone(const tonight_graph_t *g, int k)
{
    if (k == 1) {
        return TONIGHT_ZONE_FAIR;
    }
    return (k == 0) == g->higher_better ? TONIGHT_ZONE_POOR : TONIGHT_ZONE_GOOD;
}

static bool has_zones(const tonight_graph_t *g)
{
    return !isnan(g->limit[0]) && !isnan(g->limit[1]);
}

static void band_bounds(const tonight_graph_t *g, float b[4])
{
    b[0] = g->vmin;
    b[1] = clampf(g->limit[0], g->vmin, g->vmax);
    b[2] = clampf(g->limit[1], b[1], g->vmax);
    b[3] = g->vmax;
}

static float grid_step(int metric, const tonight_graph_t *g)
{
    switch (metric) {
    case TONIGHT_CLOUD:        return 50.0f;
    case TONIGHT_SEEING:       return 1.0f;
    case TONIGHT_TRANSPARENCY: return g->vmax - g->vmin;
    default:                   return 10.0f;
    }
}

/* Value of @p s nearest design x, NAN when no point within 3 hours. */
static float value_at_x(const tonight_graph_t *g, const tl_axis_t *a, const float *s, int x)
{
    float best = NAN, dist = 3.5f * G_PX;
    for (int i = 0; i < g->count; i++) {
        const float dd = fabsf(axx(a, g->utc[i]) - (float)x);
        if (!isnan(s[i]) && dd < dist) {
            dist = dd;
            best = s[i];
        }
    }
    return best;
}

static float now_value(const tonight_graph_t *g, const float *s, uint32_t now)
{
    const int i = g->now_index;
    if (i < 0 || isnan(s[i])) {
        return NAN;
    }
    if (i + 1 < g->count && !isnan(s[i + 1]) && g->utc[i + 1] - g->utc[i] <= 3600u && now > g->utc[i]) {
        const float f = fminf((float)(now - g->utc[i]) / 3600.0f, 1.0f);
        return s[i] + (s[i + 1] - s[i]) * f;
    }
    return s[i];
}

static bool near_any(const int *ys, int n, int y)
{
    for (int i = 0; i < n; i++) {
        if (abs(ys[i] - y) < 20) {
            return true;
        }
    }
    return false;
}

/* A line name next to its line: above it by default, below when asked or
 * when above would leave the plot. */
static int tag_y(float yline, bool below)
{
    int y = below ? ipx(yline) + 8 : ipx(yline) - 30;
    if (y < G_YT + 32) {
        y = ipx(yline) + 8;
    }
    return y > G_YB - 24 ? G_YB - 24 : y;
}

static void graph_tags(tg_data_t *d, const tl_axis_t *a)
{
    const tonight_graph_t *g = &d->g;
    if (d->metric == (int)TONIGHT_CLOUD) {
        bool band = false;
        for (int i = 1; i < g->count && !band; i++) {
            band = !isnan(g->v2[i - 1]) && !isnan(g->v3[i - 1]) && !isnan(g->v2[i]) && !isnan(g->v3[i]);
        }
        int y_other = -100;
        const float hi = value_at_x(g, a, g->v3, 120);
        if (band && !isnan(hi)) {
            y_other = tag_y(yv(g, hi), false);
            add_text(d, 120, y_other, LV_TEXT_ALIGN_LEFT, F16, C_TAG, "Other models");
        }
        const float v = value_at_x(g, a, g->v, 150);
        if (!isnan(v)) {
            int y = tag_y(yv(g, v), false);
            if (abs(y - y_other) < 22) {
                y = tag_y(yv(g, v), true);
            }
            add_text(d, 150, y, LV_TEXT_ALIGN_LEFT, F16, C_LINE, "Astrospheric");
        }
    } else if (d->metric == (int)TONIGHT_TEMP) {
        const float v = value_at_x(g, a, g->v, 270), v2 = value_at_x(g, a, g->v2, 580);
        if (!isnan(v)) {
            add_text(d, 270, tag_y(yv(g, v), false), LV_TEXT_ALIGN_LEFT, F16, C_LINE, "Temperature");
        }
        if (!isnan(v2)) {
            add_text(d, 580, tag_y(yv(g, v2), true), LV_TEXT_ALIGN_LEFT, F16, C_DEW, "Dew point");
        }
        if (!isnan(d->freeze) && d->freeze >= g->vmin && d->freeze <= g->vmax) {
            add_text(d, 470, tag_y(yv(g, d->freeze), false), LV_TEXT_ALIGN_LEFT, F16, C_TAG, "Freezing");
        }
    }
}

/* Temperature lane: an hour is in the frost span the headline names. */
static bool in_frost(const tonight_graph_t *g, uint32_t utc)
{
    return g->frost_end_utc > g->frost_start_utc && utc >= g->frost_start_utc && utc < g->frost_end_utc;
}

/* The view's frost label centred over its span in the lane, when it fits.
 * Cells are centred on their hour, so a span edge is half a cell back. */
static void frost_label(tg_data_t *d, const tl_axis_t *a)
{
    const tonight_graph_t *g = &d->g;
    if (g->frost_end_utc <= g->frost_start_utc || g->frost_label[0] == '\0') {
        return;
    }
    const float x1 = axx(a, g->frost_start_utc) - G_PX * 0.5f, x2 = axx(a, g->frost_end_utc) - G_PX * 0.5f;
    if (x2 - x1 >= (float)(text_w(F16, g->frost_label) + 8)) {
        add_text(d, ipx((x1 + x2) * 0.5f), G_LY + 1, LV_TEXT_ALIGN_CENTER, F16, C_DARK_TXT, g->frost_label);
    }
}

static void graph_prep(tg_data_t *d)
{
    tl_block_t *b = s_blk;
    const tonight_view_t *v = &b->view;
    const tonight_units_t u = units_now();
    const tonight_metric_t m = s_graph;
    tonight_limits_t lim;
    char text[48];

    tonight_limits_from_config(app_config_get(), &lim);
    d->metric = (int)m;
    d->now = b->now_utc / 60u * 60u;
    tonight_graph_build(b->fc, &b->night, &b->dew, m, &u, &lim, b->now_utc, &d->g);
    night_times(&d->nt, v, b->have_moon ? &b->moon : NULL);
    d->freeze = m == TONIGHT_TEMP ? (u.metric ? 0.0f : 32.0f) : NAN;

    const tonight_graph_t *g = &d->g;
    head_set(g->name, g->headline, m == TONIGHT_TEMP ? C_ICE : tonight_zone_word_rgb(g->headline_zone),
             g->support);
    add_text(d, G_LBL_X, G_DK_Y + 2, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, "Dark");
    add_text(d, G_LBL_X, G_LY + 2, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, k_lane_name[m]);
    if (g->count <= 0) {
        return;
    }
    const tl_axis_t a = graph_axis(g);

    /* Tonight's dark times in the bar; "Dark" already leads it. */
    const char *dl = v->dark_label;
    if (strncmp(dl, "Dark ", 5) == 0) {
        dl += 5;
    }
    dark_label(d, &a, G_DK_Y + 2, dl);

    /* Band words inside their bands. */
    if (has_zones(g)) {
        float bb[4];
        band_bounds(g, bb);
        for (int k = 0; k < 3; k++) {
            const float ybot = yv(g, bb[k]), ytop = yv(g, bb[k + 1]);
            if (ybot - ytop >= 22.0f) {
                const tonight_zone_t z = band_zone(g, k);
                add_text(d, k_zone_x[m], ipx(ybot + (ytop - ybot) * k_zone_f[m]) - 10, LV_TEXT_ALIGN_RIGHT,
                         F16, tonight_zone_word_rgb(z), g->band_word[z - TONIGHT_ZONE_GOOD]);
            }
        }
    }

    /* Limit numbers on their dashed lines, then the scale where they leave room. */
    const char *suffix = m == TONIGHT_CLOUD ? "%" : m == TONIGHT_TEMP ? TL_DEG : "";
    int used[3], nused = 0;
    for (int j = 0; j < 2; j++) {
        if (!isnan(g->limit[j]) && g->limit[j] >= g->vmin && g->limit[j] <= g->vmax) {
            used[nused] = ipx(yv(g, g->limit[j]));
            fmt_num(text, sizeof(text), g->limit[j], suffix);
            add_text(d, G_LBL_X, used[nused++] - 10, LV_TEXT_ALIGN_RIGHT, F16, C_LIMIT_TXT, text);
        }
    }
    if (!isnan(d->freeze) && d->freeze >= g->vmin && d->freeze <= g->vmax) {
        used[nused] = ipx(yv(g, d->freeze));
        fmt_num(text, sizeof(text), d->freeze, suffix);
        add_text(d, G_LBL_X, used[nused++] - 10, LV_TEXT_ALIGN_RIGHT, F16, C_LIMIT_TXT, text);
    }
    float lstep = g->vmax - g->vmin;
    if (m == TONIGHT_TEMP) {
        lstep = lstep > 60.0f ? 20.0f : 10.0f;
    }
    if (lstep > 0.0f) {
        int n = 0;
        for (float s = g->vmin; s <= g->vmax + 0.01f && n < 24; s += lstep, n++) {
            const int y = ipx(yv(g, s));
            if (!near_any(used, nused, y)) {
                fmt_num(text, sizeof(text), s, suffix);
                add_text(d, G_LBL_X, y - 10, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, text);
            }
        }
    }

    graph_tags(d, &a);
    if (m == TONIGHT_TEMP) {
        frost_label(d, &a);
    }

    /* Axis: every six local hours, the day name at midnight. */
    for (int i = 0; i < g->count; i++) {
        struct tm tm;
        const time_t t = (time_t)g->utc[i];
        localtime_r(&t, &tm);
        if (tm.tm_hour % 6 == 0) {
            const int x = ipx(axx(&a, g->utc[i]));
            if (tm.tm_hour == 0) {
                add_text(d, x, G_AX_Y, LV_TEXT_ALIGN_CENTER, G_AX_FONT, C_BRIGHT, k_wday[tm.tm_wday % 7]);
            } else {
                tonight_format_hour(text, sizeof(text), g->utc[i], &u);
                add_text(d, x, G_AX_Y, LV_TEXT_ALIGN_CENTER, G_AX_FONT, C_BODY, text);
            }
        }
    }

    /* Now: line, dots and the pill with the value now. */
    if (g->now_index >= 0) {
        d->now_on = true;
        snprintf(text, sizeof(text), "Now %s", g->now_value);
        now_pill(d, ipx(axx(&a, d->now)), G_YT + 4, text, false, G_X0);
    }
}

static void series(lv_layer_t *layer, int dx, int dy, const tonight_graph_t *g, const tl_axis_t *a,
                   const float *s, uint32_t rgb)
{
    for (int i = 1; i < g->count; i++) {
        if (isnan(s[i - 1]) || isnan(s[i]) || g->utc[i] - g->utc[i - 1] > 3600u) {
            continue;
        }
        seg(layer, dx + ipx(axx(a, g->utc[i - 1])), dy + ipx(yv(g, s[i - 1])),
            dx + ipx(axx(a, g->utc[i])), dy + ipx(yv(g, s[i])), rgb, 4, 0);
    }
}

static void graph_draw(lv_layer_t *layer, int dx, int dy, const tg_data_t *d)
{
    const tonight_graph_t *g = &d->g;
    if (g->count <= 0) {
        return;
    }
    const tl_axis_t a = graph_axis(g);
    const bool zones = has_zones(g);

    if (d->nt.ok) {
        dark_bar(layer, dx, dy, &a, G_DK_Y, G_DK_H, &d->nt, -1, 1);
    }
    if (zones) {
        float bb[4];
        band_bounds(g, bb);
        for (int k = 0; k < 3; k++) {
            const int y1 = ipx(yv(g, bb[k + 1])), y2 = ipx(yv(g, bb[k])) - 1;
            if (y2 >= y1) {
                fill(layer, dx + G_X0, dy + y1, dx + G_X1, dy + y2, tonight_zone_tint_rgb(band_zone(g, k)), 0);
            }
        }
    }
    /* Night in the plot: shaded over the bands, solid without them. */
    if (d->nt.ok && d->nt.de > d->nt.ds) {
        for (int k = -1; k <= 1; k++) {
            const int x1 = ipx(fmaxf(axx(&a, shift_day(d->nt.ds, k)), (float)G_X0));
            const int x2 = ipx(fminf(axx(&a, shift_day(d->nt.de, k)), (float)G_X1));
            if (x2 > x1) {
                fill_opa(layer, dx + x1, dy + G_YT, dx + x2 - 1, dy + G_YB, zones ? C_SHADE : C_NIGHT, 0,
                         zones ? SHADE_OPA : LV_OPA_COVER);
            }
        }
    }
    const float step = grid_step(d->metric, g);
    if (step > 0.0f) {
        int n = 0;
        for (float s = g->vmin; s <= g->vmax + 0.01f && n < 24; s += step, n++) {
            const int y = ipx(yv(g, s));
            seg(layer, dx + G_X0, dy + y, dx + G_X1, dy + y, C_GGRID, 1, 0);
        }
    }
    for (int j = 0; j < 2; j++) {
        if (!isnan(g->limit[j]) && g->limit[j] >= g->vmin && g->limit[j] <= g->vmax) {
            const int y = ipx(yv(g, g->limit[j]));
            seg(layer, dx + G_X0, dy + y, dx + G_X1, dy + y, C_LIMIT, 2, 6);
        }
    }
    if (!isnan(d->freeze) && d->freeze >= g->vmin && d->freeze <= g->vmax) {
        const int y = ipx(yv(g, d->freeze));
        seg(layer, dx + G_X0, dy + y, dx + G_X1, dy + y, C_LIMIT, 2, 6);
    }
    /* Cloud: the other models' spread as quads under the line. */
    if (d->metric == (int)TONIGHT_CLOUD) {
        for (int i = 1; i < g->count; i++) {
            if (isnan(g->v2[i - 1]) || isnan(g->v3[i - 1]) || isnan(g->v2[i]) || isnan(g->v3[i]) ||
                g->utc[i] - g->utc[i - 1] > 3600u) {
                continue;
            }
            const float xa = axx(&a, g->utc[i - 1]), xb = axx(&a, g->utc[i]);
            const float a3 = yv(g, g->v3[i - 1]), b3 = yv(g, g->v3[i]);
            const float a2 = yv(g, g->v2[i - 1]), b2 = yv(g, g->v2[i]);
            tri(layer, dx, dy, xa, a3, xb, b3, xb, b2, C_BAND, BAND_OPA);
            tri(layer, dx, dy, xa, a3, xb, b2, xa, a2, C_BAND, BAND_OPA);
        }
    }
    series(layer, dx, dy, g, &a, g->v, C_LINE);
    if (d->metric == (int)TONIGHT_TEMP) {
        series(layer, dx, dy, g, &a, g->v2, C_DEW);
    }
    /* Lane strip: the hours in zone colours; temperature shows its frost hours. */
    for (int i = 0; i < g->count; i++) {
        const float xc = axx(&a, g->utc[i]);
        const int x1 = ipx(xc - G_PX * 0.5f + 0.5f), x2 = ipx(xc + G_PX * 0.5f - 0.5f) - 1;
        uint32_t rgb = tonight_zone_cell_rgb(g->zone[i]);
        if (d->metric == (int)TONIGHT_TEMP) {
            rgb = in_frost(g, g->utc[i]) ? C_ICE : C_FROST_OFF;
        }
        fill(layer, dx + x1, dy + G_LY, dx + x2, dy + G_LY + G_LH - 1, rgb, 2);
    }
    if (d->now_on) {
        const int xn = ipx(axx(&a, d->now));
        seg(layer, dx + xn, dy + G_YT, dx + xn, dy + G_YB, C_BRIGHT, 2, 0);
        const float n1 = now_value(g, g->v, d->now);
        if (!isnan(n1)) {
            dot(layer, dx + xn, dy + ipx(yv(g, n1)), C_LINE);
        }
        if (d->metric == (int)TONIGHT_TEMP) {
            const float n2 = now_value(g, g->v2, d->now);
            if (!isnan(n2)) {
                dot(layer, dx + xn, dy + ipx(yv(g, n2)), C_DEW);
            }
        }
        fill(layer, dx + d->pill_x, dy + G_YT + 4, dx + d->pill_x + d->pill_w - 1, dy + G_YT + 27, C_BRIGHT, 12);
    }
}

/* ---- Graph screens: the Moon -------------------------------------------- */

static tl_axis_t moon_axis(const tg_data_t *d)
{
    const tl_axis_t a = { (float)M_X0, (float)M_X1, d->t0, d->t1 };
    return a;
}

/* A tile value in the largest face of the ladder that fits the tile, kept on
 * the bold 28 line's centre. */
static void tile_value(tg_data_t *d, int tile, const char *s)
{
    const int n = (int)(sizeof(k_tile_ladder) / sizeof(k_tile_ladder[0]));
    int f = k_tile_ladder[n - 1];
    for (int i = 0; i < n; i++) {
        if (text_w(k_tile_ladder[i], s) <= TILE_ROOM) {
            f = k_tile_ladder[i];
            break;
        }
    }
    const int dy = (lv_font_get_line_height(k_gfont[FB28]) - lv_font_get_line_height(k_gfont[f])) / 2;
    add_text(d, k_mtile[tile].x + MT_PAD, k_mtile[tile].y + MT_VAL_Y + dy, LV_TEXT_ALIGN_LEFT, f, C_VALUE, s);
}

static void moon_prep(tg_data_t *d)
{
    tl_block_t *b = s_blk;
    const tonight_view_t *v = &b->view;
    const tonight_units_t u = units_now();
    const tonight_reading_t *lit = &v->reading[TONIGHT_MOON];
    char text[48], hour[16];

    d->metric = (int)TONIGHT_MOON;
    d->now = b->now_utc / 60u * 60u;
    d->now_alt = NAN;
    d->freeze = NAN;
    text[0] = '\0';
    if (lit->value[0] != '\0' && strcmp(lit->value, "--") != 0) {
        snprintf(text, sizeof(text), "%s lit", lit->value);
    }
    head_set("MOON", v->moon_headline, C_MOONC, text);

    d->moon_ok = b->have_moon && b->moon.count > 1 && v->night_hours > 0;
    if (!d->moon_ok) {
        add_text(d, s_off + s_root_w / 2, 340, LV_TEXT_ALIGN_CENTER, F16, C_BRIGHT,
                 "No dark hours in the forecast.");
        return;
    }
    memcpy(&d->moon, &b->moon, sizeof(d->moon));
    const moon_night_t *mn = &d->moon;
    d->t0 = axis_t0(v);
    d->t1 = axis_t1(v);
    night_times(&d->nt, v, mn);
    if (v->moonless_end_utc > v->moonless_start_utc) {
        d->ms = clamp_u(v->moonless_start_utc, d->t0, d->t1);
        d->me = clamp_u(v->moonless_end_utc, d->ms, d->t1);
    }
    const tl_axis_t a = moon_axis(d);

    add_text(d, M_GX, ipx(ya(30.0f)) - 10, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, "30" TL_DEG);
    add_text(d, M_GX, ipx(ya(60.0f)) - 10, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, "60" TL_DEG);
    add_text(d, M_X0 + 6, M_YH + 6, LV_TEXT_ALIGN_LEFT, F16, C_MUTED, "Horizon");
    add_text(d, M_GX, M_DK_Y + 3, LV_TEXT_ALIGN_RIGHT, F16, C_MUTED, "Dark");
    dark_label(d, &a, M_DK_Y + 3, v->dark_label);

    /* Moonless bracket label, right-aligned under its right end. */
    if (d->me > d->ms) {
        char h1[16], h2[16];
        tonight_format_hour(h1, sizeof(h1), v->moonless_start_utc, &u);
        tonight_format_hour(h2, sizeof(h2), v->moonless_end_utc, &u);
        snprintf(text, sizeof(text), "Moonless %s to %s", h1, h2);
        const int w = text_w(F16, text);
        int xr = ipx(axx(&a, d->me)) - 4;
        if (xr - w < M_X0) {
            xr = M_X0 + w;
        }
        add_text(d, xr, M_BR_Y + 6, LV_TEXT_ALIGN_RIGHT, F16, C_BRACKET_TXT, text);
    }

    /* Moonset on the horizon. */
    if (mn->set >= d->t0 && mn->set <= d->t1) {
        tonight_format_hour(hour, sizeof(hour), mn->set, &u);
        snprintf(text, sizeof(text), "Sets %s", hour);
        const int x = ipx(axx(&a, mn->set));
        if (x + 10 + text_w(F16, text) > s_off + s_root_w - 4) {
            add_text(d, x - 10, M_YH - 30, LV_TEXT_ALIGN_RIGHT, F16, C_MOONC, text);
        } else {
            add_text(d, x + 10, M_YH - 30, LV_TEXT_ALIGN_LEFT, F16, C_MOONC, text);
        }
    }

    /* Now: the altitude between the two samples around it. */
    if (d->now >= d->t0 && d->now < d->t1) {
        d->now_on = true;
        const uint32_t end = mn->start + (uint32_t)(mn->count - 1) * MOON_NIGHT_STEP_S;
        if (d->now >= mn->start && d->now <= end) {
            const uint32_t k = (d->now - mn->start) / MOON_NIGHT_STEP_S;
            const float f = (float)((d->now - mn->start) % MOON_NIGHT_STEP_S) / (float)MOON_NIGHT_STEP_S;
            const float a0 = mn->alt[k];
            const float a1 = (int)k + 1 < mn->count ? mn->alt[k + 1] : a0;
            if (!isnan(a0) && !isnan(a1)) {
                d->now_alt = a0 + (a1 - a0) * f;
            }
        }
        if (isnan(d->now_alt)) {
            snprintf(text, sizeof(text), "Now");
        } else {
            snprintf(text, sizeof(text), "Now %d" TL_DEG, ipx(d->now_alt));
        }
        now_pill(d, ipx(axx(&a, d->now)), M_YTOP + 4, text, true, M_X0);
    }

    for (int i = 0; i < v->night_hours; i += 2) {
        tonight_format_hour(hour, sizeof(hour), v->hour_utc[i], &u);
        add_text(d, ipx(axx(&a, v->hour_utc[i])), M_AX_Y, LV_TEXT_ALIGN_CENTER, G_AX_FONT, C_BODY, hour);
    }

    /* Tiles: Lit, Highest, Sets. */
    add_text(d, k_mtile[0].x + MT_PAD, k_mtile[0].y + MT_LBL_Y, LV_TEXT_ALIGN_LEFT, F16, C_MUTED, "Lit");
    tile_value(d, 0, lit->value);
    add_text(d, k_mtile[1].x + MT_PAD, k_mtile[1].y + MT_LBL_Y, LV_TEXT_ALIGN_LEFT, F16, C_MUTED, "Highest");
    /* "--" on a night the Moon stays below the horizon. */
    if (mn->peak >= 0 && mn->peak < mn->count && !isnan(mn->alt[mn->peak]) && mn->alt[mn->peak] >= 0.0f) {
        tonight_format_hour(hour, sizeof(hour), mn->start + (uint32_t)mn->peak * MOON_NIGHT_STEP_S, &u);
        snprintf(text, sizeof(text), "%d" TL_DEG " at %s", ipx(clampf(mn->alt[mn->peak], 0.0f, 90.0f)), hour);
        tile_value(d, 1, text);
    } else {
        tile_value(d, 1, "--");
    }
    add_text(d, k_mtile[2].x + MT_PAD, k_mtile[2].y + MT_LBL_Y, LV_TEXT_ALIGN_LEFT, F16, C_MUTED, "Sets");
    if (mn->set != 0) {
        tonight_format_hour(hour, sizeof(hour), mn->set, &u);
    } else {
        snprintf(hour, sizeof(hour), "--");
    }
    tile_value(d, 2, hour);
}

/* One pass over the Moon samples: 0 fill above the horizon, 1 the path below
 * it (every other segment, so it reads dashed), 2 the path above it. */
static void moon_pass(lv_layer_t *layer, int dx, int dy, const tg_data_t *d, const tl_axis_t *a, int pass)
{
    const moon_night_t *mn = &d->moon;
    for (int i = 1; i < mn->count && i < MOON_NIGHT_MAX; i++) {
        const uint32_t ta = mn->start + (uint32_t)(i - 1) * MOON_NIGHT_STEP_S, tb = ta + MOON_NIGHT_STEP_S;
        const float a0 = mn->alt[i - 1], a1 = mn->alt[i];
        if (ta < a->t0 || tb > a->t1 || isnan(a0) || isnan(a1)) {
            continue;
        }
        const float xa = axx(a, ta), xb = axx(a, tb);
        const bool up0 = a0 >= 0.0f, up1 = a1 >= 0.0f;
        const float xc = up0 == up1 ? xb : xa + (xb - xa) * a0 / (a0 - a1);   /* meets the horizon */
        const float y0 = ya(a0), y1 = ya(a1), yh = (float)M_YH;
        if (pass == 0) {
            if (up0 && up1) {
                tri(layer, dx, dy, xa, y0, xb, y1, xb, yh, C_MOON_FILL, LV_OPA_COVER);
                tri(layer, dx, dy, xa, y0, xb, yh, xa, yh, C_MOON_FILL, LV_OPA_COVER);
            } else if (up0) {
                tri(layer, dx, dy, xa, y0, xc, yh, xa, yh, C_MOON_FILL, LV_OPA_COVER);
            } else if (up1) {
                tri(layer, dx, dy, xc, yh, xb, y1, xb, yh, C_MOON_FILL, LV_OPA_COVER);
            }
        } else if (pass == 1 && (i & 1) == 0) {
            if (!up0 && !up1) {
                seg(layer, dx + ipx(xa), dy + ipx(y0), dx + ipx(xb), dy + ipx(y1), C_MOON_DOWN, 3, 0);
            } else if (!up0) {
                seg(layer, dx + ipx(xa), dy + ipx(y0), dx + ipx(xc), dy + M_YH, C_MOON_DOWN, 3, 0);
            } else if (!up1) {
                seg(layer, dx + ipx(xc), dy + M_YH, dx + ipx(xb), dy + ipx(y1), C_MOON_DOWN, 3, 0);
            }
        } else if (pass == 2) {
            if (up0 && up1) {
                seg(layer, dx + ipx(xa), dy + ipx(y0), dx + ipx(xb), dy + ipx(y1), C_MOONC, 4, 0);
            } else if (up0) {
                seg(layer, dx + ipx(xa), dy + ipx(y0), dx + ipx(xc), dy + M_YH, C_MOONC, 4, 0);
            } else if (up1) {
                seg(layer, dx + ipx(xc), dy + M_YH, dx + ipx(xb), dy + ipx(y1), C_MOONC, 4, 0);
            }
        }
    }
}

static void moon_draw(lv_layer_t *layer, int dx, int dy, const tg_data_t *d)
{
    if (!d->moon_ok) {
        return;
    }
    const tl_axis_t a = moon_axis(d);
    if (d->nt.ok && d->nt.de > d->nt.ds) {
        fill(layer, dx + ipx(axx(&a, d->nt.ds)), dy + M_YTOP, dx + ipx(axx(&a, d->nt.de)) - 1, dy + M_YH,
             C_NIGHT, 0);
    }
    const int yg[3] = { ipx(ya(30.0f)), ipx(ya(60.0f)), ipx(ya(-30.0f)) };
    for (int k = 0; k < 3; k++) {
        seg(layer, dx + M_X0, dy + yg[k], dx + M_X1, dy + yg[k], C_MGRID, 1, 0);
    }
    moon_pass(layer, dx, dy, d, &a, 0);
    seg(layer, dx + M_X0 - 6, dy + M_YH, dx + M_X1 + 6, dy + M_YH, C_MUTED, 2, 0);
    moon_pass(layer, dx, dy, d, &a, 1);
    moon_pass(layer, dx, dy, d, &a, 2);
    if (d->nt.ok) {
        dark_bar(layer, dx, dy, &a, M_DK_Y, M_DK_H, &d->nt, 0, 0);
    }
    if (d->me > d->ms) {
        const int x1 = ipx(axx(&a, d->ms)), x2 = ipx(axx(&a, d->me));
        seg(layer, dx + x1, dy + M_BR_Y + 10, dx + x1, dy + M_BR_Y, C_BRACKET, 3, 0);
        seg(layer, dx + x1, dy + M_BR_Y, dx + x2, dy + M_BR_Y, C_BRACKET, 3, 0);
        seg(layer, dx + x2, dy + M_BR_Y, dx + x2, dy + M_BR_Y + 10, C_BRACKET, 3, 0);
    }
    if (d->moon.set >= d->t0 && d->moon.set <= d->t1) {
        dot(layer, dx + ipx(axx(&a, d->moon.set)), dy + M_YH, C_MOONC);
    }
    if (d->now_on) {
        const int xn = ipx(axx(&a, d->now));
        seg(layer, dx + xn, dy + M_YTOP, dx + xn, dy + M_YH, C_BRIGHT, 2, 0);
        if (!isnan(d->now_alt)) {
            dot(layer, dx + xn, dy + ipx(ya(d->now_alt)), C_LINE);
        }
        fill(layer, dx + d->pill_x, dy + M_YTOP + 4, dx + d->pill_x + d->pill_w - 1, dy + M_YTOP + 27,
             C_BRIGHT, 12);
    }
    /* The tiles behind the tile words are objects (s_mtile) under this one. */
}

/* ---- Graph screens: open, refresh, close -------------------------------- */

static void graph_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !s_blk || s_graph == NO_GRAPH) {
        return;
    }
    const tg_data_t *d = &s_blk->gcur;
    lv_area_t area;
    lv_obj_get_coords(s_gdraw, &area);
    const int dx = area.x1 - s_off, dy = area.y1 - s_off;
    if (d->metric == (int)TONIGHT_MOON) {
        moon_draw(layer, dx, dy, d);
    } else {
        graph_draw(layer, dx, dy, d);
    }
    for (int i = 0; i < d->ntext && i < G_TEXTS; i++) {
        const tg_text_t *t = &d->text[i];
        const lv_font_t *font = k_gfont[t->font];
        lv_draw_label_dsc_t ld;
        lv_draw_label_dsc_init(&ld);
        ld.text = t->s;
        ld.font = font;
        ld.color = col(t->rgb);
        ld.opa = LV_OPA_COVER;
        ld.align = (lv_text_align_t)t->align;
        const lv_area_t ta = { dx + t->x1, dy + t->y, dx + t->x2, dy + t->y + lv_font_get_line_height(font) - 1 };
        lv_draw_label(layer, &ld, &ta);
    }
}

/* Rebuilds the open screen from the last update; redraws only on change. */
static void graph_refresh(bool force)
{
    tg_data_t *nx = &s_blk->gnext;
    memset(nx, 0, sizeof(*nx));
    if (s_graph == TONIGHT_MOON) {
        moon_prep(nx);
    } else {
        graph_prep(nx);
    }
    for (int i = 0; i < 3; i++) {
        set_hidden(s_mtile[i], !nx->moon_ok);
    }
    if (!force && memcmp(&s_blk->gcur, nx, sizeof(*nx)) == 0) {
        return;
    }
    memcpy(&s_blk->gcur, nx, sizeof(*nx));
    lv_obj_invalidate(s_gdraw);
}

void tonight_axis_graph_open(tonight_metric_t metric)
{
    if (!s_blk || !s_gview || !s_blk->have || !s_blk->fc || s_graph != NO_GRAPH ||
        metric < TONIGHT_CLOUD || metric >= TONIGHT_METRICS) {
        return;
    }
    s_graph = metric;
    nav_arbiter_notify_modal_open();        /* hold automatic page changes, as the classic graph does */
    s_on_change(true);
    graph_refresh(true);
    set_hidden(s_gview, false);
}

void tonight_axis_graph_close(void)
{
    if (s_graph == NO_GRAPH) {
        return;
    }
    s_graph = NO_GRAPH;
    if (s_gview) {
        set_hidden(s_gview, true);
    }
    s_on_change(false);
    nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    tonight_axis_graph_close();
}

static void create_graph_view(lv_obj_t *root, int h)
{
    s_gview = plain_box(root, s_root_w, h);
    for (int i = 0; i < 3; i++) {           /* Moon tiles: before the drawing, so under its words */
        s_mtile[i] = plain_box(s_gview, MT_W, MT_H);
        lv_obj_set_pos(s_mtile[i], R(k_mtile[i].x), R(k_mtile[i].y));
        bento(s_mtile[i]);
        set_hidden(s_mtile[i], true);
    }
    s_gdraw = plain_box(s_gview, s_root_w, h);
    lv_obj_add_event_cb(s_gdraw, graph_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    s_gname = text(s_gview, &lv_font_montserrat_16, C_MUTED, R(HEAD_X), R(HEAD_NAME_Y));
    lv_obj_set_style_text_letter_space(s_gname, 1, 0);
    s_ghead = text(s_gview, k_ghead_ladder[0], C_BRIGHT, R(HEAD_X), R(HEAD_LINE_Y));
    s_gsub = text(s_gview, k_gsub_ladder[0], C_BRIGHT, R(HEAD_X), R(HEAD_SUB_Y));

    /* Top right, the look of the classic graph screen's Back button. */
    s_gback = lv_obj_create(s_gview);
    lv_obj_remove_style_all(s_gback);
    lv_obj_set_size(s_gback, BACK_W, BACK_H);
    lv_obj_align(s_gback, LV_ALIGN_TOP_RIGHT, BACK_DX, BACK_DY);
    lv_obj_remove_flag(s_gback, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_gback, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_gback, 14, 0);
    lv_obj_set_style_bg_opa(s_gback, LV_OPA_COVER, 0);
    paint_back();
    lv_obj_add_event_cb(s_gback, back_cb, LV_EVENT_CLICKED, NULL);   /* a hold counts too, see the round layout */
    lv_obj_t *icon = text(s_gback, &lv_font_montserrat_24, C_BRIGHT, 0, 0);
    lv_label_set_text(icon, LV_SYMBOL_LEFT);
    lv_obj_center(icon);
    set_hidden(s_gview, true);
}

/* ---- Module interface --------------------------------------------------- */

bool tonight_axis_graph_create(lv_obj_t *root, int w, int h, void (*on_change)(bool open))
{
    s_blk = heap_caps_calloc(1, sizeof(*s_blk), MALLOC_CAP_SPIRAM);
    if (!s_blk) {
        return false;
    }
    s_root_w = w;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    s_off = 0;                              /* the root is the whole panel */
#else
    s_off = (screen_size() - w) / 2;
#endif
    s_on_change = on_change;
    s_graph = NO_GRAPH;
    create_graph_view(root, h);
    return true;
}

void tonight_axis_graph_destroy(void)
{
    tonight_axis_graph_close();             /* releases the page-change hold */
    if (s_gview) {
        lv_obj_delete(s_gview);
    }
    heap_caps_free(s_blk);
    s_blk = NULL;
    s_gview = s_gdraw = s_gback = s_gname = s_ghead = s_gsub = NULL;
    memset(s_mtile, 0, sizeof(s_mtile));
    s_on_change = NULL;
}

void tonight_axis_graph_update(const tonight_axis_graph_in_t *in)
{
    if (!s_blk) {
        return;
    }
    /* night and dew are copies (the page's are on its stack), the forecast
     * stays valid until the next update. */
    memcpy(&s_blk->view, in->view, sizeof(s_blk->view));
    s_blk->fc = in->fc;
    s_blk->night = *in->night;
    s_blk->dew = *in->dew;
    s_blk->have_moon = in->moon && in->moon->count > 0;
    if (s_blk->have_moon) {
        memcpy(&s_blk->moon, in->moon, sizeof(s_blk->moon));
    }
    s_blk->now_utc = in->now_utc;
    s_blk->have = true;
    if (s_graph != NO_GRAPH) {
        graph_refresh(false);               /* Now marker and data stay current */
    }
}

void tonight_axis_graph_clear(void)
{
    tonight_axis_graph_close();             /* no night to graph any more */
    if (s_blk) {
        s_blk->have = false;
        s_blk->fc = NULL;
    }
}

bool tonight_axis_graph_visible(void)
{
    return s_graph != NO_GRAPH;
}

void tonight_axis_graph_apply_theme(void)
{
    if (!s_gview) {
        return;
    }
    paint_labels(s_gview);
    paint_back();
    lv_obj_invalidate(s_gdraw);             /* graph colours are taken at draw time */
}
