/* nina_tonight.c - see nina_tonight.h. */

#include "nina_tonight.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "esp_heap_caps.h"
#include "moon_ephemeris.h"
#include "nina_tonight_graph.h"
#include "screen_geom.h"
#include "ui_helpers.h"
#include "ui_round.h"

#define REFRESH_MS      1000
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

#define CLOCK_VALID_UTC 1704067200  /* 2024-01-01; earlier means time not set */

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
static lv_timer_t *s_timer;
static astro_forecast_t *s_fc;      /* PSRAM, owned by the page */
static uint32_t    s_shown_gen;
static bool        s_can_refresh;
static time_t      s_shown_minute;

/* Raw colour -> screen colour: night red, then the brightness setting. */
lv_color_t nina_tonight_color(uint32_t rgb)
{
    if (theme_is_red_night(current_theme)) {
        rgb = theme_red_luma(rgb);
    }
    return lv_color_hex(app_config_apply_brightness(rgb, app_config_get()->color_brightness));
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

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
    if (st->credits_left >= 0 && st->credits_left <= ASTRO_MONTHLY_CREDITS) {
        const time_t then = (time_t)st->credits_utc;
        struct tm a, b;
        gmtime_r(&then, &a);
        gmtime_r(&now, &b);
        const bool same_month = a.tm_mon == b.tm_mon && a.tm_year == b.tm_year;
        format_thousands(used, sizeof(used),
                         same_month ? ASTRO_MONTHLY_CREDITS - st->credits_left : 0);
        format_thousands(total, sizeof(total), ASTRO_MONTHLY_CREDITS);
        lv_label_set_text_fmt(s_credits, "Credits used: %s / %s", used, total);
    } else {
        format_thousands(used, sizeof(used), st->credits_spent);
        lv_label_set_text_fmt(s_credits, "Credits used: %s since restart", used);
    }
}

static lv_obj_t *plain_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text_at(lv_obj_t *parent, const lv_font_t *font, lv_align_t align, int x, int y)
{
    lv_obj_t *l = ui_label(parent, "", font, UI_THEME_COLOR(text_color));
    lv_obj_align(l, align, x, y);
    return l;
}

static void show_message(const char *text)
{
    nina_tonight_graph_close();     /* nothing to plot; this also shows the body */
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

static const char *message_for(astro_state_t state)
{
    switch (state) {
    case ASTRO_STATE_NO_KEY:
        return "Add your Astrospheric API key\nin the web settings, under\nPages > Astrospheric.";
    case ASTRO_STATE_NO_LOCATION:
        return "Set your location in the web settings,\nunder Device > System.";
    case ASTRO_STATE_NO_COVERAGE:
        return "Astrospheric has no forecast\nfor this location.";
    case ASTRO_STATE_REFUSED:
        return "Astrospheric refused the request.\nCheck the API key and your\nremaining monthly credits.";
    case ASTRO_STATE_ERROR:
        return "Could not get the forecast.\nTrying again later.";
    default:
        return "Getting the forecast...";
    }
}

static void render(void)
{
    astro_status_t st;
    if (!s_root || !astro_client_get(&st, s_fc)) {
        return;                             /* busy: the next tick retries */
    }
    const time_t now = time(NULL);
    s_shown_gen = st.generation;
    s_shown_minute = now / 60;

    /* Nothing to refresh without a key or a location. */
    s_can_refresh = st.have_data || st.state == ASTRO_STATE_OK || st.state >= ASTRO_STATE_NO_COVERAGE;
    set_hidden(s_refresh, !s_can_refresh || nina_tonight_graph_visible());
    lv_obj_set_style_opa(s_refresh, st.busy ? LV_OPA_40 : LV_OPA_COVER, 0);

    if (!st.have_data) {
        show_message(message_for(st.busy ? ASTRO_STATE_LOADING : st.state));
        return;
    }
    if (now < CLOCK_VALID_UTC) {
        show_message("Waiting for the clock to be set...");
        return;
    }
    astro_night_t n;
    astro_analyze_night(s_fc, st.lat, st.lon, (uint32_t)now, &n);
    if (n.verdict == ASTRO_VERDICT_NO_DATA) {
        show_message("No dark hours in the forecast.");
        return;
    }
    set_hidden(s_message, true);
    set_hidden(s_body, nina_tonight_graph_visible());

    char text[96];
    if (st.busy) {
        snprintf(text, sizeof(text), "Updating...");
    } else {
        format_age(text, sizeof(text), st.fetched_utc, now, st.state != ASTRO_STATE_OK);
    }
    lv_label_set_text(s_age, text);

    render_credits(&st, now);

    const bool go = n.verdict == ASTRO_VERDICT_GO, no_go = n.verdict == ASTRO_VERDICT_NO_GO;
    lv_label_set_text(s_verdict, go ? "GO" : no_go ? "NO GO" : "MAYBE");
    lv_obj_set_style_text_color(s_verdict,
        nina_tonight_color(go ? COLOR_GO : no_go ? COLOR_NO_GO : COLOR_MAYBE), 0);

    if (n.best_count > 0) {
        char from[16], to[16];
        nina_tonight_format_hour(from, sizeof(from), s_fc->hours[n.best_start].utc);
        nina_tonight_format_hour(to, sizeof(to), s_fc->hours[n.best_start + n.best_count - 1].utc + 3600u);
        snprintf(text, sizeof(text), "Best %s to %s", from, to);
        lv_label_set_text(s_window, text);
    } else {
        lv_label_set_text(s_window, "No clear window");
    }
    snprintf(text, sizeof(text), "%s confidence%s%s",
             n.confidence == ASTRO_CONFIDENCE_HIGH   ? "High"
           : n.confidence == ASTRO_CONFIDENCE_MEDIUM ? "Medium" : "Low",
             n.poor_seeing ? ", poor seeing" : "",
             n.twilight_only ? ", no full darkness" : "");
    lv_label_set_text(s_detail, text);

    render_hours(&n);
    astro_dew_t dew;
    astro_analyze_dew(s_fc, n.night_start, n.night_count, &dew);
    render_tiles(&n, &dew);
    nina_tonight_graph_update(s_fc, &n, st.lat, st.lon, (uint32_t)now);
    render_moon(&n, &st);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    astro_status_t st;
    if (astro_client_get(&st, NULL) &&
        (st.generation != s_shown_gen || time(NULL) / 60 != s_shown_minute)) {
        render();
    }
}

static void create_hours(lv_obj_t *parent, int w)
{
    static const char *const names[ROWS] = { "Cloud", "Seeing", "Clarity" };
    const int label_w = k_layout.label_w, cell_h = k_layout.cell_h, top = k_layout.hours_y;
    const int cell_w = (w - label_w) / COLS;

    for (int r = 0; r < ROWS; r++) {
        const int y = top + r * (cell_h + 4);
        lv_obj_t *l = text_at(parent, k_layout.row, LV_ALIGN_TOP_LEFT, 0,
                              y + (cell_h - lv_font_get_line_height(k_layout.row)) / 2);
        lv_label_set_text(l, names[r]);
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

static void tile_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    set_hidden(s_body, true);
    set_hidden(s_refresh, true);
    nina_tonight_graph_open((tonight_metric_t)(intptr_t)lv_event_get_user_data(e));
}

static void create_tiles(lv_obj_t *parent, int w)
{
    static const char *const names[TILES] = {
        "CLOUD", "SEEING", "TRANSPARENCY", "WIND", "LOW TEMP", "MOON"
    };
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
        s_tile[i].name = create_small_label(box, names[i]);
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
    if (SCREEN_ROUND) {
        nina_tonight_place_round_button(s_refresh);
    } else {
        lv_obj_set_size(s_refresh, 84, 60);
        lv_obj_align(s_refresh, LV_ALIGN_TOP_RIGHT, 0, 42);
    }
    lv_obj_set_style_radius(s_refresh, 14, 0);
    lv_obj_set_style_bg_opa(s_refresh, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_refresh, refresh_cb, LV_EVENT_CLICKED, NULL);
    s_refresh_label = ui_label(s_refresh, LV_SYMBOL_REFRESH, &lv_font_montserrat_24,
                               UI_THEME_COLOR(text_color));
    lv_obj_center(s_refresh_label);
}

static lv_obj_t *tonight_create(lv_obj_t *parent)
{
    if (!s_fc) {
        s_fc = heap_caps_calloc(1, sizeof(*s_fc), MALLOC_CAP_SPIRAM);
        if (!s_fc) {
            return NULL;
        }
    }
    /* Square panels use all of main_cont. Round ones use the whole panel, with
     * the body in the inscribed square. */
    const int inset = ui_page_inset() > MAIN_PAD ? ui_page_inset() : MAIN_PAD;
    const int w = screen_size() - 2 * inset;
    const int root_w = SCREEN_ROUND ? screen_size() : w;

    s_root = plain_box(parent, root_w, root_w);
    lv_obj_center(s_root);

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
        lv_obj_delete(s_root);
        s_root = NULL;
        return NULL;
    }

    show_message(message_for(ASTRO_STATE_LOADING));
    s_timer = lv_timer_create(timer_cb, REFRESH_MS, NULL);
    if (s_timer) {
        lv_timer_pause(s_timer);
    }
    return s_root;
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

static void tonight_apply_theme(void)
{
    if (!s_root) {
        return;
    }
    recolor_labels(s_root);
    ui_set_theme_text_color(s_title, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(s_age, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(s_credits, UI_THEME_COLOR(label_color));
    nina_tonight_graph_apply_theme();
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
    render();       /* restores the verdict and cell colours */
}

static lv_obj_t *tonight_get_obj(void)
{
    return s_root;
}

static void tonight_show(void)
{
    astro_page_active = true;
    render();
    if (s_timer) {
        lv_timer_resume(s_timer);
    }
}

static void tonight_hide(void)
{
    astro_page_active = false;
    nina_tonight_graph_close();
    if (s_timer) {
        lv_timer_pause(s_timer);
    }
}

static bool tonight_is_available(void)
{
    return s_root != NULL && app_config_get()->astro_enabled;
}

void nina_tonight_config_changed(void)
{
    render();
}

static const page_ops_t s_ops = {
    .create       = tonight_create,
    .get_obj      = tonight_get_obj,
    .show         = tonight_show,
    .hide         = tonight_hide,
    .apply_theme  = tonight_apply_theme,
    .is_available = tonight_is_available,
};

const page_ops_t *nina_tonight_page_ops(void)
{
    return &s_ops;
}
