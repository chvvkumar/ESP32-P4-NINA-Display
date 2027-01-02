#pragma once

/**
 * @file nina_adsb_internal.h
 * @brief Layout seam for the ADS-B page.
 *
 * nina_adsb.c owns EVERYTHING except widget construction and placement: the
 * snapshot, the gestures, the rotation, the projections, the declutter pass,
 * every string and every colour. A family builder creates widgets, positions
 * them, writes their handles through adsb_slots_t and fills adsb_geom_t with
 * the numbers the page's maths needs to agree with what was drawn.
 *
 * A builder may leave any slot untouched. Slots are addresses of the page's own
 * file statics, which are zero at first create, so an unbuilt widget stays NULL
 * and every write site in nina_adsb.c null-checks before it touches a handle.
 *
 * The landscape builder also writes the fixed captions of its text panel; every
 * string that changes stays with the page.
 *
 * A builder sets NO colour: apply_colors() paints every handle it knows about,
 * and it runs before the first recompute().
 *
 * Everything here runs with the LVGL display lock held by the CALLER.
 */

#include "sdkconfig.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define ADSB_TAG_COUNT   3      /* Sky Dome boxed tags (rank 0-2) */
#define ADSB_BOARD_ROWS  5

#define ADSB_NO_GO_MAX   4      /* declutter exclusion rectangles */

/* flights_mode 3: the Radar Scope with an aircraft list beside it. Landscape
 * only; the other panels store it and draw the plain Radar Scope. */
#define ADSB_MODE_LIST   3

#define ADSB_LIST_ROWS   6      /* list view: rows under the nearest-aircraft card */

/* Values on the Board's detail card. Landscape adds the heading (index 9). */
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define ADSB_CARD_FIELDS 10
#else
#define ADSB_CARD_FIELDS 9
#endif

/** Size and text lines of a tag block. */
typedef struct {
    int16_t w, h;
    const lv_font_t *font1, *font2;
    int16_t l1_y, l2_y;
} adsb_tag_t;

/**
 * Family geometry. Indices [0] and [1] are the two disc modes (Sky, Scope);
 * the Board mode has no disc. Every value is absolute pixels: the 800 panel
 * keeps the same strokes and the same distances from the rim.
 */
typedef struct {
    int16_t disc_cx, disc_cy;   /* disc centre */
    int16_t disc_edge_r;     /* outer radius of the Sky Dome and, except on round
                              * (rim circle), of the Radar Scope */
    int16_t tag_w;           /* tag block width, the partner of tag_h below */
    lv_area_t field;         /* where marks, tags and letters may go: x1, y1
                              * inclusive, x2, y2 one past the last pixel */
    bool    drag_in_disc_only; /* a drag that starts outside the disc does not
                              * rotate the view (a text panel sits beside it) */
    int16_t card_off_v[2];   /* cardinal pull-in from the disc, near-vertical letters */
    int16_t card_off_h[2];   /* the same, near-horizontal letters */
    int16_t card_off_diag;   /* Scope only: a letter carried 15..75 degrees either
                              * side of up sits in the two rim arclabel spans
                              * (range, CONTACTS) and steps in to this instead.
                              * Square has no rim arclabels: 24, same as the rest */
    int16_t rim_w[2];        /* outer ring stroke width */
    int16_t ring_inset;      /* pull-in of the OUTERMOST ring number (slot 2) from
                              * its ring. The two inner numbers always use
                              * ADSB_RING_INSET_INNER. */
    int16_t ring_lbl_w;      /* width of a ring-number no-go rectangle, anchored
                              * 24 px left of the label position (same for all
                              * three slots). 84 covers the 22 px square face;
                              * the 28 px round face needs 100. */
    int16_t tag_h;           /* tag block height used by the declutter pass */
    /* The two tag text lines, shared by the Sky tag boxes and the Scope contact
     * labels the draw callback paints, so the declutter footprint and the drawn
     * text stay the same size. Pointers and ints only: the draw callback reads
     * them and still does no maths. */
    const lv_font_t *tag_font1;
    const lv_font_t *tag_font2;
    int16_t tag_l1_y;        /* line 1 offset inside the tag block */
    int16_t tag_l2_y;
    adsb_tag_t scope_tag;    /* Scope contact labels when they differ from the Sky
                              * tags above. All zero: both use the same block. */
    int16_t card_north_extra; /* extra pull-in of the N letter, which shares its
                              * bearing with the true-north tick */
    /* Vertical reserve for tag placement and the cardinal clamp, per disc mode
     * ([0] Sky, [1] Scope, indexed the same way as card_off_v/h). On round
     * these are the two 72 px chord caps on Sky; the round Scope draws no caps
     * so its reserve is 0. Square keeps the same 44 px header/strip reserve on
     * both modes. */
    int16_t scrim_top[2];
    int16_t scrim_bot[2];
    int16_t scope_lbl_r;     /* Scope: push a contact label outward to at most this
                              * radius. 0 keeps the plain quadrant search. */
    bool    short_caps;      /* Sky Dome mount/strip text uses the short forms that
                              * fit the round chord instead of the square sentence. */
    bool    board_marks;     /* Board mode also draws s_mark glyphs (heading arrows) */
    bool    ring_lbl_west;   /* Scope: ring numbers and the range label run along the
                              * nine o'clock radius instead of the NNW diagonal */
    uint8_t no_go_n;
    lv_area_t no_go[ADSB_NO_GO_MAX];
} adsb_geom_t;

/**
 * Where a builder writes its handles. Array members point at the first element
 * of the page's array; the counts are the ADSB_* constants above.
 */
typedef struct {
    lv_obj_t **disc;
    lv_obj_t **lbl_card;              /* [4] N E S W */
    lv_obj_t **lbl_ring;              /* [3] */
    lv_obj_t **tag_box;               /* [ADSB_TAG_COUNT] */
    lv_obj_t **tag_l1;
    lv_obj_t **tag_l2;
    lv_obj_t **hdr;
    lv_obj_t **lbl_title;
    lv_obj_t **lbl_mount;
    lv_obj_t **strip;
    lv_obj_t **lbl_strip;
    lv_obj_t **sc_within;
    lv_obj_t **sc_call;
    lv_obj_t **sc_alt;
    lv_obj_t **sc_dist;
    lv_obj_t **sc_rate;
    lv_obj_t **sc_cue;                /* the three reconnect cues are children of root: they never dim */
    lv_obj_t **sky_cue;
    lv_obj_t **board_cue;
    lv_obj_t **sc_contacts_ring;      /* Scope: within/tracked as a rim arc */
    lv_obj_t **sc_contacts_arclabel;  /* Scope: "CONTACTS n / m" on the bottom rim, an arclabel */
    lv_obj_t **sc_rate_arclabel;      /* Scope: "n msg/s" on the bottom rim, an arclabel */
    lv_obj_t **board;
    lv_obj_t **lbl_glance;
    lv_obj_t **lbl_gsub;
    lv_obj_t **row_panel;             /* [ADSB_BOARD_ROWS] */
    lv_obj_t **row_call;
    lv_obj_t **row_dot;
    lv_obj_t **row_rail;
    lv_obj_t **lbl_legend;

    /* Handles only the landscape builder writes; round leaves them NULL. */

    /* Radar Scope side panel */
    lv_obj_t **sc_cap_contacts;
    lv_obj_t **sc_cap_range;
    lv_obj_t **sc_range;
    lv_obj_t **sc_ident;
    lv_obj_t **sc_cap_near;
    /* Radar Scope with aircraft list */
    lv_obj_t **list;                  /* container of everything below but the cue */
    lv_obj_t **list_status;
    lv_obj_t **list_rate;
    lv_obj_t **list_cue;              /* child of root: never dims */
    lv_obj_t **list_empty;
    lv_obj_t **list_lead;             /* nearest card */
    lv_obj_t **list_eyebrow;
    lv_obj_t **list_mil;
    lv_obj_t **list_call;
    lv_obj_t **list_desc;
    lv_obj_t **list_alt;
    lv_obj_t **list_gs;
    lv_obj_t **list_trk;
    lv_obj_t **list_dist;
    lv_obj_t **list_row;              /* [ADSB_LIST_ROWS] */
    lv_obj_t **list_row_call;
    lv_obj_t **list_row_alt;
    lv_obj_t **list_row_sub;
    lv_obj_t **list_row_dist;
    /* Sky Dome side panel */
    lv_obj_t **sky_side;              /* container of everything below but the cue */
    lv_obj_t **sky_title;
    lv_obj_t **sky_above;
    lv_obj_t **sky_gate;
    lv_obj_t **sky_tracked;
    lv_obj_t **sky_tracked_cap;
    lv_obj_t **sky_cap_mount;
    lv_obj_t **sky_mount;
    /* Board */
    lv_obj_t **lbl_gkk;
    lv_obj_t **hdr_col;               /* [5] CALLSIGN ROUTE ALT HDG DIST */
    lv_obj_t **hdr_type;
    lv_obj_t **hdr_gs;
    lv_obj_t **row_route;             /* [ADSB_BOARD_ROWS] */
    lv_obj_t **row_type;
    lv_obj_t **row_alt;
    lv_obj_t **row_gs;
    lv_obj_t **row_hdg;
    lv_obj_t **row_dist;
    lv_obj_t **card;                  /* lead card, callsign and details in one */
    lv_obj_t **card_mil;
    lv_obj_t **card_key;              /* [ADSB_CARD_FIELDS] */
    lv_obj_t **card_val;
    lv_obj_t **clear_box;             /* shown instead of card and rows */
    lv_obj_t **clear_kk;
    lv_obj_t **clear_word;
    lv_obj_t **clear_sub;
} adsb_slots_t;

/* Sky Dome side panel: the words after a 96 px count start here, or
 * ADSB_LAND_SKY_GAP after the count when it is wider than two digits. */
#define ADSB_LAND_SKY_X     20
#define ADSB_LAND_SKY_CAP_X 172
#define ADSB_LAND_SKY_GAP   16

/**
 * Build the round composition of all three views under @p content (data layer)
 * and @p root (scrims and anything that must not dim on STALE).
 *
 * Writes handles through @p s and geometry through @p g. Sets no colours and
 * no text.
 */
void adsb_round_build(lv_obj_t *root, lv_obj_t *content,
                      const adsb_slots_t *s, adsb_geom_t *g);

/**
 * Build the landscape composition of all four views: the disc on the right, a
 * text panel on the left, and the Board across the whole panel. Same contract
 * as adsb_round_build(). Everything that does not dim while reconnecting (the
 * reconnect cues) is a child of @p root, everything else of @p content.
 */
void adsb_landscape_build(lv_obj_t *root, lv_obj_t *content,
                          const adsb_slots_t *s, adsb_geom_t *g);
