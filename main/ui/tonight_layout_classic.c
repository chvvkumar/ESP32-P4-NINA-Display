/* tonight_layout_classic.c - layout 0 of the Tonight page: the contributor's
 * design (verdict, hour strip, six tiles, refresh button, credit line and the
 * tiles' graph screen), moved here unchanged from nina_tonight.c behind the
 * layout ops in tonight_layout.h. It draws from the forecast and the night
 * analysis and leaves the view model unused. */

#include "tonight_layout.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "moon_ephemeris.h"
#include "nina_tonight.h"
#include "nina_tonight_graph.h"
#include "screen_geom.h"
#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "tonight_axis_graph.h"
#include "ui_text_fit.h"
#endif
#include "ui_helpers.h"
#include "ui_round.h"

/* The tiles' graph screens: landscape shares the ones of the whole night
 * layout. Both sets have the same open, close, visible, destroy, apply_theme. */
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define GRAPH(op) tonight_axis_graph_##op
LV_FONT_DECLARE(lv_font_montserrat_bold_56);
#else
#define GRAPH(op) nina_tonight_graph_##op
#endif

#define COLS            16          /* hours drawn; longer nights are cut off */
#define ROWS            3           /* cloud, seeing, transparency */
#define TILES           TONIGHT_METRICS
#define GAP             10
#define FOOTER_H        (SCREEN_ROUND ? 0 : 18)     /* credit line; round has the cap */
#define MAIN_PAD        16          /* main_cont's own padding (OUTER_PADDING) */

#define COLOR_GO        0x22c55eu
#define COLOR_MAYBE     0xf59e0bu
#define COLOR_NO_GO     0xef4444u
#define COLOR_NO_DATA   0x404040u

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* Positions and fonts per panel shape. On round panels the body is the square
 * inscribed in the circle (510 or 564 px). The title and age go in the cap above
 * it and the button in the cap below. */
typedef struct {
    int verdict_y, window_y, detail_y, hours_y, tiles_y;
    int label_w, cell_h, tile_pad;
    const lv_font_t *window, *detail, *row, *hour, *tile_name, *tile_value, *tile_note;
} layout_t;

static const layout_t k_layout = SCREEN_ROUND
    ? (layout_t){ 0, 56, 94, 126, 246, 84, 26, 10,
                  &lv_font_montserrat_28, &lv_font_montserrat_20, &lv_font_montserrat_18,
                  &lv_font_montserrat_16, &lv_font_montserrat_14, &lv_font_montserrat_28,
                  &lv_font_montserrat_14 }
    : (layout_t){ 46, 112, 156, 206, 360, 128, 34, 12,
                  &lv_font_montserrat_32, &lv_font_montserrat_22, &lv_font_montserrat_20,
                  &lv_font_montserrat_18, NULL, &lv_font_montserrat_32,
                  &lv_font_montserrat_16 };
#endif

typedef struct {
    lv_obj_t *name;
    lv_obj_t *value;
    lv_obj_t *note;
    lv_obj_t *arrow;
} tile_t;

static lv_obj_t   *s_root, *s_body, *s_message;
static lv_obj_t   *s_refresh, *s_refresh_label;
static lv_obj_t   *s_credits;
static lv_obj_t   *s_title, *s_age, *s_verdict, *s_window, *s_detail;
static lv_obj_t   *s_cell[ROWS][COLS], *s_hour[COLS];
static tile_t      s_tile[TILES];
static const astro_forecast_t *s_fc;    /* owned by the page */
static bool        s_can_refresh;

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}
#endif

static struct tm local_time(uint32_t utc)
{
    const time_t t = (time_t)utc;
    struct tm tm;
    localtime_r(&t, &tm);
    return tm;
}

static bool use_24h(void)
{
    return app_config_get()->weather_time_format == 1;
}

static int hour12(int h)
{
    return h % 12 == 0 ? 12 : h % 12;
}

/* "11 PM" or "23:00", local time. */
void nina_tonight_format_hour(char *out, size_t size, uint32_t utc)
{
    const struct tm tm = local_time(utc);
    if (use_24h()) {
        snprintf(out, size, "%02d:00", tm.tm_hour);
    } else {
        snprintf(out, size, "%d %s", hour12(tm.tm_hour), tm.tm_hour < 12 ? "AM" : "PM");
    }
}

static void format_age(char *out, size_t size, uint32_t fetched, time_t now, bool failed)
{
    const long min = now > (time_t)fetched ? (long)(now - (time_t)fetched) / 60 : 0;
    const char *tail = failed ? ", update failed" : "";
    if (min < 2) {
        snprintf(out, size, "Updated just now%s", tail);
    } else if (min < 120) {
        snprintf(out, size, "Updated %ld min ago%s", min, tail);
    } else {
        snprintf(out, size, "Updated %ld h ago%s", min / 60, tail);
    }
}

/* 12345 -> "12,345" */
static void format_thousands(char *out, size_t size, int n)
{
    if (n < 1000) {
        snprintf(out, size, "%d", n);
    } else {
        snprintf(out, size, "%d,%03d", n / 1000, n % 1000);
    }
}

/* The account's use this month when the service reported it, else what this
 * display spent since it started. */
static void render_credits(const astro_status_t *st, time_t now)
{
    char used[16], total[16];
    if (st->demo) {
        lv_label_set_text(s_credits, "Demo");
        return;
    }
    if (st->credits_left >= 0 && st->credits_left <= ASTRO_MONTHLY_CREDITS) {
        const time_t then = (time_t)st->credits_utc;
        struct tm a, b;
        gmtime_r(&then, &a);
        gmtime_r(&now, &b);
        const bool same_month = a.tm_mon == b.tm_mon && a.tm_year == b.tm_year;
        format_thousands(used, sizeof(used),
                         same_month ? ASTRO_MONTHLY_CREDITS - st->credits_left : 0);
        format_thousands(total, sizeof(total), ASTRO_MONTHLY_CREDITS);
        lv_label_set_text_fmt(s_credits, "Credits used: %s / %s%s", used, total,
                              st->guard == ASTRO_GUARD_STOPPED ? "  Paused" :
                              st->guard == ASTRO_GUARD_SLOWED ? "  Slowed" : "");
    } else {
        format_thousands(used, sizeof(used), st->credits_spent);
        lv_label_set_text_fmt(s_credits, "Credits used: %s since restart%s", used,
                              st->guard == ASTRO_GUARD_STOPPED ? "  Paused" :
                              st->guard == ASTRO_GUARD_SLOWED ? "  Slowed" : "");
    }
}

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static lv_obj_t *plain_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}
#endif

static lv_obj_t *text_at(lv_obj_t *parent, const lv_font_t *font, lv_align_t align, int x, int y)
{
    lv_obj_t *l = ui_label(parent, "", font, UI_THEME_COLOR(text_color));
    lv_obj_align(l, align, x, y);
    return l;
}

static void show_message(const char *text)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    tonight_axis_graph_clear();     /* closes it too, which shows the body */
#else
    nina_tonight_graph_close();     /* nothing to plot; this also shows the body */
#endif
    lv_label_set_text(s_message, text);
    set_hidden(s_message, false);
    set_hidden(s_body, true);
}

static void set_tile(int i, const char *value, const char *note)
{
    lv_label_set_text(s_tile[i].value, value);
    lv_label_set_text(s_tile[i].note, note);
}

/* Moon illumination, and whether it rises or sets during or after the night. */
static void render_moon(const astro_night_t *n, const astro_status_t *st)
{
    const time_t start = (time_t)s_fc->hours[n->night_start].utc;
    const double lat = (double)st->lat, lon = (double)st->lon;
    char value[16], note[40], when[16];

    moon_state_t moon;
    moon_compute(start + n->night_count * 1800, lat, lon, &moon);   /* mid-night */
    snprintf(value, sizeof(value), "%d%%", (int)lroundf(moon.illum * 100.0f));

    time_t rise = 0, set = 0;
    bool rise_ok = false, set_ok = false;
    moon_rise_set(start, lat, lon, &rise, &rise_ok, &set, &set_ok);
    /* The half hour rounds to the nearest hour. */
    if (rise_ok && rise > start) {
        nina_tonight_format_hour(when, sizeof(when), (uint32_t)rise + 1800u);
        snprintf(note, sizeof(note), "Rises about %s", when);
    } else if (set_ok) {
        nina_tonight_format_hour(when, sizeof(when), (uint32_t)set + 1800u);
        snprintf(note, sizeof(note), "Sets about %s", when);
    } else {
        snprintf(note, sizeof(note), "%s", moon.phase_name ? moon.phase_name : "");
    }
    set_tile(TONIGHT_MOON, value, note);
}

static void render_tiles(const astro_night_t *n, const astro_dew_t *dew)
{
    const bool imperial = app_config_get()->weather_units == 0;
    char v[24];

    snprintf(v, sizeof(v), "%d%%", (int)lroundf(n->cloud_avg));
    set_tile(TONIGHT_CLOUD, v, n->confidence == ASTRO_CONFIDENCE_HIGH   ? "Models agree"
                       : n->confidence == ASTRO_CONFIDENCE_MEDIUM ? "Models differ a little"
                                                                  : "Models disagree");
    if (isnan(n->seeing_avg)) {
        set_tile(TONIGHT_SEEING, "--", "No data");
    } else {
        snprintf(v, sizeof(v), "%.1f / 5", (double)n->seeing_avg);
        set_tile(TONIGHT_SEEING, v, n->poor_seeing ? "Poor" : n->seeing_avg < 3.5f ? "Average" : "Good");
    }
    if (isnan(n->transparency_avg)) {
        set_tile(TONIGHT_TRANSPARENCY, "--", "No data");
    } else {
        snprintf(v, sizeof(v), "%d", (int)lroundf(n->transparency_avg));
        set_tile(TONIGHT_TRANSPARENCY, v, "Lower is better");
    }
    if (isnan(n->wind_max_ms)) {
        set_tile(TONIGHT_WIND, "--", "No data");
    } else {
        const float speed = n->wind_max_ms * (imperial ? 2.23694f : 3.6f);
        snprintf(v, sizeof(v), "%d %s", (int)lroundf(speed), imperial ? "mph" : "km/h");
        set_tile(TONIGHT_WIND, v, "Strongest");
    }
    if (isnan(n->temp_min_c)) {
        set_tile(TONIGHT_TEMP, "--", "No data");
    } else {
        const float temp = imperial ? n->temp_min_c * 1.8f + 32.0f : n->temp_min_c;
        snprintf(v, sizeof(v), "%d\xC2\xB0%s", (int)lroundf(temp), imperial ? "F" : "C");
        set_tile(TONIGHT_TEMP, v, dew->level == ASTRO_DEW_HEAVY  ? (dew->frost ? "Heavy frost" : "Heavy dew")
                          : dew->level == ASTRO_DEW_LIKELY ? (dew->frost ? "Frost likely" : "Dew likely")
                          : dew->level == ASTRO_DEW_NONE   ? "Dew unlikely" : "Lowest");
    }
    if (dew->level >= ASTRO_DEW_LIKELY && theme_is_red_night(current_theme)) {
        ui_set_theme_text_color(s_tile[TONIGHT_TEMP].note, UI_THEME_COLOR(text_color));
    } else if (dew->level >= ASTRO_DEW_LIKELY) {
        lv_obj_set_style_text_color(s_tile[TONIGHT_TEMP].note, nina_tonight_color(
            dew->level == ASTRO_DEW_HEAVY ? COLOR_NO_GO : COLOR_MAYBE), 0);
    } else {
        ui_set_theme_text_color(s_tile[TONIGHT_TEMP].note, UI_THEME_COLOR(label_color));
    }
}

/* Cloud uses the cautious multi-model value, so it needs its own ramp. It
 * follows the forecast's style: dark blue is clear, near white is overcast. */
static uint32_t cloud_color(float percent)
{
    const float f = fminf(fmaxf(percent / 100.0f, 0.0f), 1.0f);
    return ((uint32_t)(f * 235.0f) << 16) |
           ((uint32_t)(62.0f + f * 173.0f) << 8) |
           (uint32_t)(126.0f + f * 109.0f);
}

static void render_hours(const astro_night_t *n)
{
    for (int c = 0; c < COLS; c++) {
        const bool used = c < n->night_count;
        set_hidden(s_hour[c], !used);
        for (int r = 0; r < ROWS; r++) {
            set_hidden(s_cell[r][c], !used);
        }
        if (!used) {
            continue;
        }
        const int i = n->night_start + c;
        const astro_hour_t *h = &s_fc->hours[i];
        const uint32_t colors[ROWS] = { cloud_color(h->cloud_plan), h->seeing_color,
                                        h->transparency_color };
        for (int r = 0; r < ROWS; r++) {
            const uint32_t rgb = colors[r] == ASTRO_COLOR_NONE ? COLOR_NO_DATA : colors[r];
            lv_obj_set_style_bg_color(s_cell[r][c], nina_tonight_color(rgb), 0);
        }
        const int hour = local_time(h->utc).tm_hour;
        lv_label_set_text_fmt(s_hour[c], "%d", use_24h() ? hour : hour12(hour));
        const bool best = i >= n->best_start && i < n->best_start + n->best_count;
        ui_set_theme_text_color(s_hour[c], best ? UI_THEME_COLOR(text_color)
                                                : UI_THEME_COLOR(label_color));
    }
}

/* The refresh button follows the status on every repaint, message or night. */
static void show_refresh(const astro_status_t *st)
{
    s_can_refresh = nina_tonight_can_refresh(st);
    set_hidden(s_refresh, !s_can_refresh || GRAPH(visible)());
    lv_obj_set_style_opa(s_refresh, st->busy ? LV_OPA_40 : LV_OPA_COVER, 0);
}

static const char *const k_row_name[ROWS] = { "Cloud", "Seeing", "Clarity" };
static const char *const k_tile_name[TILES] = {
    "CLOUD", "SEEING", "TRANSPARENCY", "WIND", "LOW TEMP", "MOON"
};

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static void create_hours(lv_obj_t *parent, int w)
{
    const int label_w = k_layout.label_w, cell_h = k_layout.cell_h, top = k_layout.hours_y;
    const int cell_w = (w - label_w) / COLS;

    for (int r = 0; r < ROWS; r++) {
        const int y = top + r * (cell_h + 4);
        lv_obj_t *l = text_at(parent, k_layout.row, LV_ALIGN_TOP_LEFT, 0,
                              y + (cell_h - lv_font_get_line_height(k_layout.row)) / 2);
        lv_label_set_text(l, k_row_name[r]);
        for (int c = 0; c < COLS; c++) {
            s_cell[r][c] = plain_box(parent, cell_w - 3, cell_h);
            lv_obj_set_pos(s_cell[r][c], label_w + c * cell_w, y);
            lv_obj_set_style_radius(s_cell[r][c], 4, 0);
            lv_obj_set_style_bg_opa(s_cell[r][c], LV_OPA_COVER, 0);
        }
    }
    for (int c = 0; c < COLS; c++) {
        s_hour[c] = text_at(parent, k_layout.hour, LV_ALIGN_TOP_LEFT,
                            label_w + c * cell_w, top + ROWS * (cell_h + 4));
        lv_obj_set_width(s_hour[c], cell_w - 3);
        lv_obj_set_style_text_align(s_hour[c], LV_TEXT_ALIGN_CENTER, 0);
    }
}

static void graph_closed_cb(void)
{
    set_hidden(s_refresh, !s_can_refresh);
    set_hidden(s_body, false);
}

static void open_tile(tonight_metric_t metric)
{
    set_hidden(s_body, true);
    set_hidden(s_refresh, true);
    nina_tonight_graph_open(metric);
}
#else
/* The body and the button give way to an open graph and come back. */
static void graph_changed(bool open)
{
    set_hidden(s_refresh, open || !s_can_refresh);
    set_hidden(s_body, open);
}

static void open_tile(tonight_metric_t metric)
{
    tonight_axis_graph_open(metric);
}
#endif

static void tile_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    open_tile((tonight_metric_t)(intptr_t)lv_event_get_user_data(e));
}

/* The remote open: only over a night (no message up), one graph at a time. */
static void classic_open_graph(tonight_metric_t metric)
{
    if (!s_root || !s_fc || !lv_obj_has_flag(s_message, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    GRAPH(close)();                 /* releases the freeze that open retakes */
    open_tile(metric);
}

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static void create_tiles(lv_obj_t *parent, int w)
{
    const int tile_w = (w - 2 * GAP) / 3;
    const int top = k_layout.tiles_y;
    const int tile_h = (w - top - GAP - FOOTER_H) / 2;

    for (int i = 0; i < TILES; i++) {
        lv_obj_t *box = create_bento_box(parent);
        lv_obj_set_size(box, tile_w, tile_h);
        lv_obj_set_pos(box, (i % 3) * (tile_w + GAP), top + (i / 3) * (tile_h + GAP));
        lv_obj_set_style_pad_all(box, k_layout.tile_pad, 0);
        lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(box, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_tile[i].name = create_small_label(box, k_tile_name[i]);
        if (k_layout.tile_name) {
            lv_obj_set_style_text_font(s_tile[i].name, k_layout.tile_name, 0);
        }
        lv_obj_align(s_tile[i].name, LV_ALIGN_TOP_LEFT, 0, 0);
        s_tile[i].value = text_at(box, k_layout.tile_value, LV_ALIGN_LEFT_MID, 0, 0);
        s_tile[i].note = text_at(box, k_layout.tile_note, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        s_tile[i].arrow = text_at(box, &lv_font_montserrat_18, LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_label_set_text(s_tile[i].arrow, LV_SYMBOL_RIGHT);
    }
}
#endif

void nina_tonight_place_round_button(lv_obj_t *btn)
{
    lv_obj_set_size(btn, 108, 52);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -(ui_page_inset() - 10 - 52));
}

/* Each press costs credits, so one right after a download does nothing. */
static void refresh_cb(lv_event_t *e)
{
    (void)e;
    astro_status_t st;
    if (!astro_client_get(&st, NULL) ||
        (st.state == ASTRO_STATE_OK && time(NULL) < (time_t)st.fetched_utc + 60)) {
        return;
    }
    astro_client_refresh();
}

static void create_refresh_button(void)
{
    s_refresh = lv_button_create(s_root);
    lv_obj_remove_style_all(s_refresh);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    const lv_font_t *const icon = &lv_font_montserrat_28;   /* placed by the message or the night */
    lv_obj_set_style_radius(s_refresh, 16, 0);
#else
    const lv_font_t *const icon = &lv_font_montserrat_24;
    if (SCREEN_ROUND) {
        nina_tonight_place_round_button(s_refresh);
    } else {
        lv_obj_set_size(s_refresh, 84, 60);
        lv_obj_align(s_refresh, LV_ALIGN_TOP_RIGHT, 0, 42);
    }
    lv_obj_set_style_radius(s_refresh, 14, 0);
#endif
    lv_obj_set_style_bg_opa(s_refresh, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_refresh, refresh_cb, LV_EVENT_CLICKED, NULL);
    s_refresh_label = ui_label(s_refresh, LV_SYMBOL_REFRESH, icon,
                               UI_THEME_COLOR(text_color));
    lv_obj_center(s_refresh_label);
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* ---- Landscape: absolute panel pixels, the root is the whole panel ------ */

#define LEFT_X      37              /* text of the left card */
#define LEFT_W      262
#define FOOT_BOTTOM 565
#define FOOT_SPACE  4               /* between footer lines: 22 px a line */
#define TILE_W      213
#define TILE_TEXT_W 179

static lv_obj_t *s_card[2];         /* left card, hour strip card */

static lv_obj_t *land_card(int x, int y, int w, int h)
{
    lv_obj_t *box = create_bento_box(s_body);
    lv_obj_set_size(box, w, h);
    lv_obj_set_pos(box, x, y);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

static lv_obj_t *land_wrapped(const lv_font_t *font, int y)
{
    lv_obj_t *l = text_at(s_body, font, LV_ALIGN_TOP_LEFT, LEFT_X, y);
    lv_obj_set_width(l, LEFT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

static void land_create(void)
{
    s_card[0] = land_card(16, 16, 304, 568);
    s_title = text_at(s_body, &lv_font_montserrat_16, LV_ALIGN_TOP_LEFT, LEFT_X, 37);
    lv_obj_set_style_text_letter_space(s_title, 1, 0);
    s_verdict = text_at(s_body, &lv_font_montserrat_bold_56, LV_ALIGN_TOP_LEFT, LEFT_X, 74);
    s_window = text_at(s_body, &lv_font_montserrat_28, LV_ALIGN_TOP_LEFT, LEFT_X, 167);
    s_detail = land_wrapped(&lv_font_montserrat_22, 213);
    s_age = land_wrapped(&lv_font_montserrat_16, FOOT_BOTTOM - 44);
    lv_obj_set_style_text_line_space(s_age, FOOT_SPACE, 0);
    s_credits = land_wrapped(&lv_font_montserrat_16, FOOT_BOTTOM - 22);
    lv_obj_set_style_text_line_space(s_credits, FOOT_SPACE, 0);

    s_card[1] = land_card(336, 16, 672, 208);
    for (int r = 0; r < ROWS; r++) {
        const int y = 33 + 50 * r;
        lv_obj_t *l = text_at(s_body, &lv_font_montserrat_20, LV_ALIGN_TOP_LEFT, 355,
                              y + (44 - lv_font_get_line_height(&lv_font_montserrat_20)) / 2);
        lv_label_set_text(l, k_row_name[r]);
        for (int c = 0; c < COLS; c++) {
            s_cell[r][c] = plain_box(s_body, 31, 44);
            lv_obj_set_pos(s_cell[r][c], 447 + (3407 * c + 50) / 100, y);
            lv_obj_set_style_radius(s_cell[r][c], 4, 0);
            lv_obj_set_style_bg_opa(s_cell[r][c], LV_OPA_COVER, 0);
        }
    }
    for (int c = 0; c < COLS; c++) {
        s_hour[c] = text_at(s_body, &lv_font_montserrat_18, LV_ALIGN_TOP_LEFT,
                            447 + (3407 * c + 50) / 100, 183);
        lv_obj_set_width(s_hour[c], 31);
        lv_obj_set_style_text_align(s_hour[c], LV_TEXT_ALIGN_CENTER, 0);
    }

    for (int i = 0; i < TILES; i++) {
        static const int k_x[3] = { 336, 565, 795 };
        lv_obj_t *box = land_card(k_x[i % 3], 240 + 180 * (i / 3), TILE_W, 164);
        lv_obj_set_style_pad_all(box, 16, 0);       /* 17 with the border */
        lv_obj_add_event_cb(box, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_tile[i].name = create_small_label(box, k_tile_name[i]);
        lv_obj_set_style_text_font(s_tile[i].name, &lv_font_montserrat_16, 0);
        lv_obj_align(s_tile[i].name, LV_ALIGN_TOP_LEFT, 0, 0);
        s_tile[i].value = text_at(box, &lv_font_montserrat_44, LV_ALIGN_TOP_LEFT, 0, 57 - 17);
        s_tile[i].note = text_at(box, &lv_font_montserrat_18, LV_ALIGN_TOP_LEFT, 0, 125 - 17);
        s_tile[i].arrow = text_at(box, &lv_font_montserrat_18, LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_label_set_text(s_tile[i].arrow, LV_SYMBOL_RIGHT);
    }
}

static int land_foot_height(lv_obj_t *label)
{
    lv_point_t p;
    lv_text_get_size(&p, lv_label_get_text(label), &lv_font_montserrat_16, 0, FOOT_SPACE, LEFT_W,
                     LV_TEXT_FLAG_NONE);
    return (int)p.y + FOOT_SPACE;
}

/* After the writers: fits the one-line texts to their width, and stacks the footer and the button from the bottom up. */
static void land_fit(void)
{
    static const lv_font_t *const window[] = {
        &lv_font_montserrat_28, &lv_font_montserrat_26, &lv_font_montserrat_24,
    };
    static const lv_font_t *const value[] = {
        &lv_font_montserrat_44, &lv_font_montserrat_36, &lv_font_montserrat_32,
    };
    static const lv_font_t *const note[] = { &lv_font_montserrat_18, &lv_font_montserrat_16 };

    ui_fit_label(s_window, window, 3, LEFT_W);
    for (int i = 0; i < TILES; i++) {
        ui_fit_label_font(s_tile[i].value, value, 3, TILE_TEXT_W);
        ui_fit_label(s_tile[i].note, note, 2, TILE_TEXT_W);
    }

    const int credits_y = FOOT_BOTTOM - land_foot_height(s_credits);
    const int age_y = credits_y - land_foot_height(s_age);
    lv_obj_set_y(s_credits, credits_y + FOOT_SPACE / 2);
    lv_obj_set_y(s_age, age_y + FOOT_SPACE / 2);
    lv_obj_set_size(s_refresh, LEFT_W, 64);
    lv_obj_set_pos(s_refresh, LEFT_X, age_y - 14 - 64);
}
#endif

/* ---- Layout ops --------------------------------------------------------- */

static lv_obj_t *classic_create(lv_obj_t *root, int root_w)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    s_root = root;
    s_fc = NULL;

    s_message = text_at(s_root, &lv_font_montserrat_32, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_width(s_message, 928);
    lv_obj_set_style_text_line_space(s_message, 10, 0);
    lv_obj_set_style_text_align(s_message, LV_TEXT_ALIGN_CENTER, 0);

    s_body = plain_box(s_root, root_w, screen_h());
    land_create();
    lv_label_set_text(s_title, "TONIGHT");
    create_refresh_button();
    if (!tonight_axis_graph_create(s_root, root_w, screen_h(), graph_changed)) {
        s_root = NULL;              /* the page deletes what was built */
        return NULL;
    }
    return s_body;
#else
    /* Square panels use all of main_cont. Round ones use the whole panel, with
     * the body in the inscribed square. */
    const int inset = ui_page_inset() > MAIN_PAD ? ui_page_inset() : MAIN_PAD;
    const int w = screen_size() - 2 * inset;

    s_root = root;
    s_fc = NULL;

    s_message = text_at(s_root, &lv_font_montserrat_28, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_text_align(s_message, LV_TEXT_ALIGN_CENTER, 0);

    s_body = plain_box(s_root, root_w, root_w);
    lv_obj_t *inner = s_body;
    if (SCREEN_ROUND) {
        inner = plain_box(s_body, w, w);
        lv_obj_center(inner);
        s_title = text_at(s_body, &lv_font_montserrat_24, LV_ALIGN_TOP_MID, 0, inset - 69);
        s_age = text_at(s_body, &lv_font_montserrat_18, LV_ALIGN_TOP_MID, 0, inset - 37);
    } else {
        s_title = text_at(s_body, &lv_font_montserrat_24, LV_ALIGN_TOP_LEFT, 0, 0);
        s_age = text_at(s_body, &lv_font_montserrat_20, LV_ALIGN_TOP_RIGHT, 0, 2);
    }
    lv_label_set_text(s_title, "TONIGHT");
    if (SCREEN_ROUND) {     /* below the refresh button */
        s_credits = text_at(s_body, &lv_font_montserrat_12, LV_ALIGN_BOTTOM_MID, 0, -(inset - 82));
    } else {
        s_credits = text_at(s_body, &lv_font_montserrat_14, LV_ALIGN_BOTTOM_RIGHT, 0, 2);
    }
    s_verdict = text_at(inner, &lv_font_montserrat_48, LV_ALIGN_TOP_LEFT, 0, k_layout.verdict_y);
    s_window = text_at(inner, k_layout.window, LV_ALIGN_TOP_LEFT, 0, k_layout.window_y);
    s_detail = text_at(inner, k_layout.detail, LV_ALIGN_TOP_LEFT, 0, k_layout.detail_y);
    create_hours(inner, w);
    create_tiles(inner, w);
    create_refresh_button();
    if (!nina_tonight_graph_create(s_root, root_w, w, graph_closed_cb)) {
        s_root = NULL;              /* the page deletes what was built */
        return NULL;
    }
    return s_body;
#endif
}

static void classic_destroy(void)
{
    GRAPH(destroy)();               /* closes it first, which ends the page-change freeze */
    if (s_root) {
        lv_obj_clean(s_root);
    }
    s_root = NULL;
    s_fc = NULL;
}

static void classic_show_message(const char *text, const astro_status_t *st)
{
    if (st) {
        show_refresh(st);
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_size(s_refresh, 136, 64);
    lv_obj_set_pos(s_refresh, 872, 16);
#endif
    show_message(text);
}

static void classic_update(const tonight_view_t *view, const astro_forecast_t *fc,
                           const astro_night_t *n, const astro_dew_t *dew, const moon_night_t *moon,
                           const astro_status_t *st, uint32_t now_utc)
{
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    (void)view;     /* this design reads the forecast and the night directly */
#endif
    const time_t now = (time_t)now_utc;
    s_fc = fc;
    show_refresh(st);
    set_hidden(s_message, true);
    set_hidden(s_body, GRAPH(visible)());

    char text[96];
    if (st->busy) {
        snprintf(text, sizeof(text), "Updating...");
    } else {
        format_age(text, sizeof(text), st->fetched_utc, now, st->state != ASTRO_STATE_OK);
    }
    lv_label_set_text(s_age, text);

    render_credits(st, now);

    const bool go = n->verdict == ASTRO_VERDICT_GO, no_go = n->verdict == ASTRO_VERDICT_NO_GO;
    lv_label_set_text(s_verdict, go ? "GO" : no_go ? "NO GO" : "MAYBE");
    lv_obj_set_style_text_color(s_verdict,
        nina_tonight_color(go ? COLOR_GO : no_go ? COLOR_NO_GO : COLOR_MAYBE), 0);

    if (n->best_count > 0) {
        char from[16], to[16];
        nina_tonight_format_hour(from, sizeof(from), s_fc->hours[n->best_start].utc);
        nina_tonight_format_hour(to, sizeof(to), s_fc->hours[n->best_start + n->best_count - 1].utc + 3600u);
        snprintf(text, sizeof(text), "Best %s to %s", from, to);
        lv_label_set_text(s_window, text);
    } else {
        lv_label_set_text(s_window, "No clear window");
    }
    snprintf(text, sizeof(text), "%s confidence%s%s",
             n->confidence == ASTRO_CONFIDENCE_HIGH   ? "High"
           : n->confidence == ASTRO_CONFIDENCE_MEDIUM ? "Medium" : "Low",
             n->poor_seeing ? ", poor seeing" : "",
             n->twilight_only ? ", no full darkness" : "");
    lv_label_set_text(s_detail, text);

    render_hours(n);
    render_tiles(n, dew);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    const tonight_axis_graph_in_t in = {
        .view = view, .fc = fc, .night = n, .dew = dew, .moon = moon, .now_utc = now_utc,
    };
    tonight_axis_graph_update(&in);
#else
    nina_tonight_graph_update(s_fc, n, moon, st->lat, st->lon, now_utc);
#endif
    render_moon(n, st);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    land_fit();
#endif
}

/* Put every label on the main text colour. */
static void recolor_labels(lv_obj_t *obj)
{
    const uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            ui_set_theme_text_color(child, UI_THEME_COLOR(text_color));
        } else {
            recolor_labels(child);
        }
    }
}

static void classic_apply_theme(void)
{
    if (!s_root) {
        return;
    }
    recolor_labels(s_root);
    ui_set_theme_text_color(s_title, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(s_age, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(s_credits, UI_THEME_COLOR(label_color));
    GRAPH(apply_theme)();
    if (current_theme) {
        lv_obj_set_style_bg_color(s_refresh, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_color(s_refresh, lv_color_hex(current_theme->progress_color), LV_STATE_PRESSED);
    }
    for (int i = 0; i < TILES; i++) {
        ui_set_theme_text_color(s_tile[i].name, UI_THEME_COLOR(label_color));
        ui_set_theme_text_color(s_tile[i].note, UI_THEME_COLOR(label_color));
        ui_set_theme_text_color(s_tile[i].arrow, UI_THEME_COLOR(label_color));
        ui_styles_set_widget_draw_cbs(lv_obj_get_parent(s_tile[i].name));
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    ui_styles_set_widget_draw_cbs(s_card[0]);
    ui_styles_set_widget_draw_cbs(s_card[1]);
#endif
}

static const tonight_layout_ops_t s_classic_ops = {
    .create        = classic_create,
    .destroy       = classic_destroy,
    .update        = classic_update,
    .show_message  = classic_show_message,
    .apply_theme   = classic_apply_theme,
    .close_graph   = GRAPH(close),
    .graph_visible = GRAPH(visible),
    .open_graph    = classic_open_graph,
};

const tonight_layout_ops_t *tonight_layout_classic(void)
{
    return &s_classic_ops;
}
