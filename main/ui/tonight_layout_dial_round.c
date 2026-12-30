/* tonight_layout_dial_round.c - layout 1 ("Dial") of the Tonight page on the
 * round panels: the main screen of design 1, Revision 5 of
 * docs/superpowers/astrospheric/mockups/round-main/NOTES.md.
 *
 * Upper half: three hour rings (Cloud, Seeing, Clarity) and a thin best-hours
 * arc, each cut level at its own end line, with a name tab hanging under each
 * ring at twelve o'clock and hour numbers at the Cloud ring. Lower half: six
 * reading segments cut level at the top, each with a status rim arc. Centre:
 * night label, forecast age, verdict, best hours, confidence pill and the
 * press-and-hold refresh button.
 *
 * Every length below is a design number for an 800 px circle, centre 400,
 * multiplied by tg_scale(root width). Angles are degrees clockwise from twelve
 * o'clock. All shapes are drawn by one object from a draw-event callback; the
 * texts are labels on top of it. Round family only.
 *
 * A tap on a reading segment opens that reading's 48 hour graph: design 2's
 * 270 degree dial (docs/superpowers/astrospheric/mockups/design2/gen.py,
 * rd_graph). Time runs clockwise round the circle with the gap at the bottom,
 * the value is the distance from the centre. One graph object, shown over the
 * main screen, serves all five readings; the Moon screen is dial_open_moon(). */

#include "tonight_layout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "moon_ephemeris.h"
#include "nina_nav_arbiter.h"
#include "nina_tonight.h"
#include "sun_pos.h"
#include "themes.h"
#include "tonight_geom.h"
#include "ui_arclabel.h"
#include "ui_helpers.h"
#include "ui_styles.h"
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_montserrat_bold_22);
LV_FONT_DECLARE(lv_font_montserrat_bold_28);
LV_FONT_DECLARE(lv_font_montserrat_bold_56);
LV_FONT_DECLARE(lv_font_montserrat_bold_96);

static const char *TAG = "tonight_dial";

/* ---- Design geometry (800 px circle) ------------------------------------ */

#define D_C             400.0f      /* centre */
/* Hour rings (Task 10b, supersedes the Revision 5 staggered level ends): the
 * three rings and the best-hours arc all span -RING_END_DEG..+RING_END_DEG,
 * ends cut radially, and every cell edge sits on a whole degree, so the hour
 * breaks line up across the rings and each cell is one plain arc. */
#define RING_END_DEG    87          /* the Cloud ring's old end, 87.26, rounded */
#define RING_GAP_WIDE   2           /* degrees between cells for 8 hours or fewer ... */
#define RING_GAP        1           /* ... and for more */
#define RING_WIDE_MAX   8
#define TAB_DEPTH       23.0f       /* tab from (ring inner - 23) ... */
#define TAB_LIP         1.0f        /* ... to (ring inner + 1) */
#define TAB_BASELINE    17.5f       /* tab text baseline at (ring inner - 17.5) */
#define HOUR_R          253.5f      /* hour numbers: the band between Clarity (268) and the best-hours arc (239) */
#define HOUR_W          22.0f
#define HOUR_TAB_CLEAR  1.0f        /* degrees a number keeps off the Clarity name tab */
#define HOUR_LABELS     10          /* every second break of 16 hours (9) plus room */
#define ARC_R1          233.0f      /* best-hours arc */
#define ARC_R2          239.0f
#define SEG_R1          222.0f      /* reading segments */
#define SEG_R2          386.0f
#define SEG_YL          456.0f
#define SEG_FROM        90.0f
#define SEG_SWEEP       30.0f
#define SEG_GAP         2.0f
#define RIM_R1          368.0f      /* status rim arc, out to SEG_R2 */
#define RIM_INSET       0.6f
#define BOX_LINE        27.0f       /* label and note centres above and below the value */
#define SIDE_VALUE_Y    92.0f       /* outer segments: value row this far below the centre ... */
#define SIDE_LINE       22.0f       /* ... with the label and note this far above and below it */
#define TEXT_MARGIN     3.0f        /* text keeps this far from every segment edge and the rim arc */
#define TAP_SLOP        8.0f        /* a tap this far inside the inner edge or above the cut still counts */
#define SEGMENTS        6
#define LADDER_N        3

/* Centre block, centre-line y of each row unless noted. */
#define NIGHT_TOP       186.0f      /* top */
#define AGE_TOP         210.0f      /* top */
#define VERDICT_Y       320.0f      /* box 268 + 104 / 2 */
#define BEST_Y          400.0f      /* box 378 + 44 / 2 */
#define BEST_HALF_Y     22.0f       /* half the best-hours line height */
#define BEST_MARGIN     8.0f
#define PILL_Y          456.0f      /* 438 + 36 / 2 */
#define PILL_H          36.0f
#define PILL_PAD        18.0f
#define PILL_RADIUS     20.0f
#define PILL_BORDER     2
#define BTN_Y           520.0f      /* 490 + 60 / 2 */
#define BTN_W           180.0f
#define BTN_H           60.0f
#define BTN_GAP         10.0f
#define REFRESH_SLOP_PX 12          /* a press that moved further is a swipe, not a hold */
#define MARK_X          106.0f      /* low-credit mark: right of the button */
#define MARK_D          14.0f
#define MSG_R           330.0f      /* message: wrapped to the chord ... */
#define MSG_HALF_Y      90.0f       /* ... this far above and below the centre */

/* Draw tessellation. */
#define BAND_STEP_DEG   2.0f        /* sample step where a level cut crosses a band */
#define BAND_MAX_STEPS  128
#define SEAM_OVER_DEG   0.3f        /* triangle pieces overlap their neighbours to hide AA seams */

/* Colours. A value with TH_ROLE set is not a colour but a theme role, which
 * col() looks up in the current theme: surfaces as the theme gives them (as
 * the shared panel style does), text through the text brightness setting. */
#define TH_ROLE         0x01000000u
#define TH_BG           (TH_ROLE | 0u)      /* bg_main */
#define TH_PANEL        (TH_ROLE | 1u)      /* bento_bg */
#define TH_EDGE         (TH_ROLE | 2u)      /* bento_border */
#define TH_ACCENT       (TH_ROLE | 3u)      /* progress_color */
#define TH_LABEL        (TH_ROLE | 4u)      /* label_color, dimmed */
#define TH_TEXT         (TH_ROLE | 5u)      /* text_color, dimmed */
#define C_TAB           TH_EDGE
#define C_TEXT          TH_TEXT
#define C_MUTED         TH_LABEL
#define C_BODY          TH_LABEL
#define C_ICON          TH_TEXT
#define C_TRACK         TH_EDGE
#define C_LINE          0xf5f5f5u           /* plotted series, Now line and dots: data, not theme */
#define C_GO            0x22c55eu
#define C_MAYBE         0xf59e0bu
#define C_NO_GO         0xef4444u
#define C_NONE          0x404040u

/* ---- Graph screens (design 2 dial, 800 px circle) ------------------------ */

#define G_HOURS         TONIGHT_GRAPH_HOURS
#define G_T0            (-135.0f)   /* first hour, lower left; the last is at +135 */
#define G_SWEEP         270.0f
#define G_GAP_HALF      45.0f       /* half the bottom gap, degrees */
#define G_R0            150.0f      /* value axis: vmin at R0 ... */
#define G_R1            320.0f      /* ... vmax at R1 */
#define G_LANE_R1       328.0f      /* hourly lane ring */
#define G_LANE_R2       340.0f
#define G_DARK_R1       378.0f      /* darkness ring at the glass */
#define G_DARK_R2       392.0f
#define G_CELL_INSET    0.4f        /* degrees trimmed off both ends of an hour cell */
#define G_HOUR_R        358.0f      /* hour and day labels, and the Now pill */
#define G_HOUR_STEP     6           /* a label every six local hours */
#define G_HOUR_CLEAR    2           /* no hour label this many hours or fewer from Now */
#define G_END_DEG       140.0f      /* ring-end labels: limit numbers left, zone words right */
#define G_END_CLEAR     21.0f       /* ring-end labels keep this far apart along the radius */
#define G_END_N         4           /* per side */
#define G_END_TRIES     6           /* ... nudged up to 10 degrees further into the gap */
#define G_TAG_R         306.0f      /* temperature: "Frost" written on the dial */
#define G_NOW_R1        144.0f      /* Now line, R0 - 6 ... */
#define G_NOW_R2        346.0f
#define G_NOW_W         3.0f
#define G_DOT_R         8.0f
#define G_DOT_BORDER    2.0f
#define G_PILL_W        56.0f
#define G_PILL_H        26.0f
#define G_SERIES_W      4.0f
#define G_DASH          6.0f        /* limit circles: 6 on, 6 off */
#define G_DASH_W        1.5f
#define G_DASH_MAX      160
#define G_GRID_MAX      8
#define G_BAND_OPA      115         /* other models' band, 45 % */
#define G_NIGHT_KEEP    0.55f       /* zone tints in dark hours: 45 % black over them */
#define G_DISC_R        142.0f      /* centre disc text stays inside this */
#define G_NAME_Y        309.6f      /* centre lines: centre-line y */
#define G_VALUE_Y       362.0f
#define G_JUDGE_Y       417.2f
#define G_NAME_SPACE    1.5f        /* letter spacing of the name */
#define G_STACK_Y       560.0f      /* supporting block: first line's top */
#define G_BACK_Y        684.0f      /* Back: top */
#define G_BACK_D        64.0f
#define G_BACK_RADIUS   16.0f
#define G_BACK_CLEAR    4.0f        /* the block ends this far above Back */
#define G_LINE_GAP      2.0f
#define G_ITEM_GAP      3.0f
#define G_LINES         4           /* headline and support, two lines each at most */
#define G_GAP_MARGIN    10.0f       /* off the wedge edge */
#define G_RIM_MARGIN    20.0f       /* off the glass */
#define G_BOX_MARGIN    8.0f        /* off a ring label beside the line */
#define G_BOX_PAD       3.0f
#define G_KEY_H         20.0f
#define G_KEY_ROW       26.0f
#define G_KEY_SW        22.0f       /* swatch width; its text starts at +30 */
#define G_KEY_TEXT      30.0f
#define G_KEY_GAP       18.0f
#define G_KEY_LINE_H    4.0f
#define G_KEY_BOX_H     16.0f
#define G_TWILIGHT_DEG  (-6.0f)     /* darkness ring: fair below this, good below the dark limit */
#define G_MPH_PER_MS    2.23694f
#define G_HOUR_LABELS   9
#define G_BOXES         (2 * G_END_N + G_HOUR_LABELS + 1)
#define G_RUNS          (G_HOURS / 2 + 1)
#define DEG_SIGN        "\xc2\xb0"

/* Moon screen (gen.py rd_moon): one night, sunset to sunrise, on a 180
 * degree dial over the top; the horizon is the inner half circle. */
#define M_RH            160.0f      /* horizon */
#define M_TOP           328.0f      /* altitude scale top, at the lane ring's inner edge ... */
#define M_ALT_TOP       80.0f       /* ... is 80 degrees */
#define M_HORIZON_W     3.0f
#define M_CURVE_W       4.0f
#define M_FREE_R1       343.5f      /* moon-free arc: r 346, 5 wide */
#define M_FREE_R2       348.5f
#define M_EVENT_DOT     7.0f        /* set and rise marks on the horizon */
#define M_EVENT_GAP     12.0f       /* their words start this far out */
#define M_DARK_Y        93.6f       /* "Dark ..." centre line */
#define M_HORIZON_Y     223.6f      /* "Horizon" centre line */
#define M_SKY_IN        6.0f        /* sky words stay this far inside the lane ring */
#define M_GROUND_CLEAR  4.0f        /* and this far above the ground line */
#define M_FREE_R0       300.0f      /* moon-free words: first radius tried ... */
#define M_FREE_RSTEP    20.0f       /* ... then this much further in */
#define M_FREE_ASTEP    4.0f        /* ... and this many degrees toward twelve */
#define M_HOUR_CLEAR    9.0f        /* no hour label this many degrees from Now */
#define M_HEAD_Y        442.0f      /* below the ground: centre lines */
#define M_COL_X         200.0f
#define M_COL_HALF      90.0f
#define M_LABEL_Y       491.6f
#define M_VALUE_Y       528.0f
#define M_PHASE_Y       606.0f
#define M_PHASE_R       34.0f
#define M_PHASE_ROWS    24
#define M_GROUND_X      380.0f      /* ground line half length */
#define M_GROUND_W      2.0f
#define M_HOUR_LABELS   14
#define M_RUNS          128

#define C_MOON          0xfde68au
#define C_MOON_FILL     0x2a2410u
#define C_GROUND        TH_PANEL
#define C_GROUND_LINE   TH_EDGE

#define C_BG            TH_BG
#define C_GRID          TH_EDGE
#define C_LIMIT         0x94a3b8u
#define C_NUM           TH_TEXT
#define C_DEW           0x38bdf8u
#define C_BAND          0x64748bu
#define C_NIGHT         0x0c1426u
#define C_ICE           0x7dd3fcu
#define C_DRY           0x1f2937u

typedef struct {
    const char *name;
    float r1, r2, tab_half;
} ring_t;

static const ring_t k_rings[3] = {
    { "Cloud",   368.0f, 386.0f, 6.5f  },
    { "Seeing",  318.0f, 336.0f, 8.7f  },
    { "Clarity", 268.0f, 286.0f, 11.7f },
};

/* Reading text centres from the mockup, segment 0 (rightmost, 90 to 120)
 * first: (angle, r). Only their height is used: each row is centred across
 * the free width of its own segment at that height. The two outer segments
 * narrow fast below the level cut, so their rows move up (SIDE_VALUE_Y). */
static const float k_box[SEGMENTS][2] = {
    { 111.0f, 292.0f }, { 135.0f, 300.0f }, { 166.0f, 298.0f },
    { 194.0f, 298.0f }, { 225.0f, 300.0f }, { 249.0f, 292.0f },
};

enum { CUT_NONE = 0, CUT_ABOVE, CUT_BELOW };    /* which side of the end line is kept */

/* cx, cy: the whole-pixel centre handed to lv_draw_arc. lv_draw_arc builds
 * its circle on x1 = cx - r, x2 = cx + r - 1, so the circle it draws is
 * centred half a pixel up and left of that; tx, ty is that true centre, and
 * every triangle and line uses it so they meet the arcs without a step. */
typedef struct {
    lv_layer_t *layer;
    float cx, cy, tx, ty, s;
} dctx_t;

/* ---- State ---------------------------------------------------------------- */

static lv_obj_t *s_root, *s_body, *s_message;
static lv_obj_t *s_night, *s_age, *s_verdict, *s_best, *s_pill;
static lv_obj_t *s_refresh, *s_mark, *s_demo;
static lv_obj_t *s_tab[3];
static lv_obj_t *s_hour[HOUR_LABELS];
static lv_obj_t *s_read[SEGMENTS][3];       /* label, value, note */
static int   s_read_w[SEGMENTS][3];         /* free width of each row inside its segment, px */
static tonight_view_t *s_view;              /* PSRAM: the view last drawn */
static bool  s_have_view, s_dirty, s_last_24h;
static float s_s;
static int   s_half;                        /* half the root width, px */
static tonight_metric_t s_graph = TONIGHT_METRICS;
static const lv_font_t *s_best_ladder[4];
static const lv_font_t *s_small_ladder[LADDER_N];   /* reading label and note */
static const lv_font_t *s_value_ladder[2];          /* reading value */
static lv_point_t s_press_at;               /* where the refresh press started */

/* Graph screens. What a graph is built from: compared whole with the next
 * rebuild, so the dial redraws only when something in it changed. */
typedef struct {
    tonight_graph_t g;
    tonight_zone_t  dark[G_HOURS];          /* GOOD dark, FAIR twilight, POOR day */
    bool            h24, metric;
} gdata_t;

typedef struct { float x0, y0, x1, y1; } gbox_t;   /* px from the centre */

/* What the Moon screen is built from: the update's inputs (min), to which
 * the build adds the clock, the minute and the phase. Compared whole. */
typedef struct {
    moon_night_t moon;
    bool     have;                          /* two samples or more */
    float    dark_deg, lat, lon;
    uint32_t dark_s, dark_e;                /* Sun below the dark limit, from the view */
    char     dark_label[32], headline[32], lit[16];
    bool     h24, metric;
    uint32_t now_min;
    bool     waxing;
    float    illum;
} mdata_t;

/* Everything over 1 KB, in PSRAM: the data and the geometry built from it,
 * in px from the centre, so a redraw does no trigonometry. */
typedef struct {
    gdata_t       cur, next;
    astro_night_t night;                    /* copies of what the last update was given */
    astro_dew_t   dew;
    tg_pt_t       pt[3][G_HOURS];           /* v, v2, v3 */
    bool          ok[3][G_HOURS];
    bool          band;                     /* v2..v3 band (other cloud models) */
    uint32_t      lane_rgb[G_HOURS];
    int           nring;                    /* zone rings: nring + 1 radii */
    float         ring_r[4];
    uint32_t      ring_rgb[3], ring_night_rgb[3];
    int           ngrid;
    float         grid_r[G_GRID_MAX];
    int           ndash[2];
    tg_pt_t       dash[2][G_DASH_MAX][2];
    int           nrun;                     /* dark hours, as angle runs */
    float         run_a[G_RUNS], run_b[G_RUNS];
    bool          now;
    float         now_deg;
    tg_pt_t       now_p1, now_p2;
    int           ndot;
    tg_pt_t       dot[2];
    uint32_t      dot_rgb[2];
    int           nbox;                     /* placed labels the next ones keep clear of */
    gbox_t        box[G_BOXES + M_HOUR_LABELS];
    /* Moon screen. */
    mdata_t       min, mcur, mnext;
    bool          m_seg[MOON_NIGHT_MAX];    /* curve piece i..i+1 above the horizon */
    tg_pt_t       m_ca[MOON_NIGHT_MAX], m_cb[MOON_NIGHT_MAX];   /* on the curve */
    tg_pt_t       m_ha[MOON_NIGHT_MAX], m_hb[MOON_NIGHT_MAX];   /* under it on the horizon */
    int           m_nrun;                   /* ring cells: darkness and Moon lane */
    float         m_ra[M_RUNS], m_rb[M_RUNS];
    uint32_t      m_rrgb[M_RUNS];
    bool          m_rlane[M_RUNS];
    bool          m_sky, m_free;
    float         m_sky_a, m_sky_b, m_free_a, m_free_b;
    int           m_nev;
    tg_pt_t       m_ev[2];
    bool          m_now, m_now_dot;
    tg_pt_t       m_now_p1, m_now_p2, m_now_dp;
    float         m_now_deg;
    bool          m_phase;
    float         m_ph_y[M_PHASE_ROWS + 1], m_ph_xl[M_PHASE_ROWS + 1], m_ph_xr[M_PHASE_ROWS + 1];
} dgraph_t;

static dgraph_t *s_gr;                      /* PSRAM */
static lv_obj_t *s_g, *s_g_back, *s_g_pill, *s_g_tag;
static lv_obj_t *s_cv[2];     /* stored pictures: 0 the dial, 1 the graph screens */
static lv_obj_t *s_g_name, *s_g_value, *s_g_judge;
static lv_obj_t *s_g_end[2 * G_END_N];      /* left side first */
static lv_obj_t *s_g_hour[G_HOUR_LABELS];
static lv_obj_t *s_g_line[G_LINES];
static lv_obj_t *s_g_key[2], *s_g_sw[2];
static const lv_font_t *s_g_value_ladder[4], *s_g_judge_ladder[3], *s_g_head_ladder[3];
static const astro_forecast_t *s_g_fc;      /* the page's forecast, valid until the next update */
static float    s_g_lat, s_g_lon;
static uint32_t s_g_now;
static bool     s_g_dirty;
static lv_obj_t *s_gg, *s_gm;               /* label groups: metric graph, Moon screen */
static bool     s_moon_mode;                /* the open screen is the Moon's */
static lv_obj_t *s_m_msg, *s_m_dark, *s_m_horizon, *s_m_pill, *s_m_head;
static lv_obj_t *s_m_event[2], *s_m_free[2], *s_m_hour[M_HOUR_LABELS];
static lv_obj_t *s_m_col[3][2];             /* Lit, Sets or Rises, Moon-free: label, value */
static const lv_font_t *s_m_head_ladder[3], *s_m_value_ladder[3];

static void graph_close(void);
static bool graph_visible(void);
static void graph_open(void);
static void moon_open(void);
static void moon_draw(const dctx_t *c, int32_t bottom);

/* ---- Small helpers ------------------------------------------------------- */

/* A theme role: surfaces raw, as the shared panel style and the Classic
 * layout use them; text through the brightness setting. A Red Night theme's
 * own colours are already red, so they skip the red remap. */
static lv_color_t theme_col(uint32_t role)
{
    const theme_t *t = current_theme ? current_theme : themes_get(0);
    const uint32_t raw[6] = {
        t->bg_main, t->bento_bg, t->bento_border, t->progress_color, t->label_color, t->text_color,
    };
    const uint32_t r = role < 6u ? role : 5u;
    if (r >= (TH_LABEL & 0xffu)) {
        return lv_color_hex(app_config_apply_brightness(raw[r], app_config_get()->color_brightness));
    }
    return lv_color_hex(raw[r]);
}

static lv_color_t col(uint32_t rgb)
{
    if (rgb & TH_ROLE) {
        return theme_col(rgb & 0xffu);
    }
    return nina_tonight_color(rgb);     /* Red Night remap, then the brightness setting */
}

static int px(float design)
{
    return (int)lroundf(design * s_s);
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (!obj) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (l && strcmp(lv_label_get_text(l), t) != 0) {
        lv_label_set_text(l, t);
    }
}

static void set_text_color(lv_obj_t *o, uint32_t rgb)
{
    if (o) {
        lv_obj_set_style_text_color(o, col(rgb), 0);
    }
}

static uint32_t verdict_rgb(astro_verdict_t v)
{
    return v == ASTRO_VERDICT_GO ? C_GO : v == ASTRO_VERDICT_MAYBE ? C_MAYBE
         : v == ASTRO_VERDICT_NO_GO ? C_NO_GO : C_NONE;
}

static uint32_t status_rgb(tonight_zone_t z)
{
    return z == TONIGHT_ZONE_GOOD ? C_GO : z == TONIGHT_ZONE_FAIR ? C_MAYBE
         : z == TONIGHT_ZONE_POOR ? C_NO_GO : C_NONE;
}

static const tonight_zone_t *ring_zones(const tonight_view_t *v, int k)
{
    return k == 0 ? v->cloud : k == 1 ? v->seeing : v->transp;
}

static int night_hours(const tonight_view_t *v)
{
    int n = v->night_hours;
    if (n < 0) {
        n = 0;
    }
    if (n > TONIGHT_MAX_NIGHT_HOURS) {
        n = TONIGHT_MAX_NIGHT_HOURS;
    }
    return n;
}

/* Fonts do not scale: each design size steps down one entry below 800 px and
 * lands on the largest face the firmware has at or under that size. */
static const lv_font_t *font_regular(int size)
{
    static const struct { int px; const lv_font_t *f; } k[] = {
        { 12, &lv_font_montserrat_12 },
        { 14, &lv_font_montserrat_14 }, { 16, &lv_font_montserrat_16 }, { 18, &lv_font_montserrat_18 },
        { 20, &lv_font_montserrat_20 }, { 22, &lv_font_montserrat_22 }, { 24, &lv_font_montserrat_24 },
        { 28, &lv_font_montserrat_28 }, { 32, &lv_font_montserrat_32 }, { 36, &lv_font_montserrat_36 },
    };
    const lv_font_t *f = k[0].f;
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (k[i].px <= size) {
            f = k[i].f;
        }
    }
    return f;
}

static const lv_font_t *font_bold(int size)
{
    static const struct { int px; const lv_font_t *f; } k[] = {
        { 22, &lv_font_montserrat_bold_22 }, { 28, &lv_font_montserrat_bold_28 },
        { 56, &lv_font_montserrat_bold_56 }, { 96, &lv_font_montserrat_bold_96 },
    };
    const lv_font_t *f = NULL;
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (k[i].px <= size) {
            f = k[i].f;
        }
    }
    return f ? f : font_regular(size);
}

static const lv_font_t *font_at(int design_px, bool bold)
{
    const int size = tg_font_step(design_px, (int)lroundf(800.0f * s_s));
    return bold ? font_bold(size) : font_regular(size);
}

/* ---- Hour grid: one set of whole-degree breaks shared by every ring ------- */

static int ring_gap(int n)
{
    return n <= RING_WIDE_MAX ? RING_GAP_WIDE : RING_GAP;
}

/* Start of the gap before cell i (1 <= i < n): breaks spaced by the cell
 * width w = (2E - (n - 1) gap) / n, so end and middle cells get the same
 * share, rounded to the nearest whole degree (halves away from zero, which
 * keeps the grid symmetric about twelve). */
static int gap_start(int n, int i)
{
    const float g = (float)ring_gap(n);
    const float w = ((float)(2 * RING_END_DEG) - (float)(n - 1) * g) / (float)n;
    return (int)lroundf((float)(-RING_END_DEG) + (float)i * w + (float)(i - 1) * g);
}

/* Cell i of n, whole degrees: the first starts at -E, the last ends at +E. */
static void cell_span(int n, int i, int *a, int *b)
{
    *a = i == 0 ? -RING_END_DEG : gap_start(n, i) + ring_gap(n);
    *b = i == n - 1 ? RING_END_DEG : gap_start(n, i + 1);
}

/* Break k of n (0..n): the ring ends at 0 and n, else the middle of a gap. */
static float break_deg(int n, int k)
{
    if (k <= 0) {
        return (float)(-RING_END_DEG);
    }
    if (k >= n) {
        return (float)RING_END_DEG;
    }
    return (float)gap_start(n, k) + 0.5f * (float)ring_gap(n);
}

/* ---- Drawing ------------------------------------------------------------- */

static float norm360(float a)
{
    while (a < 0.0f) {
        a += 360.0f;
    }
    while (a >= 360.0f) {
        a -= 360.0f;
    }
    return a;
}

static bool kept(float y, int cut, float yl)
{
    return cut == CUT_ABOVE ? y <= yl : cut == CUT_BELOW ? y >= yl : true;
}

static void tri_opa(const dctx_t *c, tg_pt_t a, tg_pt_t b, tg_pt_t d, lv_color_t color, lv_opa_t opa)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = color;
    t.opa = opa;
    t.p[0].x = a.x;
    t.p[0].y = a.y;
    t.p[1].x = b.x;
    t.p[1].y = b.y;
    t.p[2].x = d.x;
    t.p[2].y = d.y;
    lv_draw_triangle(c->layer, &t);
}

static void tri(const dctx_t *c, tg_pt_t a, tg_pt_t b, tg_pt_t d, lv_color_t color)
{
    tri_opa(c, a, b, d, color, LV_OPA_COVER);
}

/* One small annular quad t0..t1, clipped by the level line, as a triangle fan. */
static void quad(const dctx_t *c, float r1, float r2, float t0, float t1, int cut, float yl,
                 lv_color_t color)
{
    tg_pt_t in[4], out[6];
    int m = 0;
    in[0] = tg_polar(c->tx, c->ty, r2, t0);
    in[1] = tg_polar(c->tx, c->ty, r2, t1);
    in[2] = tg_polar(c->tx, c->ty, r1, t1);
    in[3] = tg_polar(c->tx, c->ty, r1, t0);
    for (int i = 0; i < 4; i++) {
        const tg_pt_t cur = in[i];
        const tg_pt_t prev = in[(i + 3) % 4];
        const bool ci = kept(cur.y, cut, yl);
        const bool pi = kept(prev.y, cut, yl);
        if (ci != pi) {
            const float t = (yl - prev.y) / (cur.y - prev.y);
            out[m].x = prev.x + t * (cur.x - prev.x);
            out[m].y = yl;
            m++;
        }
        if (ci) {
            out[m++] = cur;
        }
    }
    for (int k = 1; k + 1 < m; k++) {
        tri(c, out[0], out[k], out[k + 1], color);
    }
}

/* The software arc renderer truncates its angles to whole degrees, so the arc
 * covers only the whole degrees inside a..b and one quad each fills the
 * fractional ends. */
static void segment(const dctx_t *c, float r1, float r2, float a, float b, lv_color_t color)
{
    const float wa = ceilf(a), wb = floorf(b);
    if (wb - wa < 1.0f) {
        quad(c, r1, r2, a, b, CUT_NONE, 0.0f, color);
        return;
    }
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = color;
    d.opa = LV_OPA_COVER;
    d.center.x = (int32_t)c->cx;
    d.center.y = (int32_t)c->cy;
    d.radius = (uint16_t)r2;
    d.width = (int32_t)(r2 - r1);
    d.start_angle = norm360(wa - 90.0f);     /* LVGL: 0 is three o'clock */
    d.end_angle = norm360(wb - 90.0f);
    d.rounded = 0;
    lv_draw_arc(c->layer, &d);
    if (wa > a) {
        quad(c, r1, r2, a, fminf(wa + SEAM_OVER_DEG, b), CUT_NONE, 0.0f, color);
    }
    if (wb < b) {
        quad(c, r1, r2, fmaxf(wb - SEAM_OVER_DEG, a), b, CUT_NONE, 0.0f, color);
    }
}

static bool quad_kept(const dctx_t *c, float r1, float r2, float t0, float t1, int cut, float yl)
{
    return kept(tg_polar(c->tx, c->ty, r1, t0).y, cut, yl) && kept(tg_polar(c->tx, c->ty, r2, t0).y, cut, yl) &&
           kept(tg_polar(c->tx, c->ty, r1, t1).y, cut, yl) && kept(tg_polar(c->tx, c->ty, r2, t1).y, cut, yl);
}

/* Annular band r1..r2 (px), angles a..b, optionally cut level at y = yl (px,
 * absolute). Stretches clear of the line are arcs, the stretch the line
 * crosses is clipped quads. */
static void band(const dctx_t *c, float r1, float r2, float a, float b, int cut, float yl,
                 lv_color_t color)
{
    r1 = roundf(r1);
    r2 = roundf(r2);
    if (b <= a || r2 <= r1) {
        return;
    }
    if (cut == CUT_NONE) {
        segment(c, r1, r2, a, b, color);
        return;
    }
    int n = (int)ceilf((b - a) / BAND_STEP_DEG);
    if (n < 1) {
        n = 1;
    }
    if (n > BAND_MAX_STEPS) {
        n = BAND_MAX_STEPS;
    }
    float run0 = a;
    bool run = false;
    for (int k = 0; k < n; k++) {
        const float t0 = a + (b - a) * (float)k / (float)n;
        const float t1 = a + (b - a) * (float)(k + 1) / (float)n;
        if (quad_kept(c, r1, r2, t0, t1, cut, yl)) {
            if (!run) {
                run0 = t0;
                run = true;
            }
            continue;
        }
        if (run) {
            segment(c, r1, r2, run0, t0, color);
            run = false;
        }
        quad(c, r1, r2, fmaxf(a, t0 - SEAM_OVER_DEG), fminf(b, t1 + SEAM_OVER_DEG), cut, yl, color);
    }
    if (run) {
        segment(c, r1, r2, run0, b, color);
    }
}

static float abs_y(const dctx_t *c, float design_y)
{
    return c->cy + (design_y - D_C) * c->s;
}

/* One plain arc a..b (whole degrees, ours: 0 at twelve) over r1..r2 px. The
 * angles are whole, so the renderer's truncation to whole degrees moves
 * nothing and no end pieces are needed. */
static void ring_arc(const dctx_t *c, float r1, float r2, int a, int b, lv_color_t color)
{
    r1 = roundf(r1);
    r2 = roundf(r2);
    if (b <= a || r2 <= r1) {
        return;
    }
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = color;
    d.opa = LV_OPA_COVER;
    d.center.x = (int32_t)c->cx;
    d.center.y = (int32_t)c->cy;
    d.radius = (uint16_t)r2;
    d.width = (int32_t)(r2 - r1);
    d.start_angle = norm360((float)(a - 90));      /* LVGL: 0 is three o'clock */
    d.end_angle = norm360((float)(b - 90));
    d.rounded = 0;
    lv_draw_arc(c->layer, &d);
}

static void draw_rings(const dctx_t *c, const tonight_view_t *v)
{
    const int n = night_hours(v);
    const lv_color_t tab = col(C_TAB);
    for (int k = 0; k < 3; k++) {
        const ring_t *g = &k_rings[k];
        const tonight_zone_t *z = ring_zones(v, k);
        for (int i = 0; i < n; i++) {
            int a, b;
            cell_span(n, i, &a, &b);
            ring_arc(c, g->r1 * c->s, g->r2 * c->s, a, b, col(tonight_zone_cell_rgb(z[i])));
        }
        band(c, (g->r1 - TAB_DEPTH) * c->s, (g->r1 + TAB_LIP) * c->s, -g->tab_half, g->tab_half,
             CUT_NONE, 0.0f, tab);
    }
}

static void draw_best(const dctx_t *c, const tonight_view_t *v)
{
    const int n = night_hours(v);
    ring_arc(c, ARC_R1 * c->s, ARC_R2 * c->s, -RING_END_DEG, RING_END_DEG, col(C_TRACK));
    if (n <= 0 || v->best_first < 0 || v->best_first >= n || v->best_count <= 0) {
        return;
    }
    int last = v->best_first + v->best_count - 1;
    if (last > n - 1) {
        last = n - 1;
    }
    int a, b, unused;
    cell_span(n, v->best_first, &a, &unused);
    cell_span(n, last, &unused, &b);
    ring_arc(c, ARC_R1 * c->s, ARC_R2 * c->s, a, b, col(verdict_rgb(v->verdict)));
}

static int32_t bento_num(lv_style_prop_t p, int32_t dflt)
{
    lv_style_value_t v;
    return lv_style_get_prop(&style_bento_box, p, &v) == LV_STYLE_RES_FOUND ? v.num : dflt;
}

static lv_color_t bento_color(lv_style_prop_t p, lv_color_t dflt)
{
    lv_style_value_t v;
    return lv_style_get_prop(&style_bento_box, p, &v) == LV_STYLE_RES_FOUND ? v.color : dflt;
}

/* The reading segments are wedges, so they take what of the shared panel
 * style a wedge can show: its fill colour and opacity, and its border
 * colour, width, opacity and sides. Opacities are mixed over the page
 * background here, so every piece is drawn opaque and no seam shows. The
 * level cut and the inner edge face the centre and count as the top; the
 * outer edge, under the status rim arc, is the bottom. */
static void draw_readings(const dctx_t *c, const tonight_view_t *v)
{
    const float ro = roundf(SEG_R2 * c->s), ri = roundf(SEG_R1 * c->s);
    const float yl = abs_y(c, SEG_YL);
    const lv_color_t bg = col(C_BG);
    const lv_color_t fill = lv_color_mix(bento_color(LV_STYLE_BG_COLOR, col(TH_PANEL)), bg,
                                         (uint8_t)bento_num(LV_STYLE_BG_OPA, LV_OPA_COVER));
    const lv_color_t edge = lv_color_mix(bento_color(LV_STYLE_BORDER_COLOR, col(TH_EDGE)), fill,
                                         (uint8_t)bento_num(LV_STYLE_BORDER_OPA, LV_OPA_COVER));
    const float w = (float)bento_num(LV_STYLE_BORDER_WIDTH, 0);
    const int32_t side = bento_num(LV_STYLE_BORDER_SIDE, LV_BORDER_SIDE_FULL);
    const bool full = (side & LV_BORDER_SIDE_FULL) == LV_BORDER_SIDE_FULL;
    const float w_in = w > 0.0f && (full || (side & LV_BORDER_SIDE_TOP)) ? w : 0.0f;
    const float w_out = w > 0.0f && (full || (side & LV_BORDER_SIDE_BOTTOM)) ? w : 0.0f;
    const float w_deg = w > 0.0f && full ? w * TG_RAD2DEG / ri : 0.0f;   /* w px at the inner edge */
    for (int i = 0; i < SEGMENTS; i++) {
        const tonight_metric_t m = (tonight_metric_t)(TONIGHT_MOON - i);
        const float a = SEG_FROM + (float)i * SEG_SWEEP + 0.5f * SEG_GAP;
        const float b = SEG_FROM + (float)(i + 1) * SEG_SWEEP - 0.5f * SEG_GAP;
        if (w_in > 0.0f || w_out > 0.0f || w_deg > 0.0f) {
            band(c, ri, ro, a, b, CUT_BELOW, yl, edge);
        }
        band(c, ri + w_in, ro - w_out, a + w_deg, b - w_deg, CUT_BELOW, yl + w_in, fill);
        band(c, RIM_R1 * c->s, SEG_R2 * c->s, a + RIM_INSET, b - RIM_INSET, CUT_BELOW, yl,
             col(status_rgb(v->reading[m].zone)));
    }
}

static void dial_paint(lv_layer_t *layer, float cx, float cy)
{
    if (!s_view || !s_have_view || !s_view->valid) {
        return;
    }
    const dctx_t c = { layer, cx, cy, cx - 0.5f, cy - 0.5f, s_s };
    draw_rings(&c, s_view);
    draw_best(&c, s_view);
    draw_readings(&c, s_view);
}

/* Only without a stored picture (no memory for one): draw on every repaint. */
static void dial_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !s_body || s_cv[0]) {
        return;
    }
    lv_area_t oa;
    lv_obj_get_coords(s_body, &oa);
    dial_paint(layer, (float)(oa.x1 + lv_area_get_width(&oa) / 2),
               (float)(oa.y1 + lv_area_get_height(&oa) / 2));
}

/* ---- Taps and the refresh button ---------------------------------------- */

static void dial_open_moon(void)
{
    moon_open();
}

static void dial_open_graph(tonight_metric_t metric)
{
    s_graph = metric;
    if (metric == TONIGHT_MOON) {
        dial_open_moon();
        return;
    }
    graph_open();
}

/* One handler for the six segments: hit test by angle and radius. The hit
 * area is the whole drawn segment and its rim arc out to the glass, a
 * TAP_SLOP margin past the inner edge and the level cut, and a tap in the
 * gap between two segments goes to the nearer one. The labels on top take
 * no taps (LVGL labels are not clickable), so a tap on the text lands here. */
static void dial_click_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !s_have_view || !s_view->valid) {
        return;
    }
    if (lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;                             /* a swipe, not a tap */
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t oa;
    lv_obj_get_coords(s_body, &oa);
    const float dx = ((float)p.x - (float)(oa.x1 + lv_area_get_width(&oa) / 2)) / s_s;
    const float dy = ((float)p.y - (float)(oa.y1 + lv_area_get_height(&oa) / 2)) / s_s;
    const float r = sqrtf(dx * dx + dy * dy);
    if (r < SEG_R1 - TAP_SLOP || r > D_C || dy < SEG_YL - D_C - TAP_SLOP) {
        return;
    }
    const float deg = norm360(atan2f(dx, -dy) * TG_RAD2DEG);
    if (deg < SEG_FROM || deg >= SEG_FROM + SEGMENTS * SEG_SWEEP) {
        return;
    }
    /* Each gap is centred on a 30 degree boundary, so the plain division
     * already gives a tap in a gap to the nearer segment. */
    int i = (int)((deg - SEG_FROM) / SEG_SWEEP);
    if (i > SEGMENTS - 1) {
        i = SEGMENTS - 1;
    }
    dial_open_graph((tonight_metric_t)(TONIGHT_MOON - i));
}

/* Remember where a press on the refresh button started. */
static void refresh_pressed_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
        lv_indev_get_point(indev, &s_press_at);
    }
}

/* Each download costs credits: long press only (LONG_PRESSED fires once per
 * press; the repeat event is not registered), not when the finger is
 * sliding into a swipe, and nothing right after a download. */
static void refresh_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    const int32_t mx = p.x - s_press_at.x, my = p.y - s_press_at.y;
    if (mx * mx + my * my > REFRESH_SLOP_PX * REFRESH_SLOP_PX) {
        return;
    }
    astro_status_t st;
    if (!astro_client_get(&st, NULL) ||
        (st.state == ASTRO_STATE_OK && time(NULL) < (time_t)st.fetched_utc + 60)) {
        return;
    }
    astro_client_refresh();
}

static void show_refresh(const astro_status_t *st)
{
    const bool can = st != NULL && nina_tonight_can_refresh(st);
    const bool low = can && (st->guard == ASTRO_GUARD_SLOWED || st->guard == ASTRO_GUARD_STOPPED);
    set_hidden(s_refresh, !can);
    set_hidden(s_demo, !(st != NULL && st->demo));
    set_hidden(s_mark, !low);
    if (can) {
        lv_obj_set_style_opa(s_refresh, st->busy ? LV_OPA_40 : LV_OPA_COVER, 0);
    }
    if (low) {
        lv_obj_set_style_bg_color(s_mark, col(st->guard == ASTRO_GUARD_STOPPED ? C_NO_GO : C_MAYBE), 0);
    }
}

/* ---- Widgets ------------------------------------------------------------- */

static lv_obj_t *text_at(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

/* A one-line box of design width w, centred at design offset (x, y) from the centre. */
static lv_obj_t *box_at(lv_obj_t *parent, const lv_font_t *font, float w, float x, float y)
{
    lv_obj_t *l = text_at(parent, font);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, px(w), lv_font_get_line_height(font));
    lv_obj_align(l, LV_ALIGN_CENTER, px(x), px(y));
    return l;
}

static void create_tabs(void)
{
    const lv_font_t *f = font_at(18, false);
    const int ascent = lv_font_get_line_height(f) - f->base_line;
    for (int k = 0; k < 3; k++) {
        /* Clockwise with leading alignment puts the glyph cell's outer edge on
         * the radius given, so the baseline lands an ascent inside it. */
        s_tab[k] = ui_arclabel_create(s_body, f, px(k_rings[k].r1 - TAB_BASELINE) + ascent,
                                      240, 60, true, LV_ARCLABEL_TEXT_ALIGN_CENTER);
        if (s_tab[k]) {
            lv_arclabel_set_text(s_tab[k], k_rings[k].name);
        }
    }
}

static void create_centre(void)
{
    s_night = text_at(s_body, font_at(18, false));
    lv_obj_set_style_text_letter_space(s_night, px(2.0f), 0);
    lv_obj_align(s_night, LV_ALIGN_TOP_MID, 0, px(NIGHT_TOP));

    s_age = text_at(s_body, font_at(16, false));
    lv_obj_align(s_age, LV_ALIGN_TOP_MID, 0, px(AGE_TOP));

    s_verdict = text_at(s_body, font_at(96, true));
    lv_obj_set_style_text_letter_space(s_verdict, px(-2.0f), 0);
    lv_obj_align(s_verdict, LV_ALIGN_CENTER, 0, px(VERDICT_Y - D_C));

    s_best_ladder[0] = font_at(36, false);
    s_best_ladder[1] = font_at(32, false);
    s_best_ladder[2] = font_at(28, false);
    s_best_ladder[3] = font_at(24, false);
    s_best = text_at(s_body, s_best_ladder[0]);
    lv_obj_align(s_best, LV_ALIGN_CENTER, 0, px(BEST_Y - D_C));

    const lv_font_t *pf = font_at(18, false);
    s_pill = text_at(s_body, pf);
    lv_obj_set_style_pad_hor(s_pill, px(PILL_PAD), 0);
    /* LVGL counts the border inside the object: 36 tall includes both 2 px edges. */
    lv_obj_set_style_pad_ver(s_pill, (px(PILL_H) - lv_font_get_line_height(pf) - 2 * PILL_BORDER) / 2, 0);
    lv_obj_set_style_radius(s_pill, px(PILL_RADIUS), 0);
    lv_obj_set_style_border_width(s_pill, PILL_BORDER, 0);
    lv_obj_align(s_pill, LV_ALIGN_CENTER, 0, px(PILL_Y - D_C));
}

/* Whether the point (x, y) px from the centre lies inside segment a..b with
 * TEXT_MARGIN to spare: off the inner edge, inside the status rim arc, below
 * the level cut and clear of both radial edges. */
static bool in_segment(float x, float y, float a, float b)
{
    const float m = TEXT_MARGIN * s_s;
    const float r = sqrtf(x * x + y * y);
    if (r < SEG_R1 * s_s + m || r > RIM_R1 * s_s - m || y < (SEG_YL - D_C) * s_s + m) {
        return false;
    }
    const float th = norm360(atan2f(x, -y) * TG_RAD2DEG);
    if (th < a || th > b) {
        return false;
    }
    return r * sinf(fminf(th - a, b - th) * TG_DEG2RAD) >= m;
}

/* The widest stretch of segment i free across a row of height h centred y
 * px below the centre: its width and its left x. Scanned once per create. */
static void row_span(int i, float y, int h, int *w, int *x0)
{
    const float a = SEG_FROM + (float)i * SEG_SWEEP + 0.5f * SEG_GAP;
    const float b = a + SEG_SWEEP - SEG_GAP;
    const float y0 = y - 0.5f * (float)h, y1 = y + 0.5f * (float)h;
    int best = 0, best_x0 = 0, run_x0 = 0;
    bool run = false;
    for (int x = -s_half; x <= s_half + 1; x++) {
        const bool ok = x <= s_half && in_segment((float)x, y0, a, b) && in_segment((float)x, y1, a, b);
        if (ok && !run) {
            run = true;
            run_x0 = x;
        } else if (!ok && run) {
            run = false;
            if (x - run_x0 > best) {
                best = x - run_x0;
                best_x0 = run_x0;
            }
        }
    }
    *w = best;
    *x0 = best_x0;
}

/* Label, value and note rows per segment, all three centred on one x: the
 * middle of the stretch every row has free (the overlap of their free
 * stretches), so no row loses more than it must. Each row is then as wide
 * as its own free stretch allows on both sides of that x. */
static void create_readings(void)
{
    for (int k = 0; k < LADDER_N; k++) {
        s_small_ladder[k] = font_at(16 - 2 * k, false);    /* 16, 14, 12 at 800 */
    }
    s_value_ladder[0] = font_at(28, true);
    s_value_ladder[1] = font_at(22, true);
    for (int i = 0; i < SEGMENTS; i++) {
        const bool side = i == 0 || i == SEGMENTS - 1;
        const float yv = side ? SIDE_VALUE_Y : tg_polar(0.0f, 0.0f, k_box[i][1], k_box[i][0]).y;
        const float off = side ? SIDE_LINE : BOX_LINE;
        int x0[3], x1[3], lo = -s_half, hi = s_half, sum = 0, rows = 0;
        for (int row = 0; row < 3; row++) {
            const lv_font_t *f = row == 1 ? s_value_ladder[0] : s_small_ladder[0];
            const float y = (yv + (float)(row - 1) * off) * s_s;
            int w = 0;
            row_span(i, y, lv_font_get_line_height(f), &w, &x0[row]);
            x1[row] = x0[row] + w;
            if (w > 0) {                    /* a row with no room is hidden anyway */
                lo = x0[row] > lo ? x0[row] : lo;
                hi = x1[row] < hi ? x1[row] : hi;
                sum += 2 * x0[row] + w;
                rows++;
            }
        }
        /* No overlap: the mean of the middles. */
        const int xc = hi > lo ? (lo + hi) / 2 : rows > 0 ? sum / (2 * rows) : 0;
        for (int row = 0; row < 3; row++) {
            const lv_font_t *f = row == 1 ? s_value_ladder[0] : s_small_ladder[0];
            const float y = (yv + (float)(row - 1) * off) * s_s;
            const int left = xc - x0[row], right = x1[row] - xc;
            int w = 2 * (left < right ? left : right);
            if (w < 0) {
                w = 0;
            }
            lv_obj_t *l = text_at(s_body, f);
            lv_obj_set_size(l, w > 0 ? w : 1, lv_font_get_line_height(f));
            lv_obj_align(l, LV_ALIGN_CENTER, xc, (int32_t)lroundf(y));
            s_read[i][row] = l;
            s_read_w[i][row] = w;
        }
    }
}

/* Largest ladder face that fits the row; a text no face fits is hidden,
 * never shown cut or with dots. */
static void fit_row(lv_obj_t *l, const char *t, const lv_font_t *const *ladder, int n, int avail)
{
    set_text(l, t);
    if (avail <= 0 || t[0] == '\0') {
        set_hidden(l, true);
        return;
    }
    ui_fit_label(l, ladder, n, avail);
    lv_point_t size;
    lv_text_get_size(&size, t, lv_obj_get_style_text_font(l, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    set_hidden(l, size.x > avail);
}

/* A button in the shared panel look, as the Classic tiles: the widget style's
 * fill, border, corners' extra drawing and shadow; the caller keeps its own
 * size and radius. No padding, so the content stays where it was. Pressed:
 * the theme accent, opaque, as the Classic refresh button. */
static void themed_button(lv_obj_t *b)
{
    lv_obj_remove_style_all(b);
    lv_obj_add_style(b, &style_bento_box, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    ui_styles_set_widget_draw_cbs(b);
}

static void create_refresh(void)
{
    s_refresh = lv_button_create(s_root);
    themed_button(s_refresh);
    lv_obj_set_size(s_refresh, px(BTN_W), px(BTN_H));
    lv_obj_align(s_refresh, LV_ALIGN_CENTER, 0, px(BTN_Y - D_C));
    lv_obj_set_style_radius(s_refresh, px(BTN_H / 2.0f), 0);
    lv_obj_set_flex_flow(s_refresh, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_refresh, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_refresh, px(BTN_GAP), 0);
    lv_obj_add_event_cb(s_refresh, refresh_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_refresh, refresh_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_t *icon = text_at(s_refresh, font_at(28, false));
    lv_label_set_text(icon, LV_SYMBOL_REFRESH);
    lv_obj_t *word = text_at(s_refresh, font_at(16, false));
    lv_label_set_text(word, "Hold to refresh");
    set_hidden(s_refresh, true);

    s_mark = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_mark);
    lv_obj_remove_flag(s_mark, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_mark, px(MARK_D), px(MARK_D));
    lv_obj_set_style_radius(s_mark, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_mark, LV_OPA_COVER, 0);
    lv_obj_align(s_mark, LV_ALIGN_CENTER, px(MARK_X), px(BTN_Y - D_C));
    set_hidden(s_mark, true);

    s_demo = text_at(s_root, font_at(18, false));
    lv_label_set_text(s_demo, "Demo");
    lv_obj_align(s_demo, LV_ALIGN_CENTER, 0, px(BTN_Y - D_C));
    set_hidden(s_demo, true);
}

/* Colours that do not follow the data. */
static void recolor(void)
{
    set_text_color(s_message, C_TEXT);
    set_text_color(s_night, C_MUTED);
    set_text_color(s_age, C_BODY);
    set_text_color(s_best, C_TEXT);
    set_text_color(s_demo, C_BODY);
    for (int k = 0; k < 3; k++) {
        set_text_color(s_tab[k], C_TEXT);
    }
    for (int i = 0; i < HOUR_LABELS; i++) {
        set_text_color(s_hour[i], C_BODY);
    }
    for (int i = 0; i < SEGMENTS; i++) {
        set_text_color(s_read[i][0], C_MUTED);
        set_text_color(s_read[i][1], C_TEXT);
        set_text_color(s_read[i][2], C_BODY);
    }
    if (s_refresh) {
        lv_obj_set_style_bg_color(s_refresh, col(TH_ACCENT), LV_STATE_PRESSED);
        set_text_color(lv_obj_get_child(s_refresh, 0), C_ICON);
        set_text_color(lv_obj_get_child(s_refresh, 1), C_TEXT);
    }
    if (s_g) {
        lv_obj_set_style_bg_color(s_g, col(C_BG), 0);
        set_text_color(s_g_name, C_MUTED);
        set_text_color(s_g_value, C_TEXT);
        set_text_color(s_g_pill, C_BG);
        lv_obj_set_style_bg_color(s_g_pill, col(C_TEXT), 0);
        set_text_color(s_g_tag, C_ICE);
        for (int i = 0; i < 2; i++) {
            set_text_color(s_g_key[i], C_BODY);
        }
        lv_obj_set_style_bg_color(s_g_back, col(TH_ACCENT), LV_STATE_PRESSED);
        set_text_color(lv_obj_get_child(s_g_back, 0), C_ICON);
        set_text_color(s_m_msg, C_TEXT);
        set_text_color(s_m_pill, C_BG);
        lv_obj_set_style_bg_color(s_m_pill, col(C_TEXT), 0);
    }
}

/* Whether a number box centred at p (design units from the centre) would
 * touch the Clarity name tab at twelve o'clock: its corners' angles against
 * the tab's half width, plus a small clearance. */
static bool hour_hits_tab(tg_pt_t p, float half_w, float half_h)
{
    float lo = 360.0f, hi = -360.0f;
    for (int k = 0; k < 4; k++) {
        const float x = p.x + ((k & 1) ? half_w : -half_w);
        const float y = p.y + ((k & 2) ? half_h : -half_h);
        const float deg = atan2f(x, -y) * TG_RAD2DEG;
        lo = fminf(lo, deg);
        hi = fmaxf(hi, deg);
    }
    const float tab = k_rings[2].tab_half + HOUR_TAB_CLEAR;
    return hi >= -tab && lo <= tab;
}

/* Hour numbers, only on the innermost ring: in the band between Clarity and
 * the best-hours arc, on the radial line of every second break from the
 * first, plus the last break if it is not already numbered. Dropped only
 * when the box would touch the Clarity tab. "18" or "6": the hour part of
 * tonight_format_hour(), cut at its ':' or ' '. */
static void place_hours(const tonight_view_t *v, bool h24)
{
    const tonight_units_t units = { .metric = true, .clock_24h = h24, .compact = true };
    const int n = night_hours(v);
    int used = 0;
    for (int i = 0; n > 0 && i <= n && used < HOUR_LABELS; i++) {
        if (i % 2 != 0 && i != n) {
            continue;
        }
        const tg_pt_t p = tg_polar(0.0f, 0.0f, HOUR_R, break_deg(n, i));
        const float half_h = 0.5f * (float)lv_font_get_line_height(lv_obj_get_style_text_font(s_hour[used], 0)) / s_s;
        if (hour_hits_tab(p, 0.5f * HOUR_W, half_h)) {
            continue;
        }
        char t[16];
        tonight_format_hour(t, sizeof(t), i < n ? v->hour_utc[i] : v->hour_utc[n - 1] + 3600u, &units);
        t[strcspn(t, ": ")] = '\0';
        lv_obj_t *l = s_hour[used++];
        set_text(l, t);
        lv_obj_align(l, LV_ALIGN_CENTER, px(p.x), px(p.y));
        set_hidden(l, false);
    }
    for (; used < HOUR_LABELS; used++) {
        set_hidden(s_hour[used], true);
    }
}

static void show_text(const char *text)
{
    graph_close();
    s_graph = TONIGHT_METRICS;
    set_text(s_message, text);
    set_hidden(s_message, false);
    set_hidden(s_body, true);
}

/* ---- Graph screens: data -------------------------------------------------- */

static bool frosty(tonight_zone_t z)
{
    return z == TONIGHT_ZONE_FAIR || z == TONIGHT_ZONE_POOR;
}

static int graph_hours(const tonight_graph_t *g)
{
    return g->count < 0 ? 0 : g->count > G_HOURS ? G_HOURS : g->count;
}

/* Hour i (fractions allowed) on the dial: 48 hours over 270 degrees. */
static float g_deg(float i)
{
    return tg_dial_angle_f(G_T0, G_SWEEP, i / (float)(G_HOURS - 1));
}

/* Value to radius in px. Not inverted for transparency: low values are good
 * there, and the spec puts the good ring innermost (section 6.3). */
static float g_rad(const tonight_graph_t *g, float v)
{
    return tg_dial_radius(G_R0, G_R1, g->vmin, g->vmax, v, false) * s_s;
}

static tg_pt_t g_at(float r_px, float deg)
{
    return tg_polar(0.0f, 0.0f, r_px, deg);
}

static uint32_t darken(uint32_t rgb, float keep)
{
    const uint32_t r = (uint32_t)lroundf((float)((rgb >> 16) & 0xffu) * keep);
    const uint32_t g = (uint32_t)lroundf((float)((rgb >> 8) & 0xffu) * keep);
    const uint32_t b = (uint32_t)lroundf((float)(rgb & 0xffu) * keep);
    return (r << 16) | (g << 8) | b;
}

/* Rebuild the graph for s_graph into d from what the last update handed over. */
static bool graph_build(gdata_t *d)
{
    if (!s_gr || !s_g_fc || s_graph >= TONIGHT_MOON) {
        return false;
    }
    const app_config_t *cfg = app_config_get();
    const tonight_units_t u = {
        .metric    = cfg->weather_units != 0,
        .clock_24h = cfg->weather_time_format == 1,
        .compact   = true,
    };
    tonight_limits_t lim;
    tonight_limits_from_config(cfg, &lim);
    memset(d, 0, sizeof(*d));
    tonight_graph_build(s_g_fc, &s_gr->night, &s_gr->dew, s_graph, &u, &lim, s_g_now, &d->g);
    d->h24 = u.clock_24h;
    d->metric = u.metric;
    const float dark = tonight_dark_deg(&s_gr->night);
    const int n = graph_hours(&d->g);
    for (int i = 0; i < n; i++) {
        const float alt = sun_elevation_deg(s_g_lat, s_g_lon, d->g.utc[i] + 1800u);
        d->dark[i] = alt < dark ? TONIGHT_ZONE_GOOD : alt < G_TWILIGHT_DEG ? TONIGHT_ZONE_FAIR
                   : TONIGHT_ZONE_POOR;
    }
    return true;
}

/* Plot geometry: series points, zone rings, grid, dashes, dark runs, Now. */
static void graph_geometry(void)
{
    dgraph_t *G = s_gr;
    const tonight_graph_t *g = &G->cur.g;
    const int n = graph_hours(g);
    const float *src[3] = { g->v, g->v2, g->v3 };

    G->band = false;
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < G_HOURS; i++) {
            G->ok[k][i] = i < n && !isnan(src[k][i]);
            if (G->ok[k][i]) {
                G->pt[k][i] = g_at(g_rad(g, src[k][i]), g_deg((float)i));
            }
        }
    }
    for (int i = 0; i < n; i++) {
        G->band = G->band || (G->ok[1][i] && G->ok[2][i]);
    }
    if (s_graph == TONIGHT_TEMP) {
        G->band = false;
    }

    /* Hourly lane: zone colours; temperature: ice where dew or frost is likely. */
    for (int i = 0; i < n; i++) {
        const bool frost = g->frost_end_utc > g->frost_start_utc && g->utc[i] >= g->frost_start_utc &&
                           g->utc[i] < g->frost_end_utc;
        G->lane_rgb[i] = s_graph != TONIGHT_TEMP ? tonight_zone_cell_rgb(g->zone[i])
                       : frost ? C_ICE
                       : g->zone[i] == TONIGHT_ZONE_NONE ? C_NONE : C_DRY;
    }

    /* Zone rings between the limits, in band order from the centre out. */
    G->nring = 0;
    if (s_graph != TONIGHT_TEMP) {
        static const tonight_zone_t up[3] = { TONIGHT_ZONE_GOOD, TONIGHT_ZONE_FAIR, TONIGHT_ZONE_POOR };
        static const tonight_zone_t down[3] = { TONIGHT_ZONE_POOR, TONIGHT_ZONE_FAIR, TONIGHT_ZONE_GOOD };
        const tonight_zone_t *z = g->higher_better ? down : up;
        const float l0 = fminf(fmaxf(g->limit[0], g->vmin), g->vmax);    /* NAN -> vmin */
        const float l1 = fminf(fmaxf(g->limit[1], l0), g->vmax);
        const float edge[4] = { g->vmin, l0, l1, g->vmax };
        G->nring = 3;
        for (int k = 0; k < 4; k++) {
            G->ring_r[k] = g_rad(g, edge[k]);
        }
        for (int k = 0; k < 3; k++) {
            G->ring_rgb[k] = tonight_zone_tint_rgb(z[k]);
            G->ring_night_rgb[k] = darken(G->ring_rgb[k], G_NIGHT_KEEP);
        }
    }

    /* Grid circles: the axis top for cloud and transparency, every unit of
     * seeing, every 10 (or more, to stay under G_GRID_MAX) for wind and
     * temperature, temperature also at its axis bottom (it has no zone rings). */
    G->ngrid = 0;
    const float range = g->vmax - g->vmin;
    float step = s_graph == TONIGHT_SEEING ? 1.0f : 10.0f;
    float from = g->vmin + step;
    if (s_graph == TONIGHT_CLOUD || s_graph == TONIGHT_TRANSPARENCY) {
        from = g->vmax;
    } else if (s_graph == TONIGHT_TEMP) {
        from = g->vmin;
    }
    while (range / step > (float)(G_GRID_MAX - 1)) {
        step += 10.0f;
    }
    for (float v = from; v <= g->vmax + 0.01f && G->ngrid < G_GRID_MAX; v += step) {
        G->grid_r[G->ngrid++] = g_rad(g, v);
    }

    /* Dashed limit circles: the two zone limits, or freezing on temperature. */
    float lim[2] = { g->limit[0], g->limit[1] };
    if (s_graph == TONIGHT_TEMP) {
        lim[0] = G->cur.metric ? 0.0f : 32.0f;
        lim[1] = NAN;
    }
    for (int k = 0; k < 2; k++) {
        G->ndash[k] = 0;
        if (isnan(lim[k]) || lim[k] <= g->vmin || lim[k] >= g->vmax) {
            continue;
        }
        const float r = g_rad(g, lim[k]);
        const float dash = G_DASH * s_s / r * TG_RAD2DEG;
        int m = (int)(G_SWEEP / (2.0f * dash));
        if (m > G_DASH_MAX) {
            m = G_DASH_MAX;
        }
        for (int j = 0; j < m; j++) {
            const float a = G_T0 + 2.0f * dash * (float)j;
            G->dash[k][j][0] = g_at(r, a);
            G->dash[k][j][1] = g_at(r, a + dash);
        }
        G->ndash[k] = m;
    }

    /* Dark hours as runs of angle, each hour half an hour either side. */
    G->nrun = 0;
    for (int i = 0; i < n; i++) {
        if (G->cur.dark[i] != TONIGHT_ZONE_GOOD) {
            continue;
        }
        const float a = fmaxf(G_T0, g_deg((float)i - 0.5f));
        const float b = fminf(-G_T0, g_deg((float)i + 0.5f));
        if (G->nrun > 0 && i > 0 && G->cur.dark[i - 1] == TONIGHT_ZONE_GOOD) {
            G->run_b[G->nrun - 1] = b;
        } else if (G->nrun < G_RUNS) {
            G->run_a[G->nrun] = a;
            G->run_b[G->nrun] = b;
            G->nrun++;
        }
    }

    /* Now: a line from inside the axis to the lane ring, dots on the series. */
    G->now = g->now_index >= 0 && g->now_index < n;
    G->ndot = 0;
    if (G->now) {
        const int i = g->now_index;
        G->now_deg = g_deg((float)i);
        G->now_p1 = g_at(G_NOW_R1 * s_s, G->now_deg);
        G->now_p2 = g_at(G_NOW_R2 * s_s, G->now_deg);
        if (G->ok[0][i]) {
            G->dot[G->ndot] = G->pt[0][i];
            G->dot_rgb[G->ndot++] = C_LINE;
        }
        if (s_graph == TONIGHT_TEMP && G->ok[1][i]) {
            G->dot[G->ndot] = G->pt[1][i];
            G->dot_rgb[G->ndot++] = C_DEW;
        }
    }
}

/* ---- Graph screens: labels ------------------------------------------------ */

static int text_w(const char *t, const lv_font_t *f)
{
    lv_point_t size;
    lv_text_get_size(&size, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

/* Show l with t centred at (x, y) px from the centre; record its box when it
 * sits in the bottom gap, where the supporting block must keep clear of it. */
static void g_place(lv_obj_t *l, const char *t, uint32_t rgb, tg_pt_t p)
{
    const lv_font_t *f = lv_obj_get_style_text_font(l, 0);
    set_text(l, t);
    set_text_color(l, rgb);
    lv_obj_align(l, LV_ALIGN_CENTER, (int32_t)lroundf(p.x), (int32_t)lroundf(p.y));
    set_hidden(l, false);
    dgraph_t *G = s_gr;
    if (p.y > 0.0f && G->nbox < G_BOXES) {
        const float hw = 0.5f * (float)text_w(t, f), hh = 0.5f * (float)lv_font_get_line_height(f);
        G->box[G->nbox++] = (gbox_t){ p.x - hw, p.y - hh, p.x + hw, p.y + hh };
    }
}

/* Whether t in f centred at p stays off every gap label already placed. */
static bool g_clear(const char *t, const lv_font_t *f, tg_pt_t p)
{
    const float hw = 0.5f * (float)text_w(t, f) + G_BOX_PAD * s_s;
    const float hh = 0.5f * (float)lv_font_get_line_height(f) + G_BOX_PAD * s_s;
    for (int k = 0; k < s_gr->nbox; k++) {
        const gbox_t *b = &s_gr->box[k];
        if (p.x - hw < b->x1 && b->x0 < p.x + hw && p.y - hh < b->y1 && b->y0 < p.y + hh) {
            return false;
        }
    }
    const dgraph_t *G = s_gr;
    if (G->now) {
        /* Off the Now line by its half width and the same pad. */
        const float nx = cosf(G->now_deg * TG_DEG2RAD), ny = sinf(G->now_deg * TG_DEG2RAD);
        const float ext = hw * fabsf(nx) + hh * fabsf(ny) + 0.5f * G_NOW_W * s_s;
        const bool ahead = p.x * ny - p.y * nx > 0.0f;     /* on the line's side of the centre */
        if (ahead && fabsf(p.x * nx + p.y * ny) < ext) {
            return false;
        }
    }
    return true;
}

/* "30", "-4"; seeing in tenths, "1.5", whole values still without one. */
static void fmt_num(char *out, size_t size, float v, const char *suffix)
{
    const int q = s_graph == TONIGHT_SEEING ? (int)lroundf(v * 10.0f) : 10 * (int)lroundf(v);
    const int a = q < 0 ? -q : q;
    if (a % 10 == 0) {
        snprintf(out, size, "%d%s", q / 10, suffix);
    } else {
        snprintf(out, size, "%s%d.%d%s", q < 0 ? "-" : "", a / 10, a % 10, suffix);
    }
}

typedef struct {
    float    v;
    char     text[48];
    uint32_t rgb;
} gend_t;

/* One side of the gap: candidates in priority order; each is shown only when
 * it keeps G_END_CLEAR from every one already shown on that side. */
static void g_side(lv_obj_t *const *labels, const gend_t *c, int nc, float deg)
{
    const tonight_graph_t *g = &s_gr->cur.g;
    float placed[G_END_N];
    int used = 0;
    for (int k = 0; k < nc && used < G_END_N; k++) {
        if (isnan(c[k].v) || c[k].text[0] == '\0') {
            continue;
        }
        const float r = g_rad(g, c[k].v);
        bool clear = true;
        for (int j = 0; j < used; j++) {
            clear = clear && fabsf(r - placed[j]) >= G_END_CLEAR * s_s;
        }
        /* Step away from the dial end, 2 degrees at a time, past the Now line or pill. */
        const lv_font_t *f = lv_obj_get_style_text_font(labels[used], 0);
        tg_pt_t p = g_at(r, deg);
        bool fits = false;
        for (int t = 0; clear && t < G_END_TRIES && !fits; t++) {
            p = g_at(r, deg + (deg < 0.0f ? -2.0f : 2.0f) * (float)t);
            fits = g_clear(c[k].text, f, p);
        }
        if (!fits) {
            continue;
        }
        g_place(labels[used], c[k].text, c[k].rgb, p);
        placed[used++] = r;
    }
    for (; used < G_END_N; used++) {
        set_hidden(labels[used], true);
    }
}

/* Limit numbers on the left end, zone words (temperature: its scale and the
 * freezing line) on the right end, both just past the ring ends. */
static void graph_end_labels(void)
{
    const dgraph_t *G = s_gr;
    const tonight_graph_t *g = &G->cur.g;
    const char *unit = s_graph == TONIGHT_CLOUD ? "%" : s_graph == TONIGHT_TEMP ? DEG_SIGN : "";
    gend_t c[G_END_N];
    int nc = 0;

    if (s_graph == TONIGHT_TEMP) {
        for (int k = 0; k < G_END_N; k++) {
            set_hidden(s_g_end[k], true);       /* nothing on the left */
        }
        const float frz = G->cur.metric ? 0.0f : 32.0f;
        c[nc].v = frz > g->vmin && frz < g->vmax ? frz : NAN;
        fmt_num(c[nc].text, sizeof(c[nc].text), frz, DEG_SIGN " freezing");
        c[nc++].rgb = C_NUM;
    } else {
        for (int k = 0; k < 2; k++) {
            c[nc].v = g->limit[k] > g->vmin && g->limit[k] < g->vmax ? g->limit[k] : NAN;
            fmt_num(c[nc].text, sizeof(c[nc].text), g->limit[k], unit);
            c[nc++].rgb = C_NUM;
        }
    }
    c[nc].v = g->vmin;
    fmt_num(c[nc].text, sizeof(c[nc].text), g->vmin, unit);
    c[nc++].rgb = C_MUTED;
    c[nc].v = g->vmax;
    fmt_num(c[nc].text, sizeof(c[nc].text), g->vmax, unit);
    c[nc++].rgb = C_MUTED;
    if (s_graph == TONIGHT_TEMP) {
        g_side(s_g_end + G_END_N, c, nc, G_END_DEG);
        return;
    }
    g_side(s_g_end, c, nc, -G_END_DEG);

    /* Zone words, each in the middle of its own ring. */
    static const tonight_zone_t up[3] = { TONIGHT_ZONE_GOOD, TONIGHT_ZONE_FAIR, TONIGHT_ZONE_POOR };
    static const tonight_zone_t down[3] = { TONIGHT_ZONE_POOR, TONIGHT_ZONE_FAIR, TONIGHT_ZONE_GOOD };
    const tonight_zone_t *z = g->higher_better ? down : up;
    const float l0 = fminf(fmaxf(g->limit[0], g->vmin), g->vmax);
    const float l1 = fminf(fmaxf(g->limit[1], l0), g->vmax);
    const float edge[4] = { g->vmin, l0, l1, g->vmax };
    nc = 0;
    for (int k = 0; k < 3; k++) {
        c[nc].v = edge[k + 1] > edge[k] ? 0.5f * (edge[k] + edge[k + 1]) : NAN;
        snprintf(c[nc].text, sizeof(c[nc].text), "%s", g->band_word[z[k] - TONIGHT_ZONE_GOOD]);
        c[nc++].rgb = tonight_zone_word_rgb(z[k]);
    }
    g_side(s_g_end + G_END_N, c, nc, G_END_DEG);
}

/* Day names at local midnight, hour numbers every six hours, none beside Now. */
static void graph_hour_labels(void)
{
    const dgraph_t *G = s_gr;
    const tonight_graph_t *g = &G->cur.g;
    const tonight_units_t u = { .metric = G->cur.metric, .clock_24h = G->cur.h24, .compact = true };
    const int n = graph_hours(g);
    int used = 0;
    for (int i = 0; i < n && used < G_HOUR_LABELS; i++) {
        struct tm tm;
        const time_t t = (time_t)g->utc[i];
        if (!localtime_r(&t, &tm) || tm.tm_hour % G_HOUR_STEP != 0) {
            continue;
        }
        if (G->now && abs(i - g->now_index) <= G_HOUR_CLEAR) {
            continue;
        }
        char text[16];
        const bool day = tm.tm_hour == 0;
        if (day) {
            strftime(text, sizeof(text), "%a", &tm);
        } else {
            tonight_format_hour(text, sizeof(text), g->utc[i], &u);
            text[strcspn(text, ": ")] = '\0';
        }
        g_place(s_g_hour[used++], text, day ? C_ICON : C_BODY, g_at(G_HOUR_R * s_s, g_deg((float)i)));
    }
    for (; used < G_HOUR_LABELS; used++) {
        set_hidden(s_g_hour[used], true);
    }
    set_hidden(s_g_pill, !G->now);
    if (G->now) {
        const int before = s_gr->nbox;
        const tg_pt_t p = g_at(G_HOUR_R * s_s, G->now_deg);
        g_place(s_g_pill, "Now", C_BG, p);
        if (s_gr->nbox > before) {          /* the pill, not its text, is what the block avoids */
            const float hw = 0.5f * G_PILL_W * s_s, hh = 0.5f * G_PILL_H * s_s;
            s_gr->box[before] = (gbox_t){ p.x - hw, p.y - hh, p.x + hw, p.y + hh };
        }
    }
}

/* Temperature: the frost span's label ("Frost 21:00 to 05:00") on the dial
 * over the middle of the span, inside the lane ring; when it cannot fit, the
 * single word "Frost" or "Dew" from the dew analysis. */
static void graph_tag(void)
{
    const tonight_graph_t *g = &s_gr->cur.g;
    set_hidden(s_g_tag, true);
    if (s_graph != TONIGHT_TEMP || graph_hours(g) <= 0 || g->frost_end_utc <= g->frost_start_utc) {
        return;
    }
    const uint32_t mid = g->frost_start_utc + (g->frost_end_utc - g->frost_start_utc) / 2u;
    const float deg = g_deg(mid > g->utc[0] ? (float)(mid - g->utc[0]) / 3600.0f : 0.0f);
    const char *const text[2] = { g->frost_label, s_gr->dew.frost ? "Frost" : "Dew" };
    const lv_font_t *f = lv_obj_get_style_text_font(s_g_tag, 0);
    const float rout = (G_LANE_R1 - M_SKY_IN) * s_s, hh = 0.5f * (float)lv_font_get_line_height(f);
    for (int k = 0; k < 2; k++) {
        if (text[k][0] == '\0') {
            continue;
        }
        const float hw = 0.5f * (float)text_w(text[k], f);
        for (float r = G_TAG_R; r >= G_R0 + 20.0f; r -= 20.0f) {
            const tg_pt_t p = g_at(r * s_s, deg);
            const float fx = fabsf(p.x) + hw, fy = fabsf(p.y) + hh;
            if (fx * fx + fy * fy <= rout * rout) {
                g_place(s_g_tag, text[k], C_ICE, p);
                return;
            }
        }
    }
}

/* Width of the centre disc at a text line centred y design px from the top,
 * measured at the line's edge farther from the centre. */
static int disc_w(float y, const lv_font_t *f)
{
    const float d = fabsf((y - D_C) * s_s) + 0.5f * (float)lv_font_get_line_height(f);
    return (int)(2.0f * tg_chord_half(G_DISC_R * s_s, 0.0f, d));
}

static uint32_t graph_judge_rgb(const tonight_graph_t *g)
{
    if (s_graph == TONIGHT_TEMP && frosty(g->now_zone)) {
        return C_ICE;
    }
    return tonight_zone_word_rgb(g->now_zone);
}

/* The headline's colour class comes with the graph; temperature's dew or
 * frost reads in ice, as on its lane. */
static uint32_t graph_head_rgb(const tonight_graph_t *g)
{
    if (s_graph == TONIGHT_TEMP) {
        return frosty(g->headline_zone) ? C_ICE : C_TEXT;
    }
    return tonight_zone_word_rgb(g->headline_zone);
}

static void graph_centre(void)
{
    const tonight_graph_t *g = &s_gr->cur.g;
    const int space = lv_obj_get_style_text_letter_space(s_g_name, 0) * (int)strlen(g->name);
    fit_row(s_g_name, g->name, s_small_ladder, LADDER_N, disc_w(G_NAME_Y, s_small_ladder[0]) - space);
    fit_row(s_g_value, g->now_value, s_g_value_ladder, 4, disc_w(G_VALUE_Y, s_g_value_ladder[0]));
    fit_row(s_g_judge, g->now_word, s_g_judge_ladder, 3, disc_w(G_JUDGE_Y, s_g_judge_ladder[0]));
    set_text_color(s_g_judge, graph_judge_rgb(g));
}

/* Free half width of the bottom gap for a line spanning y0..y1 px below the
 * centre: the wedge less a margin, the glass less a margin, and clear of any
 * ring label beside it. */
static float g_free_half(float y0, float y1)
{
    const dgraph_t *G = s_gr;
    float hw = tg_gap_half(G_GAP_HALF, 0.0f, y0, G_R0 * s_s) - G_GAP_MARGIN * s_s;
    hw = fminf(hw, tg_chord_half(D_C * s_s, 0.0f, fmaxf(fabsf(y0), fabsf(y1))) - G_RIM_MARGIN * s_s);
    float left = -hw, right = hw;
    const float pad = G_BOX_PAD * s_s, m = G_BOX_MARGIN * s_s;
    for (int k = 0; k < G->nbox; k++) {
        const gbox_t *b = &G->box[k];
        if (b->y0 < y1 + pad && y0 - pad < b->y1) {
            if (b->x1 <= 0.0f) {
                left = fmaxf(left, b->x1 + m);
            } else if (b->x0 >= 0.0f) {
                right = fminf(right, b->x0 - m);
            }
        }
    }
    const float w = fminf(-left, right);
    return w > 0.0f ? w : 0.0f;
}

/* Lay text out from y (px below the centre) in face f, at most max_lines
 * lines, each broken at spaces to the width free at its own height. Returns
 * the lines used, 0 when a word does not fit or the block would reach Back.
 * With commit set, writes the lines to s_g_line[first ...]. */
static int g_wrap(const char *text, const lv_font_t *f, float y, int first, int max_lines, bool commit,
                  uint32_t rgb, float *end)
{
    const float lh = (float)lv_font_get_line_height(f);
    const float limit = (G_BACK_Y - G_BACK_CLEAR - D_C) * s_s;
    char line[48];
    int lines = 0;
    while (*text != '\0') {
        while (*text == ' ') {
            text++;
        }
        if (*text == '\0') {
            break;
        }
        if (lines >= max_lines || y + lh > limit) {
            return 0;
        }
        const float avail = 2.0f * g_free_half(y, y + lh);
        size_t fit = 0, e = 0;
        for (;;) {
            while (text[e] == ' ') {
                e++;
            }
            if (text[e] == '\0') {
                break;
            }
            while (text[e] != ' ' && text[e] != '\0') {
                e++;
            }
            if (e >= sizeof(line)) {
                break;
            }
            memcpy(line, text, e);
            line[e] = '\0';
            if ((float)text_w(line, f) > avail) {
                break;
            }
            fit = e;
        }
        if (fit == 0) {
            return 0;
        }
        if (commit) {
            lv_obj_t *l = s_g_line[first + lines];
            memcpy(line, text, fit);
            line[fit] = '\0';
            lv_obj_set_style_text_font(l, f, 0);
            set_text(l, line);
            set_text_color(l, rgb);
            lv_obj_align(l, LV_ALIGN_CENTER, 0, (int32_t)lroundf(y + 0.5f * lh));
            set_hidden(l, false);
        }
        lines++;
        text += fit;
        y += lh + G_LINE_GAP * s_s;
    }
    *end = y;
    return lines;
}

/* The key row (or one item per row when the pair does not fit); hidden when
 * neither fits above Back. */
static void graph_key(float y)
{
    for (int i = 0; i < 2; i++) {
        set_hidden(s_g_key[i], true);
        set_hidden(s_g_sw[i], true);
    }
    const bool temp = s_graph == TONIGHT_TEMP;
    if (!temp && !(s_graph == TONIGHT_CLOUD && s_gr->band)) {
        return;
    }
    const char *text[2] = { temp ? "Temperature" : "Astrospheric", temp ? "Dew point" : "Others" };
    const uint32_t rgb[2] = { C_LINE, temp ? C_DEW : C_BAND };
    const bool box[2] = { false, !temp };
    const lv_font_t *f = s_small_ladder[0];
    const float h = G_KEY_H * s_s, limit = (G_BACK_Y - G_BACK_CLEAR - D_C) * s_s;
    float w[2];
    for (int i = 0; i < 2; i++) {
        w[i] = G_KEY_TEXT * s_s + (float)text_w(text[i], f);
    }
    int rows;
    if (y + h <= limit && w[0] + w[1] + G_KEY_GAP * s_s <= 2.0f * g_free_half(y, y + h)) {
        rows = 1;
    } else if (y + G_KEY_ROW * s_s + h <= limit && w[0] <= 2.0f * g_free_half(y, y + h) &&
               w[1] <= 2.0f * g_free_half(y + G_KEY_ROW * s_s, y + G_KEY_ROW * s_s + h)) {
        rows = 2;
    } else {
        return;
    }
    float x = rows == 1 ? -0.5f * (w[0] + w[1] + G_KEY_GAP * s_s) : -0.5f * w[0];
    for (int i = 0; i < 2; i++) {
        const float yc = y + 0.5f * h;
        lv_obj_t *sw = s_g_sw[i];
        const int sh = px(box[i] ? G_KEY_BOX_H : G_KEY_LINE_H);
        lv_obj_set_size(sw, px(G_KEY_SW), sh > 0 ? sh : 1);
        lv_obj_set_style_radius(sw, box[i] ? px(3.0f) : 0, 0);
        lv_obj_set_style_bg_opa(sw, box[i] ? LV_OPA_80 : LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(sw, col(rgb[i]), 0);
        lv_obj_align(sw, LV_ALIGN_CENTER, (int32_t)lroundf(x + 0.5f * G_KEY_SW * s_s), (int32_t)lroundf(yc));
        set_hidden(sw, false);
        lv_obj_set_style_text_font(s_g_key[i], f, 0);
        set_text(s_g_key[i], text[i]);
        lv_obj_align(s_g_key[i], LV_ALIGN_CENTER, (int32_t)lroundf(x + w[i] - 0.5f * (float)text_w(text[i], f)),
                     (int32_t)lroundf(yc));
        set_hidden(s_g_key[i], false);
        if (rows == 1) {
            x += w[i] + G_KEY_GAP * s_s;
        } else {
            y += G_KEY_ROW * s_s;
            x = -0.5f * w[1];
        }
    }
}

/* Headline, supporting line and key, from y 560 down the gap. A text no face
 * of its ladder can lay out is left out, never cut. */
static void graph_stack(void)
{
    const tonight_graph_t *g = &s_gr->cur.g;
    for (int i = 0; i < G_LINES; i++) {
        set_hidden(s_g_line[i], true);
    }
    const char *text[2] = { g->headline, g->support };
    const lv_font_t *const *ladder[2] = { s_g_head_ladder, s_small_ladder };
    const uint32_t rgb[2] = { graph_head_rgb(g), C_ICON };
    float y = (G_STACK_Y - D_C) * s_s;
    int used = 0;
    /* Tried in turn: one line at the two larger faces, then two lines at
     * them, the smallest face last. */
    static const struct { int lines, face; } k_try[] = {
        { 1, 0 }, { 1, 1 }, { 2, 0 }, { 2, 1 }, { 1, 2 }, { 2, 2 },
    };
    for (int k = 0; k < 2; k++) {
        bool done = text[k][0] == '\0';
        for (size_t t = 0; t < sizeof(k_try) / sizeof(k_try[0]) && !done; t++) {
            const lv_font_t *f = ladder[k][k_try[t].face];
            float end = y;
            const int nl = g_wrap(text[k], f, y, used, k_try[t].lines, false, rgb[k], &end);
            if (nl > 0) {
                g_wrap(text[k], f, y, used, k_try[t].lines, true, rgb[k], &end);
                used += nl;
                y = end + G_ITEM_GAP * s_s;
                done = true;
            }
        }
    }
    graph_key(y);
}

/* Everything the data decides: geometry, then the labels in an order where
 * every gap label is placed before the block that must keep clear of it. */
static void graph_layout(void)
{
    s_gr->nbox = 0;
    graph_geometry();
    graph_hour_labels();                    /* first: the ring-end labels give way to Now */
    graph_end_labels();
    graph_tag();
    graph_centre();
    graph_stack();
}

/* ---- Graph screens: drawing ----------------------------------------------- */

static void g_line(const dctx_t *c, tg_pt_t a, tg_pt_t b, int w, lv_color_t color, bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color;
    d.width = w > 0 ? w : 1;
    d.opa = LV_OPA_COVER;
    d.round_start = round;
    d.round_end = round;
    d.p1.x = c->tx + a.x;
    d.p1.y = c->ty + a.y;
    d.p2.x = c->tx + b.x;
    d.p2.y = c->ty + b.y;
    lv_draw_line(c->layer, &d);
}

static tg_pt_t g_abs(const dctx_t *c, tg_pt_t p)
{
    return (tg_pt_t){ c->tx + p.x, c->ty + p.y };
}

static void g_series(const dctx_t *c, int k, uint32_t rgb)
{
    const dgraph_t *G = s_gr;
    const lv_color_t color = col(rgb);
    const int w = px(G_SERIES_W);
    for (int i = 0; i + 1 < G_HOURS; i++) {
        if (G->ok[k][i] && G->ok[k][i + 1]) {
            g_line(c, G->pt[k][i], G->pt[k][i + 1], w, color, true);
        }
    }
}

static void graph_paint(lv_layer_t *layer, float cx, float cy, int32_t bottom)
{
    if (!s_gr) {
        return;
    }
    const dgraph_t *G = s_gr;
    const dctx_t c = { layer, cx, cy, cx - 0.5f, cy - 0.5f, s_s };
    if (s_moon_mode) {
        moon_draw(&c, bottom);
        return;
    }
    const float a0 = G_T0, a1 = -G_T0;

    /* Zone rings, darker over the dark hours; temperature: dark hours only. */
    for (int k = 0; k < G->nring; k++) {
        band(&c, G->ring_r[k], G->ring_r[k + 1], a0, a1, CUT_NONE, 0.0f, col(G->ring_rgb[k]));
        for (int j = 0; j < G->nrun; j++) {
            band(&c, G->ring_r[k], G->ring_r[k + 1], G->run_a[j], G->run_b[j], CUT_NONE, 0.0f,
                 col(G->ring_night_rgb[k]));
        }
    }
    if (G->nring == 0) {
        for (int j = 0; j < G->nrun; j++) {
            band(&c, G_R0 * c.s, G_R1 * c.s, G->run_a[j], G->run_b[j], CUT_NONE, 0.0f, col(C_NIGHT));
        }
    }
    for (int k = 0; k < G->ngrid; k++) {
        band(&c, G->grid_r[k] - 0.5f, G->grid_r[k] + 0.5f, a0, a1, CUT_NONE, 0.0f, col(C_GRID));
    }
    const lv_color_t limit = col(C_LIMIT);
    for (int k = 0; k < 2; k++) {
        for (int j = 0; j < G->ndash[k]; j++) {
            g_line(&c, G->dash[k][j][0], G->dash[k][j][1], px(G_DASH_W), limit, false);
        }
    }

    /* Lane ring and darkness ring, one cell per hour. */
    const int n = graph_hours(&G->cur.g);
    for (int i = 0; i < n; i++) {
        const float a = g_deg((float)i - 0.5f) + G_CELL_INSET, b = g_deg((float)i + 0.5f) - G_CELL_INSET;
        band(&c, G_LANE_R1 * c.s, G_LANE_R2 * c.s, a, b, CUT_NONE, 0.0f, col(G->lane_rgb[i]));
        band(&c, G_DARK_R1 * c.s, G_DARK_R2 * c.s, a, b, CUT_NONE, 0.0f,
             col(tonight_zone_cell_rgb(G->cur.dark[i])));
    }

    /* Other models' band: two triangles per hour where both edges are set. */
    if (G->band) {
        const lv_color_t bc = col(C_BAND);
        for (int i = 0; i + 1 < G_HOURS; i++) {
            if (G->ok[1][i] && G->ok[2][i] && G->ok[1][i + 1] && G->ok[2][i + 1]) {
                tri_opa(&c, g_abs(&c, G->pt[1][i]), g_abs(&c, G->pt[2][i]), g_abs(&c, G->pt[2][i + 1]), bc,
                        G_BAND_OPA);
                tri_opa(&c, g_abs(&c, G->pt[1][i]), g_abs(&c, G->pt[2][i + 1]), g_abs(&c, G->pt[1][i + 1]), bc,
                        G_BAND_OPA);
            }
        }
    }
    if (s_graph == TONIGHT_TEMP) {
        g_series(&c, 1, C_DEW);
    }
    g_series(&c, 0, C_LINE);

    if (G->now) {
        g_line(&c, G->now_p1, G->now_p2, px(G_NOW_W), col(C_LINE), false);
        const int r = px(G_DOT_R);
        for (int k = 0; k < G->ndot; k++) {
            const tg_pt_t p = g_abs(&c, G->dot[k]);
            const int32_t x = (int32_t)lroundf(p.x), y = (int32_t)lroundf(p.y);
            lv_draw_rect_dsc_t d;
            lv_draw_rect_dsc_init(&d);
            d.radius = LV_RADIUS_CIRCLE;
            d.bg_color = col(G->dot_rgb[k]);
            d.bg_opa = LV_OPA_COVER;
            d.border_color = col(C_BG);
            d.border_width = px(G_DOT_BORDER);
            d.border_opa = LV_OPA_COVER;
            const lv_area_t a = { x - r, y - r, x + r, y + r };
            lv_draw_rect(c.layer, &d, &a);
        }
    }
}

/* Only without a stored picture (no memory for one): draw on every repaint. */
static void graph_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !s_g || s_cv[1]) {
        return;
    }
    lv_area_t oa;
    lv_obj_get_coords(s_g, &oa);
    graph_paint(layer, (float)(oa.x1 + lv_area_get_width(&oa) / 2),
                (float)(oa.y1 + lv_area_get_height(&oa) / 2), oa.y2);
}

/* ---- Stored pictures --------------------------------------------------------
 * The arcs and triangles of a screen cost a few hundred ms to draw in
 * software, and the panel repaints whole on any change, a pressed button
 * included. So each screen is drawn once into a picture when its data
 * changes, and a repaint only copies that picture. */

static void bake_delete_cb(lv_event_t *e)
{
    lv_draw_buf_destroy(lv_canvas_get_draw_buf(lv_event_get_target_obj(e)));
}

/* The picture for parent, under its other children. NULL without memory;
 * the screen then draws on every repaint as before. */
static lv_obj_t *bake_create(lv_obj_t *parent, int w)
{
    lv_draw_buf_t *buf = lv_draw_buf_create((uint32_t)w, (uint32_t)w, LV_COLOR_FORMAT_RGB565, 0);
    if (!buf) {
        ESP_LOGW(TAG, "no memory for a stored picture, drawing live");
        return NULL;
    }
    lv_draw_buf_clear(buf, NULL);
    lv_obj_t *cv = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(cv, buf);
    lv_obj_center(cv);
    lv_obj_move_to_index(cv, 0);
    lv_obj_add_event_cb(cv, bake_delete_cb, LV_EVENT_DELETE, NULL);
    return cv;
}

/* Redraw one screen's picture: 0 the dial, 1 the graph screens. */
static void bake(int which)
{
    lv_obj_t *cv = s_cv[which];
    if (!cv) {
        lv_obj_invalidate(which ? s_g : s_body);
        return;
    }
    lv_canvas_fill_bg(cv, col(C_BG), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(cv, &layer);
    if (which) {
        graph_paint(&layer, (float)s_half, (float)s_half, 2 * s_half - 1);
    } else {
        dial_paint(&layer, (float)s_half, (float)s_half);
    }
    lv_canvas_finish_layer(cv, &layer);
}

/* ---- Moon screen ------------------------------------------------------------ */

static uint32_t m_end(const moon_night_t *m)
{
    return m->start + (uint32_t)(m->count - 1) * MOON_NIGHT_STEP_S;
}

/* Time on the 180 degree dial: sunset at -90, sunrise at +90. */
static float m_deg(const moon_night_t *m, uint32_t t)
{
    const uint32_t t1 = m_end(m);
    if (t <= m->start) {
        return -90.0f;
    }
    if (t >= t1) {
        return 90.0f;
    }
    return -90.0f + 180.0f * (float)(t - m->start) / (float)(t1 - m->start);
}

/* Altitude to radius in px: the horizon at 0, M_TOP at 80 degrees. */
static float m_rad(float alt)
{
    const float a = isnan(alt) ? 0.0f : fminf(fmaxf(alt, 0.0f), M_ALT_TOP);
    return (M_RH + a / M_ALT_TOP * (M_TOP - M_RH)) * s_s;
}

static bool in_night(const moon_night_t *m, uint32_t t)
{
    return t != 0 && t >= m->start && t <= m_end(m);
}

/* Inputs from the update; the pointer to the Moon night dies with the call. */
static void moon_store(const tonight_view_t *view, const moon_night_t *moon, const astro_night_t *night,
                       const astro_status_t *st)
{
    mdata_t *m = &s_gr->min;
    memset(m, 0, sizeof(*m));
    if (moon && moon->count >= 2 && moon->count <= MOON_NIGHT_MAX) {
        m->moon = *moon;
        m->have = true;
    }
    m->dark_deg = tonight_dark_deg(night);
    m->lat = st->lat;
    m->lon = st->lon;
    m->dark_s = view->dark_start_utc;
    m->dark_e = view->dark_end_utc;
    snprintf(m->dark_label, sizeof(m->dark_label), "%s", view->dark_label);
    snprintf(m->headline, sizeof(m->headline), "%s", view->moon_headline);
    snprintf(m->lit, sizeof(m->lit), "%s", view->reading[TONIGHT_MOON].value);
}

static void moon_build(mdata_t *d)
{
    const app_config_t *cfg = app_config_get();
    memcpy(d, &s_gr->min, sizeof(*d));
    d->h24 = cfg->weather_time_format == 1;
    d->metric = cfg->weather_units != 0;
    d->now_min = s_g_now / 60u;
    if (d->have) {
        /* The phase at the middle of the night, as the page computes the lit share. */
        moon_state_t ms;
        const uint32_t mid = d->moon.start + (uint32_t)(d->moon.count - 1) * (MOON_NIGHT_STEP_S / 2);
        moon_compute((time_t)mid, (double)d->lat, (double)d->lon, &ms);
        d->illum = fminf(fmaxf(ms.illum, 0.0f), 1.0f);
        d->waxing = ms.waxing;
    }
}

/* One ring cell from a to b; a cell edge on an hour or a night end is pulled
 * in by the cell gap, an edge where only the colour changes is not. */
static void m_run_add(const moon_night_t *m, bool lane, uint32_t a, uint32_t b, bool gap_a, bool gap_b,
                      uint32_t rgb)
{
    dgraph_t *G = s_gr;
    const float da = m_deg(m, a) + (gap_a ? G_CELL_INSET : 0.0f);
    const float db = m_deg(m, b) - (gap_b ? G_CELL_INSET : 0.0f);
    if (db > da && G->m_nrun < M_RUNS) {
        G->m_ra[G->m_nrun] = da;
        G->m_rb[G->m_nrun] = db;
        G->m_rrgb[G->m_nrun] = rgb;
        G->m_rlane[G->m_nrun++] = lane;
    }
}

/* Ring cells: one piece per 10 minute sample, cut at every local hour; runs of
 * one colour merge. */
static void moon_rings(const mdata_t *d)
{
    const moon_night_t *m = &d->moon;
    const uint32_t t0 = m->start, t1 = m_end(m);
    s_gr->m_nrun = 0;
    for (int lane = 0; lane < 2; lane++) {
        struct tm tm;
        const time_t ts = (time_t)t0;
        uint32_t hb = t0 + 3600u;
        if (localtime_r(&ts, &tm)) {
            hb = t0 - (uint32_t)(tm.tm_min * 60 + tm.tm_sec) + 3600u;
        }
        uint32_t p0 = t0, run0 = t0, rgb = 0;
        bool open = false, edge0 = true;
        while (p0 < t1) {
            int k = (int)((p0 - t0 + MOON_NIGHT_STEP_S / 2) / MOON_NIGHT_STEP_S);
            if (k > m->count - 1) {
                k = m->count - 1;
            }
            const uint32_t send = t0 + (uint32_t)k * MOON_NIGHT_STEP_S + MOON_NIGHT_STEP_S / 2;
            while (hb <= p0) {
                hb += 3600u;
            }
            uint32_t p1 = send < hb ? send : hb;
            if (p1 > t1) {
                p1 = t1;
            }
            const tonight_zone_t z = lane ? (m->alt[k] > 0.0f ? TONIGHT_ZONE_POOR : TONIGHT_ZONE_GOOD)
                                   : m->sun[k] < d->dark_deg ? TONIGHT_ZONE_GOOD
                                   : m->sun[k] < G_TWILIGHT_DEG ? TONIGHT_ZONE_FAIR : TONIGHT_ZONE_POOR;
            const uint32_t c = tonight_zone_cell_rgb(z);
            if (open && c != rgb) {
                m_run_add(m, lane != 0, run0, p0, edge0, false, rgb);
                run0 = p0;
                edge0 = false;
            }
            if (!open) {
                run0 = p0;
                open = true;
            }
            rgb = c;
            if (p1 == hb || p1 == t1) {
                m_run_add(m, lane != 0, run0, p1, edge0, true, rgb);
                open = false;
                edge0 = true;
            }
            p0 = p1;
        }
    }
}

/* The Moon's altitude above the horizon, and the fill under it: one piece
 * per sample pair, ended at the horizon where the Moon rises or sets. */
static void moon_curve(const mdata_t *d)
{
    dgraph_t *G = s_gr;
    const moon_night_t *m = &d->moon;
    const float rh = M_RH * s_s;
    for (int i = 0; i < MOON_NIGHT_MAX; i++) {
        G->m_seg[i] = false;
    }
    for (int i = 0; i + 1 < m->count; i++) {
        const float a0 = isnan(m->alt[i]) ? -1.0f : m->alt[i];
        const float a1 = isnan(m->alt[i + 1]) ? -1.0f : m->alt[i + 1];
        const bool up0 = a0 > 0.0f, up1 = a1 > 0.0f;
        if (!up0 && !up1) {
            continue;
        }
        const float d0 = m_deg(m, m->start + (uint32_t)i * MOON_NIGHT_STEP_S);
        const float d1 = m_deg(m, m->start + (uint32_t)(i + 1) * MOON_NIGHT_STEP_S);
        float da = d0, db = d1;
        if (!up0) {
            da = d0 + (d1 - d0) * (-a0) / (a1 - a0);    /* a1 > 0 >= a0 */
        }
        if (!up1) {
            db = d0 + (d1 - d0) * a0 / (a0 - a1);       /* a0 > 0 >= a1 */
        }
        G->m_ca[i] = up0 ? g_at(m_rad(a0), d0) : g_at(rh, da);
        G->m_cb[i] = up1 ? g_at(m_rad(a1), d1) : g_at(rh, db);
        G->m_ha[i] = g_at(rh, da);
        G->m_hb[i] = g_at(rh, db);
        G->m_seg[i] = true;
    }
}

static void moon_geometry(const mdata_t *d)
{
    dgraph_t *G = s_gr;
    const moon_night_t *m = &d->moon;
    moon_rings(d);
    moon_curve(d);

    G->m_sky = d->dark_s != 0 && d->dark_e > d->dark_s;
    if (G->m_sky) {
        G->m_sky_a = m_deg(m, d->dark_s);
        G->m_sky_b = m_deg(m, d->dark_e);
    }
    G->m_free = m->free_start != 0 && m->free_end > m->free_start;
    if (G->m_free) {
        G->m_free_a = m_deg(m, m->free_start);
        G->m_free_b = m_deg(m, m->free_end);
    }
    G->m_nev = 0;
    const uint32_t ev[2] = { m->set, m->rise };
    for (int k = 0; k < 2; k++) {
        if (in_night(m, ev[k])) {
            G->m_ev[G->m_nev++] = g_at(M_RH * s_s, m_deg(m, ev[k]));
        }
    }

    const uint32_t now = d->now_min * 60u;
    G->m_now = in_night(m, now);
    G->m_now_dot = false;
    if (G->m_now) {
        G->m_now_deg = m_deg(m, now);
        G->m_now_p1 = g_at(M_RH * s_s, G->m_now_deg);
        G->m_now_p2 = g_at(G_NOW_R2 * s_s, G->m_now_deg);
        int k = (int)((now - m->start + MOON_NIGHT_STEP_S / 2) / MOON_NIGHT_STEP_S);
        if (k > m->count - 1) {
            k = m->count - 1;
        }
        G->m_now_dot = m->alt[k] > 0.0f;
        if (G->m_now_dot) {
            G->m_now_dp = g_at(m_rad(m->alt[k]), G->m_now_deg);
        }
    }

    /* Phase disc: rows between the terminator and the lit limb. Waxing is lit
     * on the right seen from the north, mirrored south of the equator. */
    G->m_phase = true;
    const float r = M_PHASE_R * s_s, k = d->illum;
    const bool right = d->waxing == (d->lat >= 0.0f);
    for (int j = 0; j <= M_PHASE_ROWS; j++) {
        const float y = -r + 2.0f * r * (float)j / (float)M_PHASE_ROWS;
        const float w = sqrtf(fmaxf(r * r - y * y, 0.0f));
        const float t = (1.0f - 2.0f * k) * w;
        G->m_ph_y[j] = y;
        G->m_ph_xl[j] = right ? t : -w;
        G->m_ph_xr[j] = right ? w : -t;
    }
}

/* Whether box b stays inside the sky band (inside the lane ring, outside the
 * horizon, above the ground) and off every placed label. */
static bool m_box_ok(gbox_t b)
{
    const float rin = (M_RH + M_SKY_IN) * s_s, rout = (G_LANE_R1 - M_SKY_IN) * s_s;
    if (b.y1 > -M_GROUND_CLEAR * s_s) {
        return false;
    }
    const float fx = fmaxf(fabsf(b.x0), fabsf(b.x1)), fy = fmaxf(fabsf(b.y0), fabsf(b.y1));
    if (fx * fx + fy * fy > rout * rout) {
        return false;
    }
    const float nx = b.x0 > 0.0f ? b.x0 : b.x1 < 0.0f ? b.x1 : 0.0f;
    const float ny = b.y0 > 0.0f ? b.y0 : b.y1 < 0.0f ? b.y1 : 0.0f;
    if (nx * nx + ny * ny < rin * rin) {
        return false;
    }
    const float pad = G_BOX_PAD * s_s;
    for (int k = 0; k < s_gr->nbox; k++) {
        const gbox_t *o = &s_gr->box[k];
        if (b.x0 < o->x1 + pad && o->x0 - pad < b.x1 && b.y0 < o->y1 + pad && o->y0 - pad < b.y1) {
            return false;
        }
    }
    return true;
}

static void m_box_add(gbox_t b)
{
    if (s_gr->nbox < (int)(sizeof(s_gr->box) / sizeof(s_gr->box[0]))) {
        s_gr->box[s_gr->nbox++] = b;
    }
}

/* Show l with t at centre (x, y) px when the box fits the sky band; else hide. */
static bool m_sky_text(lv_obj_t *l, const char *t, uint32_t rgb, float x, float y)
{
    const lv_font_t *f = lv_obj_get_style_text_font(l, 0);
    const float hw = 0.5f * (float)text_w(t, f), hh = 0.5f * (float)lv_font_get_line_height(f);
    const gbox_t b = { x - hw, y - hh, x + hw, y + hh };
    if (t[0] == '\0' || !m_box_ok(b)) {
        set_hidden(l, true);
        return false;
    }
    set_text(l, t);
    set_text_color(l, rgb);
    lv_obj_align(l, LV_ALIGN_CENTER, (int32_t)lroundf(x), (int32_t)lroundf(y));
    set_hidden(l, false);
    m_box_add(b);
    return true;
}

/* Even local hours along the rim, the Now pill, none beside it or at the
 * ground line. */
static void moon_hours(const mdata_t *d, const tonight_units_t *u)
{
    const dgraph_t *G = s_gr;
    const moon_night_t *m = &d->moon;
    const uint32_t t1 = m_end(m);
    struct tm tm;
    const time_t ts = (time_t)m->start;
    uint32_t b = m->start + 3600u;
    if (localtime_r(&ts, &tm)) {
        b = m->start - (uint32_t)(tm.tm_min * 60 + tm.tm_sec) + 3600u;
    }
    const lv_font_t *f = lv_obj_get_style_text_font(s_m_hour[0], 0);
    const float hh = 0.5f * (float)lv_font_get_line_height(f);
    int used = 0;
    for (; b < t1 && used < M_HOUR_LABELS; b += 3600u) {
        const time_t tb = (time_t)b;
        if (!localtime_r(&tb, &tm) || tm.tm_hour % 2 != 0) {
            continue;
        }
        const float deg = m_deg(m, b);
        const tg_pt_t p = g_at(G_HOUR_R * s_s, deg);
        if (p.y + hh > -M_GROUND_CLEAR * s_s || (G->m_now && fabsf(deg - G->m_now_deg) < M_HOUR_CLEAR)) {
            continue;
        }
        char text[16];
        tonight_format_hour(text, sizeof(text), b, u);
        text[strcspn(text, ": ")] = '\0';
        lv_obj_t *l = s_m_hour[used++];
        set_text(l, text);
        set_text_color(l, C_BODY);
        lv_obj_align(l, LV_ALIGN_CENTER, (int32_t)lroundf(p.x), (int32_t)lroundf(p.y));
        set_hidden(l, false);
    }
    for (; used < M_HOUR_LABELS; used++) {
        set_hidden(s_m_hour[used], true);
    }
    set_hidden(s_m_pill, !G->m_now);
    if (G->m_now) {
        const tg_pt_t p = g_at(G_HOUR_R * s_s, G->m_now_deg);
        lv_obj_align(s_m_pill, LV_ALIGN_CENTER, (int32_t)lroundf(p.x), (int32_t)lroundf(p.y));
    }
}

/* Words on the sky: the dark span at the top, "Horizon", the set and rise
 * marks, and the moon-free arc's two lines next to it. */
static void moon_sky_words(const mdata_t *d, const tonight_units_t *u)
{
    const dgraph_t *G = s_gr;
    const moon_night_t *m = &d->moon;
    char t[16], text[48];

    /* The dark span at the top, in the chord inside the lane ring: as high as
     * the mockup puts it, lowered just enough for a long (12 hour) line. */
    set_hidden(s_m_dark, true);
    if (d->dark_label[0] != '\0') {
        const float rout = (G_LANE_R1 - M_SKY_IN) * s_s;
        for (int f = 0; f < LADDER_N; f++) {
            const lv_font_t *font = s_small_ladder[f];
            const float hw = 0.5f * (float)text_w(d->dark_label, font);
            const float hh = 0.5f * (float)lv_font_get_line_height(font);
            const float top = hw < rout ? -sqrtf(rout * rout - hw * hw) : 0.0f;
            const float y = fmaxf((M_DARK_Y - D_C) * s_s, top + hh + 0.5f);
            lv_obj_set_style_text_font(s_m_dark, font, 0);
            if (m_sky_text(s_m_dark, d->dark_label, tonight_zone_word_rgb(TONIGHT_ZONE_GOOD), 0.0f, y)) {
                break;
            }
        }
    }
    m_sky_text(s_m_horizon, "Horizon", C_MUTED, 0.0f, (M_HORIZON_Y - D_C) * s_s);

    /* Set and rise: words beside their mark, on the outer side, top level with it. */
    const uint32_t ev[2] = { m->set, m->rise };
    const char *const verb[2] = { "Sets", "Rises" };
    for (int k = 0; k < 2; k++) {
        set_hidden(s_m_event[k], true);
        if (!in_night(m, ev[k])) {
            continue;
        }
        tonight_format_hour(t, sizeof(t), ev[k], u);
        snprintf(text, sizeof(text), "%s %s", verb[k], t);
        const tg_pt_t p = g_at(M_RH * s_s, m_deg(m, ev[k]));
        const lv_font_t *f = lv_obj_get_style_text_font(s_m_event[k], 0);
        const float w = (float)text_w(text, f), hh = 0.5f * (float)lv_font_get_line_height(f);
        const float gap = M_EVENT_GAP * s_s;
        const float x = p.x >= 0.0f ? p.x + gap + 0.5f * w : p.x - gap - 0.5f * w;
        const float y = fminf(p.y + hh, -M_GROUND_CLEAR * s_s - hh - 1.0f);
        if (!m_sky_text(s_m_event[k], text, C_MOON, x, y)) {
            /* Near twelve the side spot dips inside the horizon: go straight out instead. */
            const tg_pt_t q = g_at(M_RH * s_s + gap + sqrtf(0.25f * w * w + hh * hh), m_deg(m, ev[k]));
            m_sky_text(s_m_event[k], text, C_MOON, q.x, q.y);
        }
    }

    /* Moon-free: "Moon-free" over its times, searched from the arc's middle
     * inward and toward twelve until both lines fit the sky band. */
    set_hidden(s_m_free[0], true);
    set_hidden(s_m_free[1], true);
    if (!G->m_free) {
        return;
    }
    char a[16], b[16];
    tonight_format_hour(a, sizeof(a), m->free_start, u);
    tonight_format_hour(b, sizeof(b), m->free_end, u);
    snprintf(text, sizeof(text), "%s to %s", a, b);
    const lv_font_t *f = lv_obj_get_style_text_font(s_m_free[0], 0);
    const float lh = (float)lv_font_get_line_height(f);
    const float hw = 0.5f * fmaxf((float)text_w("Moon-free", f), (float)text_w(text, f));
    const float mid = 0.5f * (G->m_free_a + G->m_free_b);
    for (float r = M_FREE_R0; r >= M_RH + 40.0f; r -= M_FREE_RSTEP) {
        for (float step = 0.0f; step <= 90.0f; step += M_FREE_ASTEP) {
            const float deg = mid >= 0.0f ? mid - step : mid + step;
            if ((mid >= 0.0f && deg < 0.0f) || (mid < 0.0f && deg > 0.0f)) {
                break;
            }
            const tg_pt_t p = g_at(r * s_s, deg);
            const gbox_t box = { p.x - hw, p.y - lh, p.x + hw, p.y + lh };
            if (!m_box_ok(box)) {
                continue;
            }
            const uint32_t green = tonight_zone_word_rgb(TONIGHT_ZONE_GOOD);
            set_text(s_m_free[0], "Moon-free");
            set_text(s_m_free[1], text);
            for (int i = 0; i < 2; i++) {
                set_text_color(s_m_free[i], green);
                lv_obj_align(s_m_free[i], LV_ALIGN_CENTER, (int32_t)lroundf(p.x),
                             (int32_t)lroundf(p.y + ((float)i - 0.5f) * lh));
                set_hidden(s_m_free[i], false);
            }
            m_box_add(box);
            return;
        }
    }
}

/* Width of the panel for a line centred y design px down, at its far edge,
 * less the glass margin, capped to a column half width around x. */
static int ground_w(float y, const lv_font_t *f, float x, float half)
{
    const float d = fabsf((y - D_C) * s_s) + 0.5f * (float)lv_font_get_line_height(f);
    const float c = tg_chord_half(D_C * s_s, 0.0f, d) - G_RIM_MARGIN * s_s - fabsf(x * s_s);
    return (int)(2.0f * fminf(c, half * s_s));
}

/* Below the ground line: headline, the three values, the phase disc. */
static void moon_ground(const mdata_t *d, const tonight_units_t *u)
{
    const moon_night_t *m = &d->moon;
    fit_row(s_m_head, d->headline, s_m_head_ladder, 3, ground_w(M_HEAD_Y, s_m_head_ladder[0], 0.0f, D_C));
    set_text_color(s_m_head, C_MOON);

    char t[16], v[3][24];
    const char *lbl[3] = { "Lit", "", "Moon-free" };
    snprintf(v[0], sizeof(v[0]), "%s", d->lit);
    v[1][0] = '\0';
    if (in_night(m, m->set)) {
        lbl[1] = "Sets";
        tonight_format_hour(t, sizeof(t), m->set, u);
        snprintf(v[1], sizeof(v[1]), "%s", t);
    } else if (in_night(m, m->rise)) {
        lbl[1] = "Rises";
        tonight_format_hour(t, sizeof(t), m->rise, u);
        snprintf(v[1], sizeof(v[1]), "%s", t);
    }
    const int mins = m->free_end > m->free_start && m->free_start != 0
                   ? (int)((m->free_end - m->free_start + 30u) / 60u) : 0;
    if (mins < 60) {
        snprintf(v[2], sizeof(v[2]), "%d min", mins);
    } else if (mins % 60 == 0) {
        snprintf(v[2], sizeof(v[2]), "%d h", mins / 60);
    } else {
        snprintf(v[2], sizeof(v[2]), "%d h %d min", mins / 60, mins % 60);
    }
    for (int i = 0; i < 3; i++) {
        const float x = (float)(i - 1) * M_COL_X;
        lv_obj_t *l = s_m_col[i][0], *val = s_m_col[i][1];
        const bool show = v[i][0] != '\0' && lbl[i][0] != '\0';
        fit_row(l, show ? lbl[i] : "", s_small_ladder, LADDER_N, ground_w(M_LABEL_Y, s_small_ladder[0], x, M_COL_HALF));
        fit_row(val, show ? v[i] : "", s_m_value_ladder, 3, ground_w(M_VALUE_Y, s_m_value_ladder[0], x, M_COL_HALF));
        set_text_color(l, C_MUTED);
        set_text_color(val, C_TEXT);
    }
}

static void moon_layout(void)
{
    const mdata_t *d = &s_gr->mcur;
    const bool have = d->have;
    s_gr->nbox = 0;
    set_hidden(s_m_msg, have);
    lv_obj_t *const others[] = { s_m_dark, s_m_horizon, s_m_pill, s_m_head, s_m_event[0], s_m_event[1],
                                 s_m_free[0], s_m_free[1] };
    if (!have) {
        for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
            set_hidden(others[i], true);
        }
        for (int i = 0; i < M_HOUR_LABELS; i++) {
            set_hidden(s_m_hour[i], true);
        }
        for (int i = 0; i < 3; i++) {
            set_hidden(s_m_col[i][0], true);
            set_hidden(s_m_col[i][1], true);
        }
        return;
    }
    const tonight_units_t u = { .metric = d->metric, .clock_24h = d->h24, .compact = true };
    moon_geometry(d);
    moon_hours(d, &u);
    moon_sky_words(d, &u);
    moon_ground(d, &u);
}

static void moon_draw(const dctx_t *c, int32_t bottom)
{
    const dgraph_t *G = s_gr;
    const mdata_t *d = &G->mcur;
    if (!d->have) {
        return;
    }
    const float s = c->s;

    /* Sky: dark span, altitude circles at 30 and 60, the fill under the Moon,
     * the horizon and the Moon's path. */
    if (G->m_sky) {
        band(c, M_RH * s, M_TOP * s, G->m_sky_a, G->m_sky_b, CUT_NONE, 0.0f, col(C_NIGHT));
    }
    for (int k = 1; k <= 2; k++) {
        const float r = m_rad(30.0f * (float)k);
        band(c, r - 0.5f, r + 0.5f, -90.0f, 90.0f, CUT_NONE, 0.0f, col(C_GRID));
    }
    const lv_color_t fill = col(C_MOON_FILL), moonc = col(C_MOON);
    for (int i = 0; i + 1 < d->moon.count; i++) {
        if (G->m_seg[i]) {
            tri(c, g_abs(c, G->m_ha[i]), g_abs(c, G->m_ca[i]), g_abs(c, G->m_cb[i]), fill);
            tri(c, g_abs(c, G->m_ha[i]), g_abs(c, G->m_cb[i]), g_abs(c, G->m_hb[i]), fill);
        }
    }
    const float hw = 0.5f * (float)px(M_HORIZON_W);
    band(c, M_RH * s - hw, M_RH * s + hw, -90.0f, 90.0f, CUT_NONE, 0.0f, col(C_MUTED));
    for (int i = 0; i + 1 < d->moon.count; i++) {
        if (G->m_seg[i]) {
            g_line(c, G->m_ca[i], G->m_cb[i], px(M_CURVE_W), moonc, true);
        }
    }

    /* Rim: darkness ring and Moon lane, the moon-free arc, the marks, Now. */
    for (int k = 0; k < G->m_nrun; k++) {
        const float r1 = G->m_rlane[k] ? G_LANE_R1 : G_DARK_R1, r2 = G->m_rlane[k] ? G_LANE_R2 : G_DARK_R2;
        band(c, r1 * s, r2 * s, G->m_ra[k], G->m_rb[k], CUT_NONE, 0.0f, col(G->m_rrgb[k]));
    }
    if (G->m_free) {
        band(c, M_FREE_R1 * s, M_FREE_R2 * s, G->m_free_a, G->m_free_b, CUT_NONE, 0.0f,
             col(tonight_zone_cell_rgb(TONIGHT_ZONE_GOOD)));
    }
    lv_draw_rect_dsc_t rd;
    for (int k = 0; k < G->m_nev; k++) {
        const tg_pt_t p = g_abs(c, G->m_ev[k]);
        const int32_t x = (int32_t)lroundf(p.x), y = (int32_t)lroundf(p.y), r = px(M_EVENT_DOT);
        lv_draw_rect_dsc_init(&rd);
        rd.radius = LV_RADIUS_CIRCLE;
        rd.bg_color = moonc;
        rd.bg_opa = LV_OPA_COVER;
        const lv_area_t a = { x - r, y - r, x + r, y + r };
        lv_draw_rect(c->layer, &rd, &a);
    }
    if (G->m_now) {
        g_line(c, G->m_now_p1, G->m_now_p2, px(G_NOW_W), col(C_LINE), false);
        if (G->m_now_dot) {
            const tg_pt_t p = g_abs(c, G->m_now_dp);
            const int32_t x = (int32_t)lroundf(p.x), y = (int32_t)lroundf(p.y), r = px(G_DOT_R);
            lv_draw_rect_dsc_init(&rd);
            rd.radius = LV_RADIUS_CIRCLE;
            rd.bg_color = col(C_LINE);
            rd.bg_opa = LV_OPA_COVER;
            rd.border_color = col(C_BG);
            rd.border_width = px(G_DOT_BORDER);
            rd.border_opa = LV_OPA_COVER;
            const lv_area_t a = { x - r, y - r, x + r, y + r };
            lv_draw_rect(c->layer, &rd, &a);
        }
    }

    /* Ground: everything below the line is text, the phase disc and Back. */
    const int32_t gy = (int32_t)lroundf(c->ty);
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = col(C_GROUND);
    rd.bg_opa = LV_OPA_COVER;
    const lv_area_t ga = { (int32_t)lroundf(c->tx - D_C * s) - 1, gy, (int32_t)lroundf(c->tx + D_C * s) + 1, bottom };
    lv_draw_rect(c->layer, &rd, &ga);
    g_line(c, (tg_pt_t){ -M_GROUND_X * s, 0.0f }, (tg_pt_t){ M_GROUND_X * s, 0.0f }, px(M_GROUND_W),
           col(C_GROUND_LINE), false);

    const float py = (M_PHASE_Y - D_C) * s, pr = M_PHASE_R * s;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = col(C_TAB);
    rd.bg_opa = LV_OPA_COVER;
    const lv_area_t pa = { (int32_t)lroundf(c->tx - pr), (int32_t)lroundf(c->ty + py - pr),
                           (int32_t)lroundf(c->tx + pr), (int32_t)lroundf(c->ty + py + pr) };
    lv_draw_rect(c->layer, &rd, &pa);
    for (int j = 0; G->m_phase && j < M_PHASE_ROWS; j++) {
        const tg_pt_t a = { G->m_ph_xl[j], py + G->m_ph_y[j] }, b = { G->m_ph_xr[j], py + G->m_ph_y[j] };
        const tg_pt_t e = { G->m_ph_xr[j + 1], py + G->m_ph_y[j + 1] };
        const tg_pt_t f = { G->m_ph_xl[j + 1], py + G->m_ph_y[j + 1] };
        if (G->m_ph_xr[j] - G->m_ph_xl[j] > 0.0f || G->m_ph_xr[j + 1] - G->m_ph_xl[j + 1] > 0.0f) {
            tri(c, g_abs(c, a), g_abs(c, b), g_abs(c, e), moonc);
            tri(c, g_abs(c, a), g_abs(c, e), g_abs(c, f), moonc);
        }
    }
}

static bool moon_refresh(bool force)
{
    if (!s_gr) {
        return false;
    }
    moon_build(&s_gr->mnext);
    if (!force && !s_g_dirty && memcmp(&s_gr->mnext, &s_gr->mcur, sizeof(mdata_t)) == 0) {
        return true;
    }
    memcpy(&s_gr->mcur, &s_gr->mnext, sizeof(mdata_t));
    s_g_dirty = false;
    moon_layout();
    if (graph_visible() && s_moon_mode) {
        bake(1);
    }
    return true;
}

static void create_moon(const lv_font_t *f16)
{
    s_gm = lv_obj_create(s_g);
    lv_obj_remove_style_all(s_gm);
    lv_obj_set_size(s_gm, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_gm, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_gm, LV_OBJ_FLAG_HIDDEN);

    s_m_msg = text_at(s_gm, font_at(28, false));
    lv_label_set_long_mode(s_m_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s_m_msg, px(2.0f * tg_chord_half(MSG_R, 0.0f, MSG_HALF_Y)));
    lv_label_set_text(s_m_msg, "No Moon data for this night.");
    lv_obj_center(s_m_msg);

    s_m_dark = text_at(s_gm, f16);
    s_m_horizon = text_at(s_gm, f16);
    for (int i = 0; i < 2; i++) {
        s_m_event[i] = text_at(s_gm, f16);
        s_m_free[i] = text_at(s_gm, f16);
    }
    for (int i = 0; i < M_HOUR_LABELS; i++) {
        s_m_hour[i] = text_at(s_gm, f16);
    }
    s_m_pill = text_at(s_gm, f16);
    lv_label_set_text(s_m_pill, "Now");
    lv_obj_set_size(s_m_pill, px(G_PILL_W), px(G_PILL_H));
    lv_obj_set_style_pad_top(s_m_pill, (px(G_PILL_H) - lv_font_get_line_height(f16)) / 2, 0);
    lv_obj_set_style_radius(s_m_pill, px(G_PILL_H / 2.0f), 0);
    lv_obj_set_style_bg_opa(s_m_pill, LV_OPA_COVER, 0);

    s_m_head_ladder[0] = font_at(30, true);
    s_m_head_ladder[1] = font_at(22, true);
    s_m_head_ladder[2] = font_at(18, false);
    s_m_value_ladder[0] = font_at(40, false);
    s_m_value_ladder[1] = font_at(28, true);
    s_m_value_ladder[2] = font_at(22, true);
    s_m_head = text_at(s_gm, s_m_head_ladder[0]);
    lv_obj_align(s_m_head, LV_ALIGN_CENTER, 0, px(M_HEAD_Y - D_C));
    for (int i = 0; i < 3; i++) {
        s_m_col[i][0] = text_at(s_gm, s_small_ladder[0]);
        lv_obj_align(s_m_col[i][0], LV_ALIGN_CENTER, px((float)(i - 1) * M_COL_X), px(M_LABEL_Y - D_C));
        s_m_col[i][1] = text_at(s_gm, s_m_value_ladder[0]);
        lv_obj_align(s_m_col[i][1], LV_ALIGN_CENTER, px((float)(i - 1) * M_COL_X), px(M_VALUE_Y - D_C));
    }
}

/* ---- Graph screens: open and close ---------------------------------------- */

static bool graph_visible(void)
{
    return s_g != NULL && !lv_obj_has_flag(s_g, LV_OBJ_FLAG_HIDDEN);
}

/* Rebuild from the last update; lay out and redraw only when it changed.
 * False when there is nothing to build from. */
static bool graph_refresh(bool force)
{
    if (!graph_build(&s_gr->next)) {
        return false;
    }
    if (!force && !s_g_dirty && memcmp(&s_gr->next, &s_gr->cur, sizeof(gdata_t)) == 0) {
        return true;
    }
    memcpy(&s_gr->cur, &s_gr->next, sizeof(gdata_t));
    s_g_dirty = false;
    graph_layout();
    if (graph_visible() && !s_moon_mode) {
        bake(1);
    }
    return true;
}

/* Show the graph for s_graph. Needs a forecast from an update; opening one
 * graph over another only swaps the data. Freezes automatic page changes. */
/* Show s_g with one label group; the freeze is taken only on hidden to
 * visible, so switching between the Moon and a graph never counts twice. */
static void screen_show(bool moon)
{
    s_moon_mode = moon;
    set_hidden(s_gg, moon);
    set_hidden(s_gm, !moon);
    bake(1);
    if (!graph_visible()) {
        set_hidden(s_g, false);
        nav_arbiter_notify_modal_open();
    }
}

static void graph_open(void)
{
    if (!s_g || !s_gr || !s_have_view || !graph_refresh(true)) {
        return;
    }
    screen_show(false);
}

/* The Moon screen; with no Moon data it shows its own message. */
static void moon_open(void)
{
    if (!s_g || !s_gr || !s_have_view || !moon_refresh(true)) {
        return;
    }
    screen_show(true);
}

/* Every close path comes here: releases the freeze once, only when open. */
static void graph_close(void)
{
    if (graph_visible()) {
        set_hidden(s_g, true);
        nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
    }
}

static void graph_back_cb(lv_event_t *e)
{
    (void)e;
    graph_close();
    s_graph = TONIGHT_METRICS;
}

static void create_graph(int root_w)
{
    s_g_fc = NULL;
    s_g_dirty = true;

    /* Opaque and on top of the main screen, which is not drawn under it, and
     * clickable so no tap reaches the segments or the refresh button below. */
    s_g = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_g);
    lv_obj_set_size(s_g, root_w, root_w);
    lv_obj_center(s_g);
    lv_obj_remove_flag(s_g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_g, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(s_g, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_g, graph_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_flag(s_g, LV_OBJ_FLAG_HIDDEN);
    s_cv[1] = bake_create(s_g, root_w);

    /* Two label groups, shown one at a time; neither takes taps. */
    s_gg = lv_obj_create(s_g);
    lv_obj_remove_style_all(s_gg);
    lv_obj_set_size(s_gg, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_gg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    const lv_font_t *f16 = font_at(16, false);
    for (int i = 0; i < 2 * G_END_N; i++) {
        s_g_end[i] = text_at(s_gg, f16);
        set_hidden(s_g_end[i], true);
    }
    for (int i = 0; i < G_HOUR_LABELS; i++) {
        s_g_hour[i] = text_at(s_gg, f16);
        set_hidden(s_g_hour[i], true);
    }
    s_g_tag = text_at(s_gg, f16);
    set_hidden(s_g_tag, true);

    s_g_pill = text_at(s_gg, f16);
    lv_obj_set_size(s_g_pill, px(G_PILL_W), px(G_PILL_H));
    lv_obj_set_style_pad_top(s_g_pill, (px(G_PILL_H) - lv_font_get_line_height(f16)) / 2, 0);
    lv_obj_set_style_radius(s_g_pill, px(G_PILL_H / 2.0f), 0);
    lv_obj_set_style_bg_opa(s_g_pill, LV_OPA_COVER, 0);
    set_hidden(s_g_pill, true);

    s_g_value_ladder[0] = font_at(60, true);     /* the mockup's 60: bold 56 on both panels */
    s_g_value_ladder[1] = font_at(36, false);
    s_g_value_ladder[2] = font_at(32, false);
    s_g_value_ladder[3] = font_at(28, true);
    s_g_judge_ladder[0] = font_at(22, true);
    s_g_judge_ladder[1] = font_at(18, false);
    s_g_judge_ladder[2] = font_at(16, false);
    s_g_head_ladder[0] = font_at(18, false);
    s_g_head_ladder[1] = font_at(16, false);
    s_g_head_ladder[2] = font_at(14, false);

    s_g_name = text_at(s_gg, s_small_ladder[0]);
    lv_obj_set_style_text_letter_space(s_g_name, px(G_NAME_SPACE), 0);
    lv_obj_align(s_g_name, LV_ALIGN_CENTER, 0, px(G_NAME_Y - D_C));
    s_g_value = text_at(s_gg, s_g_value_ladder[0]);
    lv_obj_align(s_g_value, LV_ALIGN_CENTER, 0, px(G_VALUE_Y - D_C));
    s_g_judge = text_at(s_gg, s_g_judge_ladder[0]);
    lv_obj_align(s_g_judge, LV_ALIGN_CENTER, 0, px(G_JUDGE_Y - D_C));

    for (int i = 0; i < G_LINES; i++) {
        s_g_line[i] = text_at(s_gg, s_g_head_ladder[0]);
        set_hidden(s_g_line[i], true);
    }
    for (int i = 0; i < 2; i++) {
        s_g_sw[i] = lv_obj_create(s_gg);
        lv_obj_remove_style_all(s_g_sw[i]);
        lv_obj_remove_flag(s_g_sw[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        set_hidden(s_g_sw[i], true);
        s_g_key[i] = text_at(s_gg, s_small_ladder[0]);
        set_hidden(s_g_key[i], true);
    }

    create_moon(f16);

    s_g_back = lv_button_create(s_g);
    themed_button(s_g_back);
    lv_obj_set_size(s_g_back, px(G_BACK_D), px(G_BACK_D));
    lv_obj_align(s_g_back, LV_ALIGN_CENTER, 0, px(G_BACK_Y + 0.5f * G_BACK_D - D_C));
    lv_obj_set_style_radius(s_g_back, px(G_BACK_RADIUS), 0);
    /* CLICKED, not SHORT_CLICKED: the press repaints the whole dial, and a tap
     * that outlasts that repaint counts as a long press, which SHORT_CLICKED
     * drops. A hold on Back is harmless. */
    lv_obj_add_event_cb(s_g_back, graph_back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *icon = text_at(s_g_back, font_at(28, false));
    lv_label_set_text(icon, LV_SYMBOL_LEFT);
    lv_obj_center(icon);
}

/* ---- Layout ops ----------------------------------------------------------- */

static lv_obj_t *dial_create(lv_obj_t *root, int root_w)
{
    if (!s_view) {
        s_view = heap_caps_calloc(1, sizeof(*s_view), MALLOC_CAP_SPIRAM);
        if (!s_view) {
            return NULL;
        }
    }
    if (!s_gr) {
        s_gr = heap_caps_calloc(1, sizeof(*s_gr), MALLOC_CAP_SPIRAM);
        if (!s_gr) {
            ESP_LOGE(TAG, "no PSRAM for the graph screens (%u bytes)", (unsigned)sizeof(*s_gr));
            return NULL;
        }
    }
    s_root = root;
    s_s = tg_scale(root_w);
    s_half = root_w / 2;
    s_have_view = false;
    s_dirty = true;
    s_graph = TONIGHT_METRICS;

    /* The message: wrapped to the circle's chord just off its middle. */
    s_message = text_at(s_root, font_at(28, false));
    lv_label_set_long_mode(s_message, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s_message, px(2.0f * tg_chord_half(MSG_R, 0.0f, MSG_HALF_Y)));
    lv_obj_center(s_message);
    set_hidden(s_message, true);

    /* The drawing object: full circle, the click target of the six segments. */
    s_body = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_body);
    lv_obj_set_size(s_body, root_w, root_w);
    lv_obj_center(s_body);
    lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_body, dial_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    /* CLICKED, not SHORT_CLICKED: a tap that outlasts a slow repaint counts
     * as a long press, which SHORT_CLICKED drops (as on Back). */
    lv_obj_add_event_cb(s_body, dial_click_cb, LV_EVENT_CLICKED, NULL);
    s_cv[0] = bake_create(s_body, root_w);

    create_tabs();
    const lv_font_t *hf = font_at(16, false);     /* fits the 29 px band between Clarity and the arc */
    for (int i = 0; i < HOUR_LABELS; i++) {
        s_hour[i] = box_at(s_body, hf, HOUR_W, 0.0f, 0.0f);
        set_hidden(s_hour[i], true);
    }
    create_centre();
    create_readings();
    create_refresh();
    create_graph(root_w);                   /* last: on top of the main screen */
    recolor();
    return s_body;
}

static void dial_destroy(void)
{
    graph_close();                          /* releases the page-change freeze if open */
    if (s_root) {
        lv_obj_clean(s_root);
    }
    heap_caps_free(s_view);
    s_view = NULL;
    heap_caps_free(s_gr);
    s_gr = NULL;
    s_g = s_g_back = s_g_pill = s_g_tag = NULL;
    s_cv[0] = s_cv[1] = NULL;
    s_g_name = s_g_value = s_g_judge = NULL;
    memset(s_g_end, 0, sizeof(s_g_end));
    memset(s_g_hour, 0, sizeof(s_g_hour));
    memset(s_g_line, 0, sizeof(s_g_line));
    memset(s_g_key, 0, sizeof(s_g_key));
    memset(s_g_sw, 0, sizeof(s_g_sw));
    memset(s_g_value_ladder, 0, sizeof(s_g_value_ladder));
    memset(s_g_judge_ladder, 0, sizeof(s_g_judge_ladder));
    memset(s_g_head_ladder, 0, sizeof(s_g_head_ladder));
    s_gg = s_gm = NULL;
    s_m_msg = s_m_dark = s_m_horizon = s_m_pill = s_m_head = NULL;
    memset(s_m_event, 0, sizeof(s_m_event));
    memset(s_m_free, 0, sizeof(s_m_free));
    memset(s_m_hour, 0, sizeof(s_m_hour));
    memset(s_m_col, 0, sizeof(s_m_col));
    memset(s_m_head_ladder, 0, sizeof(s_m_head_ladder));
    memset(s_m_value_ladder, 0, sizeof(s_m_value_ladder));
    s_moon_mode = false;
    s_g_fc = NULL;
    s_g_dirty = false;
    s_root = s_body = s_message = NULL;
    s_night = s_age = s_verdict = s_best = s_pill = NULL;
    s_refresh = s_mark = s_demo = NULL;
    memset(s_tab, 0, sizeof(s_tab));
    memset(s_hour, 0, sizeof(s_hour));
    memset(s_read, 0, sizeof(s_read));
    memset(s_best_ladder, 0, sizeof(s_best_ladder));
    memset(s_small_ladder, 0, sizeof(s_small_ladder));
    memset(s_value_ladder, 0, sizeof(s_value_ladder));
    memset(s_read_w, 0, sizeof(s_read_w));
    s_have_view = false;
    s_dirty = false;
    s_graph = TONIGHT_METRICS;
}

static void dial_show_message(const char *text, const astro_status_t *st)
{
    if (!s_root) {
        return;
    }
    show_refresh(st);
    show_text(text);
}

static void dial_update(const tonight_view_t *view, const astro_forecast_t *fc,
                        const astro_night_t *night, const astro_dew_t *dew, const moon_night_t *moon,
                        const astro_status_t *st, uint32_t now_utc)
{
    if (!s_root) {
        return;
    }
    show_refresh(st);
    if (!view->valid) {
        show_text("No dark hours in the forecast.");
        return;
    }
    set_hidden(s_message, true);
    set_hidden(s_body, false);

    /* What a graph is built from; an open graph follows it. */
    s_g_fc = fc;
    s_gr->night = *night;
    s_gr->dew = *dew;
    s_g_lat = st->lat;
    s_g_lon = st->lon;
    s_g_now = now_utc;
    moon_store(view, moon, night, st);
    if (graph_visible()) {
        if (s_moon_mode) {
            moon_refresh(false);
        } else {
            graph_refresh(false);
        }
    }

    char text[48];
    if (st->busy) {
        set_text(s_age, "Updating...");
    } else {
        tonight_format_age(text, sizeof(text), st->fetched_utc, now_utc);
        set_text(s_age, text);
    }

    /* Everything else follows the view: redraw only when it changed. */
    const bool h24 = app_config_get()->weather_time_format == 1;
    if (!s_dirty && s_have_view && h24 == s_last_24h && memcmp(s_view, view, sizeof(*s_view)) == 0) {
        return;
    }
    memcpy(s_view, view, sizeof(*s_view));
    s_have_view = true;
    s_dirty = false;
    s_last_24h = h24;

    set_text(s_night, view->night_label);
    set_text(s_verdict, view->verdict_word);
    set_text_color(s_verdict, verdict_rgb(view->verdict));
    set_text(s_best, view->headline);
    ui_fit_label(s_best, s_best_ladder, 4,
                 px(2.0f * (tg_chord_half(SEG_R1, 0.0f, BEST_HALF_Y) - BEST_MARGIN)));

    /* The pill: green when the models agree, amber otherwise. */
    const uint32_t pill = night->confidence == ASTRO_CONFIDENCE_HIGH ? C_GO : C_MAYBE;
    set_text(s_pill, view->confidence);
    set_text_color(s_pill, pill);
    lv_obj_set_style_border_color(s_pill, col(pill), 0);

    for (int i = 0; i < SEGMENTS; i++) {
        const tonight_reading_t *r = &view->reading[TONIGHT_MOON - i];
        fit_row(s_read[i][0], r->label, s_small_ladder, LADDER_N, s_read_w[i][0]);
        fit_row(s_read[i][1], r->value, s_value_ladder, 2, s_read_w[i][1]);
        fit_row(s_read[i][2], r->note, s_small_ladder, LADDER_N, s_read_w[i][2]);
    }
    place_hours(view, h24);
    bake(0);
}

static void dial_apply_theme(void)
{
    if (!s_root) {
        return;
    }
    recolor();
    s_dirty = true;     /* the next update re-applies the data colours */
    s_g_dirty = true;
    lv_obj_invalidate(s_body);
    lv_obj_invalidate(s_g);
}

static void dial_close_graph(void)
{
    graph_close();
    s_graph = TONIGHT_METRICS;
}

static bool dial_graph_visible(void)
{
    return graph_visible();
}

/* The remote open: the tap's guard and open, after closing any open screen. */
static void dial_remote_open(tonight_metric_t metric)
{
    if (!s_body || lv_obj_has_flag(s_body, LV_OBJ_FLAG_HIDDEN) || !s_have_view || !s_view->valid) {
        return;                             /* a message, not a night */
    }
    dial_close_graph();
    dial_open_graph(metric);
}

static const tonight_layout_ops_t s_dial_ops = {
    .create        = dial_create,
    .destroy       = dial_destroy,
    .update        = dial_update,
    .show_message  = dial_show_message,
    .apply_theme   = dial_apply_theme,
    .close_graph   = dial_close_graph,
    .graph_visible = dial_graph_visible,
    .open_graph    = dial_remote_open,
};

const tonight_layout_ops_t *tonight_layout_new(void)
{
    return &s_dial_ops;
}
