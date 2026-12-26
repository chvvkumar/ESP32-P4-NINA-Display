/**
 * @file nina_spotify_landscape.c
 * @brief Spotify page on the 1024x600 landscape panel: whole cover, a side
 *        column with the track and controls, and a background gradient in the
 *        cover's colour. Compiled for the landscape family only.
 */

#include "nina_spotify_internal.h"

#include <string.h>

#include "esp_heap_caps.h"

#include "app_config.h"
#include "cover_tint.h"
#include "screen_geom.h"
#include "ui_landscape.h"

#define COVER_X_ARTWORK 212
#define SIDE_W          360     /* Playing column */
#define TRACK_W         356     /* Track info column */

#define STRIP_W         64
#define STRIP_H         600
#define STRIP_BYTES     (STRIP_W * STRIP_H * 2)

static lv_obj_t *s_page;
static lv_obj_t *s_back;        /* gradient strip, tiled across the page */
static lv_obj_t *s_cover;       /* 600 x 600 box, the picture is centred in it */
static lv_obj_t *s_side;
static lv_obj_t *s_track;

/* ── Background gradient ─────────────────────────────────────────────── */

/* Two strips, allocated once and never freed. s_front is the one LVGL draws
 * from: it is written only under the display lock. s_spare is written only by
 * spotify_landscape_stage_cover(), without the lock. They change places in
 * spotify_landscape_show_staged(), which runs on the staging task with the lock
 * held, so neither side can see the other's buffer half written. */
static uint16_t *s_front;
static uint16_t *s_spare;
static lv_image_dsc_t s_strip_dsc;
static uint32_t s_front_top;
static bool     s_front_valid;

/* Owned by the staging task. */
static bool     s_staged_have;
static uint32_t s_staged_rgb;
static uint32_t s_staged_top;
static bool     s_staged_drawn;

static void show_front(void)
{
    memset(&s_strip_dsc, 0, sizeof(s_strip_dsc));
    s_strip_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_strip_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_strip_dsc.header.w = STRIP_W;
    s_strip_dsc.header.h = STRIP_H;
    s_strip_dsc.header.stride = STRIP_W * 2;
    s_strip_dsc.data = (const uint8_t *)s_front;
    s_strip_dsc.data_size = STRIP_BYTES;
    lv_image_set_src(s_back, &s_strip_dsc);
    lv_obj_invalidate(s_back);
}

void spotify_landscape_set_tint(uint32_t top_rgb)
{
    if (!s_page || (s_front_valid && s_front_top == top_rgb)) {
        return;
    }
    s_front_top = top_rgb;
    s_front_valid = true;
    if (!s_front) {
        lv_obj_set_style_bg_color(s_page, lv_color_hex(top_rgb), 0);
        return;
    }
    cover_tint_strip(s_front, STRIP_W, STRIP_H, top_rgb, cover_tint_floor(top_rgb));
    show_front();
}

void spotify_landscape_stage_cover(const uint16_t *px, uint32_t w, uint32_t h)
{
    s_staged_drawn = false;
    s_staged_have = cover_tint_pick(px, (size_t)w * h, &s_staged_rgb);
    if (!s_staged_have || !s_spare) {
        return;
    }
    s_staged_top = cover_tint_darken(s_staged_rgb);
    cover_tint_strip(s_spare, STRIP_W, STRIP_H, s_staged_top, cover_tint_floor(s_staged_top));
    s_staged_drawn = true;
}

bool spotify_landscape_staged_tint(uint32_t *out_rgb)
{
    if (s_staged_have) {
        *out_rgb = s_staged_rgb;
    }
    return s_staged_have;
}

void spotify_landscape_show_staged(uint32_t top_rgb)
{
    if (!s_page || !s_front || !s_staged_drawn || s_staged_top != top_rgb ||
        (s_front_valid && s_front_top == top_rgb)) {
        return;
    }
    uint16_t *old = s_front;
    s_front = s_spare;
    s_spare = old;
    s_staged_drawn = false;
    s_front_top = top_rgb;
    s_front_valid = true;
    show_front();
}

/* ── Track texts ─────────────────────────────────────────────────────── */

static const lv_font_t *const TITLE_FONTS[] = {
    &lv_font_montserrat_36, &lv_font_montserrat_30, &lv_font_montserrat_26,
};
static const lv_font_t *const TRACK_TITLE_FONTS[] = {
    &lv_font_montserrat_40, &lv_font_montserrat_36, &lv_font_montserrat_30, &lv_font_montserrat_26,
};
static const lv_font_t *const FONT_30[] = { &lv_font_montserrat_30 };
static const lv_font_t *const FONT_26[] = { &lv_font_montserrat_26 };
static const lv_font_t *const FONT_24[] = { &lv_font_montserrat_24 };
static const lv_font_t *const FONT_22[] = { &lv_font_montserrat_22 };

typedef struct {
    lv_obj_t *lbl;
    const lv_font_t *const *fonts;  /* largest first */
    uint8_t  n_fonts;
    uint8_t  max_lines;
    bool     dirty;
    int16_t  w;
    uint32_t hash;                  /* of the full text last written */
} track_text_t;

#define TRACK_TEXTS 8
static track_text_t s_texts[TRACK_TEXTS];
static int  s_text_count;
static bool s_scroll;

/* FNV-1a. ponytail: two texts with the same 32-bit hash in a row would leave the
 * old one up, keep full copies if that is ever seen. */
static uint32_t text_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h = (h ^ (uint8_t)*s++) * 16777619u;
    }
    return h;
}

void spotify_landscape_set_text(lv_obj_t *label, const char *text)
{
    for (int i = 0; i < s_text_count; i++) {
        track_text_t *t = &s_texts[i];
        if (t->lbl != label) {
            continue;
        }
        uint32_t hash = text_hash(text);
        if (hash != t->hash) {
            t->hash = hash;
            t->dirty = true;
            lv_label_set_text(label, text);
        }
        return;
    }
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static void fit_one(track_text_t *t)
{
    lv_obj_t *lbl = t->lbl;

    /* Writing a label's own text back restores the characters under the dots. */
    lv_label_set_text(lbl, lv_label_get_text(lbl));

    if (s_scroll) {
        lv_obj_set_style_text_font(lbl, t->fonts[0], 0);
        lv_obj_set_height(lbl, LV_SIZE_CONTENT);
        lv_obj_set_style_anim_duration(lbl, lv_anim_speed_clamped(60, 1000, 20000), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        return;
    }

    int32_t letter_space = lv_obj_get_style_text_letter_space(lbl, LV_PART_MAIN);
    int32_t line_space = lv_obj_get_style_text_line_space(lbl, LV_PART_MAIN);
    const lv_font_t *font = NULL;
    int32_t max_h = 0;
    bool fits = false;
    for (int i = 0; i < t->n_fonts && !fits; i++) {
        lv_point_t size;
        font = t->fonts[i];
        max_h = t->max_lines * (lv_font_get_line_height(font) + line_space) - line_space;
        lv_text_get_size(&size, lv_label_get_text(lbl), font, letter_space, line_space,
                         t->w, LV_TEXT_FLAG_NONE);
        fits = size.y <= max_h;
    }
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_height(lbl, fits ? LV_SIZE_CONTENT : max_h);
    lv_label_set_long_mode(lbl, fits ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
}

void spotify_landscape_fit_text(void)
{
    bool scroll = app_config_get()->spotify_scroll_text;
    bool all = scroll != s_scroll;

    s_scroll = scroll;
    for (int i = 0; i < s_text_count; i++) {
        if (all || s_texts[i].dirty) {
            s_texts[i].dirty = false;
            fit_one(&s_texts[i]);
        }
    }
}

/* ── Widgets ─────────────────────────────────────────────────────────── */

static lv_obj_t *plain_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(box, w, h);
    return box;
}

static lv_obj_t *track_text(lv_obj_t *parent, const lv_font_t *const *fonts, int n_fonts,
                            int max_lines, int w, int gap)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, "");
    lv_obj_set_width(lbl, w);
    lv_obj_set_style_text_font(lbl, fonts[0], 0);
    lv_obj_set_style_margin_top(lbl, gap, 0);
    s_texts[s_text_count++] = (track_text_t){
        .lbl = lbl, .fonts = fonts, .n_fonts = (uint8_t)n_fonts,
        .max_lines = (uint8_t)max_lines, .dirty = true, .w = (int16_t)w, .hash = text_hash(""),
    };
    return lbl;
}

static lv_obj_t *round_button(lv_obj_t *parent, int size, const char *symbol, const lv_font_t *font,
                              int border)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_border_width(btn, border, 0);
    lv_obj_t *icon = lv_label_create(btn);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, font, 0);
    lv_obj_center(icon);
    return btn;
}

static lv_obj_t *time_label(lv_obj_t *parent)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, "0:00");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_22, 0);
    return lbl;
}

static lv_obj_t *progress_bar(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *bar = ui_land_bar(parent, 0, 0, w, h);
    lv_bar_set_range(bar, 0, 1000);
    return bar;
}

static void build_side(const spotify_slots_t *s)
{
    s_side = plain_box(s_page, SIDE_W, 548);
    lv_obj_set_pos(s_side, 632, 24);
    lv_obj_set_flex_flow(s_side, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_side, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    /* Takes the taps between the controls, up to the cover and the panel edge,
     * so that a near miss does not close the controls. */
    lv_obj_add_flag(s_side, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_side, 32);

    lv_obj_t *info = plain_box(s_side, SIDE_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
    *s->title    = track_text(info, TITLE_FONTS, 3, 3, SIDE_W, 0);
    *s->subtitle = track_text(info, FONT_24, 1, 2, SIDE_W, 4);
    *s->artist   = track_text(info, FONT_26, 1, 2, SIDE_W, 14);
    *s->album    = track_text(info, FONT_22, 1, 2, SIDE_W, 8);

    lv_obj_t *mid = plain_box(s_side, SIDE_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, 8, 0);
    *s->progress = progress_bar(mid, SIDE_W, 8);
    lv_obj_t *times = plain_box(mid, SIDE_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(times, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(times, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    *s->elapsed = time_label(times);
    *s->total   = time_label(times);

    lv_obj_t *row = plain_box(s_side, SIDE_W, 108);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 28, 0);
    *s->prev = round_button(row, 80, LV_SYMBOL_PREV, &lv_font_montserrat_32, 1);
    *s->play = round_button(row, 108, LV_SYMBOL_PLAY, &lv_font_montserrat_48, 0);
    *s->next = round_button(row, 80, LV_SYMBOL_NEXT, &lv_font_montserrat_32, 1);

    *s->info_box = info;
    *s->controls_box = s_side;
}

static void build_track(const spotify_slots_t *s)
{
    s_track = plain_box(s_page, TRACK_W, 520);
    lv_obj_set_pos(s_track, 634, 40);
    lv_obj_set_flex_flow(s_track, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_track, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    *s->min_title    = track_text(s_track, TRACK_TITLE_FONTS, 4, 3, TRACK_W, 0);
    *s->min_subtitle = track_text(s_track, FONT_26, 1, 2, TRACK_W, 8);
    *s->min_artist   = track_text(s_track, FONT_30, 1, 2, TRACK_W, 22);
    *s->min_album    = track_text(s_track, FONT_22, 1, 2, TRACK_W, 16);
    lv_obj_set_style_text_letter_space(*s->min_album, 2, 0);
    *s->min_progress = progress_bar(s_track, TRACK_W, 10);
    lv_obj_set_style_margin_top(*s->min_progress, 32, 0);

    *s->min_box = s_track;
}

bool spotify_landscape_build(lv_obj_t *page, const spotify_slots_t *s)
{
    s_page = page;
    s_text_count = 0;
    s_front_valid = false;
    if (!s_front) {
        s_front = heap_caps_aligned_calloc(128, 1, STRIP_BYTES, MALLOC_CAP_SPIRAM);
    }
    if (!s_spare) {
        s_spare = heap_caps_aligned_calloc(128, 1, STRIP_BYTES, MALLOC_CAP_SPIRAM);
    }

    s_back = lv_image_create(page);
    lv_obj_set_pos(s_back, 0, 0);
    lv_obj_set_size(s_back, screen_w(), screen_h());
    lv_image_set_inner_align(s_back, LV_IMAGE_ALIGN_TILE);

    s_cover = plain_box(page, SPOTIFY_LAND_COVER, SPOTIFY_LAND_COVER);
    *s->art = lv_image_create(s_cover);
    lv_obj_center(*s->art);
    lv_obj_add_flag(*s->art, LV_OBJ_FLAG_HIDDEN);

    build_side(s);
    build_track(s);
    lv_obj_add_flag(*s->subtitle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(*s->min_subtitle, LV_OBJ_FLAG_HIDDEN);
    spotify_landscape_fit_text();
    spotify_landscape_set_view(SPOTIFY_VIEW_ARTWORK);
    return s_front != NULL;
}

void spotify_landscape_set_view(spotify_view_t view)
{
    lv_obj_set_pos(s_cover, view == SPOTIFY_VIEW_ARTWORK ? COVER_X_ARTWORK : 0, 0);
    lv_obj_set_flag(s_side, LV_OBJ_FLAG_HIDDEN, view != SPOTIFY_VIEW_PLAYING);
    lv_obj_set_flag(s_track, LV_OBJ_FLAG_HIDDEN, view != SPOTIFY_VIEW_TRACK_INFO);
}
