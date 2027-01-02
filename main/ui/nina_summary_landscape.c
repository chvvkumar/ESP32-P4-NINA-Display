/**
 * @file nina_summary_landscape.c
 * @brief Summary page, landscape (1024x600) cards.
 *
 * Every card owns one widget set and is placed by the table of its row style
 * (summary_land_geom.h): the one-rig page, large and compact rows, and the
 * offline row. The card itself is an unstyled tap area as wide as the panel;
 * its boxes are drawn first as siblings of the text, so a box border never
 * shifts anything. x is a panel pixel, y is relative to the row, and a
 * negative y counts from the bottom of the row.
 *
 * nina_summary.c owns the data, the exposure bar and the colours it caches.
 * Compiled only for the landscape family.
 */

#include "nina_summary_internal.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "image_red_remap.h"
#include "jpeg_utils.h"
#include "nina_connection.h"
#include "nina_dashboard_internal.h"
#include "nina_empty_state.h"      /* ICON_CLOUD_OFF */
#include "nina_plan_segments.h"
#include "nina_session_stats.h"
#include "nina_summary.h"
#include "screen_geom.h"
#include "themes.h"
#include "time_parse.h"
#include "ui_helpers.h"
#include "ui_landscape.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_material_safety);
LV_FONT_DECLARE(lv_font_material_idle_72);
LV_FONT_DECLARE(lv_font_montserrat_64);

/* ── Placement tables ──────────────────────────────────────────────── */

enum {
    T_NAME, T_CAM, T_PCT, T_TIME_TITLE, T_TIME, T_STARS, T_LEFT,
    T_SEQ_TITLE, T_SEQ, T_STEP_TITLE, T_STEP, T_DONE_TITLE, T_DONE, T_COUNT,
    T_RMS_TITLE, T_HFR_TITLE, T_FLIP_TITLE, T_RMS, T_HFR, T_FLIP,
    T_OFF_TITLE, T_OFF_HINT,
    T_COUNT_OF
};

/* One text line. font NULL: hidden in this style. */
typedef struct {
    const lv_font_t *font;
    uint8_t color;             /* theme_t offset, or COL_SHARED */
    uint8_t align;             /* ui_land_align_t */
    int16_t x, b, w;
} land_txt_t;

#define COL_SHARED 0           /* nina_summary.c writes this colour */
#define COL_LABEL  offsetof(theme_t, label_color)
#define COL_TEXT   offsetof(theme_t, text_color)
#define COL_HEAD   offsetof(theme_t, header_text_color)

#define LADDER_MAX 5
typedef struct {
    const lv_font_t *f[LADDER_MAX];   /* largest first, NULL terminated */
} land_ladder_t;

typedef struct {
    land_txt_t     t[T_COUNT_OF];
    ui_land_rect_t bar, seq_bar;      /* seq_bar.w 0: runs up to the count */
    ui_land_rect_t shield;
    int16_t        badge_x, badge_y, badge_h;
    int16_t        badge_text_w;      /* longest filter name */
    int16_t        work_w;            /* badge and time share this width; 0: they do not */
    land_ladder_t  badge_font;
    int16_t        target_x, target_b, target_w;
    uint8_t        target_lines;
    bool           name_below;        /* name line follows the last target line */
    land_ladder_t  target_font;
} land_spec_t;

#define MONT(n) &lv_font_montserrat_##n

static const land_spec_t s_spec[] = {
    [SUM_LAND_SINGLE] = {
        /* this row starts at panel y 12 and is 576 high */
        .t = {
            [T_NAME]       = { MONT(24), COL_SHARED, LAND_L, 693,  41, 240 },
            [T_CAM]        = { MONT(18), COL_LABEL,  LAND_L, 693,  68, 240 },
            [T_PCT]        = { MONT(64), COL_SHARED, LAND_R, 987, 279, 180 },
            [T_TIME_TITLE] = { MONT(24), COL_TEXT,   LAND_L, 693, 361, 120 },
            [T_TIME]       = { MONT(24), COL_TEXT,   LAND_R, 987, 361, 170 },
            [T_STARS]      = { MONT(18), COL_TEXT,   LAND_L, 693, 407, 130 },
            [T_LEFT]       = { MONT(18), COL_TEXT,   LAND_R, 987, 407, 160 },
            [T_SEQ_TITLE]  = { MONT(18), COL_LABEL,  LAND_L,  37, 477, 110 },
            [T_STEP_TITLE] = { MONT(18), COL_LABEL,  LAND_L,  37, 505, 110 },
            [T_DONE_TITLE] = { MONT(18), COL_LABEL,  LAND_L,  37, 533, 110 },
            [T_SEQ]        = { MONT(18), COL_HEAD,   LAND_R, 467, 477, 310 },
            [T_STEP]       = { MONT(18), COL_TEXT,   LAND_R, 467, 505, 310 },
            [T_DONE]       = { MONT(18), COL_TEXT,   LAND_R, 467, 533, 310 },
            [T_RMS_TITLE]  = { MONT(16), COL_LABEL,  LAND_L, 493, 468, 100 },
            [T_HFR_TITLE]  = { MONT(16), COL_LABEL,  LAND_L, 645, 468, 100 },
            [T_FLIP_TITLE] = { MONT(16), COL_LABEL,  LAND_L, 797, 468, 100 },
            [T_RMS]        = { MONT(44), COL_SHARED, LAND_L, 493, 512, 146 },
            [T_HFR]        = { MONT(44), COL_SHARED, LAND_L, 645, 512, 146 },
            [T_FLIP]       = { MONT(44), COL_SHARED, LAND_L, 797, 512, 200 },
        },
        .bar = { 693, 300, 294, 18 },
        .seq_bar = { 37, 548, 430, 8 },
        .shield = { 937, 19, 50, 50 },
        .badge_x = 693, .badge_y = 237, .badge_h = 42, .badge_text_w = 105,
        .badge_font = {{ MONT(30), MONT(24), MONT(20), MONT(18) }},
        .target_x = 693, .target_b = 125, .target_w = 294, .target_lines = 3,
        .target_font = {{ MONT(30) }},
    },
    [SUM_LAND_LARGE] = {
        .t = {
            [T_NAME]       = { MONT(18), COL_SHARED, LAND_L, 433,   59, 500 },
            [T_TIME]       = { MONT(22), COL_TEXT,   LAND_R, 985, -155, 150 },
            [T_SEQ]        = { MONT(18), COL_LABEL,  LAND_L, 433, -113, 552 },
            [T_COUNT]      = { MONT(18), COL_TEXT,   LAND_R, 985,  -87, 160 },
            [T_RMS_TITLE]  = { MONT(16), COL_LABEL,  LAND_L, 433,  -61, 100 },
            [T_HFR_TITLE]  = { MONT(16), COL_LABEL,  LAND_L, 622,  -61, 100 },
            [T_FLIP_TITLE] = { MONT(16), COL_LABEL,  LAND_L, 802,  -61, 100 },
            [T_RMS]        = { MONT(44), COL_SHARED, LAND_L, 433,  -18, 180 },
            [T_HFR]        = { MONT(44), COL_SHARED, LAND_L, 622,  -18, 170 },
            [T_FLIP]       = { MONT(44), COL_SHARED, LAND_L, 802,  -18, 200 },
        },
        .bar = { 433, -144, 552, 10 },
        .seq_bar = { 433, -96, 0, 6 },
        .shield = { 939, 11, 46, 46 },
        .badge_x = 433, .badge_y = -175, .badge_h = 26, .badge_text_w = 300,
        .work_w = 552,
        .badge_font = {{ MONT(20), MONT(18), MONT(16) }},
        .target_x = 433, .target_b = 36, .target_w = 500, .target_lines = 2,
        .name_below = true,
        .target_font = {{ MONT(28), MONT(26), MONT(24) }},
    },
    [SUM_LAND_COMPACT] = {
        .t = {
            [T_NAME]       = { MONT(18), COL_SHARED, LAND_L, 287,  59, 640 },
            [T_TIME]       = { MONT(20), COL_TEXT,   LAND_R, 555, -78, 140 },
            [T_SEQ]        = { MONT(16), COL_LABEL,  LAND_L, 287, -36, 268 },
            [T_COUNT]      = { MONT(16), COL_TEXT,   LAND_R, 555, -14, 140 },
            [T_RMS_TITLE]  = { MONT(16), COL_LABEL,  LAND_R, 677, -61, 100 },
            [T_HFR_TITLE]  = { MONT(16), COL_LABEL,  LAND_R, 787, -61, 100 },
            [T_FLIP_TITLE] = { MONT(16), COL_LABEL,  LAND_R, 987, -61, 100 },
            [T_RMS]        = { MONT(44), COL_SHARED, LAND_R, 677, -18, 120 },
            [T_HFR]        = { MONT(44), COL_SHARED, LAND_R, 787, -18, 106 },
            [T_FLIP]       = { MONT(44), COL_SHARED, LAND_R, 987, -18, 194 },
        },
        .bar = { 287, -68, 268, 12 },
        .seq_bar = { 287, -22, 0, 6 },
        .shield = { 941, 11, 46, 46 },
        .badge_x = 287, .badge_y = -97, .badge_h = 24, .badge_text_w = 106,
        .work_w = 268,
        .badge_font = {{ MONT(18), MONT(16) }},
        .target_x = 287, .target_b = 36, .target_w = 640, .target_lines = 1,
        .name_below = true,
        .target_font = {{ MONT(26), MONT(24), MONT(20) }},
    },
    [SUM_LAND_OFFLINE] = {
        .t = {
            [T_OFF_TITLE]  = { MONT(28), COL_TEXT,  LAND_L, 287,  70, 700 },
            [T_OFF_HINT]   = { MONT(20), COL_LABEL, LAND_L, 287, 101, 700 },
        },
    },
};

/* RMS, HFR and flip figures: "FLIPPING" and long figures take a smaller face. */
static const land_ladder_t s_value_font = {{ MONT(44), MONT(36), MONT(28) }};

#define SPARK_N 20
#define SPARK_W 126
#define SPARK_H 26

/* What each card currently shows, so an unchanged poll touches no widget. */
static struct {
    int  y, h;                 /* row the card is placed on */
    char target[64];
    char filter[32];
    char count[32];
    /* lv_line keeps a pointer to its points */
    lv_point_precise_t pts[2][SPARK_N];
    int  pts_n[2];
} s_land[MAX_NINA_INSTANCES];

/* ── Small helpers ─────────────────────────────────────────────────── */

static int from_row(int v, int h) { return v < 0 ? h + v : v; }

static void set_shown(lv_obj_t *obj, bool shown)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == shown) {
        lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !shown);
    }
}

/* Plain compare, for a label that nina_summary.c writes as well. */
static void put(lv_obj_t *lbl, const char *text)
{
    if (strcmp(lv_label_get_text(lbl), text) != 0) {
        lv_label_set_text(lbl, text);
    }
}

static lv_obj_t *text_obj(const summary_card_t *sc, int id)
{
    switch (id) {
    case T_NAME:       return sc->lbl_name;
    case T_CAM:        return sc->lbl_cam;
    case T_PCT:        return sc->lbl_pct;
    case T_TIME_TITLE: return sc->lbl_time_title;
    case T_TIME:       return sc->lbl_time;
    case T_STARS:      return sc->lbl_stars;
    case T_LEFT:       return sc->lbl_left;
    case T_SEQ_TITLE:  return sc->lbl_seq_title;
    case T_SEQ:        return sc->lbl_seq_name;
    case T_STEP_TITLE: return sc->lbl_step_title;
    case T_STEP:       return sc->lbl_seq_step;
    case T_DONE_TITLE: return sc->lbl_exp_title;
    case T_DONE:       return sc->lbl_done;
    case T_COUNT:      return sc->lbl_count;
    case T_RMS_TITLE:  return sc->lbl_rms_label;
    case T_HFR_TITLE:  return sc->lbl_hfr_label;
    case T_FLIP_TITLE: return sc->lbl_flip_label;
    case T_RMS:        return sc->lbl_rms_val;
    case T_HFR:        return sc->lbl_hfr_val;
    case T_FLIP:       return sc->lbl_flip_val;
    case T_OFF_TITLE:  return sc->lbl_off_title;
    default:           return sc->lbl_off_hint;
    }
}

static int text_width(const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/* Largest face that sets @p text in at most @p max_lines lines of @p w. The
 * smallest one when none does; the label then ends in dots. */
static const lv_font_t *pick_font(const land_ladder_t *ladder, const char *text,
                                  int w, int max_lines, int *lines)
{
    const lv_font_t *font = ladder->f[0];
    for (int i = 0; i < LADDER_MAX && ladder->f[i]; i++) {
        lv_point_t size;
        font = ladder->f[i];
        lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
        *lines = size.y / lv_font_get_line_height(font);
        if (*lines < 1) {
            *lines = 1;
        }
        if (*lines <= max_lines) {
            return font;
        }
    }
    *lines = max_lines;
    return font;
}

/* Place a label by baseline in a box of @p lines lines. The height is explicit
 * because LVGL only adds dots to a label with a bounded height. */
static void place(lv_obj_t *lbl, const lv_font_t *font, int x, int baseline, int w,
                  int lines, ui_land_align_t align)
{
    if (lv_obj_get_style_text_font(lbl, LV_PART_MAIN) != font) {
        lv_obj_set_style_text_font(lbl, font, 0);
    }
    ui_land_text_place(lbl, x, baseline, w, align);
    lv_obj_set_height(lbl, lines * lv_font_get_line_height(font));
}

static void place_bar(lv_obj_t *bar, const ui_land_rect_t *r, int h)
{
    lv_obj_set_pos(bar, r->x, from_row(r->y, h));
    lv_obj_set_size(bar, r->w, r->h);
    lv_obj_set_style_radius(bar, r->h / 2, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, r->h / 2, LV_PART_INDICATOR);
}

/* ── Parts that depend on their text ───────────────────────────────── */

static void fit_target(summary_card_t *sc)
{
    const land_spec_t *sp = &s_spec[sc->land_style];
    const char *text = s_land[sc->instance_index].target;
    int lines;
    const lv_font_t *font = pick_font(&sp->target_font, text, sp->target_w,
                                      sp->target_lines, &lines);

    place(sc->lbl_target, font, sp->target_x, sp->target_b, sp->target_w, lines, LAND_L);
    lv_label_set_text(sc->lbl_target, text);   /* undo dots cut for the old box */

    if (sp->name_below) {
        const land_txt_t *t = &sp->t[T_NAME];
        place(sc->lbl_name, t->font, t->x,
              t->b + (lines - 1) * (int)lv_font_get_line_height(font), t->w, 1, LAND_L);
    }
}

static void fit_badge(summary_card_t *sc)
{
    const land_spec_t *sp = &s_spec[sc->land_style];
    const char *text = s_land[sc->instance_index].filter;
    int lines;
    const lv_font_t *font = pick_font(&sp->badge_font, text, sp->badge_text_w, 1, &lines);
    int w = text_width(text, font);
    if (w > sp->badge_text_w) {
        w = sp->badge_text_w;
    }

    lv_obj_set_style_text_font(sc->lbl_filter, font, 0);
    lv_obj_set_size(sc->lbl_filter, w, lv_font_get_line_height(font));
    lv_label_set_text(sc->lbl_filter, text);
    lv_obj_set_pos(sc->filter_box, sp->badge_x,
                   from_row(sp->badge_y, s_land[sc->instance_index].h));
    lv_obj_set_size(sc->filter_box, w + 16, sp->badge_h);

    /* A step name beside the badge gets what the badge leaves. */
    if (sp->work_w > 0) {
        lv_obj_t *lbl = sc->lbl_time;
        const land_txt_t *t = &sp->t[T_TIME];
        place(lbl, t->font, t->x, from_row(t->b, s_land[sc->instance_index].h),
              sp->work_w - (w + 16) - 8, 1, LAND_R);
    }
}

static void fit_count(summary_card_t *sc)
{
    const land_spec_t *sp = &s_spec[sc->land_style];
    const char *text = s_land[sc->instance_index].count;

    lv_label_set_text(sc->lbl_count, text);
    if (sp->seq_bar.w == 0 && sp->t[T_COUNT].font) {
        lv_obj_set_width(sc->bar_seq, sp->work_w - text_width(text, sp->t[T_COUNT].font) - 10);
    }
}

/* Largest face for a figure that nina_summary.c has just written. */
static void fit_value(summary_card_t *sc, int id)
{
    const land_txt_t *t = &s_spec[sc->land_style].t[id];
    lv_obj_t *lbl = text_obj(sc, id);
    int lines;
    if (!t->font) {
        return;
    }
    const lv_font_t *font = pick_font(&s_value_font, lv_label_get_text(lbl), t->w, 1, &lines);
    if (lv_obj_get_style_text_font(lbl, LV_PART_MAIN) != font) {
        place(lbl, font, t->x, from_row(t->b, s_land[sc->instance_index].h), t->w, 1,
              (ui_land_align_t)t->align);
    }
}

/* ── Picture ───────────────────────────────────────────────────────── */

/* The page is the only owner of buf from summary_shot_set() on. The picture
 * stays while the page is hidden: three at the largest size are about 1.7 MB. */
static struct {
    summary_card_t *sc;        /* NULL until the page exists */
    uint8_t *buf;              /* tight RGB565, NULL: no picture */
    lv_image_dsc_t dsc;        /* describes buf; the widget points at it */
    int  box_w, box_h;         /* picture box of the row */
    int  req_w, req_h;         /* box of the last request */
    bool asked;                /* requested, or failed: wait for a new image */
    bool stale;
    bool red;                  /* buf is remapped for Red Night */
} s_shot[MAX_NINA_INSTANCES];

static bool shot_live(int slot)
{
    const summary_card_t *sc = s_shot[slot].sc;
    return sc && sc->land_style != SUM_LAND_HIDDEN && sc->land_style != SUM_LAND_OFFLINE &&
           nina_slot_available[slot] && nina_connection_is_connected(slot) &&
           !app_config_get()->demo_mode;
}

/* Detach the picture from the widget, then release it. */
static void shot_drop(int slot)
{
    if (s_shot[slot].buf) {
        lv_image_set_src(s_shot[slot].sc->land_img, NULL);
        free(s_shot[slot].buf);
        s_shot[slot].buf = NULL;
        s_shot[slot].red = false;
    }
}

/* Scale *buf down once when it is larger than the box, so it is never cropped.
 * Consumes *buf when it scales; false: scaling failed and nothing is left. */
static bool shot_fit(int slot, uint8_t **buf, uint32_t *w, uint32_t *h, uint32_t *size)
{
    const uint32_t box_w = (uint32_t)s_shot[slot].box_w;
    const uint32_t box_h = (uint32_t)s_shot[slot].box_h;
    if (*w <= box_w && *h <= box_h) {
        return true;
    }
    size_t fit_size = 0;
    uint8_t *fit = ppa_fit_rgb565(*buf, *w, *h, box_w, box_h, w, h, &fit_size);
    free(*buf);
    *buf = fit;
    *size = (uint32_t)fit_size;
    return fit != NULL;
}

/* Take ownership of a picture that fits the box and show it 1:1, centred. */
static void shot_attach(int slot, uint8_t *buf, uint32_t w, uint32_t h, uint32_t size, bool red)
{
    shot_drop(slot);
    lv_image_dsc_t *dsc = &s_shot[slot].dsc;
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic  = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf     = LV_COLOR_FORMAT_RGB565;
    dsc->header.w      = w;
    dsc->header.h      = h;
    dsc->header.stride = w * 2;
    dsc->data          = buf;
    dsc->data_size     = size;
    s_shot[slot].buf = buf;
    s_shot[slot].red = red;
    lv_image_set_src(s_shot[slot].sc->land_img, dsc);   /* land_img is centred in its box */
}

/* The row got another size: a picture that is now too large is scaled down
 * until one in the right size arrives. */
static void shot_resize(int slot, int box_w, int box_h)
{
    s_shot[slot].box_w = box_w;
    s_shot[slot].box_h = box_h;

    uint8_t *buf = s_shot[slot].buf;
    uint32_t w = s_shot[slot].dsc.header.w;
    uint32_t h = s_shot[slot].dsc.header.h;
    uint32_t size = s_shot[slot].dsc.data_size;
    const bool red = s_shot[slot].red;
    if (!buf || (w <= (uint32_t)box_w && h <= (uint32_t)box_h)) {
        return;
    }
    lv_image_set_src(s_shot[slot].sc->land_img, NULL);
    s_shot[slot].buf = NULL;
    if (shot_fit(slot, &buf, &w, &h, &size)) {
        shot_attach(slot, buf, w, h, size, red);
    }
}

/* Called on every theme change. Red pixels cannot be turned back, so leaving
 * Red Night waits for the new picture; entering it does not. */
static void shot_theme(int slot)
{
    if (!s_shot[slot].buf || s_shot[slot].red == image_red_remap_active()) {
        return;
    }
    if (!s_shot[slot].red) {
        image_red_remap_rgb565((uint16_t *)s_shot[slot].buf,
                               (size_t)s_shot[slot].dsc.header.w * s_shot[slot].dsc.header.h);
        s_shot[slot].red = true;
        lv_obj_invalidate(s_shot[slot].sc->land_img);
    }
    summary_shot_mark_stale(slot);
}

bool summary_shot_wanted(int instance, int *w, int *h)
{
    if (instance < 0 || instance >= MAX_NINA_INSTANCES ||
        !shot_live(instance) || s_shot[instance].asked) {
        return false;
    }
    if (s_shot[instance].buf && !s_shot[instance].stale &&
        s_shot[instance].req_w == s_shot[instance].box_w &&
        s_shot[instance].req_h == s_shot[instance].box_h) {
        return false;
    }
    *w = s_shot[instance].box_w;
    *h = s_shot[instance].box_h;
    return true;
}

void summary_shot_mark_stale(int instance)
{
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) {
        return;
    }
    s_shot[instance].stale = true;
    s_shot[instance].asked = false;
}

void summary_shot_note_request(int instance, bool asked)
{
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) {
        return;
    }
    if (!asked) {
        summary_shot_mark_stale(instance);
        return;
    }
    /* stale is cleared here and not on arrival, so an image that NINA saves
     * while this request is on its way is fetched afterwards. */
    s_shot[instance].asked = true;
    s_shot[instance].stale = false;
    s_shot[instance].req_w = s_shot[instance].box_w;
    s_shot[instance].req_h = s_shot[instance].box_h;
}

void summary_shot_set(int instance, uint8_t *rgb565, uint32_t w, uint32_t h, uint32_t size)
{
    if (!rgb565) {
        return;
    }
    if (instance < 0 || instance >= MAX_NINA_INSTANCES || w == 0 || h == 0 || size == 0) {
        free(rgb565);
        return;
    }
    if (!shot_live(instance)) {
        free(rgb565);
        summary_shot_mark_stale(instance);   /* ask again once the rig is back */
        return;
    }
    if (!shot_fit(instance, &rgb565, &w, &h, &size)) {
        return;   /* the latch stays set: no retry until the next image */
    }
    image_red_remap_rgb565((uint16_t *)rgb565, (size_t)w * h);
    shot_attach(instance, rgb565, w, h, size, image_red_remap_active());
    s_shot[instance].asked = false;
}

/* ── Creation ──────────────────────────────────────────────────────── */

static lv_obj_t *make_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_line_space(lbl, 0, 0);
    lv_obj_set_style_text_letter_space(lbl, 0, 0);
    return lbl;
}

static lv_obj_t *make_plain(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static lv_obj_t *make_box(lv_obj_t *parent)
{
    lv_obj_t *box = make_plain(parent);
    lv_obj_add_style(box, &style_glass_card, 0);
    ui_styles_set_widget_draw_cbs(box);
    return box;
}

static lv_obj_t *make_bar(lv_obj_t *parent)
{
    lv_obj_t *bar = ui_land_bar(parent, 0, 0, 10, 10);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    return bar;
}

void nina_summary_landscape_create_card(summary_card_t *sc, lv_obj_t *parent, int slot)
{
    memset(sc, 0, sizeof(*sc));
    memset(&s_land[slot], 0, sizeof(s_land[slot]));
    strlcpy(s_land[slot].filter, "--", sizeof(s_land[slot].filter));
    strlcpy(s_land[slot].count, "--", sizeof(s_land[slot].count));
    sc->instance_index = slot;
    sc->land_style = SUM_LAND_HIDDEN;

    /* Invalidate the cached colours so the first update always applies */
    sc->cached_name_color        = UINT32_MAX;
    sc->cached_filter_text_color = UINT32_MAX;
    sc->cached_filter_bg_color   = UINT32_MAX;
    sc->cached_filter_bg_opa     = UINT8_MAX;
    sc->cached_target_color      = UINT32_MAX;
    sc->cached_bar_ind_color     = UINT32_MAX;
    sc->cached_bar_bg_color      = UINT32_MAX;
    sc->cached_pct_color         = UINT32_MAX;
    sc->cached_rms_color         = UINT32_MAX;
    sc->cached_hfr_color         = UINT32_MAX;
    sc->cached_flip_color        = UINT32_MAX;
    sc->cached_safety_color      = UINT32_MAX;

    sc->card = make_plain(parent);
    lv_obj_t *card = sc->card;
    summary_bind_card_tap(card, slot);

    sc->land_box   = make_box(card);
    sc->land_box_b = make_box(card);
    sc->land_shot  = make_plain(card);
    lv_obj_set_style_bg_opa(sc->land_shot, LV_OPA_COVER, 0);
    sc->land_img = lv_image_create(sc->land_shot);
    lv_obj_center(sc->land_img);
    free(s_shot[slot].buf);
    memset(&s_shot[slot], 0, sizeof(s_shot[slot]));
    s_shot[slot].sc = sc;

    sc->lbl_name   = make_label(card, "");
    sc->lbl_cam    = make_label(card, "");
    sc->lbl_target = make_label(card, "");
    sc->lbl_safety = make_label(card, "");
    lv_obj_set_style_text_font(sc->lbl_safety, &lv_font_material_safety, 0);
    lv_obj_set_style_text_align(sc->lbl_safety, LV_TEXT_ALIGN_CENTER, 0);

    sc->filter_box = make_plain(card);
    lv_obj_set_style_radius(sc->filter_box, 6, 0);
    sc->lbl_filter = make_label(sc->filter_box, "--");
    lv_obj_center(sc->lbl_filter);

    sc->lbl_pct        = make_label(card, "");
    sc->bar_progress   = make_bar(card);
    sc->lbl_time_title = make_label(card, "Exposure");
    sc->lbl_time       = make_label(card, "--");
    sc->lbl_stars      = make_label(card, "");
    sc->lbl_left       = make_label(card, "");

    sc->lbl_seq_title  = make_label(card, "Sequence");
    sc->lbl_seq_name   = make_label(card, "--");
    sc->lbl_step_title = make_label(card, "Step");
    sc->lbl_seq_step   = make_label(card, "--");
    sc->lbl_exp_title  = make_label(card, "Completed");
    sc->lbl_done       = make_label(card, "--");
    sc->bar_seq        = make_bar(card);
    sc->lbl_count      = make_label(card, "--");

    sc->lbl_rms_label  = make_label(card, "RMS");
    sc->lbl_hfr_label  = make_label(card, "HFR");
    sc->lbl_flip_label = make_label(card, "FLIP");
    lv_obj_set_style_text_letter_space(sc->lbl_rms_label, 1, 0);
    lv_obj_set_style_text_letter_space(sc->lbl_hfr_label, 1, 0);
    lv_obj_set_style_text_letter_space(sc->lbl_flip_label, 1, 0);
    sc->lbl_rms_val  = make_label(card, "--");
    sc->lbl_hfr_val  = make_label(card, "--");
    sc->lbl_flip_val = make_label(card, "--");

    for (int i = 0; i < 2; i++) {
        sc->land_spark[i] = lv_line_create(card);
        lv_obj_set_pos(sc->land_spark[i], i == 0 ? 493 : 645, 523);
        lv_obj_set_size(sc->land_spark[i], SPARK_W, SPARK_H);
        lv_obj_set_style_line_width(sc->land_spark[i], 2, 0);
        lv_obj_set_style_line_rounded(sc->land_spark[i], true, 0);
        lv_obj_add_flag(sc->land_spark[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Cloud glyph centred on 149, row y + 75 */
    sc->land_off_icon = make_label(card, ICON_CLOUD_OFF);
    lv_obj_set_style_text_font(sc->land_off_icon, &lv_font_material_idle_72, 0);
    lv_obj_set_size(sc->land_off_icon, 72, lv_font_get_line_height(&lv_font_material_idle_72));
    lv_obj_set_pos(sc->land_off_icon, 149 - 36,
                   75 - lv_font_get_line_height(&lv_font_material_idle_72) / 2);
    sc->lbl_off_title = make_label(card, "");
    sc->lbl_off_hint  = make_label(card, "Verify NINA is running on host");
}

/* ── Placement ─────────────────────────────────────────────────────── */

static void place_card(summary_card_t *sc, const sum_land_row_t *row)
{
    const land_spec_t *sp = &s_spec[row->style];
    const bool live   = row->style != SUM_LAND_OFFLINE;
    const bool single = row->style == SUM_LAND_SINGLE;
    const int h = row->h;

    sc->land_style = (uint8_t)row->style;
    lv_obj_set_pos(sc->card, 0, row->y);
    lv_obj_set_size(sc->card, screen_w(), h);

    if (single) {
        lv_obj_set_pos(sc->land_box, 672, 2);
        lv_obj_set_size(sc->land_box, 336, 428);
        lv_obj_set_pos(sc->land_box_b, 16, 442);
        lv_obj_set_size(sc->land_box_b, 992, 132);
    } else {
        lv_obj_set_pos(sc->land_box, 16, 0);
        lv_obj_set_size(sc->land_box, 992, h);
    }
    set_shown(sc->land_box_b, single);

    for (int i = 0; i < T_COUNT_OF; i++) {
        const land_txt_t *t = &sp->t[i];
        lv_obj_t *lbl = text_obj(sc, i);
        set_shown(lbl, t->font != NULL);
        if (t->font) {
            place(lbl, t->font, t->x, from_row(t->b, h), t->w, 1, (ui_land_align_t)t->align);
        }
    }

    set_shown(sc->land_off_icon, !live);
    set_shown(sc->land_shot, live);
    set_shown(sc->lbl_target, live);
    set_shown(sc->filter_box, live);
    set_shown(sc->bar_progress, live);
    set_shown(sc->bar_seq, live);
    set_shown(sc->lbl_safety, live);
    for (int i = 0; i < 2; i++) {
        set_shown(sc->land_spark[i], single && s_land[sc->instance_index].pts_n[i] >= 2);
    }

    if (live) {
        const int icon_h = lv_font_get_line_height(&lv_font_material_safety);
        lv_obj_set_pos(sc->land_shot, row->shot.x, row->shot.y - row->y);
        lv_obj_set_size(sc->land_shot, row->shot.w, row->shot.h);
        shot_resize(sc->instance_index, row->shot.w, row->shot.h);
        lv_obj_set_pos(sc->lbl_safety, sp->shield.x, sp->shield.y + (sp->shield.h - icon_h) / 2);
        lv_obj_set_size(sc->lbl_safety, sp->shield.w, icon_h);
        place_bar(sc->bar_progress, &sp->bar, h);
        place_bar(sc->bar_seq, &sp->seq_bar, h);
        fit_target(sc);
        fit_badge(sc);
        fit_count(sc);
        fit_value(sc, T_RMS);
        fit_value(sc, T_HFR);
        fit_value(sc, T_FLIP);
    }

    nina_summary_landscape_apply_theme(sc);
}

void nina_summary_landscape_apply(summary_card_t *cards, const sum_land_row_t *rows, int n)
{
    for (int i = 0; i < n; i++) {
        summary_card_t *sc = &cards[i];
        const sum_land_row_t *row = &rows[i];

        if (row->style != SUM_LAND_HIDDEN &&
            (sc->land_style != row->style || s_land[i].y != row->y || s_land[i].h != row->h)) {
            s_land[i].y = row->y;
            s_land[i].h = row->h;
            place_card(sc, row);
        }
        if (!nina_slot_available[i] || app_config_get()->demo_mode) {
            shot_drop(i);              /* rig switched off, or no longer the real one */
        }
        if (row->style == SUM_LAND_HIDDEN || row->style == SUM_LAND_OFFLINE) {
            summary_shot_mark_stale(i);   /* ask again when the rig comes back */
        }
        /* Every time: nina_summary.c hides cards on its own as well. */
        set_shown(sc->card, row->style != SUM_LAND_HIDDEN);
    }
}

/* ── Data ──────────────────────────────────────────────────────────── */

static void write_names(summary_card_t *sc, const nina_client_t *d, int slot)
{
    char host[64] = {0};
    const char *scope = d->telescope_name;
    const char *cam   = d->telescope_name[0] ? d->camera_name : "";

    if (!scope[0]) {
        scope = d->camera_name[0] ? d->camera_name : d->profile_name;
    }
    if (!scope[0]) {
        extract_host_from_url(app_config_get_instance_url(slot), host, sizeof(host));
        scope = host[0] ? host : "N.I.N.A.";
    }

    if (sc->land_style == SUM_LAND_SINGLE) {
        ui_label_set_text(sc->lbl_name, scope);
        ui_label_set_text(sc->lbl_cam, cam);
    } else if (cam[0]) {
        char both[132];
        snprintf(both, sizeof(both), "%s | %s", scope, cam);
        ui_label_set_text(sc->lbl_name, both);
    } else {
        ui_label_set_text(sc->lbl_name, scope);
    }
}

static int clamp_count(int v)
{
    return v < 0 ? 0 : v > 99999 ? 99999 : v;
}

static void write_sequence(summary_card_t *sc, const nina_client_t *d, int slot)
{
    int done = d->exposure_count;
    int total = d->exposure_iterations;
    char count[32] = "--";
    char text[64] = "--";
    int pct = 0;

    nina_plan_image_totals(&d->plan, &done, &total);
    done  = clamp_count(done);
    total = clamp_count(total);
    if (total > 0) {
        snprintf(count, sizeof(count), "%d / %d", done, total);
        pct = done >= total ? 100 : done * 100 / total;
    }
    if (strcmp(s_land[slot].count, count) != 0) {
        strlcpy(s_land[slot].count, count, sizeof(s_land[slot].count));
        fit_count(sc);
    }
    if (lv_bar_get_value(sc->bar_seq) != pct) {
        lv_bar_set_value(sc->bar_seq, pct, LV_ANIM_OFF);
    }

    ui_label_set_text(sc->lbl_seq_name, d->container_name[0] ? d->container_name : "--");
    ui_label_set_text(sc->lbl_seq_step, d->container_step[0] ? d->container_step : "--");

    if (total > 0 && d->exposure_total_count > 0) {
        char dur[24];
        fmt_duration(dur, sizeof(dur), (int32_t)(d->exposure_total_count * d->exposure_total),
                     FMT_DUR_HM_COMPACT);
        snprintf(text, sizeof(text), "%s exp   %s", count, dur);
    } else if (total > 0) {
        snprintf(text, sizeof(text), "%s exp", count);
    }
    ui_label_set_text(sc->lbl_done, text);
}

/* Last SPARK_N readings, scaled to their own range. */
static void write_spark(summary_card_t *sc, int slot, int which, uint32_t color)
{
    lv_obj_t *line = sc->land_spark[which];
    float v[SPARK_N];
    lv_point_precise_t pts[SPARK_N];
    const int n = nina_session_stats_copy_series(slot, which == 1, v, SPARK_N);

    if (n >= 2) {
        float lo = v[0];
        float hi = v[0];
        for (int i = 1; i < n; i++) {
            if (v[i] < lo) lo = v[i];
            if (v[i] > hi) hi = v[i];
        }
        const float range = hi - lo;
        for (int i = 0; i < n; i++) {
            /* 1 px inside the box on all sides, for the 2 px line */
            const float up = range > 0.0f ? (v[i] - lo) / range : 0.5f;
            pts[i].x = 1 + i * (SPARK_W - 2) / (n - 1);
            pts[i].y = 1 + (int)((1.0f - up) * (float)(SPARK_H - 2) + 0.5f);
        }
        if (n != s_land[slot].pts_n[which] ||
            memcmp(pts, s_land[slot].pts[which], (size_t)n * sizeof(pts[0])) != 0) {
            memcpy(s_land[slot].pts[which], pts, (size_t)n * sizeof(pts[0]));
            lv_line_set_points(line, s_land[slot].pts[which], (uint32_t)n);
        }
        const lv_color_t c = lv_color_hex(color);
        if (!lv_color_eq(lv_obj_get_style_line_color(line, LV_PART_MAIN), c)) {
            lv_obj_set_style_line_color(line, c, 0);
        }
    }
    s_land[slot].pts_n[which] = n;
    set_shown(line, n >= 2);
}

void nina_summary_landscape_update(summary_card_t *sc, const nina_client_t *d, int slot)
{
    const char *target = d->target_name[0] ? d->target_name : "Idle";
    const char *filter = d->current_filter[0] ? d->current_filter : "--";

    write_names(sc, d, slot);

    if (strcmp(s_land[slot].target, target) != 0) {
        strlcpy(s_land[slot].target, target, sizeof(s_land[slot].target));
        fit_target(sc);
    }
    if (strcmp(s_land[slot].filter, filter) != 0) {
        strlcpy(s_land[slot].filter, filter, sizeof(s_land[slot].filter));
        fit_badge(sc);
    }

    /* cached_total stays set from the start of a sub to the end of the gap
     * after it; the seconds are written by the bar timer in nina_summary.c. */
    if (sc->cached_total <= 0) {
        put(sc->lbl_time, d->container_step[0] ? d->container_step : "--");
    }

    write_sequence(sc, d, slot);
    fit_value(sc, T_RMS);
    fit_value(sc, T_HFR);
    fit_value(sc, T_FLIP);

    if (sc->land_style == SUM_LAND_SINGLE) {
        char text[40] = "";
        if (d->stars > 0) {
            snprintf(text, sizeof(text), "%d stars", d->stars);
        }
        ui_label_set_text(sc->lbl_stars, text);
        summary_format_time_left(d, text, sizeof(text));
        ui_label_set_text(sc->lbl_left, text);
        write_spark(sc, slot, 0, sc->cached_rms_color);
        write_spark(sc, slot, 1, sc->cached_hfr_color);
    }
}

void nina_summary_landscape_set_offline(summary_card_t *sc, int slot)
{
    const bool down = nina_connection_get_state(slot) == NINA_CONN_DISCONNECTED;
    char host[64] = {0};
    char text[80];

    extract_host_from_url(app_config_get_instance_url(slot), host, sizeof(host));
    snprintf(text, sizeof(text), "%s %s", host[0] ? host : "N.I.N.A.",
             down ? "Offline" : "Connecting...");
    ui_label_set_text(sc->lbl_off_title, text);
    set_shown(sc->lbl_off_hint, down);
}

/* ── Theme ─────────────────────────────────────────────────────────── */

void nina_summary_landscape_apply_theme(summary_card_t *sc)
{
    if (!sc->land_shot || !current_theme) {
        return;
    }
    const uint32_t accent = app_config_apply_brightness(current_theme->progress_color,
                                                        app_config_get()->color_brightness);

    for (int i = 0; i < T_COUNT_OF; i++) {
        const land_txt_t *t = &s_spec[sc->land_style].t[i];
        if (t->font && t->color != COL_SHARED) {
            uint32_t color;
            memcpy(&color, (const char *)current_theme + t->color, sizeof(color));
            ui_set_theme_text_color(text_obj(sc, i), color);
        }
    }
    lv_obj_set_style_bg_color(sc->land_shot, lv_color_hex(current_theme->bg_main), 0);
    shot_theme(sc->instance_index);
    lv_obj_set_style_bg_color(sc->bar_seq, lv_color_hex(current_theme->bento_border), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sc->bar_seq, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(sc->land_off_icon, lv_color_hex(accent), 0);
}
