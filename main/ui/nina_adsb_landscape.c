/**
 * @file nina_adsb_landscape.c
 * @brief ADS-B page on the 1024x600 landscape panel: widget construction and
 *        placement only. Compiled for the landscape family only.
 *
 * Mockups: docs/mockups/landscape-7b/imagery/adsb-dome.html (Sky Dome),
 * adsb-scope.html (Radar Scope), adsb.html (Radar Scope with aircraft list),
 * adsb-board.html and adsb-clear.html (Board).
 *
 * Same split as nina_adsb_round.c: nina_adsb.c shows and hides per view, writes
 * every changing string and sets every colour. The three disc views share one
 * disc on the right; the text panel left of it differs.
 *
 * x is a panel pixel; vertical positions are text baselines (panel pixels),
 * except for boxes, which are given by their outer rectangle.
 *
 * Runs with the LVGL display lock held by the caller.
 */

#include "nina_adsb_internal.h"
#include "screen_geom.h"
#include "ui_landscape.h"

LV_FONT_DECLARE(lv_font_montserrat_64);
LV_FONT_DECLARE(lv_font_montserrat_96);

#define DISC_CX      724
#define DISC_CY      300
#define DISC_R       294
#define FIELD_X      424     /* the text panel ends here */

#define SIDE_X        20
#define SIDE_W       384     /* right edge 404 */

#define LIST_X        16
#define LIST_W       396
#define LEAD_Y        48
#define LEAD_H       174
#define LROW_Y0      227
#define LROW_DY       61
#define LROW_H        54

#define BOARD_X       16
#define BOARD_W      992
#define BROW_Y0      293
#define BROW_DY       58
#define BROW_H        52
#define CARD_ROWS_L    5

/* -- primitives ---------------------------------------------------------- */

/** Label by baseline. w 0: content width; otherwise one line, dots past @p w. */
static lv_obj_t *text(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                      int x, int baseline, int w, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, txt);
    lv_obj_set_pos(l, x, ui_land_label_y(baseline, font->line_height, font->base_line));
    if (w > 0) {
        /* Dots need a fixed one-line height, see clip_label() in nina_adsb.c. */
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(l, w, font->line_height);
        lv_obj_set_style_text_align(l, align, 0);
    }
    return l;
}

static lv_obj_t *left(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                      int x, int baseline, int w)
{
    return text(parent, txt, font, x, baseline, w, LV_TEXT_ALIGN_LEFT);
}

/** Right-aligned label that ends at @p right. */
static lv_obj_t *right(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                       int right_x, int baseline, int w)
{
    return text(parent, txt, font, right_x - w, baseline, w, LV_TEXT_ALIGN_RIGHT);
}

/** Plain container. Presses fall through to the page root. */
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/** Full-panel container: its children use panel coordinates. */
static lv_obj_t *full(lv_obj_t *parent)
{
    return box(parent, 0, 0, screen_w(), screen_h());
}

/**
 * Card with an outline. The negative padding cancels the border width, so children
 * count from the outer edge like the mockup numbers.
 */
static lv_obj_t *card(lv_obj_t *parent, int x, int y, int w, int h, int radius, int line)
{
    lv_obj_t *o = box(parent, x, y, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_border_width(o, line, 0);
    lv_obj_set_style_pad_all(o, -line, 0);
    return o;
}

/** "MILITARY" on a filled rounded rectangle. */
static lv_obj_t *mil_chip(lv_obj_t *parent)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_label_set_text(l, "MILITARY");
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(l, 4, 0);
    lv_obj_set_style_pad_hor(l, 8, 0);
    lv_obj_set_style_pad_ver(l, 3, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

/** One line of labels laid out by flex. */
static lv_obj_t *line_box(lv_obj_t *parent, int x, int y, int w, int h, lv_flex_align_t main)
{
    lv_obj_t *o = box(parent, x, y, w, h);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, main, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return o;
}

static lv_obj_t *flex_label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

/* -- Board --------------------------------------------------------------- */

static void build_board(lv_obj_t *root, lv_obj_t *content, const adsb_slots_t *s)
{
    lv_obj_t *board = full(content);
    *s->board = board;

    /* Lead card: who it is on the left, ten values in two columns beside it. */
    lv_obj_t *lead = card(board, BOARD_X, 52, BOARD_W, 206, 24, 1);
    lv_obj_set_style_bg_opa(lead, LV_OPA_COVER, 0);
    *s->card = lead;
    /* Children count from the card, the table counts from the panel. */
    const int ox = BOARD_X, oy = 52;

    lv_obj_t *eyebrow = line_box(lead, 37 - ox, 103 - oy, 304, 26, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(eyebrow, 14, 0);
    *s->lbl_gkk = flex_label(eyebrow, &lv_font_montserrat_18);
    *s->card_mil = mil_chip(eyebrow);

    *s->lbl_glance = left(lead, "", &lv_font_montserrat_48, 37 - ox, 181 - oy, 304);
    *s->lbl_gsub = left(lead, "", &lv_font_montserrat_18, 37 - ox, 209 - oy, 304);

    /* In the order fill_card() writes the values: left column, right column. */
    static const char *const keys[ADSB_CARD_FIELDS] = {
        "Registration", "Operator", "Aircraft", "Squawk", "Vertical rate",
        "Ground speed", "Altitude", "Last position", "Dist / bearing", "Heading",
    };
    for (int i = 0; i < ADSB_CARD_FIELDS; i++) {
        bool l = i < CARD_ROWS_L;
        int base = 84 + 39 * (l ? i : i - CARD_ROWS_L) - oy;
        s->card_key[i] = left(lead, keys[i], &lv_font_montserrat_16,
                              (l ? 361 : 744) - ox, base, l ? 110 : 120);
        /* 134, not the 124 of the mockup: "41000 ft geom" is 131 px wide. It
         * ends 8 px inside the card. */
        s->card_val[i] = left(lead, "", &lv_font_montserrat_18,
                              (l ? 475 : 866) - ox, base, l ? 261 : 134);
    }

    /* Column headings and rows share one x grid. */
    static const char *const heads[5] = { "CALLSIGN", "ROUTE", "ALT", "HDG", "DIST" };
    static const int head_x[5] = { 34, 188, 658, 828, 894 };
    for (int i = 0; i < 5; i++) {
        s->hdr_col[i] = left(board, heads[i], &lv_font_montserrat_16, head_x[i], 284, 0);
    }
    *s->hdr_type = left(board, "AIRCRAFT", &lv_font_montserrat_16, 340, 284, 0);
    *s->hdr_gs   = left(board, "SPEED", &lv_font_montserrat_16, 748, 284, 0);

    for (int i = 0; i < ADSB_BOARD_ROWS; i++) {
        lv_obj_t *p = card(board, BOARD_X, BROW_Y0 + i * BROW_DY, BOARD_W, BROW_H, 12, 1);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
        s->row_panel[i] = p;
        s->row_call[i]  = left(p, "", &lv_font_montserrat_26,  34 - ox, 35, 150);
        s->row_route[i] = left(p, "", &lv_font_montserrat_20, 188 - ox, 33, 148);
        s->row_type[i]  = left(p, "", &lv_font_montserrat_20, 340 - ox, 33, 314);
        s->row_alt[i]   = left(p, "", &lv_font_montserrat_28, 658 - ox, 36, 0);
        s->row_gs[i]    = left(p, "", &lv_font_montserrat_22, 748 - ox, 34, 0);
        s->row_hdg[i]   = left(p, "", &lv_font_montserrat_22, 828 - ox, 34, 0);
        s->row_dist[i]  = left(p, "", &lv_font_montserrat_22, 894 - ox, 34, 0);
    }

    /* No aircraft. */
    lv_obj_t *clear = card(board, BOARD_X, 64, BOARD_W, 520, 24, 1);
    lv_obj_set_style_bg_opa(clear, LV_OPA_COVER, 0);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_HIDDEN);
    *s->clear_box = clear;
    *s->clear_kk   = text(clear, "TRAFFIC", &lv_font_montserrat_22, 0, 246 - 64, BOARD_W,
                          LV_TEXT_ALIGN_CENTER);
    /* The 96 px face holds digits and exactly these letters. */
    *s->clear_word = text(clear, "CLEAR SKY", &lv_font_montserrat_96, 0, 355 - 64, BOARD_W,
                          LV_TEXT_ALIGN_CENTER);
    *s->clear_sub  = text(clear, "", &lv_font_montserrat_28, 0, 416 - 64, BOARD_W,
                          LV_TEXT_ALIGN_CENTER);

    /* Header line. No strip on this family: the counts are its right part. */
    lv_obj_t *hdr = full(content);
    *s->hdr = hdr;
    *s->lbl_title = left(hdr, "ADS-B", &lv_font_montserrat_26, 20, 37, 0);
    *s->lbl_strip = right(hdr, "", &lv_font_montserrat_26, 1004, 37, 850);
    *s->board_cue = left(root, "Reconnecting...", &lv_font_montserrat_26, 150, 37, 0);
}

/* -- Sky Dome ------------------------------------------------------------ */

static void build_sky(lv_obj_t *root, lv_obj_t *content, const adsb_slots_t *s,
                      const adsb_geom_t *g)
{
    /* Letters and ring numbers of all disc views; nina_adsb.c positions them. */
    for (int i = 0; i < 4; i++) {
        s->lbl_card[i] = flex_label(content, &lv_font_montserrat_28);
    }
    for (int i = 0; i < 3; i++) {
        s->lbl_ring[i] = flex_label(content, &lv_font_montserrat_22);
    }

    for (int i = 0; i < ADSB_TAG_COUNT; i++) {
        lv_obj_t *t = box(content, 0, 0, g->tag_w, g->tag_h);
        lv_obj_set_style_bg_opa(t, LV_OPA_80, 0);
        lv_obj_set_style_border_width(t, 1, 0);
        lv_obj_set_style_border_opa(t, LV_OPA_60, 0);
        lv_obj_set_style_radius(t, 3, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
        s->tag_box[i] = t;
        s->tag_l1[i] = flex_label(t, g->tag_font1);
        lv_obj_set_pos(s->tag_l1[i], 8, g->tag_l1_y);
        s->tag_l2[i] = flex_label(t, g->tag_font2);
        lv_obj_set_pos(s->tag_l2[i], 8, g->tag_l2_y);
    }

    lv_obj_t *side = full(content);
    *s->sky_side = side;
    *s->sky_title = left(side, "ADS-B", &lv_font_montserrat_44, SIDE_X, 60, 0);

    /* A 96 px count and its words on one baseline. The page moves the words
     * right of a three-digit count. */
    *s->sky_above = left(side, "", &lv_font_montserrat_96, ADSB_LAND_SKY_X, 276, 0);
    *s->sky_gate  = left(side, "", &lv_font_montserrat_28, ADSB_LAND_SKY_CAP_X, 276, 0);
    *s->sky_tracked     = left(side, "", &lv_font_montserrat_96, ADSB_LAND_SKY_X, 382, 0);
    *s->sky_tracked_cap = left(side, "tracked", &lv_font_montserrat_28,
                               ADSB_LAND_SKY_CAP_X, 382, 0);

    *s->sky_cap_mount = left(side, "MOUNT", &lv_font_montserrat_20, SIDE_X, 527, 0);
    lv_obj_set_style_text_letter_space(*s->sky_cap_mount, 1, 0);
    *s->sky_mount = left(side, "", &lv_font_montserrat_44, SIDE_X, 570, 0);

    *s->sky_cue = left(root, "Reconnecting...", &lv_font_montserrat_22, SIDE_X, 97, 0);
}

/* -- Radar Scope --------------------------------------------------------- */

static void build_scope(lv_obj_t *root, lv_obj_t *content, const adsb_slots_t *s)
{
    const int right_x = SIDE_X + SIDE_W;

    *s->sc_cap_contacts = left(content, "CONTACTS", &lv_font_montserrat_20, SIDE_X, 39, 0);
    *s->sc_within = left(content, "", &lv_font_montserrat_44, SIDE_X, 84, 0);
    *s->sc_cap_range = right(content, "MAX RANGE", &lv_font_montserrat_20, right_x, 39, 180);
    *s->sc_range = right(content, "", &lv_font_montserrat_44, right_x, 84, 180);

    *s->sc_cap_near = left(content, "NEAREST", &lv_font_montserrat_20, SIDE_X, 230, 0);
    *s->sc_call  = left(content, "", &lv_font_montserrat_64, SIDE_X, 293, SIDE_W);
    *s->sc_ident = left(content, "", &lv_font_montserrat_28, SIDE_X, 335, SIDE_W);
    *s->sc_alt   = left(content, "", &lv_font_montserrat_28, SIDE_X, 374, SIDE_W);
    *s->sc_dist  = left(content, "", &lv_font_montserrat_28, SIDE_X, 413, 0);

    /* The rate and, in its place while reconnecting, the cue. */
    *s->sc_rate = left(content, "", &lv_font_montserrat_28, SIDE_X, 571, 0);
    *s->sc_cue  = left(root, "", &lv_font_montserrat_28, SIDE_X, 571, 0);

    lv_obj_t *caps[] = { *s->sc_cap_contacts, *s->sc_cap_range, *s->sc_cap_near };
    for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
        lv_obj_set_style_text_letter_space(caps[i], 1, 0);
    }
}

/* -- Radar Scope with aircraft list -------------------------------------- */

static void build_list(lv_obj_t *root, lv_obj_t *content, const adsb_slots_t *s)
{
    lv_obj_t *list = full(content);
    *s->list = list;

    *s->list_status = left(list, "", &lv_font_montserrat_22, 22, 33, 0);
    *s->list_rate   = right(list, "", &lv_font_montserrat_22, 406, 33, 180);
    *s->list_cue    = right(root, "Reconnecting...", &lv_font_montserrat_22, 406, 33, 184);

    /* Nearest aircraft: outline only. */
    lv_obj_t *lead = card(list, LIST_X, LEAD_Y, LIST_W, LEAD_H, 16, 2);
    *s->list_lead = lead;
    *s->list_eyebrow = left(lead, "", &lv_font_montserrat_18, 18, 33, 0);
    *s->list_mil = mil_chip(lead);
    lv_obj_align(*s->list_mil, LV_ALIGN_TOP_RIGHT, -18, 15);
    *s->list_call = left(lead, "", &lv_font_montserrat_48, 18, 88, 360);
    *s->list_desc = left(lead, "", &lv_font_montserrat_22, 18, 119, 360);
    lv_obj_t *figs = line_box(lead, 18, 132, 360, 30, LV_FLEX_ALIGN_SPACE_BETWEEN);
    *s->list_alt  = flex_label(figs, &lv_font_montserrat_24);
    *s->list_gs   = flex_label(figs, &lv_font_montserrat_24);
    *s->list_trk  = flex_label(figs, &lv_font_montserrat_24);
    *s->list_dist = flex_label(figs, &lv_font_montserrat_24);

    for (int i = 0; i < ADSB_LIST_ROWS; i++) {
        lv_obj_t *p = card(list, LIST_X, LROW_Y0 + i * LROW_DY, LIST_W, LROW_H, 12, 1);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
        s->list_row[i] = p;
        s->list_row_call[i] = left(p, "", &lv_font_montserrat_24, 16, 26, 260);
        s->list_row_alt[i]  = right(p, "", &lv_font_montserrat_24, LIST_W - 16, 26, 90);
        s->list_row_sub[i]  = left(p, "", &lv_font_montserrat_18, 16, 48, 260);
        s->list_row_dist[i] = right(p, "", &lv_font_montserrat_18, LIST_W - 16, 48, 90);
    }

    *s->list_empty = left(list, "", &lv_font_montserrat_24, 34, LEAD_Y + 33, 360);
    lv_obj_add_flag(*s->list_empty, LV_OBJ_FLAG_HIDDEN);
}

/* -- entry point --------------------------------------------------------- */

void adsb_landscape_build(lv_obj_t *root, lv_obj_t *content,
                          const adsb_slots_t *s, adsb_geom_t *g)
{
    *g = (adsb_geom_t){
        .disc_cx     = DISC_CX,
        .disc_cy     = DISC_CY,
        .disc_edge_r = DISC_R,
        .field       = { FIELD_X, 0, 1024, 600 },
        .drag_in_disc_only = true,
        .card_off_v  = { 24, 24 },
        .card_off_h  = { 24, 24 },
        .card_off_diag = 24,
        .card_north_extra = 12,   /* no header strip pushes the N off its tick here */
        .rim_w       = { 2, 2 },
        .ring_inset  = 34,        /* "100 NM" clears the rim */
        .ring_lbl_w  = 84,
        .tag_w       = 156,
        .tag_h       = 60,
        .tag_font1   = &lv_font_montserrat_24,
        .tag_font2   = &lv_font_montserrat_22,
        .tag_l1_y    = 2,
        .tag_l2_y    = 31,
        .scope_tag   = { .w = 126, .h = 40,
                         .font1 = &lv_font_montserrat_20, .font2 = &lv_font_montserrat_18,
                         .l1_y = 0, .l2_y = 20 },
        .short_caps  = true,      /* the mount line has its own caption */
    };

    /* Creation order is drawing order: the Board, the draw host, then everything
     * that sits above the aircraft symbols. */
    build_board(root, content, s);
    *s->disc = full(content);
    build_sky(root, content, s, g);
    build_scope(root, content, s);
    build_list(root, content, s);
}
