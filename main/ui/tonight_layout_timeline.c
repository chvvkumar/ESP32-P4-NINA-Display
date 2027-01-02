/* tonight_layout_timeline.c - layout 1 of the Tonight (Astrospheric) page on
 * the square panel: the "Timeline" main screen of design 2
 * (docs/superpowers/astrospheric/mockups/design2/gen.py, sq_main).
 *
 * Verdict, headline and confidence at the top; one time axis over the night
 * hours with a darkness bar, a best-window bracket, a Now line and six lanes
 * (cloud, seeing, transparency, wind, frost, Moon), each lane led by its
 * tappable reading. Everything graphic is one object drawn from an
 * LV_EVENT_DRAW_MAIN_END callback out of a PSRAM copy of the view, and it is
 * invalidated only when that copy, the minute or the theme changes.
 *
 * The graph and Moon screens are in tonight_axis_graph.c.
 *
 * Square family only. Every position below is a design coordinate on the
 * 720 px panel; R() turns it into a position under the page root. */

#include "tonight_layout.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "esp_heap_caps.h"
#include "nina_tonight.h"
#include "screen_geom.h"
#include "tonight_axis_graph.h"
#include "tonight_geom.h"
#include "ui_helpers.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_montserrat_bold_22);
LV_FONT_DECLARE(lv_font_montserrat_bold_28);
LV_FONT_DECLARE(lv_font_montserrat_bold_56);

/* sq_main geometry, 720 px design coordinates. */
#define AX_X0   258                 /* time axis left */
#define AX_X1   693                 /* 258 + 15 * 29: the mockup's axis width */
#define BR_Y    210                 /* best-window bracket reference */
#define DK_Y    216                 /* darkness bar */
#define DK_H    26
#define L0      250                 /* first lane */
#define LH      64                  /* lane height */
#define LS      70                  /* lane pitch */
#define LB      (L0 + 5 * LS + LH)  /* lanes bottom, 664 */
#define AX_Y    672                 /* hour labels */
#define TX      16                  /* reading buttons */
#define TW      230
#define HOLD_X  588
#define HOLD_Y  20
#define HOLD_W  112
#define HOLD_H  64
#define LANES   TONIGHT_METRICS
#define AXIS_LABELS (TONIGHT_MAX_NIGHT_HOURS / 2)
#define HOLD_SLOP 12                /* px a Hold press may drift and still refresh */

/* What the drawing is made from; compared byte for byte to skip redraws. */
typedef struct {
    tonight_view_t view;
    float    moon_alt[TONIGHT_MAX_NIGHT_HOURS];    /* at mid-hour; NAN outside the samples */
    uint32_t sunset, sunrise;                       /* 0 without Moon data */
    uint32_t now_min;                               /* now, whole minutes */
    int      confidence;                            /* astro_confidence_t */
} tl_data_t;

typedef struct {
    tl_data_t cur, next;
    bool      have;                                 /* a night is shown */
} tl_block_t;

static tl_block_t *s_blk;                           /* PSRAM */
static int         s_off;                           /* design origin to root origin */
static int         s_root_w;
static bool        s_dirty;                         /* relayout on the next update */
static int         s_status_key;                    /* last status applied; -1 forces */
static int         s_status_want;                   /* key of the last status received */
static lv_point_t  s_press;                         /* where the Hold press started */

static lv_obj_t *s_root, *s_body, *s_draw, *s_msg;
static lv_obj_t *s_hold, *s_mark, *s_demo;
static lv_obj_t *s_title, *s_age, *s_verdict, *s_head, *s_conf, *s_models, *s_best, *s_dark, *s_now;
static lv_obj_t *s_axis[AXIS_LABELS];
static lv_obj_t *s_lane_btn[LANES], *s_lane_label[LANES], *s_lane_value[LANES], *s_lane_note[LANES];

static const lv_font_t *const k_head_ladder[] = {
    &lv_font_montserrat_bold_22, &lv_font_montserrat_20, &lv_font_montserrat_18,
};
static const lv_font_t *const k_small_ladder[] = {
    &lv_font_montserrat_16, &lv_font_montserrat_14, &lv_font_montserrat_12,
};

static int R(int v)
{
    return v - s_off;
}

static uint32_t verdict_rgb(astro_verdict_t v)
{
    return v == ASTRO_VERDICT_GO ? C_GO : v == ASTRO_VERDICT_NO_GO ? C_NO_GO : C_MAYBE;
}

/* ---- Axis --------------------------------------------------------------- */

/* Design x of @p utc on the time axis. */
static float ax(const tonight_view_t *v, uint32_t utc)
{
    return tg_lane_x((float)AX_X0, (float)AX_X1, axis_t0(v), axis_t1(v), utc);
}

/* Centre of the Now pill (52 px wide): the line's x, kept on the panel. */
static int pill_x(int xn)
{
    const int right = s_off + s_root_w - 26;
    return xn > right ? right : xn;
}

/* ---- Drawing ------------------------------------------------------------ */

/* One run of the darkness bar, 1 px clear of its neighbours. */
static void dark_run(lv_layer_t *layer, int dx, int dy, const tonight_view_t *v,
                     uint32_t ta, uint32_t tb, tonight_zone_t zone)
{
    if (tb <= ta) {
        return;
    }
    const int x1 = ipx(ax(v, ta)) + 1, x2 = ipx(ax(v, tb)) - 2;
    if (x2 > x1) {
        fill(layer, dx + x1, dy + DK_Y, dx + x2, dy + DK_Y + DK_H - 1, tonight_zone_cell_rgb(zone), 4);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !s_blk) {
        return;
    }
    const tl_data_t *d = &s_blk->cur;
    const tonight_view_t *v = &d->view;
    if (!v->valid || v->night_hours <= 0) {
        return;
    }
    lv_area_t a;
    lv_obj_get_coords(s_draw, &a);
    const int dx = a.x1 - s_off, dy = a.y1 - s_off;    /* design -> screen */
    const int n = v->night_hours;
    const uint32_t t0 = axis_t0(v), t1 = axis_t1(v);

    /* Darkness bar: day poor, twilight fair, dark good (the zone colours). */
    const uint32_t set = d->sunset ? clamp_u(d->sunset, t0, t1) : t0;
    const uint32_t rise = d->sunrise ? clamp_u(d->sunrise, set, t1) : t1;
    dark_run(layer, dx, dy, v, t0, set, TONIGHT_ZONE_POOR);
    if (v->dark_end_utc > v->dark_start_utc) {
        const uint32_t ds = clamp_u(v->dark_start_utc, set, rise);
        const uint32_t de = clamp_u(v->dark_end_utc, ds, rise);
        dark_run(layer, dx, dy, v, set, ds, TONIGHT_ZONE_FAIR);
        dark_run(layer, dx, dy, v, ds, de, TONIGHT_ZONE_GOOD);
        dark_run(layer, dx, dy, v, de, rise, TONIGHT_ZONE_FAIR);
    } else {
        dark_run(layer, dx, dy, v, set, rise, TONIGHT_ZONE_FAIR);
    }
    dark_run(layer, dx, dy, v, rise, t1, TONIGHT_ZONE_POOR);

    /* Lanes: one cell per night hour in its zone colour. */
    const tonight_zone_t *const lanes[LANES] = { v->cloud, v->seeing, v->transp, v->wind, v->frost, v->moon };
    for (int li = 0; li < LANES; li++) {
        const int y = L0 + li * LS;
        for (int i = 0; i < n; i++) {
            const int x1 = ipx(ax(v, v->hour_utc[i])) + 1;
            const int x2 = ipx(ax(v, v->hour_utc[i] + 3600u)) - 2;
            fill(layer, dx + x1, dy + y + 6, dx + x2, dy + y + LH - 7, tonight_zone_cell_rgb(lanes[li][i]), 4);
        }
    }

    /* Moon altitude over its lane, 0 to 80 degrees. */
    const int top = L0 + TONIGHT_MOON * LS + 8, bot = L0 + TONIGHT_MOON * LS + LH - 8;
    for (int i = 1; i < n; i++) {
        const float a0 = d->moon_alt[i - 1], a1 = d->moon_alt[i];
        if (isnan(a0) || isnan(a1)) {
            continue;
        }
        const float xa = (ax(v, v->hour_utc[i - 1]) + ax(v, v->hour_utc[i - 1] + 3600u)) * 0.5f;
        const float xb = (ax(v, v->hour_utc[i]) + ax(v, v->hour_utc[i] + 3600u)) * 0.5f;
        const float ya = (float)bot - fminf(fmaxf(a0, 0.0f), 80.0f) / 80.0f * (float)(bot - top);
        const float yb = (float)bot - fminf(fmaxf(a1, 0.0f), 80.0f) / 80.0f * (float)(bot - top);
        line(layer, dx + ipx(xa), dy + ipx(ya), dx + ipx(xb), dy + ipx(yb), C_MOON_LINE, 3);
    }

    /* Hour grid every two hours. */
    for (int i = 0; i < n; i += 2) {
        const int x = ipx(ax(v, v->hour_utc[i]));
        line(layer, dx + x, dy + DK_Y + DK_H + 2, dx + x, dy + LB + 2, C_GRID, 1);
    }

    /* Best window bracket. */
    if (v->best_count > 0 && v->best_end_utc > v->best_start_utc) {
        const int x1 = ipx(ax(v, v->best_start_utc)), x2 = ipx(ax(v, v->best_end_utc));
        const uint32_t rgb = verdict_rgb(v->verdict);
        const int yb = BR_Y - 14;
        line(layer, dx + x1, dy + yb + 10, dx + x1, dy + yb, rgb, 3);
        line(layer, dx + x1, dy + yb, dx + x2, dy + yb, rgb, 3);
        line(layer, dx + x2, dy + yb, dx + x2, dy + yb + 10, rgb, 3);
    }

    /* Now line and pill (the word is a label on top). */
    const uint32_t now = d->now_min * 60u;
    if (now >= t0 && now < t1) {
        const int xn = ipx(ax(v, now)), xp = pill_x(xn);
        line(layer, dx + xn, dy + BR_Y - 6, dx + xn, dy + LB + 4, C_BRIGHT, 2);
        fill(layer, dx + xp - 26, dy + BR_Y - 30, dx + xp + 25, dy + BR_Y - 7, C_BRIGHT, 12);
    }
}

/* ---- Taps --------------------------------------------------------------- */

static void lane_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    tonight_axis_graph_open((tonight_metric_t)(intptr_t)lv_event_get_user_data(e));
}

/* Refresh costs credits: only a still press and hold refreshes. A swipe that
 * starts on the button, a press that moved, and a press within a minute of a
 * download (the classic layout's rule) do nothing. */
static void hold_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        s_press = p;
        return;
    }
    const int32_t mx = p.x - s_press.x, my = p.y - s_press.y;
    if (lv_indev_get_gesture_dir(indev) != LV_DIR_NONE ||
        mx > HOLD_SLOP || mx < -HOLD_SLOP || my > HOLD_SLOP || my < -HOLD_SLOP) {
        return;
    }
    astro_status_t st;
    if (!astro_client_get(&st, NULL) ||
        (st.state == ASTRO_STATE_OK && time(NULL) < (time_t)st.fetched_utc + 60)) {
        return;
    }
    astro_client_refresh();
}

/* ---- Status: Hold button, low-credit mark, Demo ------------------------- */

/* Applies the last status, or hides all three while a graph is open: nothing
 * on a graph screen can start a refresh. */
static void show_status(void)
{
    const int key = tonight_axis_graph_visible() ? -2 : s_status_want;
    if (key == s_status_key) {
        return;
    }
    s_status_key = key;
    if (key < 0) {
        set_hidden(s_hold, true);
        set_hidden(s_demo, true);
        set_hidden(s_mark, true);
        return;
    }
    const bool can = (key & 1) != 0;
    const bool demo = (key & 2) != 0;
    const bool busy = (key & 4) != 0;
    const int guard = key >> 3;
    set_hidden(s_hold, !can);
    lv_obj_set_style_opa(s_hold, busy ? LV_OPA_40 : LV_OPA_COVER, 0);
    set_hidden(s_demo, !demo);
    const bool low = !demo && guard != (int)ASTRO_GUARD_NORMAL;
    set_hidden(s_mark, !low);
    if (low) {
        lv_obj_set_style_bg_color(s_mark, col(guard == (int)ASTRO_GUARD_STOPPED ? C_NO_GO : C_MAYBE), 0);
    }
}

static void apply_status(const astro_status_t *st)
{
    const bool can = st && nina_tonight_can_refresh(st);
    const bool demo = st && st->demo;
    const bool busy = st && st->busy;
    const int guard = st ? (int)st->guard : (int)ASTRO_GUARD_NORMAL;
    s_status_want = (can ? 1 : 0) | (demo ? 2 : 0) | (busy ? 4 : 0) | (guard << 3);
    show_status();
}

/* ---- Text --------------------------------------------------------------- */

static void layout_text(void)
{
    const tl_data_t *d = &s_blk->cur;
    const tonight_view_t *v = &d->view;
    const tonight_units_t u = units_now();
    char hour[16];

    ui_label_set_text(s_title, v->night_label);
    ui_label_set_text(s_verdict, v->verdict_word);
    set_color(s_verdict, verdict_rgb(v->verdict));
    ui_label_set_text(s_head, v->headline);
    ui_fit_label(s_head, k_head_ladder, 3, s_root_w - R(24) - 8);

    const uint32_t ccol = d->confidence == (int)ASTRO_CONFIDENCE_HIGH ? C_GO : C_MAYBE;
    ui_label_set_text(s_conf, v->confidence);
    set_color(s_conf, ccol);
    lv_obj_set_style_border_color(s_conf, col(ccol), 0);
    ui_label_set_text(s_models, v->models);
    set_hidden(s_models, v->models[0] == '\0');

    /* Now word on the pill, the pill kept on the panel. */
    const uint32_t now = d->now_min * 60u;
    const bool on_axis = now >= axis_t0(v) && now < axis_t1(v);
    const int xp = on_axis ? pill_x(ipx(ax(v, now))) : 0;
    set_hidden(s_now, !on_axis);
    if (on_axis) {
        lv_obj_set_pos(s_now, R(xp - 26), R(BR_Y - 28));
    }

    /* Best window: the word above the bracket, dropped where the Now pill
     * would cover it (the bracket stays). */
    bool best = v->best_count > 0 && v->best_end_utc > v->best_start_utc;
    int mid = 0;
    if (best) {
        mid = ipx((ax(v, v->best_start_utc) + ax(v, v->best_end_utc)) * 0.5f);
        const int right = screen_size() - s_off - 80;   /* keep the word on the panel */
        if (mid > right) {
            mid = right;
        }
        if (on_axis && xp - mid < 80 && mid - xp < 80) {
            best = false;
        }
    }
    set_hidden(s_best, !best);
    if (best) {
        set_color(s_best, verdict_rgb(v->verdict));
        lv_obj_set_pos(s_best, R(mid - 80), R(BR_Y - 38));
    }

    /* Darkness label inside the dark run. */
    const bool dark = v->dark_end_utc > v->dark_start_utc && v->dark_label[0] != '\0';
    const int dx1 = ipx(ax(v, v->dark_start_utc)), dx2 = ipx(ax(v, v->dark_end_utc));
    set_hidden(s_dark, !dark || dx2 - dx1 < 24);
    if (dark && dx2 - dx1 >= 24) {
        ui_label_set_text(s_dark, v->dark_label);
        ui_fit_label(s_dark, k_small_ladder, 3, dx2 - dx1 - 8);
        lv_obj_set_pos(s_dark, R(dx1 + 4), R(DK_Y + 4));
    }

    /* Hour labels every two hours. */
    for (int k = 0; k < AXIS_LABELS; k++) {
        const int i = 2 * k;
        set_hidden(s_axis[k], i >= v->night_hours);
        if (i < v->night_hours) {
            tonight_format_hour(hour, sizeof(hour), v->hour_utc[i], &u);
            ui_label_set_text(s_axis[k], hour);
            lv_obj_set_pos(s_axis[k], R(ipx(ax(v, v->hour_utc[i])) - 30), R(AX_Y));
        }
    }

    /* Readings. */
    for (int li = 0; li < LANES; li++) {
        const tonight_reading_t *r = &v->reading[li];
        char up[sizeof(r->label)];
        size_t j = 0;
        for (; j + 1 < sizeof(up) && r->label[j]; j++) {
            const char c = r->label[j];
            up[j] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        up[j] = '\0';
        ui_label_set_text(s_lane_label[li], up);
        ui_label_set_text(s_lane_value[li], r->value);
        ui_label_set_text(s_lane_note[li], r->note);
        ui_fit_label(s_lane_note[li], k_small_ladder, 3, 130);
    }
}

/* A graph screen opened or closed: the main body and the Hold button give way
 * to it and come back. */
static void graph_changed(bool open)
{
    set_hidden(s_body, open || !(s_blk && s_blk->have));
    if (s_hold) {
        show_status();
    }
}

/* ---- Build -------------------------------------------------------------- */

static void create_lane(int li)
{
    const int y = L0 + li * LS;
    lv_obj_t *b = lv_obj_create(s_body);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, TW, LH);
    lv_obj_set_pos(b, R(TX), R(y));
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    bento(b);
    paint_button(b);
    lv_obj_add_event_cb(b, lane_cb, LV_EVENT_CLICKED, (void *)(intptr_t)li);   /* a slow tap counts too */
    s_lane_btn[li] = b;

    s_lane_label[li] = text(b, &lv_font_montserrat_16, C_MUTED, 12, 9);
    lv_obj_set_style_text_letter_space(s_lane_label[li], 1, 0);
    lv_obj_t *chev = text(b, &lv_font_montserrat_16, C_MUTED, 0, 0);
    lv_label_set_text(chev, LV_SYMBOL_RIGHT);
    lv_obj_align(chev, LV_ALIGN_TOP_RIGHT, -10, 8);
    s_lane_value[li] = text(b, &lv_font_montserrat_bold_22, C_VALUE, 12, 32);
    s_lane_note[li] = text(b, &lv_font_montserrat_16, C_BODY, TW - 12 - 130, 35);
    lv_obj_set_style_text_align(s_lane_note[li], LV_TEXT_ALIGN_RIGHT, 0);
}

static void create_hold(void)
{
    s_hold = lv_button_create(s_root);
    lv_obj_remove_style_all(s_hold);
    lv_obj_set_size(s_hold, HOLD_W, HOLD_H);
    lv_obj_set_pos(s_hold, R(HOLD_X), R(HOLD_Y));
    bento(s_hold);
    paint_button(s_hold);
    lv_obj_add_event_cb(s_hold, hold_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_hold, hold_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_t *icon = text(s_hold, &lv_font_montserrat_28, C_BRIGHT, 16, (HOLD_H - 30) / 2);
    lv_label_set_text(icon, LV_SYMBOL_REFRESH);
    lv_obj_t *word = text(s_hold, &lv_font_montserrat_16, C_BRIGHT, 56, (HOLD_H - 19) / 2);
    lv_label_set_text(word, "Hold");

    s_demo = text(s_root, &lv_font_montserrat_16, C_BODY, R(HOLD_X), R(HOLD_Y + (HOLD_H - 19) / 2));
    lv_obj_set_width(s_demo, HOLD_W);
    lv_obj_set_style_text_align(s_demo, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_demo, "Demo");

    s_mark = plain_box(s_root, 12, 12);
    lv_obj_set_pos(s_mark, R(HOLD_X - 18), R(HOLD_Y + 4));
    lv_obj_set_style_radius(s_mark, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_mark, LV_OPA_COVER, 0);
}

static void tl_destroy(void);

static lv_obj_t *tl_create(lv_obj_t *root, int root_w)
{
    s_blk = heap_caps_calloc(1, sizeof(*s_blk), MALLOC_CAP_SPIRAM);
    if (!s_blk) {
        return NULL;
    }
    s_root = root;
    s_root_w = root_w;
    s_off = (screen_size() - root_w) / 2;
    s_dirty = true;
    s_status_key = -1;
    s_status_want = 0;

    s_msg =text(s_root, &lv_font_montserrat_28, C_BRIGHT, 0, 0);
    lv_obj_set_width(s_msg, root_w - 32);
    lv_label_set_long_mode(s_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_msg);

    s_body = plain_box(s_root, root_w, root_w);
    s_draw = plain_box(s_body, root_w, root_w);
    lv_obj_add_event_cb(s_draw, draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);

    s_title = text(s_body, &lv_font_montserrat_16, C_MUTED, R(24), R(22));
    lv_obj_set_style_text_letter_space(s_title, 1, 0);
    s_age = text(s_body, &lv_font_montserrat_16, C_BODY, R(576 - 300), R(42));
    lv_obj_set_width(s_age, 300);
    lv_obj_set_style_text_align(s_age, LV_TEXT_ALIGN_RIGHT, 0);
    s_verdict = text(s_body, &lv_font_montserrat_bold_56, C_MAYBE, R(22), R(44));
    s_head = text(s_body, &lv_font_montserrat_bold_22, C_BRIGHT, R(24), R(112));
    /* Confidence pill, then the models word 12 px after it. */
    lv_obj_t *conf_row = plain_box(s_body, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_pos(conf_row, R(24), R(146));
    lv_obj_set_flex_flow(conf_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(conf_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(conf_row, 12, 0);
    s_conf = text(conf_row, &lv_font_montserrat_16, C_MAYBE, 0, 0);
    s_models = text(conf_row, &lv_font_montserrat_16, C_BODY, 0, 0);
    lv_obj_set_height(s_conf, 26);
    lv_obj_set_style_pad_hor(s_conf, 12, 0);
    lv_obj_set_style_pad_top(s_conf, 3, 0);
    lv_obj_set_style_border_width(s_conf, 1, 0);
    lv_obj_set_style_radius(s_conf, 13, 0);
    s_best = text(s_body, &lv_font_montserrat_16, C_MAYBE, 0, 0);
    lv_obj_set_width(s_best, 160);
    lv_obj_set_style_text_align(s_best, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_best, "Best window");
    lv_obj_t *dark_sky = text(s_body, &lv_font_montserrat_16, C_MUTED, R(TX + 8), R(DK_Y + 3));
    lv_label_set_text(dark_sky, "Dark sky");
    s_dark = text(s_body, &lv_font_montserrat_16, C_DARK_TXT, 0, 0);
    lv_obj_set_style_text_align(s_dark, LV_TEXT_ALIGN_CENTER, 0);
    for (int k = 0; k < AXIS_LABELS; k++) {
        s_axis[k] = text(s_body, &lv_font_montserrat_16, C_BODY, 0, R(AX_Y));
        lv_obj_set_width(s_axis[k], 60);
        lv_obj_set_style_text_align(s_axis[k], LV_TEXT_ALIGN_CENTER, 0);
    }
    for (int li = 0; li < LANES; li++) {
        create_lane(li);
    }
    s_now = text(s_body, &lv_font_montserrat_16, C_NOW_TXT, 0, 0);
    lv_obj_set_width(s_now, 52);
    lv_obj_set_style_text_align(s_now, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_now, "Now");

    create_hold();
    if (!tonight_axis_graph_create(s_root, root_w, root_w, graph_changed)) {
        tl_destroy();
        return NULL;
    }
    set_hidden(s_body, true);
    return s_body;
}

static void tl_destroy(void)
{
    tonight_axis_graph_destroy();           /* releases the page-change hold */
    if (s_root) {
        lv_obj_clean(s_root);
    }
    heap_caps_free(s_blk);
    s_blk = NULL;
    s_root = s_body = s_draw = s_msg = NULL;
    s_hold = s_mark = s_demo = NULL;
    s_title = s_age = s_verdict = s_head = s_conf = s_models = s_best = s_dark = s_now = NULL;
    memset(s_axis, 0, sizeof(s_axis));
    memset(s_lane_btn, 0, sizeof(s_lane_btn));
    memset(s_lane_label, 0, sizeof(s_lane_label));
    memset(s_lane_value, 0, sizeof(s_lane_value));
    memset(s_lane_note, 0, sizeof(s_lane_note));
    s_status_key = -1;
}

/* ---- Layout ops --------------------------------------------------------- */

static void tl_show_message(const char *msg, const astro_status_t *st)
{
    if (!s_root) {
        return;
    }
    s_blk->have = false;
    tonight_axis_graph_clear();             /* no night to graph any more */
    apply_status(st);
    set_hidden(s_body, true);
    if (strcmp(lv_label_get_text(s_msg), msg) != 0) {
        lv_label_set_text(s_msg, msg);
    }
    set_hidden(s_msg, false);
}

static void tl_update(const tonight_view_t *view, const astro_forecast_t *fc, const astro_night_t *night,
                      const astro_dew_t *dew, const moon_night_t *moon, const astro_status_t *st,
                      uint32_t now_utc)
{
    if (!s_root) {
        return;
    }
    if (!view->valid || view->night_hours <= 0) {
        tl_show_message("No dark hours in the forecast.", st);   /* the page's wording */
        return;
    }
    s_blk->have = true;

    apply_status(st);
    set_hidden(s_msg, true);
    set_hidden(s_body, tonight_axis_graph_visible());

    char age[32];
    if (st->busy) {
        snprintf(age, sizeof(age), "Updating...");
    } else {
        tonight_format_age(age, sizeof(age), st->fetched_utc, now_utc);
    }
    ui_label_set_text(s_age, age);

    tl_data_t *nx = &s_blk->next;
    memset(nx, 0, sizeof(*nx));
    memcpy(&nx->view, view, sizeof(nx->view));
    for (int i = 0; i < TONIGHT_MAX_NIGHT_HOURS; i++) {
        nx->moon_alt[i] = NAN;
    }
    if (moon && moon->count > 0) {
        nx->sunset = moon->start;
        nx->sunrise = moon->start + (uint32_t)(moon->count - 1) * MOON_NIGHT_STEP_S;
        for (int i = 0; i < view->night_hours; i++) {
            const uint32_t t = view->hour_utc[i] + 1800u;
            if (t >= moon->start) {
                const uint32_t k = (t - moon->start) / MOON_NIGHT_STEP_S;
                if (k < (uint32_t)moon->count) {
                    nx->moon_alt[i] = moon->alt[k];
                }
            }
        }
    }
    nx->now_min = now_utc / 60u;
    nx->confidence = (int)night->confidence;

    if (s_dirty || memcmp(&s_blk->cur, nx, sizeof(*nx)) != 0) {
        memcpy(&s_blk->cur, nx, sizeof(*nx));
        s_dirty = false;
        layout_text();
        lv_obj_invalidate(s_draw);
    }
    const tonight_axis_graph_in_t in = {
        .view = view, .fc = fc, .night = night, .dew = dew, .moon = moon, .now_utc = now_utc,
    };
    tonight_axis_graph_update(&in);
}

static void tl_apply_theme(void)
{
    if (!s_root) {
        return;
    }
    paint_labels(s_root);
    paint_button(s_hold);
    for (int li = 0; li < LANES; li++) {
        paint_button(s_lane_btn[li]);
    }
    /* The boxes' shared style is refreshed by the dashboard before this op
     * runs; only the style-specific draw callbacks need a repaint. */
    lv_obj_invalidate(s_root);
    s_dirty = true;                         /* verdict, confidence and best colours */
    s_status_key = -1;                      /* low-credit mark */
    lv_obj_invalidate(s_draw);
    tonight_axis_graph_apply_theme();
}

/* The remote open: the tap's open, after closing any graph already open. */
static void tl_open_graph(tonight_metric_t metric)
{
    if (!s_blk || !s_blk->have) {
        return;                             /* a message, not a night */
    }
    tonight_axis_graph_close();
    tonight_axis_graph_open(metric);
}

static const tonight_layout_ops_t s_timeline_ops = {
    .create        = tl_create,
    .destroy       = tl_destroy,
    .update        = tl_update,
    .show_message  = tl_show_message,
    .apply_theme   = tl_apply_theme,
    .close_graph   = tonight_axis_graph_close,
    .graph_visible = tonight_axis_graph_visible,
    .open_graph    = tl_open_graph,
};

const tonight_layout_ops_t *tonight_layout_new(void)
{
    return &s_timeline_ops;
}
