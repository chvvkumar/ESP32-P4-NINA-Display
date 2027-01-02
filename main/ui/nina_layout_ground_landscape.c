/**
 * @file nina_layout_ground_landscape.c
 * @brief Layout 8 (Horizon) on the 1024x600 landscape panel.
 *
 * The sky scene (nina_sky_scene.h) fills the panel as a panorama. The target
 * name stands in the top left corner, the seconds in the top right one, the RMS
 * and HFR trends in the two bottom corners, and the filter and picture count
 * between those two. The flip line follows the flip mark of the scene.
 *
 * The seconds place has one writer, gl_hero_write(), called by the spine's
 * 200 ms tick (p->alt.elapsed_cb) and by update(). The spine adds the trend
 * points and keeps the limit lines current.
 *
 * All rectangles are panel pixels. The page root is the full panel. Every entry
 * point runs with the LVGL display lock held by the caller; update() also runs
 * inside the caller's nina_client lock.
 */

#include "nina_layout_alt.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "nina_layout_common_landscape.h"
#include "nina_sky_scene.h"
#include "nina_sky_words.h"
#include "themes.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_hanken_bold_64);
LV_FONT_DECLARE(lv_font_hanken_bold_52);     /* digits, space, quote, - . / s */
LV_FONT_DECLARE(lv_font_hanken_bold_32);

#define GL_LEFT          32
#define GL_RIGHT        992          /* right edge of the right-hand texts */

/* Name */
#define GL_NAME_Y        22
#define GL_NAME_W       430
#define GL_NAME_H        72

/* Filter and count: centred between the RMS and HFR blocks (right edge 376,
 * left edge 648), on the middle line of their graphs. The pier foot and its
 * shadow end above it. */
#define GL_ROW_CX       512
#define GL_ROW_W        248
#define GL_CHIP_Y       526
#define GL_CHIP_H        36
#define GL_CHIP_PAD      14
#define GL_COUNT_GAP     14

/* Seconds and exposure length on one line, "7 / 30 s", in the 52 px face of
 * Horizon (Minimal). "9999 / 99999 s" needs about 400 px. "up at 18:07" is
 * 325 px wide in the 64 px face. */
#define GL_SECS_Y         8
#define GL_SECS_H        64
#define GL_WORDS_H       80
#define GL_SECS_W       420

/* RMS and HFR: one tap area each, the texts inside count from its corner. */
#define GL_EDGE_Y       504
#define GL_EDGE_W       344
#define GL_EDGE_H        80
#define GL_HFR_X        648
#define GL_VALUE_W      140
#define GL_GRAPH_W      200
#define GL_GRAPH_H       68
#define GL_GRAPH_X      144          /* RMS graph; the HFR one starts at 0 */

/* Flip line */
#define GL_FLIP_ABOVE    27          /* its bottom edge over the mark */
#define GL_FLIP_BELOW    60          /* its top edge under the mark */
#define GL_EDGE_MIN       8          /* clear of the panel edge */
#define GL_TARGET_R      26          /* the ring at the target */

/* Page state. create() clears the slot first. */
typedef struct {
    lv_obj_t *chip;
    lv_obj_t *words;                 /* a word in place of the seconds */
    lv_obj_t *rms, *hfr;             /* the two bottom corners */
    lv_obj_t *cap_rms, *cap_hfr;
    int       name_w;                /* drawn width of the name */
    int       row_left, row_right;   /* filter and count row, equal = not shown */
    int       secs;                  /* last tick, -1 = none */
    float     total, polled;
    uint32_t  filter_rgb;
    bool      flip_on, unsafe;
    char      filter[32];
    char      name[64];              /* text the name was fitted for */
} ground_land_t;

static ground_land_t s_gl[MAX_NINA_INSTANCES];

static const lv_font_t *const GL_NAME_LADDER[] = {
    &lv_font_montserrat_30, &lv_font_montserrat_28, &lv_font_montserrat_26, &lv_font_montserrat_24,
};
#define GL_NAME_LADDER_N   (int)(sizeof(GL_NAME_LADDER) / sizeof(GL_NAME_LADDER[0]))

static const lv_font_t *const GL_WORDS_LADDER[] = {
    &lv_font_hanken_bold_64, &lv_font_montserrat_48, &lv_font_montserrat_40, &lv_font_montserrat_34,
};
#define GL_WORDS_LADDER_N  (int)(sizeof(GL_WORDS_LADDER) / sizeof(GL_WORDS_LADDER[0]))

static const lv_font_t *const GL_VALUE_LADDER[] = {
    &lv_font_hanken_bold_52, &lv_font_hanken_bold_32,
};
#define GL_VALUE_LADDER_N  (int)(sizeof(GL_VALUE_LADDER) / sizeof(GL_VALUE_LADDER[0]))

static ground_land_t *gl_store(int inst)
{
    return (inst >= 0 && inst < MAX_NINA_INSTANCES) ? &s_gl[inst] : NULL;
}

static int gl_text_w(const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)size.x;
}

/* ---- seconds ------------------------------------------------------------- */

static void gl_hero_write(dashboard_page_t *p, ground_land_t *w)
{
    if (!p->alt.lbl_hero || !current_theme) return;

    const int gb = app_config_get()->color_brightness;
    const nina_sky_info_t *info = nina_sky_scene_info(p->alt.sky);
    const sky_activity_t act = info ? info->activity
                                    : ((w->secs >= 0) ? SKY_ACT_EXPOSING : SKY_ACT_RESTING);
    char text[24];
    bool digits, dim, length;
    nina_sky_words_hero(p->alt.sky, act, w->secs, w->polled, text, sizeof(text),
                        &digits, &dim, &length);
    if (!digits) {
        ui_label_set_text(w->words, text);
        ui_fit_label(w->words, GL_WORDS_LADDER, GL_WORDS_LADDER_N, GL_SECS_W);
    }
    if (digits && length && w->total > 0.0f) {
        /* Clamped as a float: casting an out-of-range float to int is undefined. */
        const float total = LV_CLAMP(1.0f, w->total, 99999.0f);
        char line[48];
        snprintf(line, sizeof(line), "%s / %d s", text, (int)(total + 0.5f));
        ui_label_set_text(p->alt.lbl_hero, line);
        nina_land_show(p->alt.lbl_hero, true);
        nina_land_show(w->words, false);
    } else {
        nina_land_secs_text(p->alt.lbl_hero, NULL, w->words, text);
    }
    nina_land_set_color(p->alt.lbl_hero,
                        nina_land_tone(dim ? LAND_TONE_LABEL : LAND_TONE_TEXT, gb));
}

/* The spine's 200 ms tick, and its idle reset (-1). */
static void gl_elapsed_cb(dashboard_page_t *p, int secs)
{
    ground_land_t *w = p ? gl_store(p->alt.inst) : NULL;
    if (!w) return;
    w->secs = secs;
    gl_hero_write(p, w);

    const bool run = secs >= 0 && p->cached_total > 0.0f;
    nina_sky_scene_set_exposure(p->alt.sky, run ? (float)secs / p->cached_total : -1.0f,
                                w->filter_rgb);
}

/* ---- flip line ----------------------------------------------------------- */

static bool gl_touch(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

/* Above the flip mark, else below it, else hidden. Runs from update() and from
 * the scene whenever something in it moved. */
static void gl_place_flip(dashboard_page_t *p, ground_land_t *w)
{
    lv_obj_t *lbl = p->alt.lbl_flip;
    nina_sky_anchor_t a;
    if (!lbl) return;
    if (!w->flip_on || !nina_sky_scene_anchor(p->alt.sky, NINA_SKY_ANCHOR_FLIP, &a)) {
        nina_land_show(lbl, false);
        return;
    }

    lv_obj_update_layout(lbl);   /* the boxes below are read from the objects */

    /* The name as wide as it is: the flip mark is often at the panel centre,
     * close to it. The seconds at their widest. */
    lv_area_t busy[8] = {
        { GL_LEFT, GL_NAME_Y, GL_LEFT + w->name_w, GL_NAME_Y + GL_NAME_H },
        { GL_RIGHT - GL_SECS_W, GL_SECS_Y, GL_RIGHT, GL_SECS_Y + GL_WORDS_H },
    };
    int n = 2;
    if (w->row_right > w->row_left) {
        const lv_area_t row = { w->row_left, GL_CHIP_Y, w->row_right, GL_CHIP_Y + GL_CHIP_H };
        busy[n++] = row;
    }
    if (nina_land_shown_box(p->lbl_stale, &busy[n])) n++;
    if (nina_land_shown_box(w->rms, &busy[n])) n++;
    if (nina_land_shown_box(w->hfr, &busy[n])) n++;
    nina_sky_anchor_t o;
    if (nina_sky_scene_anchor(p->alt.sky, NINA_SKY_ANCHOR_RIG, &o)) {
        nina_sky_scene_rig_box(p->alt.sky, &busy[n++]);
    }
    if (nina_sky_scene_anchor(p->alt.sky, NINA_SKY_ANCHOR_TARGET, &o)) {
        const lv_area_t ring = { o.x - GL_TARGET_R, o.y - GL_TARGET_R,
                                 o.x + GL_TARGET_R, o.y + GL_TARGET_R };
        busy[n++] = ring;
    }

    const lv_font_t *font = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    const int width = gl_text_w(lv_label_get_text(lbl), font);
    const int height = lv_font_get_line_height(font);
    const int x = LV_CLAMP(GL_EDGE_MIN, a.x - width / 2, screen_w() - GL_EDGE_MIN - width);
    const int tops[2] = { a.y - GL_FLIP_ABOVE - height, a.y + GL_FLIP_BELOW };
    bool fits = false;
    for (int i = 0; i < 2 && !fits; i++) {
        const lv_area_t box = { x, tops[i], x + width - 1, tops[i] + height - 1 };
        fits = box.y1 >= GL_EDGE_MIN && box.y2 < screen_h() - GL_EDGE_MIN;
        for (int k = 0; k < n && fits; k++) fits = !gl_touch(&box, &busy[k]);
        /* The scene knows where it wrote "Unsafe". */
        if (fits && w->unsafe) fits = !nina_sky_scene_box_hits_marks(p->alt.sky, &box);
        if (fits) lv_obj_set_pos(lbl, x, tops[i]);
    }
    nina_land_show(lbl, fits);
}

static void gl_moved_cb(void *user)
{
    dashboard_page_t *p = (dashboard_page_t *)user;
    ground_land_t *w = gl_store(p->alt.inst);
    if (w) gl_place_flip(p, w);
}

/* ---- create -------------------------------------------------------------- */

static void gl_build_corners(dashboard_page_t *p, ground_land_t *w, lv_obj_t *page)
{
    p->alt.lbl_target = nina_land_label(page, GL_NAME_LADDER[0], "----",
        GL_LEFT, GL_NAME_Y, GL_NAME_W, GL_NAME_H, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_target, NINA_TAP_CAPTURE);

    w->chip = nina_land_area(page, GL_ROW_CX, GL_CHIP_Y, GL_CHIP_H, GL_CHIP_H);
    lv_obj_set_style_radius(w->chip, GL_CHIP_H / 2, 0);
    lv_obj_set_style_bg_opa(w->chip, LV_OPA_COVER, 0);
    nina_dashboard_bind_tap(w->chip, NINA_TAP_FILTER);
    p->alt.lbl_filter = nina_land_label(w->chip, &lv_font_montserrat_20, "",
        GL_CHIP_PAD, 0, 1, GL_CHIP_H, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_count = nina_land_label(page, &lv_font_montserrat_24, "",
        GL_ROW_CX, GL_CHIP_Y, 1, GL_CHIP_H, LV_TEXT_ALIGN_LEFT);
    nina_dashboard_bind_tap(p->alt.lbl_count, NINA_TAP_SEQUENCE);
    nina_land_show(w->chip, false);
    nina_land_show(p->alt.lbl_count, false);

    const int x = GL_RIGHT - GL_SECS_W;
    p->alt.lbl_hero = nina_land_label(page, &lv_font_hanken_bold_52, "",
        x, GL_SECS_Y, GL_SECS_W, GL_SECS_H, LV_TEXT_ALIGN_RIGHT);
    nina_dashboard_bind_tap(p->alt.lbl_hero, NINA_TAP_EXPOSURE);
    w->words = nina_land_label(page, GL_WORDS_LADDER[0], "",
        x, GL_SECS_Y, GL_SECS_W, GL_WORDS_H, LV_TEXT_ALIGN_RIGHT);
}

static void gl_build_trends(dashboard_page_t *p, ground_land_t *w, lv_obj_t *page, int inst)
{
    w->rms = nina_land_area(page, GL_LEFT, GL_EDGE_Y, GL_EDGE_W, GL_EDGE_H);
    nina_dashboard_bind_tap(w->rms, NINA_TAP_RMS);
    w->cap_rms = nina_land_cap(w->rms, "RMS", 0, 2, 100, LV_TEXT_ALIGN_LEFT);
    p->alt.lbl_rms = nina_land_label(w->rms, GL_VALUE_LADDER[0], "--",
        0, 22, GL_VALUE_W, 56, LV_TEXT_ALIGN_LEFT);
    nina_land_spark_create(&p->alt.spark_rms, w->rms, GL_GRAPH_X, 6, GL_GRAPH_W, GL_GRAPH_H, false);
    nina_land_spark_seed(&p->alt.spark_rms, inst, LAND_METRIC_RMS);
    p->rms_chart = p->alt.spark_rms.chart;
    p->rms_ser   = p->alt.spark_rms.ser;

    w->hfr = nina_land_area(page, GL_HFR_X, GL_EDGE_Y, GL_EDGE_W, GL_EDGE_H);
    nina_dashboard_bind_tap(w->hfr, NINA_TAP_HFR);
    w->cap_hfr = nina_land_cap(w->hfr, "HFR", GL_EDGE_W - 100, 2, 100, LV_TEXT_ALIGN_RIGHT);
    p->alt.lbl_hfr = nina_land_label(w->hfr, GL_VALUE_LADDER[0], "--",
        GL_EDGE_W - GL_VALUE_W, 22, GL_VALUE_W, 56, LV_TEXT_ALIGN_RIGHT);
    nina_land_spark_create(&p->alt.spark_hfr, w->hfr, 0, 6, GL_GRAPH_W, GL_GRAPH_H, false);
    nina_land_spark_seed(&p->alt.spark_hfr, inst, LAND_METRIC_HFR);
    p->hfr_chart = p->alt.spark_hfr.chart;
    p->hfr_ser   = p->alt.spark_hfr.ser;

    nina_land_show(w->rms, false);
    nina_land_show(w->hfr, false);
}

void nina_layout_ground_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    ground_land_t *w = gl_store(page_index);
    if (!p || !parent || !w) return;
    memset(w, 0, sizeof(*w));
    w->secs = -1;

    p->alt.inst = page_index;
    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* The scene first, so every word below draws over it. */
    const nina_sky_scene_opts_t opts = { .ground_band_top = 0, .panorama = true };
    p->alt.sky = nina_sky_scene_create(parent, &opts, page_index);

    gl_build_corners(p, w, parent);
    gl_build_trends(p, w, parent, page_index);

    /* Content-sized; gl_place_flip() moves it. */
    p->alt.lbl_flip = lv_label_create(parent);
    lv_obj_set_style_text_font(p->alt.lbl_flip, &lv_font_montserrat_26, 0);
    lv_label_set_text(p->alt.lbl_flip, "");
    nina_dashboard_bind_tap(p->alt.lbl_flip, NINA_TAP_FLIP);
    nina_land_show(p->alt.lbl_flip, false);

    nina_sky_scene_set_moved_cb(p->alt.sky, gl_moved_cb, p);
    p->alt.elapsed_cb = gl_elapsed_cb;

    nina_layout_ground_apply_theme(p);
}

/* ---- theme --------------------------------------------------------------- */

static void gl_set_chip(ground_land_t *w, int inst, int gb)
{
    w->filter_rgb = nina_land_filter_tone(w->filter, inst, gb);
    const lv_color_t c = lv_color_hex(w->filter_rgb);
    if (!lv_color_eq(lv_obj_get_style_bg_color(w->chip, LV_PART_MAIN), c)) {
        lv_obj_set_style_bg_color(w->chip, c, 0);
    }
}

void nina_layout_ground_apply_theme(dashboard_page_t *p)
{
    ground_land_t *w = p ? gl_store(p->alt.inst) : NULL;
    if (!w || !w->chip || !current_theme) return;

    const int gb = app_config_get()->color_brightness;
    const uint32_t text = nina_land_tone(LAND_TONE_TEXT, gb);
    const uint32_t label = nina_land_tone(LAND_TONE_LABEL, gb);

    nina_land_set_color(p->alt.lbl_target,
                        nina_land_mix(current_theme->filter_text_color, 0.70f, gb));
    nina_land_set_color(p->alt.lbl_filter, nina_land_tone(LAND_TONE_BG, gb));
    nina_land_set_color(p->alt.lbl_count, text);
    nina_land_set_color(p->alt.lbl_flip, text);
    nina_land_set_color(w->words, text);
    nina_land_set_color(w->cap_rms, label);
    nina_land_set_color(w->cap_hfr, label);
    /* The two readings get their own tone back with the next poll. */
    nina_land_set_color(p->alt.lbl_rms, label);
    nina_land_set_color(p->alt.lbl_hfr, label);
    gl_set_chip(w, p->alt.inst, gb);

    if (p->rms_ser) {
        lv_chart_set_series_color(p->rms_chart, p->rms_ser,
                                  lv_color_hex(nina_land_tone(LAND_TONE_RMS, gb)));
    }
    if (p->hfr_ser) {
        lv_chart_set_series_color(p->hfr_chart, p->hfr_ser,
                                  lv_color_hex(nina_land_tone(LAND_TONE_HFR, gb)));
    }
    nina_land_spark_limits(&p->alt.spark_rms, p->alt.inst, LAND_METRIC_RMS, gb);
    nina_land_spark_limits(&p->alt.spark_hfr, p->alt.inst, LAND_METRIC_HFR, gb);

    nina_sky_scene_apply_theme(p->alt.sky, gb);
    gl_hero_write(p, w);
}

/* ---- update -------------------------------------------------------------- */

/* Filter chip and picture count side by side, the pair centred on the panel. A
 * long filter name is cut so that the pair stays within GL_ROW_W. */
static void gl_write_filter_row(dashboard_page_t *p, ground_land_t *w, const nina_client_t *d)
{
    const bool known = d->current_filter[0] != '\0' && strcmp(d->current_filter, "--") != 0;
    snprintf(w->filter, sizeof(w->filter), "%s", known ? d->current_filter : "");

    char buf[32];
    const bool counted = nina_sky_words_count(d, buf, sizeof(buf));
    int count_w = 0;
    if (counted) {
        ui_label_set_text(p->alt.lbl_count, buf);
        count_w = gl_text_w(buf, &lv_font_montserrat_24);
        lv_obj_set_width(p->alt.lbl_count, count_w);
    }

    const int gap = (known && counted) ? GL_COUNT_GAP : 0;
    int chip_w = 0;
    if (known) {
        const int room = LV_MAX(0, GL_ROW_W - 2 * GL_CHIP_PAD - gap - count_w);
        const int w_text = LV_MIN(gl_text_w(w->filter, &lv_font_montserrat_20), room);
        ui_label_set_text(p->alt.lbl_filter, w->filter);
        lv_obj_set_width(p->alt.lbl_filter, w_text);
        chip_w = w_text + 2 * GL_CHIP_PAD;
        lv_obj_set_width(w->chip, chip_w);
    }
    w->row_left = GL_ROW_CX - (chip_w + gap + count_w) / 2;
    w->row_right = w->row_left + chip_w + gap + count_w;
    lv_obj_set_x(w->chip, w->row_left);
    lv_obj_set_x(p->alt.lbl_count, w->row_left + chip_w + gap);
    nina_land_show(w->chip, known);
    nina_land_show(p->alt.lbl_count, counted);
}

void nina_layout_ground_update(dashboard_page_t *p, const nina_client_t *d,
                               int instance_idx, int gb)
{
    ground_land_t *w = gl_store(instance_idx);
    if (!p || !d || !w || !w->chip || !current_theme) return;

    w->unsafe = d->safety_connected && !d->safety_is_safe;
    nina_sky_scene_update(p->alt.sky, d, instance_idx, gb);
    const nina_sky_info_t *info = nina_sky_scene_info(p->alt.sky);
    const sky_activity_t act = info ? info->activity
                                    : (d->is_exposing ? SKY_ACT_EXPOSING : SKY_ACT_RESTING);

    w->total  = d->exposure_total;
    w->polled = d->exposure_current;
    if (act != SKY_ACT_EXPOSING) w->secs = -1;   /* it belongs to the finished picture */

    /* Fitted only when the name changed: once LVGL has put dots into a label
     * its text no longer tells how long the name is. */
    const char *name = d->target_name[0] ? d->target_name : "----";
    if (strcmp(w->name, name) != 0) {
        snprintf(w->name, sizeof(w->name), "%s", name);
        lv_label_set_text(p->alt.lbl_target, name);
        nina_land_fit_wrapped(p->alt.lbl_target, GL_NAME_LADDER, GL_NAME_LADDER_N,
                              GL_NAME_W, GL_NAME_H);
        lv_point_t size;
        lv_text_get_size(&size, name, lv_obj_get_style_text_font(p->alt.lbl_target, LV_PART_MAIN),
                         0, 0, GL_NAME_W, LV_TEXT_FLAG_NONE);
        w->name_w = (int)size.x;
    }

    gl_write_filter_row(p, w, d);
    gl_set_chip(w, instance_idx, gb);

    /* Both bottom corners only while pictures are being taken on the target. */
    const bool working = act == SKY_ACT_EXPOSING || act == SKY_ACT_WAITING;
    nina_land_rms_write(p->alt.lbl_rms, d, instance_idx, gb, false);
    ui_fit_label(p->alt.lbl_rms, GL_VALUE_LADDER, GL_VALUE_LADDER_N, GL_VALUE_W);
    nina_land_hfr_write(p->alt.lbl_hfr, d, instance_idx, gb);
    ui_fit_label(p->alt.lbl_hfr, GL_VALUE_LADDER, GL_VALUE_LADDER_N, GL_VALUE_W);
    nina_land_show(w->rms, working && d->guider.rms_total > 0.0f);
    nina_land_show(w->hfr, working && d->hfr > 0.0f);

    gl_hero_write(p, w);

    /* While the target is still down only the time it comes up is shown. */
    w->flip_on = info && info->flip_known && act != SKY_ACT_FLIPPING && act != SKY_ACT_BELOW;
    if (w->flip_on) {
        char buf[32];
        nina_sky_words_flip(p->alt.sky, info->minutes_to_flip, buf, sizeof(buf));
        ui_label_set_text(p->alt.lbl_flip, buf);
    }
    gl_place_flip(p, w);
}
