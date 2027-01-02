/**
 * @file nina_image_page_landscape.c
 * @brief Landscape (1024x600) composition of the image page captions.
 *
 * p->overlay_bar is one transparent full-panel container that owns every
 * landscape widget and always stays visible. One child, the text group, is what
 * the Show Overlay setting hides, so the picture never moves with it.
 * lbl_region and lbl_timestamp stay NULL: caption text arrives through
 * image_page_landscape_caption().
 *
 * The composition follows the picture, not the page (image_ls_pick()): a GOES
 * region change can turn a square source into a wide one.
 *
 *   strips  square picture in the middle, captions in the two side strips
 *   chips   wide picture, captions on it in rounded boxes
 *   panel   square picture on the right, GOES or Moon text column on the left
 *   sun     picture in the middle, headline on the left, channel arc on the right
 *
 * The Moon texts come from image_page_landscape_moon() and the Sun headline and
 * arc from image_page_landscape_sun(), not through the caption slots.
 *
 * The Sun arc opens the channel chooser, a full-screen panel over the page. It
 * is a modal surface: chooser_open_cb() and chooser_end() are the only places
 * that touch its timer and the arbiter's modal count.
 *
 * Display lock held by the caller.
 */

#include "nina_image_page_internal.h"
#include "image_layout_ls.h"
#include "nina_nav_arbiter.h"
#include "nina_empty_state.h"
#include "radar_play.h"                  /* RADAR_RING_MAX */
#include "rainviewer.h"                  /* radar_use_rainviewer */
#include "sun_channels.h"
#include "screen_geom.h"
#include "ui_helpers.h"
#include "app_config.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "core/lv_obj_event_private.h"   /* lv_hit_test_info_t */
#include <math.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(lv_font_montserrat_64);
LV_FONT_DECLARE(lv_font_montserrat_bold_22);
LV_FONT_DECLARE(lv_font_overpass_27);
LV_FONT_DECLARE(lv_font_overpass_30);
LV_FONT_DECLARE(lv_font_overpass_64);
LV_FONT_DECLARE(lv_font_overpass_96);

/* Strips: the caption style pads the label by 8 px at the sides and 3 px at the
 * bottom, so these offsets put the text 14 px from the side and 16 px from the
 * bottom edge. */
#define LS_STRIP_W        204
#define LS_STRIP_X          6
#define LS_STRIP_Y         13
#define LS_STRIP_PAD_B      3
/* Radar: a region name of 12 letters stays whole, and the text ends level with
 * the bottom of the 550 px high standard picture. */
#define LS_STRIP_RADAR_W  220
#define LS_STRIP_NATIVE_Y  22
#define LS_STRIP_TICK_X    14
#define LS_STRIP_TICK_GAP  12

/* Radar colour key. */
#define LS_KEY_W          100
#define LS_KEY_H           12

/* Chips, measured from the edges of the picture itself. The NOAA logo sits in
 * the bottom left corner of a GOES picture. */
#define LS_CHIP_H          48
#define LS_CHIP_INSET      12
#define LS_CHIP_GOES_LEFT  88
#define LS_CHIP_GOES_BOT   32

/* Panel. */
#define LS_PANEL_X         28
#define LS_PANEL_W        372
#define LS_PANEL_GAP       18
#define LS_UPDATED_GAP     20

/* Moon panel, screen pixels. */
#define LS_MOON_LIT_Y      78
#define LS_MOON_NEXT_Y    216
#define LS_MOON_COL_W      93
#define LS_MOON_DISC       52
#define LS_MOON_LIT_R      24
#define LS_MOON_ORB_R      25     /* outer edge of the 2 px outline */
#define LS_MOON_NAME_Y    275
#define LS_MOON_DAYS_Y    299
#define LS_MOON_PATH_X      6
#define LS_MOON_PATH_Y    366
#define LS_MOON_GROUND_X1  16
#define LS_MOON_GROUND_X2 500
#define LS_MOON_GROUND_Y  542
#define LS_MOON_MARK_R     11
#define LS_MOON_DOT_STEP   10.0f
#define LS_MOON_DOT_MAX    80     /* the path is at most 460 + 2 * 135 px long */
#define LS_MOON_ENDS_Y    550
#define LS_MOON_ENDS_W    466

/* Sun: headline and updated time. */
#define LS_SUN_X           24
#define LS_SUN_Y           20
#define LS_SUN_BOTTOM      22
#define LS_SUN_BIG_DX      (-4)
#define LS_SUN_DETAIL_GAP   6
#define LS_SUN_UPD_GAP      8

/* Sun arc: lengths of the marks and where the names start, from the arc line. */
#define LS_ARC_LINE_W       2
#define LS_ARC_INST_MARK   16
#define LS_ARC_CHAN_MARK    8
#define LS_ARC_ON_W         6
#define LS_ARC_INST_DX     24
#define LS_ARC_CHAN_DX     38

/* Sun chooser. */
#define LS_CH_X            40
#define LS_CH_TITLE_Y      86
#define LS_CH_TITLE_H      32
#define LS_CH_ROW_Y       130
#define LS_CH_ROW_STEP     76
#define LS_CH_BTN_X       168
#define LS_CH_BTN_H        64
#define LS_CH_BTN_MIN_W    74
#define LS_CH_BTN_GAP       8
#define LS_CH_BTN_PAD      13     /* side padding and border together */
#define LS_CH_TICK_MS     250

#define STAMP_PREFIX "Updated "
#define STAMP_PREFIX_LEN (sizeof(STAMP_PREFIX) - 1)

typedef struct {
    img_ls_comp_t comp;       /* what is built now */
    lv_obj_t *text;           /* the group Show Overlay hides */
    lv_obj_t *cap[2];         /* label behind IMG_CAP_REGION and IMG_CAP_STAMP */
    lv_obj_t *chip[2];        /* chips only, else NULL */
    lv_obj_t *band, *updated; /* GOES panel only, else NULL */
    lv_obj_t *ticks;          /* animated pages only: one child per loop frame */
    int8_t tick_pos, tick_count;
    int16_t strip_y;          /* strips: distance of the captions from the bottom */
    lv_obj_t *key, *word[2];  /* radar chips only: colour key, "Light", "Heavy" */
} ls_ui_t;

static ls_ui_t s_ui[IMG_SRC_COUNT];

/* The colour key picture, drawn once per source and theme. */
static struct {
    uint16_t *px;
    int id;                   /* what px holds: 2 * palette + red, -1 = nothing */
    lv_image_dsc_t dsc;
} s_key = { .id = -1 };

/* "Could not load ...", NULL on the pages that do not name their failures. */
static struct {
    lv_obj_t *state, *reason;
} s_failed[IMG_SRC_COUNT];

/* What the Moon panel draws, already in screen pixels. */
typedef struct {
    bool       path;                    /* false: no rise and set, no path */
    int        seen;                    /* path points behind the Moon */
    int        dots;
    lv_point_t mark;                    /* the Moon now */
    lv_point_t pt[MOON_PATH_N];
    lv_point_t dot[LS_MOON_DOT_MAX];    /* the way ahead */
    uint8_t    quarter[4];
} ls_moon_draw_t;

/* Widgets of the Moon panel, all NULL while another composition is built. */
static struct {
    lv_obj_t *canvas;
    lv_obj_t *age, *rise, *set;
    lv_obj_t *name[4], *days[4];
    lv_color_t col_dim, col_lit, col_ground;
    ls_moon_draw_t draw;
} s_moon;

/* Widgets of the Sun headline and arc, all NULL while another composition is
 * built. */
static struct {
    lv_obj_t *arc;
    lv_obj_t *name[SUN_ARC_ROWS_MAX];   /* children of arc */
    lv_obj_t *family, *big, *detail;
    lv_color_t col_line, col_on;
    sun_arc_t rows;
    uint8_t band;                       /* what the widgets show */
} s_sun;

/* The chooser. Built on the first open, then hidden and shown. */
static struct {
    lv_obj_t *panel;
    lv_obj_t *title, *row[SUN_INST_COUNT];
    lv_obj_t *btn[SUN_BAND_COUNT];      /* one label inside each */
    lv_timer_t *timer;                  /* not NULL exactly while it is open */
    int64_t touch_ms;
} s_chooser;

static lv_color_t draw_color(uint32_t theme_color);
static void chooser_close(void);

static img_ls_kind_t kind_of(image_src_t src)
{
    switch (src) {
        case IMG_SRC_GOES:
        case IMG_SRC_MOON:  return IMG_LS_KIND_PANEL;
        case IMG_SRC_SOLAR: return IMG_LS_KIND_SUN;
        default:            return IMG_LS_KIND_PLAIN;
    }
}

/* A container that never takes a press: a tap must reach the page (text toggle)
 * and a drag must reach the Moon. */
static lv_obj_t *plain_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE |
                          LV_OBJ_FLAG_SCROLLABLE |
                          LV_OBJ_FLAG_SCROLL_CHAIN_HOR |
                          LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    return o;
}

static lv_obj_t *full_layer(lv_obj_t *parent)
{
    lv_obj_t *o = plain_box(parent);
    lv_obj_set_size(o, screen_w(), screen_h());
    return o;
}

/* The loop as a row of ticks, all hidden until image_page_landscape_loop(). */
static void build_ticks(ls_ui_t *u, lv_obj_t *parent, int w, int h, int gap, int radius)
{
    u->ticks = plain_box(parent);
    lv_obj_set_size(u->ticks, LV_SIZE_CONTENT, h);
    lv_obj_set_flex_flow(u->ticks, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(u->ticks, gap, 0);
    lv_obj_add_flag(u->ticks, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < RADAR_RING_MAX; i++) {
        lv_obj_t *t = plain_box(u->ticks);
        lv_obj_set_size(t, w, h);
        lv_obj_set_style_radius(t, radius, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    }
}

static void place_strips(ls_ui_t *u, int y)
{
    if (u->strip_y == y) return;
    u->strip_y = (int16_t)y;
    lv_obj_align(u->cap[IMG_CAP_REGION], LV_ALIGN_BOTTOM_LEFT, LS_STRIP_X, -y);
    lv_obj_align(u->cap[IMG_CAP_STAMP], LV_ALIGN_BOTTOM_RIGHT, -LS_STRIP_X, -y);
    if (u->ticks) {
        lv_obj_align(u->ticks, LV_ALIGN_BOTTOM_RIGHT, -LS_STRIP_TICK_X,
                     -(y + LS_STRIP_PAD_B + lv_font_overpass_27.line_height + LS_STRIP_TICK_GAP));
    }
}

static void build_strips(const image_page_t *p, ls_ui_t *u)
{
    for (int i = 0; i < 2; i++) {
        bool left = (i == IMG_CAP_REGION);
        lv_obj_t *l = ui_label(u->text, "", &lv_font_overpass_27, UI_COLOR_NONE);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, p->src == IMG_SRC_RADAR ? LS_STRIP_RADAR_W : LS_STRIP_W);
        lv_obj_set_style_text_align(l, left ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
        u->cap[i] = l;
    }
    if (image_src_is_animated(p->src)) build_ticks(u, u->text, 9, 26, 5, 4);
    place_strips(u, LS_STRIP_Y);
}

/* The Moon lines are longer than a strip is wide. They run on into the empty
 * corner of the picture instead of wrapping. */
static void strips_no_wrap(const ls_ui_t *u)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_width(u->cap[i], LV_SIZE_CONTENT);
    }
}

/* ---- Radar colour key ---------------------------------------------------- */

typedef struct {
    uint8_t  palette;         /* 0 = the US map styles, else radar_palette */
    uint8_t  n;
    uint32_t stop[11];        /* light to heavy, evenly spaced */
} ls_key_stops_t;

/* The worldwide rows are the provider's own table. */
static const ls_key_stops_t s_key_stops[] = {
    { 0, 8, { 0xc9c9a8, 0x5a72b0, 0x45c0c8, 0x2fe06a, 0x0a8a0a, 0xf0e020, 0xf08a1c, 0xd81e1e } },
    { 1, 6, { 0xdfdfdf, 0x58ff42, 0x4793f9, 0x6153c1, 0xff3f35, 0xffeb0a } },
    { 2, 7, { 0x8f8559, 0x7fdcf0, 0x0a9ad8, 0x05507a, 0xffe000, 0xff8a00, 0xd81e1e } },
    { 4, 6, { 0x63eb63, 0x1f9e34, 0x08480c, 0xff7f00, 0xcd0000, 0x820000 } },
    { 6, 11, { 0x00efe7, 0x009cf7, 0x0000f7, 0x00ff00, 0x03b703, 0x087305,
               0xffff00, 0xecce00, 0xfe9300, 0xff0000, 0xbd0000 } },
    { 8, 6, { 0x005eb6, 0x005eb6, 0x8e4b9b, 0xffb76e, 0xfffd05, 0xfffd05 } },
};

static uint8_t radar_key_palette(const app_config_t *cfg)
{
    if (!radar_use_rainviewer(cfg)) return 0;
    return rainviewer_palette_ok(cfg->radar_palette) ? cfg->radar_palette : 6;
}

static void key_draw(const ls_key_stops_t *k, bool red)
{
    for (int x = 0; x < LS_KEY_W; x++) {
        const int at = x * (k->n - 1);
        const int i = at / (LS_KEY_W - 1);
        const int f = at % (LS_KEY_W - 1);
        uint32_t a = k->stop[i];
        uint32_t b = k->stop[i + 1 < k->n ? i + 1 : i];
        if (red) {
            a = theme_red_luma(a);
            b = theme_red_luma(b);
        }
        uint32_t rgb = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            const uint32_t ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
            rgb |= ((ca * (uint32_t)(LS_KEY_W - 1 - f) + cb * (uint32_t)f) / (LS_KEY_W - 1)) << sh;
        }
        const uint16_t px = lv_color_to_u16(lv_color_hex(rgb));
        for (int y = 0; y < LS_KEY_H; y++) s_key.px[y * LS_KEY_W + x] = px;
    }
}

/* Runs on every loop step: draws only for another source or theme. */
static void key_update(const ls_ui_t *u, uint8_t palette)
{
    if (!u->key) return;
    const bool red = theme_is_red_night(current_theme);
    const int id = 2 * palette + (red ? 1 : 0);
    if (id == s_key.id && lv_image_get_src(u->key)) return;

    if (!s_key.px) {
        s_key.px = heap_caps_malloc(LS_KEY_W * LS_KEY_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_key.px) return;
        s_key.dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
        s_key.dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
        s_key.dsc.header.w      = LS_KEY_W;
        s_key.dsc.header.h      = LS_KEY_H;
        s_key.dsc.header.stride = LS_KEY_W * 2;
        s_key.dsc.data          = (const uint8_t *)s_key.px;
        s_key.dsc.data_size     = LS_KEY_W * LS_KEY_H * 2;
    }
    if (id != s_key.id) {
        const ls_key_stops_t *k = &s_key_stops[0];
        for (size_t i = 0; i < sizeof(s_key_stops) / sizeof(s_key_stops[0]); i++) {
            if (s_key_stops[i].palette == palette) k = &s_key_stops[i];
        }
        key_draw(k, red);
        s_key.id = id;
    }
    lv_image_set_src(u->key, &s_key.dsc);
    lv_obj_invalidate(u->key);
}

static void build_chips(const image_page_t *p, ls_ui_t *u)
{
    const bool animated = image_src_is_animated(p->src);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *c = plain_box(u->text);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LS_CHIP_H);
        lv_obj_set_style_pad_hor(c, 14, 0);
        lv_obj_set_style_pad_column(c, 14, 0);
        lv_obj_set_style_radius(c, 12, 0);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        u->chip[i] = c;
        const bool clock = animated && i == IMG_CAP_STAMP;
        if (clock) build_ticks(u, c, 7, 22, 4, 3);
        u->cap[i]  = ui_label(c, "", clock ? &lv_font_overpass_30 : &lv_font_overpass_27, UI_COLOR_NONE);
    }
    if (p->src == IMG_SRC_RADAR) {
        lv_obj_t *c = u->chip[IMG_CAP_REGION];
        u->word[0] = ui_label(c, "Light", &lv_font_montserrat_18, UI_COLOR_NONE);
        u->key = lv_image_create(c);
        lv_obj_set_size(u->key, LS_KEY_W, LS_KEY_H);
        lv_obj_set_style_radius(u->key, LS_KEY_H / 2, 0);
        u->word[1] = ui_label(c, "Heavy", &lv_font_montserrat_18, UI_COLOR_NONE);
    }
}

static void build_goes_panel(ls_ui_t *u)
{
    /* A column, so the band text keeps its distance from a name of one, two or
     * three lines. */
    lv_obj_t *col = plain_box(u->text);
    lv_obj_set_pos(col, LS_PANEL_X, LS_PANEL_X);
    lv_obj_set_size(col, LS_PANEL_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, LS_PANEL_GAP, 0);

    u->cap[IMG_CAP_REGION] = ui_label(col, "", &lv_font_montserrat_48, UI_COLOR_NONE);
    lv_label_set_long_mode(u->cap[IMG_CAP_REGION], LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(u->cap[IMG_CAP_REGION], LS_PANEL_W);

    /* Fixed words: the address in image_fetch_goes() names both. */
    u->band = ui_label(col, "GOES-19\nGeoColor", &lv_font_montserrat_28, UI_COLOR_NONE);
    lv_obj_set_style_text_line_space(u->band, 5, 0);

    u->cap[IMG_CAP_STAMP] = ui_label(u->text, "", &lv_font_overpass_96, UI_COLOR_NONE);
    lv_obj_align(u->cap[IMG_CAP_STAMP], LV_ALIGN_BOTTOM_LEFT, LS_PANEL_X, -LS_PANEL_X);

    u->updated = ui_label(u->text, "UPDATED", &lv_font_montserrat_20, UI_COLOR_NONE);
    lv_obj_set_style_text_letter_space(u->updated, 1, 0);
    lv_obj_align(u->updated, LV_ALIGN_BOTTOM_LEFT, LS_PANEL_X,
                 -(LS_PANEL_X + lv_font_overpass_96.line_height + LS_UPDATED_GAP));
}

static void draw_disc(lv_layer_t *layer, int cx, int cy, int r, int width, int start, int end, lv_color_t col)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = col;
    d.center.x = cx;
    d.center.y = cy;
    d.radius = (uint16_t)r;
    d.width = width;
    d.start_angle = start;
    d.end_angle = end;
    lv_draw_arc(layer, &d);
}

static void draw_seg(lv_layer_t *layer, lv_point_t a, lv_point_t b, int width, bool round, lv_color_t col)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = col;
    d.width = width;
    d.round_start = round;
    d.round_end = round;
    d.p1.x = a.x;
    d.p1.y = a.y;
    d.p2.x = b.x;
    d.p2.y = b.y;
    lv_draw_line(layer, &d);
}

/* The four phase discs, the ground line, the path and the Moon on it. Reads
 * finished points only: no sky arithmetic runs in a draw pass. */
static void moon_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const ls_moon_draw_t *m = &s_moon.draw;
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &o);

    for (int i = 0; i < 4 && s_moon.days[i] && lv_label_get_text(s_moon.days[i])[0]; i++) {
        /* start and end of the lit part: none, right half, whole, left half */
        static const int16_t lit[4][2] = { { 0, 0 }, { 270, 90 }, { 0, 360 }, { 90, 270 } };
        const int cx = o.x1 + LS_PANEL_X + i * LS_MOON_COL_W + LS_MOON_COL_W / 2;
        const int cy = o.y1 + LS_MOON_NEXT_Y + LS_MOON_DISC / 2;
        const uint8_t q = m->quarter[i] & 3;
        draw_disc(layer, cx, cy, LS_MOON_ORB_R, 2, 0, 360, s_moon.col_dim);
        if (q != 0) {
            draw_disc(layer, cx, cy, LS_MOON_LIT_R, LS_MOON_LIT_R, lit[q][0], lit[q][1], s_moon.col_lit);
        }
    }

    const lv_point_t g1 = { o.x1 + LS_MOON_GROUND_X1, o.y1 + LS_MOON_GROUND_Y };
    const lv_point_t g2 = { o.x1 + LS_MOON_GROUND_X2, o.y1 + LS_MOON_GROUND_Y };
    draw_seg(layer, g1, g2, 2, false, s_moon.col_ground);
    if (!m->path) return;

    for (int i = 0; i < m->dots; i++) {
        const lv_area_t a = { o.x1 + m->dot[i].x - 2, o.y1 + m->dot[i].y - 2,
                              o.x1 + m->dot[i].x + 1, o.y1 + m->dot[i].y + 1 };
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = s_moon.col_dim;
        d.radius = LV_RADIUS_CIRCLE;
        lv_draw_rect(layer, &d, &a);
    }
    for (int i = 0; i < m->seen; i++) {
        lv_point_t a = m->pt[i];
        lv_point_t b = (i + 1 < m->seen) ? m->pt[i + 1] : m->mark;
        a.x += o.x1;
        a.y += o.y1;
        b.x += o.x1;
        b.y += o.y1;
        draw_seg(layer, a, b, 3, true, s_moon.col_lit);
    }
    draw_disc(layer, o.x1 + m->mark.x, o.y1 + m->mark.y, LS_MOON_MARK_R, LS_MOON_MARK_R, 0, 360, s_moon.col_lit);
}

static void build_moon_panel(ls_ui_t *u)
{
    s_moon.canvas = full_layer(u->text);
    lv_obj_add_event_cb(s_moon.canvas, moon_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    u->cap[IMG_CAP_REGION] = ui_label(u->text, "", &lv_font_montserrat_48, UI_COLOR_NONE);
    lv_obj_set_pos(u->cap[IMG_CAP_REGION], LS_PANEL_X, 22);

    /* A row, so the age keeps its distance from a percentage of any width. Both
     * lines start at the top: the padding brings the baselines level. */
    lv_obj_t *row = plain_box(u->text);
    lv_obj_set_pos(row, LS_PANEL_X, LS_MOON_LIT_Y);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 24, 0);
    u->cap[IMG_CAP_STAMP] = ui_label(row, "", &lv_font_overpass_96, UI_COLOR_NONE);
    s_moon.age = ui_label(row, "", &lv_font_montserrat_28, UI_COLOR_NONE);
    lv_obj_set_style_pad_top(s_moon.age,
                             (lv_font_overpass_96.line_height - lv_font_overpass_96.base_line) -
                             (lv_font_montserrat_28.line_height - lv_font_montserrat_28.base_line), 0);

    for (int i = 0; i < 4; i++) {
        s_moon.name[i] = ui_label(u->text, "", &lv_font_montserrat_20, UI_COLOR_NONE);
        s_moon.days[i] = ui_label(u->text, "", &lv_font_montserrat_28, UI_COLOR_NONE);
        lv_obj_t *col[2] = { s_moon.name[i], s_moon.days[i] };
        for (int k = 0; k < 2; k++) {
            lv_obj_set_pos(col[k], LS_PANEL_X + i * LS_MOON_COL_W, k == 0 ? LS_MOON_NAME_Y : LS_MOON_DAYS_Y);
            lv_obj_set_width(col[k], LS_MOON_COL_W);
            lv_obj_set_style_text_align(col[k], LV_TEXT_ALIGN_CENTER, 0);
        }
    }

    s_moon.rise = ui_label(u->text, "", &lv_font_montserrat_26, UI_COLOR_NONE);
    lv_obj_set_pos(s_moon.rise, LS_PANEL_X, LS_MOON_ENDS_Y);
    s_moon.set = ui_label(u->text, "", &lv_font_montserrat_26, UI_COLOR_NONE);
    lv_obj_align(s_moon.set, LV_ALIGN_TOP_RIGHT,
                 LS_PANEL_X + LS_MOON_ENDS_W - screen_w(), LS_MOON_ENDS_Y);
}

/* ---- Sun: headline and arc ---------------------------------------------- */

/* The channel the page names: the one of the picture on screen, or the one in
 * use while there is no picture yet. */
static uint8_t sun_band(image_page_t *p)
{
    return image_page_has_image(p) ? p->sun_shown : image_page_solar_band(app_config_get());
}

static void sun_arc_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const sun_arc_t *a = &s_sun.rows;
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &o);

    /* The line runs 14 px past the rows at both ends. The rows are centred on
     * the circle, so one angle does for both; it is a whole degree, about 5 px. */
    const float reach = (float)(a->height / 2 + SUN_ARC_HIT_Y) / (float)SUN_ARC_R;
    const int deg = (int)(asinf(reach < 1.0f ? reach : 1.0f) * 57.29578f + 0.5f);
    draw_disc(layer, o.x1 + SUN_ARC_CX, o.y1 + SUN_ARC_CY, SUN_ARC_R + LS_ARC_LINE_W / 2, LS_ARC_LINE_W,
              360 - deg, deg, s_sun.col_line);

    for (int i = 0; i < a->count; i++) {
        const sun_arc_row_t *r = &a->row[i];
        const int len = r->band < 0 ? LS_ARC_INST_MARK : LS_ARC_CHAN_MARK;
        const lv_point_t from = { o.x1 + (int)(r->x + 0.5f), o.y1 + r->yc };
        const lv_point_t to = { from.x + len, from.y };
        draw_seg(layer, from, to, r->current ? LS_ARC_ON_W : LS_ARC_LINE_W, false,
                 r->current ? s_sun.col_on : s_sun.col_line);
    }
}

/* Only the arc line and the names take a press, so a tap on the Sun reaches the
 * page. */
static void sun_arc_hit_cb(lv_event_t *e)
{
    lv_hit_test_info_t *info = lv_event_get_param(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_current_target_obj(e), &o);
    info->res = sun_arc_hit(&s_sun.rows, info->point->x - o.x1, info->point->y - o.y1);
}

static void chooser_theme(void);
static void chooser_open_cb(lv_event_t *e);

/* Write texts, places, fonts and colours of the headline, the arc and the
 * chooser for the channel in s_sun.band. */
static void sun_paint(ls_ui_t *u)
{
    const sun_channel_t *ch = sun_channel(s_sun.band);
    const bool number = strlen(ch->chan) <= 5;
    lv_label_set_text(s_sun.family, sun_inst_title(ch->inst));
    lv_label_set_text(s_sun.big, ch->chan);
    lv_label_set_text(s_sun.detail, ch->detail);
    lv_obj_set_style_text_font(s_sun.big, number ? &lv_font_montserrat_64 : &lv_font_montserrat_30, 0);
    lv_obj_set_style_translate_x(s_sun.big, number ? LS_SUN_BIG_DX : 0, 0);
    ui_set_theme_text_color(s_sun.family, UI_THEME_COLOR(text_color));
    ui_set_theme_text_color(s_sun.big, UI_THEME_COLOR(text_color));
    ui_set_theme_text_color(s_sun.detail, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(u->updated, UI_THEME_COLOR(label_color));
    ui_set_theme_text_color(u->cap[IMG_CAP_STAMP], UI_THEME_COLOR(text_color));

    sun_arc_layout(s_sun.band, &s_sun.rows);
    for (int i = 0; i < SUN_ARC_ROWS_MAX; i++) {
        lv_obj_t *l = s_sun.name[i];
        if (i >= s_sun.rows.count) {
            lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const sun_arc_row_t *r = &s_sun.rows.row[i];
        const bool inst = r->band < 0;
        const lv_font_t *font = r->current ? &lv_font_montserrat_bold_22 : &lv_font_montserrat_20;
        lv_label_set_text(l, inst ? sun_inst_name(r->inst) : sun_channel((uint8_t)r->band)->chan);
        lv_obj_set_style_text_font(l, font, 0);
        lv_obj_set_style_text_letter_space(l, inst ? 1 : 0, 0);
        lv_obj_set_pos(l, (int)(r->x + 0.5f) + (inst ? LS_ARC_INST_DX : LS_ARC_CHAN_DX),
                       r->yc - font->line_height / 2);
        ui_set_theme_text_color(l, r->open || r->current ? UI_THEME_COLOR(text_color)
                                                         : UI_THEME_COLOR(label_color));
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    s_sun.col_line = draw_color(UI_THEME_COLOR(label_color));
    s_sun.col_on   = draw_color(UI_THEME_COLOR(text_color));
    lv_obj_invalidate(s_sun.arc);
    chooser_theme();
}

static void build_sun(image_page_t *p, ls_ui_t *u)
{
    /* A column: the channel is a big number or a smaller word. */
    lv_obj_t *col = plain_box(u->text);
    lv_obj_set_pos(col, LS_SUN_X, LS_SUN_Y);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    s_sun.family = ui_label(col, "", &lv_font_montserrat_30, UI_COLOR_NONE);
    s_sun.big    = ui_label(col, "", &lv_font_montserrat_64, UI_COLOR_NONE);
    s_sun.detail = ui_label(col, "", &lv_font_montserrat_22, UI_COLOR_NONE);
    lv_obj_set_style_margin_top(s_sun.detail, LS_SUN_DETAIL_GAP, 0);

    u->cap[IMG_CAP_STAMP] = ui_label(u->text, "", &lv_font_overpass_64, UI_COLOR_NONE);
    lv_obj_align(u->cap[IMG_CAP_STAMP], LV_ALIGN_BOTTOM_LEFT, LS_SUN_X, -LS_SUN_BOTTOM);
    u->updated = ui_label(u->text, "UPDATED", &lv_font_montserrat_20, UI_COLOR_NONE);
    lv_obj_set_style_text_letter_space(u->updated, 1, 0);
    lv_obj_align(u->updated, LV_ALIGN_BOTTOM_LEFT, LS_SUN_X,
                 -(LS_SUN_BOTTOM + lv_font_overpass_64.line_height + LS_SUN_UPD_GAP));

    /* Beside the text group, not in it: the arc is the control and stays with
     * the text off. A swipe that starts on it still reaches the dashboard
     * (gesture bubble), a tap never reaches the page (no event bubble). */
    s_sun.arc = full_layer(p->overlay_bar);
    lv_obj_add_flag(s_sun.arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_remove_flag(s_sun.arc, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(s_sun.arc, sun_arc_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_sun.arc, sun_arc_hit_cb, LV_EVENT_HIT_TEST, NULL);
    lv_obj_add_event_cb(s_sun.arc, chooser_open_cb, LV_EVENT_SHORT_CLICKED, p);
    for (int i = 0; i < SUN_ARC_ROWS_MAX; i++) {
        s_sun.name[i] = ui_label(s_sun.arc, "", &lv_font_montserrat_20, UI_COLOR_NONE);
    }
    s_sun.band = sun_band(p);
}

void image_page_landscape_sun(image_page_t *p)
{
    if (p->src != IMG_SRC_SOLAR || !s_sun.arc) return;
    const uint8_t band = sun_band(p);
    if (band == s_sun.band) return;
    s_sun.band = band;
    sun_paint(&s_ui[p->src]);
}

/* ---- Sun: channel chooser ----------------------------------------------- */

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* The highlighted button is the picture on screen, as on the arc. */
static void chooser_theme(void)
{
    if (!s_chooser.panel) return;
    lv_obj_set_style_bg_color(s_chooser.panel,
                              current_theme ? lv_color_hex(current_theme->bento_bg) : lv_color_black(), 0);
    ui_set_theme_text_color(s_chooser.title, UI_THEME_COLOR(text_color));
    for (int i = 0; i < SUN_INST_COUNT; i++) {
        ui_set_theme_text_color(s_chooser.row[i], UI_THEME_COLOR(label_color));
    }
    for (int b = 0; b < SUN_BAND_COUNT; b++) {
        const bool on = (b == s_sun.band);
        const int border = on ? 2 : 1;
        lv_obj_t *btn = s_chooser.btn[b];
        lv_obj_set_style_border_width(btn, border, 0);
        lv_obj_set_style_pad_hor(btn, LS_CH_BTN_PAD - border, 0);
        lv_obj_set_style_border_color(btn, draw_color(on ? UI_THEME_COLOR(text_color)
                                                         : UI_THEME_COLOR(bento_border)), 0);
        ui_set_theme_text_color(lv_obj_get_child(btn, 0), on ? UI_THEME_COLOR(text_color)
                                                             : UI_THEME_COLOR(label_color));
    }
}

/* Safe on every path and any number of times: the timer marks the open state,
 * so the modal count goes down exactly once per open. False when not open. */
static bool chooser_end(void)
{
    if (!s_chooser.timer) return false;
    lv_timer_delete(s_chooser.timer);
    s_chooser.timer = NULL;
    nav_arbiter_notify_modal_close(now_ms());
    return true;
}

static void chooser_close(void)
{
    if (chooser_end()) lv_obj_add_flag(s_chooser.panel, LV_OBJ_FLAG_HIDDEN);
}

static void chooser_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (sun_chooser_expired(true, now_ms(), s_chooser.touch_ms)) chooser_close();
}

/* PRESSING repeats while a finger is down, so a held press also counts. */
static void chooser_touch_cb(lv_event_t *e)
{
    (void)e;
    s_chooser.touch_ms = now_ms();
}

static void chooser_deleted_cb(lv_event_t *e)
{
    (void)e;
    chooser_end();                            /* the panel itself is going away: leave it alone */
    memset(&s_chooser, 0, sizeof(s_chooser));
}

static bool chooser_swiped(void)
{
    lv_indev_t *indev = lv_indev_active();
    return indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE;
}

/* A tap beside the buttons: leave without a change. The buttons do not bubble. */
static void chooser_dismiss_cb(lv_event_t *e)
{
    (void)e;
    if (!chooser_swiped()) chooser_close();
}

static void chooser_pick_cb(lv_event_t *e)
{
    if (chooser_swiped()) return;

    image_page_t *p = image_page_get(IMG_SRC_SOLAR);
    const uint8_t band = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    const uint8_t in_use = image_page_solar_band(app_config_get());
    const uint8_t shown = sun_band(p);
    chooser_close();
    if (band != in_use) {
        image_page_solar_band_pick(band);
    } else if (band != shown) {
        image_page_request_manual_fetch(p);   /* its download failed or still runs: try again */
    }
    image_page_landscape_sun(p);              /* changes the texts only while there is no picture */
}

/* Presses and swipes stay inside the chooser. */
static lv_obj_t *chooser_box(lv_obj_t *parent, bool pressable)
{
    lv_obj_t *o = plain_box(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    if (pressable) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(o, chooser_touch_cb, LV_EVENT_PRESSING, NULL);
    }
    return o;
}

static void chooser_build(lv_obj_t *root)
{
    lv_obj_t *panel = chooser_box(root, true);
    s_chooser.panel = panel;
    lv_obj_set_size(panel, screen_w(), screen_h());
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(panel, chooser_dismiss_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(panel, chooser_deleted_cb, LV_EVENT_DELETE, NULL);

    s_chooser.title = ui_label(panel, "Choose a picture", &lv_font_montserrat_24, UI_COLOR_NONE);
    lv_obj_set_pos(s_chooser.title, LS_CH_X,
                   LS_CH_TITLE_Y + (LS_CH_TITLE_H - lv_font_montserrat_24.line_height) / 2);

    lv_obj_t *line[SUN_INST_COUNT];
    for (int i = 0; i < SUN_INST_COUNT; i++) {
        const int y = LS_CH_ROW_Y + i * LS_CH_ROW_STEP;
        s_chooser.row[i] = ui_label(panel, sun_inst_title((uint8_t)i), &lv_font_montserrat_20, UI_COLOR_NONE);
        lv_obj_set_pos(s_chooser.row[i], LS_CH_X, y + (LS_CH_BTN_H - lv_font_montserrat_20.line_height) / 2);
        line[i] = chooser_box(panel, false);
        lv_obj_set_pos(line[i], LS_CH_BTN_X, y);
        lv_obj_set_size(line[i], LV_SIZE_CONTENT, LS_CH_BTN_H);
        lv_obj_set_flex_flow(line[i], LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(line[i], LS_CH_BTN_GAP, 0);
    }
    for (int b = 0; b < SUN_BAND_COUNT; b++) {
        const sun_channel_t *ch = sun_channel((uint8_t)b);
        lv_obj_t *btn = chooser_box(line[ch->inst], true);
        lv_obj_set_size(btn, LV_SIZE_CONTENT, LS_CH_BTN_H);
        lv_obj_set_style_min_width(btn, LS_CH_BTN_MIN_W, 0);
        lv_obj_set_style_radius(btn, 12, 0);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(btn, chooser_pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)b);
        ui_label(btn, ch->chan, &lv_font_montserrat_20, UI_COLOR_NONE);
        s_chooser.btn[b] = btn;
    }
}

static void chooser_open_cb(lv_event_t *e)
{
    image_page_t *p = lv_event_get_user_data(e);
    if (s_chooser.timer) return;
    if (!s_chooser.panel) chooser_build(p->root);
    s_chooser.timer = lv_timer_create(chooser_tick_cb, LS_CH_TICK_MS, NULL);
    if (!s_chooser.timer) return;             /* without it nothing would close the panel */
    s_chooser.touch_ms = now_ms();
    chooser_theme();
    lv_obj_remove_flag(s_chooser.panel, LV_OBJ_FLAG_HIDDEN);
    nav_arbiter_notify_modal_open();
}

static void build(image_page_t *p, lv_obj_t *page_container, img_ls_comp_t comp)
{
    ls_ui_t *u = &s_ui[p->src];
    memset(u, 0, sizeof(*u));
    u->comp = comp;

    p->overlay_bar = full_layer(page_container);
    /* Children 0 and 1 of the page are the two crossfade images. The overlay is
     * child 2 again after a rebuild, below the marker and the loading state. */
    lv_obj_move_to_index(p->overlay_bar, 2);
    u->text = full_layer(p->overlay_bar);
    if (p->src == IMG_SRC_MOON) memset(&s_moon, 0, sizeof(s_moon));
    if (p->src == IMG_SRC_SOLAR) memset(&s_sun, 0, sizeof(s_sun));

    if (comp == IMG_LS_CHIPS) {
        build_chips(p, u);
    } else if (comp == IMG_LS_PANEL && p->src == IMG_SRC_GOES) {
        build_goes_panel(u);
    } else if (comp == IMG_LS_PANEL && p->src == IMG_SRC_MOON) {
        build_moon_panel(u);
    } else if (comp == IMG_LS_SUN) {
        build_sun(p, u);
    } else {
        build_strips(p, u);
        if (p->src == IMG_SRC_MOON) strips_no_wrap(u);
    }

    image_page_landscape_theme(p);
    image_page_landscape_caption(p, IMG_CAP_REGION, p->caption_shadow[IMG_CAP_REGION]);
    image_page_landscape_caption(p, IMG_CAP_STAMP,  p->caption_shadow[IMG_CAP_STAMP]);
    image_page_landscape_set_text(p, image_page_config_overlay(app_config_get(), p->src));
    image_page_landscape_moon(p);
}

/* The loop centres its own fitted picture on the panel on both animated pages, so
 * their composition places the text only. */
static void full_box(image_page_t *p)
{
    const image_rect_t full = { 0, 0, (int16_t)screen_w(), (int16_t)screen_h() };
    if (image_src_is_animated(p->src)) p->box = full;
}

static const char *failed_title(image_src_t src)
{
    switch (src) {
        case IMG_SRC_RADAR:  return "Could not load Weather Radar";
        case IMG_SRC_CLOUDS: return "Could not load Cloud Cover";
        default:             return "Could not load Custom Image";
    }
}

/* Before the first picture its size is unknown, so this builds the square
 * composition of the stored layout. */
void image_page_build_overlay_landscape(image_page_t *p, lv_obj_t *page_container)
{
    uint8_t layout = image_page_config_layout(app_config_get(), p->src);
    build(p, page_container, image_ls_pick(kind_of(p->src), layout, 0, 0, false, &p->box));
    full_box(p);

    if (!image_page_shows_error(p->src)) return;
    /* The second line is made only when there is text for it at creation. */
    lv_obj_t *s = nina_empty_state_create(page_container, ICON_CLOUD_OFF,
                                          failed_title(p->src), "Fetch failed", 0);
    s_failed[p->src].state  = s;
    s_failed[p->src].reason = s ? lv_obj_get_child(s, 2) : NULL;   /* icon, title, second line */
}

void image_page_landscape_failed(image_page_t *p, const char *reason)
{
    lv_obj_t *s = s_failed[p->src].state;
    if (!s) return;
    if (!reason || !reason[0]) {
        nina_empty_state_hide(s);
        return;
    }
    const bool waiting = image_page_error_is_wait(reason);
    set_label_if_changed(s_failed[p->src].reason, waiting ? "" : reason);
    nina_empty_state_set_title(s, waiting ? reason : failed_title(p->src));
    nina_empty_state_show(s);
}

/* Anchor the two chips to the picture inside its box. */
static void place_chips(image_page_t *p, const ls_ui_t *u, uint32_t lw, uint32_t lh, bool native)
{
    image_fit_t f;
    if (!image_ls_fit(lw, lh, (uint32_t)p->box.w, (uint32_t)p->box.h, native, &f)) return;

    bool goes   = (p->src == IMG_SRC_GOES);
    int  left   = p->box.x + (int)f.dst_x + (goes ? LS_CHIP_GOES_LEFT : LS_CHIP_INSET);
    int  right  = p->box.x + (int)(f.dst_x + f.out_w) - LS_CHIP_INSET;
    int  bottom = p->box.y + (int)(f.dst_y + f.out_h) - (goes ? LS_CHIP_GOES_BOT : LS_CHIP_INSET);

    lv_obj_align(u->chip[IMG_CAP_REGION], LV_ALIGN_BOTTOM_LEFT, left, bottom - screen_h());
    lv_obj_align(u->chip[IMG_CAP_STAMP], LV_ALIGN_BOTTOM_RIGHT, right - screen_w(), bottom - screen_h());
}

bool image_page_landscape_prepare(image_page_t *p, const app_config_t *cfg, uint32_t lw, uint32_t lh)
{
    ls_ui_t *u = &s_ui[p->src];
    /* The standard US radar picture has fine text in it: never enlarged. */
    const bool radar = p->src == IMG_SRC_RADAR;
    const uint8_t palette = radar ? radar_key_palette(cfg) : 0;
    const bool native = radar && palette == 0 && cfg->radar_map_style == 0 && cfg->radar_crop == 0;
    img_ls_comp_t comp = image_ls_pick(kind_of(p->src), image_page_config_layout(cfg, p->src),
                                       lw, lh, native, &p->box);
    full_box(p);
    const bool rebuild = comp != u->comp;
    if (rebuild) {
        if (p->src == IMG_SRC_SOLAR) chooser_close();
        lv_obj_delete(p->overlay_bar);
        build(p, p->root, comp);
    }
    if (radar && comp == IMG_LS_STRIPS) place_strips(u, native ? LS_STRIP_NATIVE_Y : LS_STRIP_Y);
    /* The loop calls this on every step and its chips never move. */
    if (comp == IMG_LS_CHIPS && (rebuild || !image_src_is_animated(p->src))) {
        place_chips(p, u, lw, lh, native);
    }
    key_update(u, palette);
    return native;
}

/* Same colour as the caption text next to them (image_page_caption_style()). */
static void ticks_theme(const ls_ui_t *u)
{
    const lv_color_t on = theme_is_red_night(current_theme) ? lv_color_hex(current_theme->text_color)
                                                            : lv_color_white();
    const lv_color_t off = draw_color(UI_THEME_COLOR(label_color));
    for (int i = 0; i < RADAR_RING_MAX; i++) {
        lv_obj_set_style_bg_color(lv_obj_get_child(u->ticks, i), i == u->tick_pos ? on : off, 0);
    }
}

void image_page_landscape_loop(image_page_t *p, int pos, int count)
{
    ls_ui_t *u = &s_ui[p->src];
    if (!u->ticks || (u->tick_pos == pos && u->tick_count == count)) return;
    u->tick_pos   = (int8_t)pos;
    u->tick_count = (int8_t)count;
    for (int i = 0; i < RADAR_RING_MAX; i++) {
        lv_obj_t *t = lv_obj_get_child(u->ticks, i);
        if (i < count) lv_obj_remove_flag(t, LV_OBJ_FLAG_HIDDEN);
        else           lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
    }
    if (count > 1) lv_obj_remove_flag(u->ticks, LV_OBJ_FLAG_HIDDEN);
    else           lv_obj_add_flag(u->ticks, LV_OBJ_FLAG_HIDDEN);
    ticks_theme(u);
}

void image_page_landscape_set_text(image_page_t *p, bool visible)
{
    lv_obj_t *t = s_ui[p->src].text;
    if (!t) return;
    if (visible) lv_obj_remove_flag(t, LV_OBJ_FLAG_HIDDEN);
    else         lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
}

void image_page_landscape_caption(image_page_t *p, int slot, const char *text)
{
    const ls_ui_t *u = &s_ui[p->src];
    if (!u->cap[slot] || p->src == IMG_SRC_MOON) return;

    char buf[sizeof(p->caption_shadow[0])];
    strlcpy(buf, text, sizeof(buf));
    const char *show = buf;
    if (slot == IMG_CAP_STAMP && strncmp(buf, STAMP_PREFIX, STAMP_PREFIX_LEN) == 0) {
        if (u->updated) {
            show = buf + STAMP_PREFIX_LEN;          /* the word is its own label */
        } else if (u->comp != IMG_LS_CHIPS) {
            buf[STAMP_PREFIX_LEN - 1] = '\n';       /* two lines in the strip */
        }
    }
    lv_label_set_text(u->cap[slot], show);

    /* No empty rounded box, and no "UPDATED" without a time. */
    lv_obj_t *partner = u->chip[slot];
    if (!partner && slot == IMG_CAP_STAMP) partner = u->updated;
    if (!partner) return;
    if (show[0]) lv_obj_remove_flag(partner, LV_OBJ_FLAG_HIDDEN);
    else         lv_obj_add_flag(partner, LV_OBJ_FLAG_HIDDEN);
}

static lv_point_t path_point(float x, float y)
{
    lv_point_t pt = { LS_MOON_PATH_X + (int)(x + 0.5f), LS_MOON_PATH_Y + (int)(y + 0.5f) };
    return pt;
}

/* The path points, the Moon's place on it now, and evenly spaced dots ahead. */
static void moon_path_points(ls_moon_draw_t *m)
{
    moon_path_t path;
    if (!moon_path_get(&path)) return;

    float peak = 0.0f;
    for (int i = 0; i < MOON_PATH_N; i++) {
        if (path.alt[i] > peak) peak = path.alt[i];
    }
    float y[MOON_PATH_N];
    for (int i = 0; i < MOON_PATH_N; i++) {
        y[i] = moon_path_py(path.alt[i], peak);
        m->pt[i] = path_point(moon_path_px(i), y[i]);
    }

    const float at = moon_path_pos(&path, (int64_t)time(NULL)) * (float)(MOON_PATH_N - 1);
    int seg = (int)at;
    if (seg > MOON_PATH_N - 2) seg = MOON_PATH_N - 2;
    const float f = at - (float)seg;
    const float mx = moon_path_px(seg) + (moon_path_px(seg + 1) - moon_path_px(seg)) * f;
    m->mark = path_point(mx, y[seg] + (y[seg + 1] - y[seg]) * f);
    m->seen = at > 0.0f ? seg + 1 : 0;

    /* Walk the whole path so the dots stay put while the Moon passes them. */
    float next = 0.0f;
    for (int i = 0; i < MOON_PATH_N - 1; i++) {
        const float x0 = moon_path_px(i);
        const float dx = moon_path_px(i + 1) - x0;
        const float dy = y[i + 1] - y[i];
        const float len = sqrtf(dx * dx + dy * dy);
        for (; next < len; next += LS_MOON_DOT_STEP) {
            const float x = x0 + dx * next / len;
            if (x > mx && m->dots < LS_MOON_DOT_MAX) {
                m->dot[m->dots++] = path_point(x, y[i] + dy * next / len);
            }
        }
        next -= len;
    }
    m->path = true;
}

/* Runs on every drag frame: a label or the drawing is touched only when it
 * really changed. */
void image_page_landscape_moon(image_page_t *p)
{
    const ls_ui_t *u = &s_ui[p->src];
    if (p->src != IMG_SRC_MOON || !u->text || lv_obj_has_flag(u->text, LV_OBJ_FLAG_HIDDEN)) return;
    const float cycle = moon_cycle_get();
    if (cycle < 0.0f) return;          /* nothing worked out yet: leave it blank */

    char name[24], pct[16], age[20], next[20], rise[20], set[20];
    moon_caption(name, sizeof(name), pct, sizeof(pct));
    moon_overlay_info(age, sizeof(age), next, sizeof(next), rise, sizeof(rise), set, sizeof(set));

    if (!s_moon.canvas) {
        char left[64], right[64];
        snprintf(left, sizeof(left), "%s\n%s\n%s", age, pct, name);
        snprintf(right, sizeof(right), "%s\n%s\n%s", next, rise, set);
        set_label_if_changed(u->cap[IMG_CAP_REGION], left);
        set_label_if_changed(u->cap[IMG_CAP_STAMP], right);
        return;
    }

    set_label_if_changed(u->cap[IMG_CAP_REGION], name);
    set_label_if_changed(u->cap[IMG_CAP_STAMP], pct);
    set_label_if_changed(s_moon.age, age);
    set_label_if_changed(s_moon.rise, rise);
    set_label_if_changed(s_moon.set, set);

    ls_moon_draw_t draw;
    memset(&draw, 0, sizeof(draw));    /* compared as bytes below */
    static const char *const names[4] = { "New", "First", "Full", "Last" };
    moon_next_t q[4];
    moon_next_quarters(cycle, q);
    for (int i = 0; i < 4; i++) {
        char days[8];
        moon_next_text(q[i].days, days, sizeof(days));
        set_label_if_changed(s_moon.name[i], names[q[i].quarter & 3]);
        set_label_if_changed(s_moon.days[i], days);
        draw.quarter[i] = q[i].quarter;
    }
    moon_path_points(&draw);
    if (memcmp(&draw, &s_moon.draw, sizeof(draw)) != 0) {
        memcpy(&s_moon.draw, &draw, sizeof(draw));
        lv_obj_invalidate(s_moon.canvas);
    }
}

static lv_color_t draw_color(uint32_t theme_color)
{
    if (theme_color == UI_COLOR_NONE) return lv_color_white();
    return lv_color_hex(app_config_apply_brightness(theme_color, app_config_get()->color_brightness));
}

static void moon_panel_theme(const ls_ui_t *u)
{
    lv_obj_t *const text[] = { u->cap[IMG_CAP_STAMP], s_moon.age, s_moon.rise, s_moon.set };
    for (size_t i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
        ui_set_theme_text_color(text[i], UI_THEME_COLOR(text_color));
    }
    ui_set_theme_text_color(u->cap[IMG_CAP_REGION], UI_THEME_COLOR(target_name_color));
    for (int i = 0; i < 4; i++) {
        ui_set_theme_text_color(s_moon.name[i], UI_THEME_COLOR(label_color));
        ui_set_theme_text_color(s_moon.days[i], UI_THEME_COLOR(text_color));
    }
    s_moon.col_dim    = draw_color(UI_THEME_COLOR(label_color));
    s_moon.col_lit    = draw_color(UI_THEME_COLOR(text_color));
    s_moon.col_ground = draw_color(UI_THEME_COLOR(bento_border));
    lv_obj_invalidate(s_moon.canvas);
}

void image_page_landscape_theme(image_page_t *p)
{
    ls_ui_t *u = &s_ui[p->src];
    nina_empty_state_apply_theme(s_failed[p->src].state, current_theme, app_config_get()->color_brightness);
    if (!u->text || !p->root) return;

    lv_color_t bg = current_theme ? lv_color_hex(current_theme->bg_main) : lv_color_black();
    lv_obj_set_style_bg_color(p->root, u->band ? bg : lv_color_black(), 0);

    if (u->band) {
        ui_set_theme_text_color(u->cap[IMG_CAP_REGION], UI_THEME_COLOR(target_name_color));
        ui_set_theme_text_color(u->band,                UI_THEME_COLOR(text_color));
        ui_set_theme_text_color(u->updated,             UI_THEME_COLOR(label_color));
        ui_set_theme_text_color(u->cap[IMG_CAP_STAMP],  UI_THEME_COLOR(text_color));
        return;
    }
    if (p->src == IMG_SRC_MOON && s_moon.canvas) {
        moon_panel_theme(u);
        return;
    }
    if (p->src == IMG_SRC_SOLAR && s_sun.arc) {
        sun_paint(u);
        return;
    }
    for (int i = 0; i < 2; i++) {
        image_page_caption_style(u->cap[i]);
        if (u->chip[i]) {
            lv_obj_set_style_pad_all(u->cap[i], 0, 0);   /* the chip has its own padding */
            lv_obj_set_style_bg_color(u->chip[i], bg, 0);
            lv_obj_set_style_bg_opa(u->chip[i], p->src == IMG_SRC_GOES ? 214 : 184, 0);
        }
        if (u->word[i]) {
            image_page_caption_style(u->word[i]);
            lv_obj_set_style_pad_all(u->word[i], 0, 0);
        }
    }
    if (u->ticks) ticks_theme(u);
    if (u->key) key_update(u, radar_key_palette(app_config_get()));
}

void image_page_landscape_leave(image_page_t *p)
{
    if (p->src == IMG_SRC_SOLAR) chooser_close();
    image_page_landscape_failed(p, NULL);
}
