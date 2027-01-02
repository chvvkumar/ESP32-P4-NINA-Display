/* tonight_layout_night_landscape.c - layout 1 of the Tonight (Astrospheric)
 * page on the 1024x600 panel: the whole night, from the afternoon to the next
 * morning.
 *
 * Left: verdict, Hold button, headline, confidence and five tappable reading
 * cards. Right: twenty hours on one axis, with a sky map (Moon path, day,
 * twilight and dark), a lane of hour cells beside each card and a Now line.
 * Everything graphic is one object drawn from an LV_EVENT_DRAW_MAIN_END
 * callback out of a PSRAM copy of the model, and it is invalidated only when
 * that copy, the minute or the theme changes.
 *
 * Landscape family only. Positions are absolute panel pixels: the root covers
 * the whole panel. The graph and Moon screens are in tonight_axis_graph.c. */

#include "tonight_layout.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "esp_heap_caps.h"
#include "nina_tonight.h"
#include "screen_geom.h"
#include "tonight_axis_graph.h"
#include "tonight_geom.h"
#include "tonight_land_geom.h"
#include "ui_helpers.h"
#include "ui_landscape.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_montserrat_bold_22);
LV_FONT_DECLARE(lv_font_montserrat_bold_28);
LV_FONT_DECLARE(lv_font_montserrat_bold_56);

#define SIDE_X    16                /* side panel */
#define SIDE_W    320
#define AX_X0     352               /* time axis: 32.8 px an hour */
#define AX_X1     1008
#define MAP_Y     44
#define MAP_H     132
#define MAP_R     16
#define HORIZON_Y 146               /* the Moon: 1 px a degree above it */
#define BRACKET_Y 76
#define NOW_W     56
#define LANE_Y    200
#define LANE_H    64
#define LANE_STEP 71
#define LANES     TONIGHT_AXIS_LANES
#define NOW_BOTTOM 548
#define HOUR_Y    560
#define HOUR_W    64
#define HOURS     (TONIGHT_AXIS_HOURS / 2)      /* a label every two hours */
#define BEST_W    160
#define DARK_W    240
#define DAY_DEG   (-0.833f)         /* the Sun's upper edge on the horizon */
#define HOLD_SLOP 12                /* px a Hold press may drift and still refresh */

/* What the page is made from; compared byte for byte to skip redraws. */
typedef struct {
    tonight_view_t view;
    tonight_axis_t axis;
    bool     sky;                   /* the axis has its Moon and Sun samples */
    float    dark_deg;
    uint32_t now_min;               /* now, whole minutes */
    int      confidence;            /* astro_confidence_t */
} tl_data_t;

typedef struct {
    tl_data_t cur, next;
    bool      have;                 /* a night is shown */
} tl_block_t;

static tl_block_t *s_blk;           /* PSRAM */
static tl_axis_latch_t s_latch;     /* outlives the widgets, so a layout switch keeps the axis */
static bool        s_dirty;         /* relayout on the next update */
static int         s_status_key;    /* last status applied; -1 forces */
static int         s_status_want;   /* key of the last status received */
static lv_point_t  s_press;         /* where the Hold press started */

static lv_obj_t *s_root, *s_body, *s_draw, *s_msg;
static lv_obj_t *s_hold, *s_hold_icon, *s_hold_word, *s_mark, *s_demo;
static lv_obj_t *s_verdict, *s_head, *s_conf, *s_models, *s_age, *s_moon_row, *s_moon;
static lv_obj_t *s_best, *s_dark, *s_now, *s_hour[HOURS];
static lv_obj_t *s_card[LANES], *s_name[LANES], *s_value[LANES], *s_note[LANES];

static const lv_font_t *const k_head_ladder[] = {
    &lv_font_montserrat_bold_28, &lv_font_montserrat_bold_22, &lv_font_montserrat_20,
};
static const lv_font_t *const k_small_ladder[] = {
    &lv_font_montserrat_18, &lv_font_montserrat_16,
};

static uint32_t verdict_rgb(astro_verdict_t v)
{
    return v == ASTRO_VERDICT_GO ? C_GO : v == ASTRO_VERDICT_NO_GO ? C_NO_GO : C_MAYBE;
}

/* Top of a label whose text sits in the middle of a line @p h high at @p y. */
static int line_y(int y, int h, const lv_font_t *font)
{
    return y + (h - lv_font_get_line_height(font)) / 2;
}

/* ---- Axis --------------------------------------------------------------- */

static float ax(const tl_data_t *d, uint32_t utc)
{
    const uint32_t t0 = d->axis.start_utc;
    return tg_lane_x((float)AX_X0, (float)AX_X1, t0, t0 + TONIGHT_AXIS_HOURS * 3600u, utc);
}

/* x of a position in the 10 minute samples. */
static float sample_x(float i)
{
    return (float)AX_X0 + (float)(AX_X1 - AX_X0) * i / (float)(TONIGHT_AXIS_SAMPLES - 1);
}

/* x of the Now line, or -1 when now is off the axis. */
static int now_x(const tl_data_t *d)
{
    const uint32_t now = d->now_min * 60u, t0 = d->axis.start_utc;
    return now >= t0 && now - t0 < TONIGHT_AXIS_HOURS * 3600u ? ipx(ax(d, now)) : -1;
}

/* ---- Drawing ------------------------------------------------------------ */

static void rect(lv_layer_t *layer, int x1, int y1, int x2, int y2, lv_color_t color, lv_opa_t opa)
{
    if (x2 < x1 || y2 < y1) {
        return;
    }
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color;
    d.bg_opa = opa;
    const lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

/* The spans of the map with the Sun above @p limit. */
static void sun_band(lv_layer_t *layer, int dx, int dy, const tl_data_t *d, float limit, lv_color_t color)
{
    int at = 0;
    float from, to;
    while (tl_above(d->axis.sun_alt, TONIGHT_AXIS_SAMPLES, limit, &at, &from, &to)) {
        rect(layer, dx + ipx(sample_x(from)), dy + MAP_Y, dx + ipx(sample_x(to)) - 1, dy + MAP_Y + MAP_H - 1,
             color, LV_OPA_COVER);
    }
}

/* The Moon above the horizon: the fill (one bar a sample, its steps hidden by
 * the path's 4 px line), then the path. */
static void moon_path(lv_layer_t *layer, int dx, int dy, const tl_data_t *d, lv_color_t color, bool path)
{
    const float *alt = d->axis.moon_alt;
    int at = 0;
    float from, to;
    while (tl_above(alt, TONIGHT_AXIS_SAMPLES, 0.0f, &at, &from, &to)) {
        float a = from;
        while (a < to) {
            const int i = (int)a;                       /* the samples around this step */
            const float b = (float)(i + 1) < to ? (float)(i + 1) : to;
            const float slope = alt[i + 1] - alt[i];    /* i < to <= last sample */
            const float ya = (float)HORIZON_Y - (alt[i] + slope * (a - (float)i));
            const float yb = (float)HORIZON_Y - (alt[i] + slope * (b - (float)i));
            const int xa = ipx(sample_x(a)), xb = ipx(sample_x(b));
            if (path) {
                lv_draw_line_dsc_t l;
                lv_draw_line_dsc_init(&l);
                l.color = color;
                l.width = 4;
                l.round_start = 1;
                l.round_end = 1;
                l.p1 = (lv_point_precise_t){ dx + xa, dy + ipx(ya) };
                l.p2 = (lv_point_precise_t){ dx + xb, dy + ipx(yb) };
                lv_draw_line(layer, &l);
            } else {
                rect(layer, dx + xa, dy + ipx((ya + yb) * 0.5f), dx + xb - 1, dy + HORIZON_Y - 1,
                     color, LV_OPA_30);
            }
            a = b;
        }
    }
}

static void draw_map(lv_layer_t *layer, int dx, int dy, const tl_data_t *d)
{
    rect(layer, dx + AX_X0, dy + MAP_Y, dx + AX_X1 - 1, dy + MAP_Y + MAP_H - 1, col(T_BOX), LV_OPA_COVER);
    if (d->sky) {
        const uint32_t sky = current_theme ? current_theme->progress_color : 0x2563ebu;
        const lv_color_t moon = current_theme
            ? lv_color_hex(app_config_apply_brightness(current_theme->filter_text_color,
                                                       app_config_get()->color_brightness))
            : nina_tonight_color(C_MOON_LINE);
        sun_band(layer, dx, dy, d, d->dark_deg, ui_land_tint(sky, 20));     /* twilight and day */
        sun_band(layer, dx, dy, d, DAY_DEG, ui_land_tint(sky, 45));
        moon_path(layer, dx, dy, d, moon, false);
        moon_path(layer, dx, dy, d, moon, true);
    }
    line(layer, dx + AX_X0, dy + HORIZON_Y, dx + AX_X1, dy + HORIZON_Y, T_LABEL, 2);

    /* Round the corners: a page coloured ring over what stands out of them,
     * then the border. */
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_opa = LV_OPA_TRANSP;
    r.radius = MAP_R;
    r.outline_color = col(T_BG);
    r.outline_opa = LV_OPA_COVER;
    r.outline_width = 8;
    r.border_color = col(T_LINE);
    r.border_opa = LV_OPA_COVER;
    r.border_width = 1;
    const lv_area_t a = { dx + AX_X0, dy + MAP_Y, dx + AX_X1 - 1, dy + MAP_Y + MAP_H - 1 };
    lv_draw_rect(layer, &r, &a);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !s_blk || !s_blk->have) {
        return;
    }
    const tl_data_t *d = &s_blk->cur;
    const tonight_view_t *v = &d->view;
    lv_area_t a;
    lv_obj_get_coords(s_draw, &a);
    const int dx = a.x1, dy = a.y1;

    draw_map(layer, dx, dy, d);

    if (v->best_count > 0 && v->best_end_utc > v->best_start_utc) {
        const int x1 = ipx(ax(d, v->best_start_utc)), x2 = ipx(ax(d, v->best_end_utc));
        const uint32_t rgb = verdict_rgb(v->verdict);
        if (x2 > x1) {
            line(layer, dx + x1, dy + BRACKET_Y + 10, dx + x1, dy + BRACKET_Y, rgb, 3);
            line(layer, dx + x1, dy + BRACKET_Y, dx + x2, dy + BRACKET_Y, rgb, 3);
            line(layer, dx + x2, dy + BRACKET_Y, dx + x2, dy + BRACKET_Y + 10, rgb, 3);
        }
    }

    /* Lanes: the height tells the zone as well as the colour, so a night reads
     * in Red Night too. An hour without a forecast is an empty track. */
    static const uint8_t k_high[] = { [TONIGHT_ZONE_NONE] = 0, [TONIGHT_ZONE_GOOD] = LANE_H,
                                      [TONIGHT_ZONE_FAIR] = 40, [TONIGHT_ZONE_POOR] = 19 };
    for (int li = 0; li < LANES; li++) {
        const int y2 = dy + LANE_Y + li * LANE_STEP + LANE_H - 1;
        for (int h = 0; h < TONIGHT_AXIS_HOURS; h++) {
            const int x1 = dx + ipx((float)AX_X0 + 32.8f * (float)h + 1.4f);
            const tonight_zone_t z = d->axis.lane[li][h];
            fill(layer, x1, y2 - LANE_H + 1, x1 + 29, y2, T_BOX, 4);
            if (k_high[z] > 0) {
                fill(layer, x1, y2 - k_high[z] + 1, x1 + 29, y2, tonight_zone_cell_rgb(z), 4);
            }
        }
    }

    const int xn = now_x(d);
    if (xn >= 0) {
        line(layer, dx + xn, dy + MAP_Y, dx + xn, dy + NOW_BOTTOM, C_BRIGHT, 2);
    }
}

/* ---- Taps --------------------------------------------------------------- */

static void open_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    tonight_axis_graph_open((tonight_metric_t)(intptr_t)lv_event_get_user_data(e));
}

/* The rules of the Timeline layout's Hold button. Refresh costs credits: only
 * a still press and hold refreshes, not a swipe, a press that moved or one
 * within a minute of a download. */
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

/* Beside the verdict with the icon over the word, or on a message in the top
 * right corner with the icon beside it. */
static void place_hold(bool message)
{
    const int x = message ? 872 : 248, w = message ? 136 : 88;
    lv_obj_set_pos(s_hold, x, 16);
    lv_obj_set_size(s_hold, w, 64);
    lv_obj_set_flex_flow(s_hold, message ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_column(s_hold, 12, 0);
    lv_obj_set_style_bg_color(s_hold, col(message ? T_LINE : T_BOX), 0);
    lv_obj_set_style_border_color(s_hold, col(T_LINE), 0);
    lv_obj_set_style_border_width(s_hold, message ? 0 : 1, 0);
    lv_obj_set_style_text_font(s_hold_icon, message ? &lv_font_montserrat_32 : &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_font(s_hold_word, message ? &lv_font_montserrat_20 : &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_demo, x, 38);
    lv_obj_set_width(s_demo, w);
}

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
    const bool message = (key & 8) != 0;
    const int guard = key >> 4;
    place_hold(message);
    set_hidden(s_hold, !can);
    lv_obj_set_style_opa(s_hold, busy ? LV_OPA_40 : LV_OPA_COVER, 0);
    set_hidden(s_demo, !demo);
    const bool low = !demo && !message && guard != (int)ASTRO_GUARD_NORMAL;
    set_hidden(s_mark, !low);
    if (low) {
        lv_obj_set_style_bg_color(s_mark, col(guard == (int)ASTRO_GUARD_STOPPED ? C_NO_GO : C_MAYBE), 0);
        lv_obj_set_style_border_color(s_mark, col(T_BG), 0);
    }
}

static void apply_status(const astro_status_t *st, bool message)
{
    const bool can = st && nina_tonight_can_refresh(st);
    const bool demo = st && st->demo;
    const bool busy = st && st->busy;
    const int guard = st ? (int)st->guard : (int)ASTRO_GUARD_NORMAL;
    s_status_want = (can ? 1 : 0) | (demo ? 2 : 0) | (busy ? 4 : 0) | (message ? 8 : 0) | (guard << 4);
    show_status();
}

/* ---- Text --------------------------------------------------------------- */

static int text_width(const lv_font_t *font, const char *s)
{
    lv_point_t p;
    lv_text_get_size(&p, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)p.x;
}

static void hour_labels(const tl_data_t *d)
{
    const tonight_units_t u = units_now();
    char hour[HOURS][16];
    int widest = 0;
    for (int k = 0; k < HOURS; k++) {
        tonight_format_hour(hour[k], sizeof(hour[k]), d->axis.start_utc + (uint32_t)k * 7200u, &u);
        const int w = text_width(&lv_font_montserrat_18, hour[k]);
        widest = w > widest ? w : widest;
    }
    /* "10:30 PM", in a half hour time zone, is wider than two hours of the
     * axis: every other label then. */
    const bool sparse = widest > HOUR_W;
    for (int k = 0; k < HOURS; k++) {
        const bool skip = sparse && (k & 1) != 0;
        set_hidden(s_hour[k], skip);
        if (!skip) {
            ui_label_set_text(s_hour[k], hour[k]);
        }
    }
}

static void layout_text(void)
{
    const tl_data_t *d = &s_blk->cur;
    const tonight_view_t *v = &d->view;

    ui_label_set_text(s_verdict, v->verdict_word);
    set_color(s_verdict, verdict_rgb(v->verdict));
    ui_label_set_text(s_head, v->headline);
    ui_fit_label(s_head, k_head_ladder, 3, SIDE_W);
    lv_obj_set_y(s_head, line_y(88, 32, lv_obj_get_style_text_font(s_head, 0)));

    const uint32_t ccol = d->confidence == (int)ASTRO_CONFIDENCE_HIGH ? C_GO : C_MAYBE;
    ui_label_set_text(s_conf, v->confidence);
    set_color(s_conf, ccol);
    lv_obj_set_style_border_color(s_conf, col(ccol), 0);
    ui_label_set_text(s_models, v->models);
    set_hidden(s_models, v->models[0] == '\0');

    /* Moon line: "8% lit  Sets 6:48 PM"; nothing without Moon data. */
    const tonight_reading_t *m = &v->reading[TONIGHT_MOON];
    const bool lit = m->value[0] != '\0' && strcmp(m->value, "--") != 0;
    char moon[56];
    snprintf(moon, sizeof(moon), "%s%s%s", lit ? m->value : "", lit ? " lit  " : "", m->note);
    set_hidden(s_moon_row, moon[0] == '\0');
    ui_label_set_text(s_moon, moon);

    const bool best = v->best_count > 0 && v->best_end_utc > v->best_start_utc &&
                      ax(d, v->best_end_utc) > ax(d, v->best_start_utc);
    set_hidden(s_best, !best);
    if (best) {
        const int mid = ipx((ax(d, v->best_start_utc) + ax(d, v->best_end_utc)) * 0.5f);
        lv_obj_set_x(s_best, tl_centre(mid, BEST_W, AX_X0, AX_X1) - BEST_W / 2);
    }

    const bool dark = v->dark_label[0] != '\0' && ax(d, v->dark_end_utc) > ax(d, v->dark_start_utc);
    set_hidden(s_dark, !dark);
    if (dark) {
        const int mid = ipx((ax(d, v->dark_start_utc) + ax(d, v->dark_end_utc)) * 0.5f);
        ui_label_set_text(s_dark, v->dark_label);
        lv_obj_set_x(s_dark, tl_centre(mid, DARK_W, AX_X0, AX_X1) - DARK_W / 2);
    }

    const int xn = now_x(d);
    set_hidden(s_now, xn < 0);
    if (xn >= 0) {
        lv_obj_set_x(s_now, tl_centre(xn, NOW_W, AX_X0, AX_X1) - NOW_W / 2);
    }

    hour_labels(d);

    /* Readings: the note takes what the value leaves of the card's width. */
    for (int li = 0; li < LANES; li++) {
        const tonight_reading_t *r = &v->reading[li];
        char up[sizeof(r->label)];
        size_t j = 0;
        for (; j + 1 < sizeof(up) && r->label[j]; j++) {
            const char c = r->label[j];
            up[j] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        up[j] = '\0';
        ui_label_set_text(s_name[li], up);
        ui_label_set_text(s_value[li], r->value);
        ui_label_set_text(s_note[li], r->note);
        const int room = SIDE_W - 2 * 16 - text_width(&lv_font_montserrat_bold_28, r->value) - 10;
        ui_fit_label(s_note[li], k_small_ladder, 2, room);
        lv_obj_set_pos(s_note[li], SIDE_W - 16 - room,
                       line_y(36, 20, lv_obj_get_style_text_font(s_note[li], 0)));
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

/* One line in a fixed box, centred. */
static lv_obj_t *box_text(const lv_font_t *font, uint32_t rgb, int y, int w, int h)
{
    lv_obj_t *l = text(s_body, font, rgb, 0, y);
    lv_obj_set_size(l, w, h);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(l, line_y(0, h, font), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    return l;
}

/* Theme fills that no shared style covers. */
static void paint_boxes(void)
{
    lv_obj_set_style_bg_color(s_best, col(T_BOX), 0);
    lv_obj_set_style_bg_color(s_dark, col(T_BOX), 0);
    lv_obj_set_style_bg_color(s_now, col(T_TEXT), 0);
    paint_button(s_hold);
    for (int li = 0; li < LANES; li++) {
        paint_button(s_card[li]);
    }
}

static void create_card(int li)
{
    lv_obj_t *b = lv_obj_create(s_body);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, SIDE_W, LANE_H);
    lv_obj_set_pos(b, SIDE_X, LANE_Y + li * LANE_STEP);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    bento(b);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_add_event_cb(b, open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)li);    /* a slow tap counts too */
    s_card[li] = b;

    s_name[li] = text(b, &lv_font_montserrat_16, C_MUTED, 16, 7);
    lv_obj_set_style_text_letter_space(s_name[li], 1, 0);
    lv_obj_t *arrow = text(b, &lv_font_montserrat_16, C_MUTED, 0, 0);
    lv_label_set_text(arrow, LV_SYMBOL_RIGHT);
    lv_obj_align(arrow, LV_ALIGN_TOP_RIGHT, -14, 7);
    s_value[li] = text(b, &lv_font_montserrat_bold_28, C_VALUE, 16,
                       line_y(28, 32, &lv_font_montserrat_bold_28));
    s_note[li] = text(b, &lv_font_montserrat_18, C_BODY, 0, 36);
    lv_obj_set_style_text_align(s_note[li], LV_TEXT_ALIGN_RIGHT, 0);
}

static void create_hold(void)
{
    s_hold = lv_button_create(s_root);
    lv_obj_remove_style_all(s_hold);
    lv_obj_set_style_radius(s_hold, 16, 0);
    lv_obj_set_style_bg_opa(s_hold, LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(s_hold, LV_OPA_COVER, 0);
    lv_obj_set_flex_align(s_hold, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(s_hold, hold_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_hold, hold_cb, LV_EVENT_LONG_PRESSED, NULL);
    s_hold_icon = text(s_hold, &lv_font_montserrat_28, C_BRIGHT, 0, 0);
    lv_label_set_text(s_hold_icon, LV_SYMBOL_REFRESH);
    s_hold_word = text(s_hold, &lv_font_montserrat_16, C_BRIGHT, 0, 0);
    lv_label_set_text(s_hold_word, "Hold");

    s_demo = text(s_root, &lv_font_montserrat_16, C_BODY, 0, 0);
    lv_obj_set_style_text_align(s_demo, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_demo, "Demo");

    s_mark = plain_box(s_root, 18, 18);
    lv_obj_set_pos(s_mark, 322, 12);
    lv_obj_set_style_radius(s_mark, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_mark, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_mark, 3, 0);
    lv_obj_set_style_border_opa(s_mark, LV_OPA_COVER, 0);
}

/* A row of words, side by side. */
static lv_obj_t *word_row(int x, int y, int gap)
{
    lv_obj_t *row = plain_box(s_body, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_pos(row, x, y);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, gap, 0);
    return row;
}

static void tl_destroy(void);

static lv_obj_t *tl_create(lv_obj_t *root, int root_w)
{
    s_blk = heap_caps_calloc(1, sizeof(*s_blk), MALLOC_CAP_SPIRAM);
    if (!s_blk) {
        return NULL;
    }
    s_root = root;
    s_dirty = true;
    s_status_key = -1;
    s_status_want = 0;

    s_msg = text(s_root, &lv_font_montserrat_32, C_BRIGHT, 0, 0);
    lv_obj_set_width(s_msg, 928);
    lv_label_set_long_mode(s_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_msg, 10, 0);
    lv_obj_center(s_msg);

    s_body = plain_box(s_root, root_w, screen_h());
    s_draw = plain_box(s_body, root_w, screen_h());
    lv_obj_add_event_cb(s_draw, draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_t *map = plain_box(s_body, AX_X1 - AX_X0, MAP_H);        /* the map's tap area */
    lv_obj_set_pos(map, AX_X0, MAP_Y);
    lv_obj_add_flag(map, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(map, open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)TONIGHT_MOON);

    s_verdict = text(s_body, &lv_font_montserrat_bold_56, C_MAYBE, SIDE_X,
                     line_y(10, 72, &lv_font_montserrat_bold_56));
    s_head = text(s_body, k_head_ladder[0], C_BRIGHT, SIDE_X, 88);

    lv_obj_t *conf_row = word_row(SIDE_X, 125, 8);
    s_conf = text(conf_row, &lv_font_montserrat_16, C_MAYBE, 0, 0);
    s_models = text(conf_row, &lv_font_montserrat_16, C_BODY, 0, 0);
    lv_obj_set_height(s_conf, 28);
    lv_obj_set_style_pad_hor(s_conf, 7, 0);
    lv_obj_set_style_pad_top(s_conf, 4, 0);
    lv_obj_set_style_border_width(s_conf, 1, 0);
    lv_obj_set_style_radius(s_conf, 14, 0);
    s_age = text(s_body, &lv_font_montserrat_16, C_BODY, SIDE_X, 160);

    s_moon_row = word_row(AX_X0, 12, 12);
    lv_obj_t *moon = text(s_moon_row, &lv_font_montserrat_20, C_MUTED, 0, 0);
    lv_label_set_text(moon, "MOON");
    s_moon = text(s_moon_row, &lv_font_montserrat_20, C_BRIGHT, 0, 0);

    s_best = box_text(&lv_font_montserrat_18, C_BRIGHT, 49, BEST_W, 24);
    lv_label_set_text(s_best, "Best window");
    s_dark = box_text(&lv_font_montserrat_16, C_BRIGHT, 149, DARK_W, 22);
    s_now = box_text(&lv_font_montserrat_16, C_NOW_TXT, 177, NOW_W, 21);
    lv_obj_set_style_radius(s_now, 11, 0);
    lv_label_set_text(s_now, "Now");

    for (int k = 0; k < HOURS; k++) {
        /* Wider than the pitch, for the sparse labels of a half hour time zone. */
        s_hour[k] = text(s_body, &lv_font_montserrat_18, C_BODY,
                         ipx((float)AX_X0 + 65.6f * (float)k) - HOUR_W, HOUR_Y);
        lv_obj_set_width(s_hour[k], 2 * HOUR_W);
        lv_obj_set_style_text_align(s_hour[k], LV_TEXT_ALIGN_CENTER, 0);
    }
    for (int li = 0; li < LANES; li++) {
        create_card(li);
    }
    create_hold();
    paint_boxes();
    if (!tonight_axis_graph_create(s_root, root_w, screen_h(), graph_changed)) {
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
    s_hold = s_hold_icon = s_hold_word = s_mark = s_demo = NULL;
    s_verdict = s_head = s_conf = s_models = s_age = s_moon_row = s_moon = NULL;
    s_best = s_dark = s_now = NULL;
    memset(s_hour, 0, sizeof(s_hour));
    memset(s_card, 0, sizeof(s_card));
    memset(s_name, 0, sizeof(s_name));
    memset(s_value, 0, sizeof(s_value));
    memset(s_note, 0, sizeof(s_note));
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
    apply_status(st, true);
    set_hidden(s_body, true);
    ui_label_set_text(s_msg, msg);
    set_hidden(s_msg, false);
}

static void tl_update(const tonight_view_t *view, const astro_forecast_t *fc, const astro_night_t *night,
                      const astro_dew_t *dew, const moon_night_t *moon, const astro_status_t *st,
                      uint32_t now_utc)
{
    if (!s_root) {
        return;
    }
    const uint32_t fresh = view->valid ? tonight_axis_start(fc, night) : 0;
    if (fresh == 0) {
        tl_show_message("No dark hours in the forecast.", st);   /* the page's wording */
        return;
    }
    s_blk->have = true;

    apply_status(st, false);
    set_hidden(s_msg, true);
    set_hidden(s_body, tonight_axis_graph_visible());

    char age[32], line2[48];
    if (st->busy) {
        snprintf(age, sizeof(age), "Updating...");
    } else {
        tonight_format_age(age, sizeof(age), st->fetched_utc, now_utc);
    }
    snprintf(line2, sizeof(line2), "%s  %s", view->night_label, age);
    ui_label_set_text(s_age, line2);

    tl_data_t *nx = &s_blk->next;
    memset(nx, 0, sizeof(*nx));
    memcpy(&nx->view, view, sizeof(nx->view));
    const uint32_t night_end = fc->hours[night->night_start + night->night_count - 1].utc + 3600u;
    nx->axis.start_utc = tl_axis_latch(&s_latch, fresh, night_end, now_utc);
    tonight_limits_t lim;
    tonight_limits_from_config(app_config_get(), &lim);
    tonight_axis_lanes(fc, &lim, &nx->axis);
    /* False until the samples for this start are worked out; the status then
     * changes and the page is drawn again. */
    nx->sky = astro_client_axis_sky(nx->axis.start_utc, st->lat, st->lon, &nx->axis);
    nx->dark_deg = tonight_dark_deg(night);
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
    paint_boxes();
    /* The cards' shared style is refreshed by the dashboard before this op
     * runs; only the style-specific draw callbacks need a repaint. */
    lv_obj_invalidate(s_root);
    s_dirty = true;                         /* verdict and confidence colours */
    s_status_key = -1;                      /* Hold button and low-credit mark */
    show_status();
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

static const tonight_layout_ops_t s_night_ops = {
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
    return &s_night_ops;
}
