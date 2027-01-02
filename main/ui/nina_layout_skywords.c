/**
 * @file nina_layout_skywords.c
 * @brief Layout 9 ("Horizon (Minimal)"), every panel family, one body.
 * The landscape panel changes sizes, places and tones only.
 *
 * The shared sky scene (nina_sky_scene.h) fills the whole safe area, and this
 * file writes the words: the target name in the bottom-left corner (wrapping
 * to more lines for a long name), the filter, picture count and seconds
 * stacked in the bottom-right corner, the flip line beside the flip mark, and
 * the rig word ("resting", "moving", "flipping") in the top-right corner. A
 * safety shield at the bottom centre stands in for the scene's word "Unsafe".
 * On a round panel the corners are those of the square inscribed in the safe
 * disc, so the blocks sit on the glass, and the shield stands below them.
 *
 * The flip line is the one moving label (sw_place(), run from update() and from
 * the scene's moved callback while the view flies or the mount moves). It tries
 * fixed spots (three, four on landscape) and scores each one: off the glass,
 * over the telescope, over a drawn mark, over anything else this page shows. It
 * hides when the best spot still covers one of those. The spot it used last
 * time gets a bonus, so it stays put unless that spot really went bad.
 *
 * The seconds have ONE writer: p->alt.elapsed_cb (sw_elapsed_cb), the spine's
 * 200 ms tick, which also feeds the scene's exposure ring.
 *
 * Full-refresh panel: every text, colour, position and flag write below is
 * compared first, so an unchanged value never repaints the screen.
 *
 * All entry points run with the LVGL display lock held by the caller; update()
 * also runs inside the caller's nina_client lock.
 */

#include "nina_layout_alt.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "themes.h"
#include "ui_text_fit.h"
#include "nina_sky_scene.h"
#include "nina_sky_words.h"
#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "nina_layout_common_landscape.h"
#endif

LV_FONT_DECLARE(lv_font_hanken_bold_28);
LV_FONT_DECLARE(lv_font_hanken_bold_52);
LV_FONT_DECLARE(lv_font_material_safety);

#if CONFIG_NINA_FAMILY_LANDSCAPE

/* ---- design tokens (panel pixels, sw_sc() does not scale them) ---------- */

#define SW_CYAN         0x00ffff   /* mixed into the text colour */
#define SW_COUNT_OPA    LV_OPA_COVER

#define SW_FONT_NAME    (&lv_font_montserrat_30)   /* first of sw_name_ladder */
#define SW_FONT_COUNT   (&lv_font_montserrat_28)
#define SW_FONT_RISE    (&lv_font_montserrat_44)   /* "up at 18:07" */
#define SW_FONT_FILTER  (&lv_font_montserrat_28)
#define SW_FONT_SECS    (&lv_font_hanken_bold_52)  /* digits, space, "/" and "s" only */
#define SW_FONT_FLIP    (&lv_font_montserrat_26)
#define SW_FONT_RIG     (&lv_font_montserrat_26)

#define SW_EDGE_X       32         /* both corner blocks from the panel side */
#define SW_NAME_BOTTOM  24         /* name from the panel bottom */
#define SW_STATS_BOTTOM 20         /* right block from the panel bottom */
#define SW_NAME_W       400
#define SW_NAME_H       108
#define SW_STATS_GAP    4
#define SW_SECS_PAD_TOP 10

#define SW_FLIP_BELOW   60
#define SW_RIG_TOP      20

#else

/* ---- design tokens (720 px reference) ----------------------------------- */

#define SW_AMBER        0xf4b860
#define SW_CYAN         0x6fd3e0
#define SW_COUNT_OPA    217        /* 85 % */

#define SW_FONT_NAME    (&lv_font_montserrat_26)
#define SW_FONT_COUNT   (&lv_font_montserrat_24)
#define SW_FONT_FILTER  (&lv_font_montserrat_26)
#define SW_FONT_SECS    (&lv_font_hanken_bold_28)
#define SW_FONT_FLIP    (&lv_font_montserrat_24)
#define SW_FONT_RIG     (&lv_font_montserrat_24)

#define SW_CORNER_PAD   16         /* corner blocks: inset past the safe inset */
#define SW_NAME_MIN_W   160
#define SW_STATS_GAP    2

#define SW_RIG_TOP      36         /* square: under the "Last update" badge */

#define SW_ICON_SAFE    "\xee\xa3\xa8"   /* U+E8E8 verified_user */
#define SW_ICON_UNSAFE  "\xef\x80\x92"   /* U+F012 gpp_bad */
#define SW_ICON_UNKNOWN "\xef\x80\x94"   /* U+F014 gpp_maybe */

#endif

/* Round panel: width kept free of the name for the bottom-right block. */
#define SW_STATS_RESERVE 230

/* Shield (one font size, so no scaling), centred and as low as it goes. The
 * pier can reach down here, so the shield has a plate of its own. */
#define SW_SHIELD_W     40
#define SW_SHIELD_H     34
#define SW_SHIELD_LOW   6          /* under it, to the panel edge */
#define SW_SHIELD_RIM   16         /* under it, to the safe disc at its middle */
#define SW_SHIELD_GAP   12         /* free width on each side */

/* Spot offsets from the anchor. */
#define SW_FLIP_ABOVE   24
#define SW_FLIP_SIDE    24
#define SW_RIG_GROW     8

/* Scores. */
#define SW_PEN_OFF      1000
#define SW_PEN_RIG      300
#define SW_PEN_MARK     150
#define SW_PEN_LABEL    100
#define SW_BONUS_PREV   60

#define SW_N_SPOTS      3
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define SW_N_FLIP_SPOTS 4
#else
#define SW_N_FLIP_SPOTS SW_N_SPOTS
#endif

#define SW_N_PLACED     5          /* name, right block, badge, rig word, shield */

/* Per-instance state. */
static uint8_t  s_sw_choice[MAX_NINA_INSTANCES];   /* the flip line's last spot */
static int      s_sw_secs[MAX_NINA_INSTANCES];
static float    s_sw_total[MAX_NINA_INSTANCES];
static float    s_sw_cur[MAX_NINA_INSTANCES];   /* last polled exposure_current */
static bool     s_sw_run[MAX_NINA_INSTANCES];   /* a picture is running now */
static uint32_t s_sw_fc[MAX_NINA_INSTANCES];
static char     s_sw_name[MAX_NINA_INSTANCES][64];
static bool     s_sw_flip_on[MAX_NINA_INSTANCES];
static bool     s_sw_rig_on[MAX_NINA_INSTANCES];

/* ---- forward declarations ----------------------------------------------- */

static int       sw_inst(const dashboard_page_t *p);
static int       sw_sc(int v);
static bool      sw_red(void);
static uint32_t  sw_dim(uint32_t color, int gb);
static bool      sw_filter_known(const char *filter);
static uint32_t  sw_filter_color(const char *filter, int inst, int gb);
static void      sw_show(lv_obj_t *obj, bool show);
static void      sw_set_text(lv_obj_t *lbl, const char *text);
static void      sw_set_color(lv_obj_t *obj, uint32_t rgb);
static lv_obj_t *sw_label(lv_obj_t *parent, const lv_font_t *font, const char *text);
static lv_obj_t *sw_group(lv_obj_t *parent, lv_flex_flow_t flow);
static void      sw_hero_write(dashboard_page_t *p);
static void      sw_set_name(dashboard_page_t *p, const char *name);
static void      sw_box(lv_area_t *a, int x, int y, int w, int h);
static bool      sw_overlap(const lv_area_t *a, const lv_area_t *b);
static int       sw_pick(const dashboard_page_t *p, const lv_point_t *spots, int n_spots,
                         int w, int h, uint8_t prev, const lv_area_t *rig, const lv_area_t *placed,
                         int n_placed, int *score_out);
static void      sw_move(lv_obj_t *obj, int x, int y);
#if !CONFIG_NINA_FAMILY_LANDSCAPE
static uint32_t  sw_fixed(uint32_t raw, int gb);
static int       sw_corner_inset(void);
#endif
static uint32_t  sw_name_rgb(int gb);
static uint32_t  sw_word_rgb(int gb);
static int       sw_name_width(void);
static int       sw_edge_x(void);
static int       sw_shield_y(void);
static void      sw_shield_write(lv_obj_t *lbl, const nina_client_t *d, int gb);
static void      sw_place(dashboard_page_t *p);
static void      sw_moved_cb(void *user);
static void      sw_elapsed_cb(dashboard_page_t *p, int secs);
static void      sw_theme_page(dashboard_page_t *p, int gb);

/* ---- small helpers ------------------------------------------------------ */

static int sw_inst(const dashboard_page_t *p)
{
    int i = p ? p->alt.inst : 0;
    if (i < 0) {
        i = 0;
    }
    if (i >= MAX_NINA_INSTANCES) {
        i = MAX_NINA_INSTANCES - 1;
    }
    return i;
}

static int sw_sc(int v)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return v;
#else
    return (v * screen_size() + 360) / 720;
#endif
}

static bool sw_red(void)
{
    return current_theme && theme_is_red_night(current_theme);
}

static uint32_t sw_dim(uint32_t color, int gb)
{
    return app_config_apply_brightness(color, gb);
}

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static uint32_t sw_fixed(uint32_t raw, int gb)
{
    return sw_dim(sw_red() ? theme_red_luma(raw) : raw, gb);
}
#endif

/* Target name and picture count. */
static uint32_t sw_name_rgb(int gb)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return nina_land_mix(current_theme->filter_text_color, 0.70f, gb);
#else
    return sw_fixed(SW_AMBER, gb);
#endif
}

/* Flip line and rig word. */
static uint32_t sw_word_rgb(int gb)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return nina_land_mix(sw_red() ? current_theme->filter_text_color : SW_CYAN, 0.55f, gb);
#else
    return sw_fixed(SW_CYAN, gb);
#endif
}

static bool sw_filter_known(const char *filter)
{
    return filter && filter[0] != '\0' && strcmp(filter, "--") != 0;
}

static uint32_t sw_filter_color(const char *filter, int inst, int gb)
{
    if (!current_theme) {
        return sw_dim(0x808080, gb);
    }
    if (sw_red()) {
        return sw_dim(current_theme->text_color, gb);
    }
    if (sw_filter_known(filter)) {
        return app_config_get_filter_color(filter, inst);
    }
    return sw_dim(current_theme->label_color, gb);
}

static void sw_show(lv_obj_t *obj, bool show)
{
    if (!obj) {
        return;
    }
    const bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (show && hidden) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else if (!show && !hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void sw_set_text(lv_obj_t *lbl, const char *text)
{
    if (!lbl || !text) {
        return;
    }
    if (strcmp(lv_label_get_text(lbl), text) == 0) {
        return;
    }
    lv_label_set_text(lbl, text);
}

static void sw_set_color(lv_obj_t *obj, uint32_t rgb)
{
    if (!obj) {
        return;
    }
    const lv_color_t c = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_text_color(obj, LV_PART_MAIN), c)) {
        return;
    }
    lv_obj_set_style_text_color(obj, c, 0);
}

/* Content-sized one-line label. */
static lv_obj_t *sw_label(lv_obj_t *parent, const lv_font_t *font, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, text ? text : "");
    return l;
}

/* Transparent, content-sized flex group. */
static lv_obj_t *sw_group(lv_obj_t *parent, lv_flex_flow_t flow)
{
    lv_obj_t *g = lv_obj_create(parent);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, flow);
    lv_obj_set_flex_align(g, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    return g;
}

/* Target name; the label is a fixed-width wrapping label (sw_name_width()),
 * so a long name takes more lines. Only rewritten when the name changes. */
static void sw_set_name(dashboard_page_t *p, const char *name)
{
    lv_obj_t *l = p->alt.lbl_target;
    if (!l || !name) {
        return;
    }
    const int inst = sw_inst(p);
    if (strncmp(s_sw_name[inst], name, sizeof(s_sw_name[inst]) - 1) == 0) {
        return;
    }
    strncpy(s_sw_name[inst], name, sizeof(s_sw_name[inst]) - 1);
    s_sw_name[inst][sizeof(s_sw_name[inst]) - 1] = '\0';
    ui_label_set_text(l, name);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* Largest face that fits, then only as high as the text: the block stands
     * on its bottom edge. */
    static const lv_font_t *const ladder[] = {
        &lv_font_montserrat_30, &lv_font_montserrat_28, &lv_font_montserrat_26,
    };
    nina_land_fit_wrapped(l, ladder, 3, SW_NAME_W, SW_NAME_H);
    lv_point_t size;
    lv_text_get_size(&size, name, lv_obj_get_style_text_font(l, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(l, LV_PART_MAIN),
                     lv_obj_get_style_text_line_space(l, LV_PART_MAIN),
                     SW_NAME_W, LV_TEXT_FLAG_NONE);
    lv_obj_set_height(l, LV_MIN(size.y, SW_NAME_H));
#endif
}

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* Inset of the two bottom corners from the panel edge: the safe inset plus a
 * pad on a square panel; on a round one the inset of the square inscribed in
 * the safe disc, so a block growing inward from the corner stays on the glass. */
static int sw_corner_inset(void)
{
    if (SCREEN_ROUND) {
        const int r = screen_safe_radius();
        return screen_center() - (int)((float)r * 0.7071f) + sw_sc(8);
    }
    return screen_safe_inset() + sw_sc(SW_CORNER_PAD);
}
#endif

/* The left and right blocks and the rig word from the panel side. */
static int sw_edge_x(void)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return SW_EDGE_X;
#else
    return sw_corner_inset();
#endif
}

/* Top of the shield. On a round panel that is below both corner blocks. */
static int sw_shield_y(void)
{
    if (SCREEN_ROUND) {
        return screen_center() + screen_safe_radius() - SW_SHIELD_RIM - SW_SHIELD_H;
    }
    return screen_h() - SW_SHIELD_LOW - SW_SHIELD_H;
}

static void sw_shield_write(lv_obj_t *lbl, const nina_client_t *d, int gb)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    nina_land_shield_write(lbl, d, gb);
#else
    const char *icon = SW_ICON_UNKNOWN;
    uint32_t rgb = sw_red() ? current_theme->label_color : 0x999999;
    if (d->safety_connected) {
        icon = d->safety_is_safe ? SW_ICON_SAFE : SW_ICON_UNSAFE;
        if (d->safety_is_safe) {
            rgb = sw_red() ? 0x7f1d1d : 0x4CAF50;
        } else {
            rgb = sw_red() ? 0xff0000 : 0xF44336;
        }
    }
    sw_set_text(lbl, icon);
    sw_set_color(lbl, sw_dim(rgb, gb));
#endif
}

/* Wrap width of the name: on a round panel what the bottom-right block leaves
 * free, on a square one what the shield leaves free. */
static int sw_name_width(void)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return SW_NAME_W;
#else
    int w = SCREEN_ROUND
                ? screen_w() - 2 * sw_corner_inset() - sw_sc(SW_STATS_RESERVE)
                : (screen_w() - SW_SHIELD_W) / 2 - SW_SHIELD_GAP - sw_corner_inset();
    if (w < sw_sc(SW_NAME_MIN_W)) {
        w = sw_sc(SW_NAME_MIN_W);
    }
    return w;
#endif
}

static void sw_box(lv_area_t *a, int x, int y, int w, int h)
{
    a->x1 = x;
    a->y1 = y;
    a->x2 = x + w - 1;
    a->y2 = y + h - 1;
}

static bool sw_overlap(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

/* Lowest score over @p n_spots spots (ties to the lower index). @p rig NULL =
 * do not score against the telescope. */
static int sw_pick(const dashboard_page_t *p, const lv_point_t *spots, int n_spots,
                   int w, int h, uint8_t prev, const lv_area_t *rig, const lv_area_t *placed,
                   int n_placed, int *score_out)
{
    int best = 0;
    int best_score = 0;
    for (int i = 0; i < n_spots; i++) {
        lv_area_t box;
        sw_box(&box, (int)spots[i].x, (int)spots[i].y, w, h);
        int score = 0;
        if (!nina_sky_scene_box_fits(p->alt.sky, &box)) {
            score += SW_PEN_OFF;
        }
        if (rig && sw_overlap(&box, rig)) {
            score += SW_PEN_RIG;
        }
        if (nina_sky_scene_box_hits_marks(p->alt.sky, &box)) {
            score += SW_PEN_MARK;
        }
        for (int k = 0; k < n_placed; k++) {
            if (sw_overlap(&box, &placed[k])) {
                score += SW_PEN_LABEL;
            }
        }
        if (i == (int)prev) {
            score -= SW_BONUS_PREV;
        }
        if (i == 0 || score < best_score) {
            best = i;
            best_score = score;
        }
    }
    *score_out = best_score;
    return best;
}

static void sw_move(lv_obj_t *obj, int x, int y)
{
    if (!obj) {
        return;
    }
    if (lv_obj_get_x(obj) == x && lv_obj_get_y(obj) == y) {
        return;
    }
    lv_obj_set_pos(obj, x, y);
}

/* ---- placement ---------------------------------------------------------- */

static void sw_place(dashboard_page_t *p)
{
    if (!p || !p->alt.grp_mid) {
        return;
    }
    const int inst = sw_inst(p);
    nina_sky_scene_t *sky = p->alt.sky;

    lv_area_t placed[SW_N_PLACED] = { { 0, 0, 0, 0 } };
    int n_placed = 0;

    /* The telescope box, grown, for the flip line. */
    lv_area_t rig_box = { 0, 0, 0, 0 };
    bool have_rig = false;
    if (sky) {
        nina_sky_anchor_t ra;
        have_rig = nina_sky_scene_anchor(sky, NINA_SKY_ANCHOR_RIG, &ra);
        nina_sky_scene_rig_box(sky, &rig_box);
    }
    lv_area_t rig_grown = { 0, 0, 0, 0 };
    if (have_rig) {
        rig_grown.x1 = rig_box.x1 - SW_RIG_GROW;
        rig_grown.y1 = rig_box.y1 - SW_RIG_GROW;
        rig_grown.x2 = rig_box.x2 + SW_RIG_GROW;
        rig_grown.y2 = rig_box.y2 + SW_RIG_GROW;
    }

    /* 1: the target name in the bottom-left corner, the count and the
     * filter/seconds row in the bottom-right corner. */
    const int inset_x = sw_edge_x();
    {
#if CONFIG_NINA_FAMILY_LANDSCAPE
        const int name_bottom = SW_NAME_BOTTOM;
        const int stats_bottom = SW_STATS_BOTTOM;
#else
        const int name_bottom = inset_x;
        const int stats_bottom = inset_x;
#endif

        lv_obj_t *name = p->alt.grp_mid;
        lv_obj_update_layout(name);
        int w = (int)lv_obj_get_width(name);
        int h = (int)lv_obj_get_height(name);
        int x = inset_x;
        int y = screen_h() - name_bottom - h;
        sw_move(name, x, y);
        sw_show(name, true);
        sw_box(&placed[n_placed++], x, y, w, h);

        lv_obj_t *st = p->alt.grp_bottom;
        if (st) {
            lv_obj_update_layout(st);
            const bool any = (p->alt.lbl_count && !lv_obj_has_flag(p->alt.lbl_count, LV_OBJ_FLAG_HIDDEN)) ||
                             (p->alt.grp_top && !lv_obj_has_flag(p->alt.grp_top, LV_OBJ_FLAG_HIDDEN));
            w = (int)lv_obj_get_width(st);
            h = (int)lv_obj_get_height(st);
            x = screen_w() - inset_x - w;
            y = screen_h() - stats_bottom - h;
            sw_move(st, x, y);
            sw_show(st, any);
            if (any) {
                sw_box(&placed[n_placed++], x, y, w, h);
            }
        }
    }

    /* The "Last update" badge, while it shows. */
    if (p->lbl_stale && !lv_obj_has_flag(p->lbl_stale, LV_OBJ_FLAG_HIDDEN)) {
        sw_box(&placed[n_placed++], (int)lv_obj_get_x(p->lbl_stale), (int)lv_obj_get_y(p->lbl_stale),
               (int)lv_obj_get_width(p->lbl_stale), (int)lv_obj_get_height(p->lbl_stale));
    }

    /* The rig word in the top-right corner, and the shield. */
    {
        lv_obj_t *lbl = p->alt.lbl_caption[0];
        const bool on = lbl && s_sw_rig_on[inst];
        if (on) {
            const int w = (int)lv_obj_get_width(lbl);
            const int h = (int)lv_obj_get_height(lbl);
            const int x = screen_w() - inset_x - w;
            const int y = SCREEN_ROUND ? inset_x : sw_sc(SW_RIG_TOP);
            sw_move(lbl, x, y);
            sw_box(&placed[n_placed++], x, y, w, h);
        }
        sw_show(lbl, on);
        sw_box(&placed[n_placed++], (screen_w() - SW_SHIELD_W) / 2, sw_shield_y(),
               SW_SHIELD_W, SW_SHIELD_H);
    }

    /* 2: the flip line, hidden when every spot covers something. */
    {
        lv_obj_t *lbl = p->alt.lbl_flip;
        nina_sky_anchor_t a;
        bool shown = false;
        if (lbl && sky && s_sw_flip_on[inst] &&
            nina_sky_scene_anchor(sky, NINA_SKY_ANCHOR_FLIP, &a)) {
            const int w = (int)lv_obj_get_width(lbl);
            const int h = (int)lv_obj_get_height(lbl);
            const int above = sw_sc(SW_FLIP_ABOVE);
            const int side  = sw_sc(SW_FLIP_SIDE);
            const lv_point_t spots[SW_N_FLIP_SPOTS] = {
                { (int32_t)(a.x - w / 2),        (int32_t)(a.y - above - h) },
#if CONFIG_NINA_FAMILY_LANDSCAPE
                { (int32_t)(a.x - w / 2),        (int32_t)(a.y + SW_FLIP_BELOW) },
#endif
                { (int32_t)(a.x + side),         (int32_t)(a.y - h / 2) },
                { (int32_t)(a.x - side - w),     (int32_t)(a.y - h / 2) },
            };
            int score;
            const int pick = sw_pick(p, spots, SW_N_FLIP_SPOTS, w, h,
                                     s_sw_choice[inst],
                                     have_rig ? &rig_grown : NULL, placed, n_placed,
                                     &score);
            bool ok = score < SW_PEN_RIG;
            /* Better no flip line than one over other words or the shield. */
            lv_area_t box;
            sw_box(&box, (int)spots[pick].x, (int)spots[pick].y, w, h);
            for (int k = 0; k < n_placed && ok; k++) {
                ok = !sw_overlap(&box, &placed[k]);
            }
            if (ok) {
                s_sw_choice[inst] = (uint8_t)pick;
                sw_move(lbl, (int)spots[pick].x, (int)spots[pick].y);
                shown = true;
            }
        }
        sw_show(lbl, shown);
    }
}

static void sw_moved_cb(void *user)
{
    sw_place((dashboard_page_t *)user);
}

/* ---- the seconds -------------------------------------------------------- */

/* Sole writer of the seconds text; called by the tick and by update(). */
static void sw_hero_write(dashboard_page_t *p)
{
    const int inst = sw_inst(p);

    if (p->alt.lbl_hero) {
        char buf[32];
        buf[0] = '\0';
        const int v = nina_sky_words_secs(s_sw_run[inst], s_sw_secs[inst], s_sw_cur[inst]);
        if (v >= 0 && s_sw_total[inst] > 0.0f) {
            float t = s_sw_total[inst];
            if (t > 99999.0f) {
                t = 99999.0f;
            }
            int ti = (int)(t + 0.5f);
            if (ti < 1) {
                ti = 1;
            }
            snprintf(buf, sizeof(buf), "%d / %d s", v, ti);
        }
        const char *cur = lv_label_get_text(p->alt.lbl_hero);
        if (strcmp(cur, buf) != 0) {
            const bool resize = strlen(cur) != strlen(buf);
            lv_label_set_text(p->alt.lbl_hero, buf);
            if (resize) {
                sw_place(p);
            }
        }
    }
}

static void sw_elapsed_cb(dashboard_page_t *p, int secs)
{
    if (!p) {
        return;
    }
    const int inst = sw_inst(p);
    s_sw_secs[inst] = secs;
    sw_hero_write(p);

    if (p->alt.sky) {
        float frac = -1.0f;
        if (secs >= 0 && p->cached_total > 0.0f) {
            frac = (float)secs / p->cached_total;
        }
        nina_sky_scene_set_exposure(p->alt.sky, frac, s_sw_fc[inst]);
    }
}

/* ---- create ------------------------------------------------------------- */

void nina_layout_skywords_create(dashboard_page_t *p, lv_obj_t *parent, int page_index)
{
    if (!p || !parent) {
        return;
    }

    p->alt.inst = page_index;
    const int inst = sw_inst(p);
    s_sw_choice[inst]   = 0;
    s_sw_secs[inst]     = -1;
    s_sw_total[inst]    = 0.0f;
    s_sw_cur[inst]      = 0.0f;
    s_sw_run[inst]      = false;
    s_sw_fc[inst]       = 0;
    s_sw_name[inst][0]  = '\0';
    s_sw_flip_on[inst]  = false;
    s_sw_rig_on[inst]   = false;

    const int gb = app_config_get()->color_brightness;

    lv_obj_set_layout(parent, LV_LAYOUT_NONE);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_gap(parent, 0, 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* The scene first, so every word below draws over it. */
    {
        const nina_sky_scene_opts_t opts = {
            .ground_band_top = 0,
            .no_unsafe_word = true,
        };
        p->alt.sky = nina_sky_scene_create(parent, &opts, page_index);
    }

    /* Target name, bottom-left: a fixed-width label that wraps a long name. */
    p->alt.grp_mid = sw_group(parent, LV_FLEX_FLOW_COLUMN);
    nina_dashboard_bind_tap(p->alt.grp_mid, NINA_TAP_SEQUENCE);

    p->alt.lbl_target = sw_label(p->alt.grp_mid, SW_FONT_NAME, "");
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_label_set_long_mode(p->alt.lbl_target, LV_LABEL_LONG_DOT);
#else
    lv_label_set_long_mode(p->alt.lbl_target, LV_LABEL_LONG_WRAP);
#endif
    lv_obj_set_width(p->alt.lbl_target, sw_name_width());
    sw_set_name(p, "----");

    /* Filter, count, then the seconds: bottom-right, right aligned. */
    p->alt.grp_bottom = sw_group(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p->alt.grp_bottom, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_gap(p->alt.grp_bottom, sw_sc(SW_STATS_GAP), 0);
    nina_dashboard_bind_tap(p->alt.grp_bottom, NINA_TAP_SEQUENCE);

    p->alt.lbl_filter = sw_label(p->alt.grp_bottom, SW_FONT_FILTER, "");
    /* A very long filter name wraps before it reaches the name or the shield. */
    lv_obj_set_style_max_width(p->alt.lbl_filter,
        SCREEN_ROUND ? sw_sc(SW_STATS_RESERVE) - SW_SHIELD_GAP
                     : (screen_w() - SW_SHIELD_W) / 2 - SW_SHIELD_GAP - sw_edge_x(), 0);
    sw_show(p->alt.lbl_filter, false);

    p->alt.lbl_count = sw_label(p->alt.grp_bottom, SW_FONT_COUNT, "");
    lv_obj_set_style_text_opa(p->alt.lbl_count, SW_COUNT_OPA, 0);
    sw_show(p->alt.lbl_count, false);

    p->alt.grp_top = sw_group(p->alt.grp_bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(p->alt.grp_top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_pad_top(p->alt.grp_top, SW_SECS_PAD_TOP, 0);
#endif
    p->alt.lbl_hero = sw_label(p->alt.grp_top, SW_FONT_SECS, "");
    sw_show(p->alt.grp_top, false);

    /* Flip line and rig word, positioned by sw_place(). */
    p->alt.lbl_flip = sw_label(parent, SW_FONT_FLIP, "");
    nina_dashboard_bind_tap(p->alt.lbl_flip, NINA_TAP_FLIP);
    sw_show(p->alt.lbl_flip, false);

    p->alt.lbl_caption[0] = sw_label(parent, SW_FONT_RIG, "");
    sw_show(p->alt.lbl_caption[0], false);

    /* Safety shield, written by update(). */
    p->alt.lbl_safety = sw_label(parent, &lv_font_material_safety, "");
    lv_label_set_long_mode(p->alt.lbl_safety, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(p->alt.lbl_safety, SW_SHIELD_W, SW_SHIELD_H);
    lv_obj_set_pos(p->alt.lbl_safety, (screen_w() - SW_SHIELD_W) / 2, sw_shield_y());
    lv_obj_set_style_text_align(p->alt.lbl_safety, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(p->alt.lbl_safety, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(p->alt.lbl_safety, LV_OPA_70, 0);
    lv_obj_set_style_radius(p->alt.lbl_safety, 8, 0);

    if (p->alt.sky) {
        nina_sky_scene_set_moved_cb(p->alt.sky, sw_moved_cb, p);
    }
    p->alt.elapsed_cb = sw_elapsed_cb;

    sw_theme_page(p, gb);
    sw_place(p);
}

/* ---- theme -------------------------------------------------------------- */

static void sw_theme_page(dashboard_page_t *p, int gb)
{
    if (!p || !current_theme) {
        return;
    }
    const int inst = sw_inst(p);

    sw_set_color(p->alt.lbl_target, sw_name_rgb(gb));
    sw_set_color(p->alt.lbl_count, sw_name_rgb(gb));
    sw_set_color(p->alt.lbl_hero, sw_dim(current_theme->text_color, gb));
    sw_set_color(p->alt.lbl_flip, sw_word_rgb(gb));
    sw_set_color(p->alt.lbl_caption[0], sw_word_rgb(gb));
    /* The shield gets its own tone back with the next poll. */
    sw_set_color(p->alt.lbl_safety, sw_dim(current_theme->label_color, gb));

    const char *filter = p->alt.lbl_filter ? lv_label_get_text(p->alt.lbl_filter) : NULL;
    s_sw_fc[inst] = sw_filter_color(filter, inst, gb);
    sw_set_color(p->alt.lbl_filter, s_sw_fc[inst]);

    if (p->alt.sky) {
        nina_sky_scene_apply_theme(p->alt.sky, gb);
    }
}

void nina_layout_skywords_apply_theme(dashboard_page_t *p)
{
    if (!p) {
        return;
    }
    sw_theme_page(p, app_config_get()->color_brightness);
}

/* ---- update ------------------------------------------------------------- */

void nina_layout_skywords_update(dashboard_page_t *p, const nina_client_t *d,
                                 int instance_idx, int gb)
{
    if (!p || !d || !current_theme) {
        return;
    }

    p->alt.inst = instance_idx;
    const int inst = sw_inst(p);
    sw_shield_write(p->alt.lbl_safety, d, gb);

    if (p->alt.sky) {
        nina_sky_scene_update(p->alt.sky, d, instance_idx, gb);
    }
    const nina_sky_info_t *info = p->alt.sky ? nina_sky_scene_info(p->alt.sky) : NULL;
    const sky_activity_t act = info ? info->activity
                                    : (d->is_exposing ? SKY_ACT_EXPOSING : SKY_ACT_RESTING);

    s_sw_total[inst] = d->exposure_total;
    s_sw_cur[inst]   = d->exposure_current;
    s_sw_run[inst]   = (act == SKY_ACT_EXPOSING);
    if (!s_sw_run[inst]) {
        s_sw_secs[inst] = -1;   /* the tick's last value belongs to the finished picture */
    }
    sw_hero_write(p);

    sw_set_name(p, (d->target_name[0] != '\0') ? d->target_name : "----");

    /* Count row, or "up at HH:MM" while the target is down. */
    {
        char buf[32];
        buf[0] = '\0';
        bool show = false;
        if (info && info->target_known && !info->target_up) {
            char t[8];
            if (info->rise_known &&
                nina_sky_scene_clock_after(p->alt.sky, info->hours_to_rise, t, sizeof(t))) {
                snprintf(buf, sizeof(buf), "up at %s", t);
                show = true;
            }
        } else {
            show = nina_sky_words_count(d, buf, sizeof(buf));
        }
#if CONFIG_NINA_FAMILY_LANDSCAPE
        {
            const lv_font_t *face = (info && info->target_known && !info->target_up)
                                    ? SW_FONT_RISE : SW_FONT_COUNT;
            if (lv_obj_get_style_text_font(p->alt.lbl_count, LV_PART_MAIN) != face) {
                lv_obj_set_style_text_font(p->alt.lbl_count, face, 0);
            }
        }
#endif
        if (show) {
            sw_set_text(p->alt.lbl_count, buf);
        }
        sw_show(p->alt.lbl_count, show);
    }

    /* Filter (above the count) and the seconds row: only while a picture
     * runs on the target. */
    {
        const bool known = sw_filter_known(d->current_filter);
        sw_set_text(p->alt.lbl_filter, known ? d->current_filter : "");
        s_sw_fc[inst] = sw_filter_color(known ? d->current_filter : NULL, instance_idx, gb);
        sw_set_color(p->alt.lbl_filter, s_sw_fc[inst]);

        const bool row = act == SKY_ACT_EXPOSING && info && info->on_target;
        sw_show(p->alt.lbl_filter, known && row);
        sw_show(p->alt.grp_top, row);
    }

    /* Flip line. */
    s_sw_flip_on[inst] = info && info->flip_known && act != SKY_ACT_FLIPPING;
    if (s_sw_flip_on[inst]) {
        char buf[32];
        nina_sky_words_flip(p->alt.sky, info->minutes_to_flip, buf, sizeof(buf));
        sw_set_text(p->alt.lbl_flip, buf);
    }

    /* Rig word. */
    {
        const char *word = NULL;
        switch (act) {
            case SKY_ACT_RESTING:
                word = "resting";
                break;
            case SKY_ACT_MOVING:
                word = "moving";
                break;
            case SKY_ACT_FLIPPING:
                word = "flipping";
                break;
            default:
                break;
        }
        s_sw_rig_on[inst] = word != NULL;
        if (word) {
            sw_set_text(p->alt.lbl_caption[0], word);
        }
    }

    sw_place(p);
}
