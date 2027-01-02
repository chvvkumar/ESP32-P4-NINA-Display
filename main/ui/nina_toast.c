/**
 * @file nina_toast.c
 * @brief Pool of 3 stacked toast bars with 16-slot FIFO backlog queue.
 *
 * Architecture: nina_toast_show() writes to a spinlock-protected pending
 * queue and returns immediately.  An LVGL timer (tick_cb, 200 ms) drains
 * the queue in the LVGL context, manages 3 independent toast bar widgets
 * stacked bottom-to-top, and promotes from a 16-slot backlog FIFO when
 * a visible toast expires or is tapped to dismiss.
 */

#include "nina_toast.h"
#include "nina_dashboard_internal.h"
#include "themes.h"
#include "display_defs.h"
#include "app_config.h"
#include "esp_attr.h"     /* EXT_RAM_BSS_ATTR */
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>

static const char *TAG = "toast";

/* ── Configuration ──────────────────────────────────────────────────── */
#define PENDING_QUEUE_SIZE  16
#define TICK_INTERVAL_MS    200
#define TOAST_POOL_SIZE     4
#define BACKLOG_SIZE        16

/* Bounds for an explicit per-toast lifetime override (nina_toast_show_timed) */
#define TOAST_OVERRIDE_MIN_MS   1000
#define TOAST_OVERRIDE_MAX_MS   120000

/* A setting notification carries this mark as its first byte, so the flag
 * travels with the text through the pending queue, the backlog and the pool.
 * The text after the mark is "Name: value"; a value of the form "NN%" is drawn
 * as a slider. */
#define TOAST_SETTING_MARK  '\x01'
#define TOAST_SETTING_MS    3000

/* Toast bar dimensions */
#define TOAST_RADIUS        18
#define TOAST_MARGIN_X      12
/* Offset from the bottom edge, above the page dots. On round the whole stack
 * lifts by the safe inset so the bottom bar sits inside the circle: -30 on
 * square, -135 at 720 round, -148 at 800 round. Used from y_for_position()
 * and create_bar(), both runtime contexts, never a static initialiser. */
#define TOAST_BOTTOM_Y      (-(30 + screen_safe_inset()))
#define TOAST_BAR_HEIGHT    68      /* 16 pad + 28 font (2 lines) + 16 pad, room for wrapped hostnames */
#define TOAST_STACK_GAP     6       /* Gap between stacked bars */
#define DOT_SIZE            14
#define DOT_RADIUS          7

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Landscape bars: the host on its own line above the message, and a place on
 * the panel that depends on the page. A bar is as large as its text needs, see
 * size_bar(). Error bars have a thick solid border and a large message. */
#define TL_GAP              8       /* between stacked bars */
#define TL_AGE_W            64      /* seconds left, room for "120s" at 24 px */
#define TL_MIN_W            260
#define TL_PAD_Y            15      /* one 24 px line: 24 + 2 * 15 + 2 borders = 56 */
#define TL_TEXT_SLACK       4       /* colour tags change the kerning by a pixel or so */
#define TL_SLIDER_W         320     /* slider and number: fixed, so the bar is steady */
#define TL_SLIDER_H         28
#define TL_BORDER           1
#define TL_BORDER_ERROR     3
#define TL_PAD_X            16
#define TL_PAD_X_ERROR      22
#define TL_COL_GAP          12
#define TL_COL_GAP_ERROR    16

/* Widest bar allowed; a narrower one keeps to the corner the stack sits in:
 * the left edge x when @c left is set, else the right edge x + w. */
typedef struct {
    int16_t x, w;
    int16_t bottom;                 /* gap from the panel bottom to the lowest bar */
    bool    left;
} toast_region_t;

/* Every page: the bottom right corner of the panel. */
static const toast_region_t TL_REGION_PAGE  = { 374, 634, 30, false };

#define TL_ERROR_LADDER_N   4
static const lv_font_t *const TL_ERROR_LADDER[TL_ERROR_LADDER_N] = {
    &lv_font_montserrat_40, &lv_font_montserrat_32,
    &lv_font_montserrat_28, &lv_font_montserrat_22,
};
#endif

/* Animation durations */
#define ANIM_ENTER_MS       300
#define ANIM_EXIT_MS        200
#define ANIM_SHIFT_MS       200

/* Severity background colors (Tailwind -950 shades, 30% opacity for glass effect) */
static const uint32_t sev_bg_colors[] = {
    [TOAST_INFO]    = 0x082f49,   /* sky-950 */
    [TOAST_SUCCESS] = 0x022c22,   /* emerald-950 */
    [TOAST_WARNING] = 0x451a03,   /* amber-950 */
    [TOAST_ERROR]   = 0x4c0519,   /* rose-950 */
};

/* Severity border colors (Tailwind -900 shades, 50% opacity) */
static const uint32_t sev_border_colors[] = {
    [TOAST_INFO]    = 0x0c4a6e,   /* sky-900 */
    [TOAST_SUCCESS] = 0x064e3b,   /* emerald-900 */
    [TOAST_WARNING] = 0x78350f,   /* amber-900 */
    [TOAST_ERROR]   = 0x881337,   /* rose-900 */
};

/* Severity dot colors (Tailwind -500 shades) */
static const uint32_t sev_dot_colors[] = {
    [TOAST_INFO]    = 0x0ea5e9,   /* sky-500 */
    [TOAST_SUCCESS] = 0x10b981,   /* emerald-500 */
    [TOAST_WARNING] = 0xf59e0b,   /* amber-500 */
    [TOAST_ERROR]   = 0xf43f5e,   /* rose-500 */
};

/* Severity age/timestamp colors (Tailwind -200 shades, rendered at 40% opa) */
static const uint32_t sev_age_colors[] = {
    [TOAST_INFO]    = 0xbae6fd,   /* sky-200 */
    [TOAST_SUCCESS] = 0xa7f3d0,   /* emerald-200 */
    [TOAST_WARNING] = 0xfde68a,   /* amber-200 */
    [TOAST_ERROR]   = 0xfecdd3,   /* rose-200 */
};

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* Severity hostname colors (midpoint between -200/60 and zinc-100) */
static const uint32_t sev_hostname_colors[] = {
    [TOAST_INFO]    = 0xB2BFC7,   /* sky mid */
    [TOAST_SUCCESS] = 0xACC3B9,   /* emerald mid */
    [TOAST_WARNING] = 0xC6BFA4,   /* amber mid */
    [TOAST_ERROR]   = 0xC6B7BA,   /* rose mid */
};
#endif

/* Severity accent colors for status keywords (Tailwind -400 shades) */
static const uint32_t sev_accent_colors[] = {
    [TOAST_INFO]    = 0x38bdf8,   /* sky-400 */
    [TOAST_SUCCESS] = 0x34d399,   /* emerald-400 */
    [TOAST_WARNING] = 0xfbbf24,   /* amber-400 */
    [TOAST_ERROR]   = 0xfb7185,   /* rose-400 */
};

/* Red Night severity backgrounds — different red brightness levels */
static const uint32_t sev_bg_red[] = {
    [TOAST_INFO]    = 0x330000,
    [TOAST_SUCCESS] = 0x450a0a,
    [TOAST_WARNING] = 0x5c1010,
    [TOAST_ERROR]   = 0x7F0000,
};

/* Red Night severity borders */
static const uint32_t sev_border_red[] = {
    [TOAST_INFO]    = 0x4a0000,
    [TOAST_SUCCESS] = 0x5c1010,
    [TOAST_WARNING] = 0x7a1a1a,
    [TOAST_ERROR]   = 0x991b1b,
};

/* Red Night severity dots — brighter red accents */
static const uint32_t sev_dot_red[] = {
    [TOAST_INFO]    = 0x991b1b,
    [TOAST_SUCCESS] = 0x7f1d1d,
    [TOAST_WARNING] = 0xcc0000,
    [TOAST_ERROR]   = 0xff0000,
};

/* ── Toast pool slot state ──────────────────────────────────────────── */
typedef struct {
    lv_obj_t           *bar;        /* Full-width toast bar */
    lv_obj_t           *dot;        /* Severity dot */
    lv_obj_t           *lbl_msg;    /* Message label */
    lv_obj_t           *lbl_age;    /* Age counter */
    lv_obj_t           *slider;     /* Percentage setting: position, display only */
    lv_obj_t           *lbl_val;    /* Percentage setting: the number */
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_t           *lbl_host;   /* Host line above the message */
    lv_obj_t           *sl_row;     /* Slider and number, below the host line */
    int                 h;          /* Height of the bar now, set by size_bar() */
#endif
    toast_severity_t    sev;
    char                message[128]; /* Original message (without dedup count) */
    int64_t             shown_ms;
    int                 lifetime_ms;
    int                 dedup_count;
    bool                safety;     /* nina_toast_show_safety(): never replaced */
    bool                active;
} toast_state_t;

/* ── Thread-safe pending queue ──────────────────────────────────────── */
typedef struct {
    toast_severity_t sev;
    char             message[128];
    uint32_t         lifetime_ms;   /* Explicit override, 0 = config default */
    bool             safety;        /* Shown at once, see show_safety_now() */
    bool             valid;
} pending_toast_t;

/* ── Backlog FIFO entry ─────────────────────────────────────────────── */
typedef struct {
    toast_severity_t sev;
    char             message[128];
    uint32_t         lifetime_ms;   /* Explicit override, 0 = config default */
} backlog_entry_t;

/* ── Module state ───────────────────────────────────────────────────── */
static lv_obj_t        *s_screen = NULL;
static toast_state_t    s_pool[TOAST_POOL_SIZE];
static lv_timer_t      *s_tick_timer = NULL;

/* Pending queue (thread-safe, spinlock-protected) */
static pending_toast_t  s_pending[PENDING_QUEUE_SIZE];
static portMUX_TYPE     s_pending_lock = portMUX_INITIALIZER_UNLOCKED;

/* Backlog FIFO ring buffer (LVGL context only, no lock needed) */
/* LVGL-context only (no spinlock, no ISR) => safe in PSRAM .ext_ram.bss.
 * s_pending above stays internal: it is written under a portMUX spinlock. */
static EXT_RAM_BSS_ATTR backlog_entry_t s_backlog[BACKLOG_SIZE];
static int              s_bl_head  = 0;  /* Next read position */
static int              s_bl_tail  = 0;  /* Next write position */
static int              s_bl_count = 0;

/* ── Helpers ────────────────────────────────────────────────────────── */
static int64_t now_ms(void) {
    return esp_timer_get_time() / 1000;
}

static bool is_setting(const char *msg) {
    return msg[0] == TOAST_SETTING_MARK;
}

/** True when both are setting messages about the same setting (same text up
 *  to and including the colon). */
static bool same_setting(const char *a, const char *b) {
    if (!is_setting(a) || !is_setting(b)) return false;
    const char *colon = strchr(b, ':');
    size_t key = colon ? (size_t)(colon - b) + 1 : strlen(b) + 1;
    return strncmp(a, b, key) == 0;
}

/** 0..100 when the value of a setting message is "NN%", else -1. */
static int setting_percent(const char *msg) {
    if (!is_setting(msg)) return -1;
    const char *colon = strchr(msg, ':');
    if (!colon) return -1;
    char *end;
    long v = strtol(colon + 1, &end, 10);
    if (end == colon + 1 || end[0] != '%' || end[1] != '\0' || v < 0 || v > 100) return -1;
    return (int)v;
}

/** Count how many pool slots are currently active. */
static int active_count(void) {
    int n = 0;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (s_pool[i].active) n++;
    }
    return n;
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
static const toast_region_t *s_region = &TL_REGION_PAGE;

/** Region for the page on screen now. */
static const toast_region_t *region_for_page(void) {
    return &TL_REGION_PAGE;
}

/** Y translate for a bar with @p below pixels of bars and gaps under it. */
static int32_t y_above(int below) {
    return -(s_region->bottom + below);
}

/** Pixels taken by every other active bar: a new bar goes on top of them all. */
static int height_of_others(int idx) {
    int sum = 0;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (i != idx && s_pool[i].active) sum += s_pool[i].h + TL_GAP;
    }
    return sum;
}
#else
/** Compute the Y translate value for a given visual stack position.
 *  Position 0 = bottommost bar, 1 = middle, 2 = topmost.
 *  Each bar sits at TOAST_BOTTOM_Y offset, then shifted up by
 *  pos * (TOAST_BAR_HEIGHT + TOAST_STACK_GAP). */
static int32_t y_for_position(int pos) {
    return TOAST_BOTTOM_Y - pos * (TOAST_BAR_HEIGHT + TOAST_STACK_GAP);
}
#endif

/** Get the configured base duration in ms. */
static int base_duration_ms(void) {
    int cfg_dur_s = app_config_get()->toast_duration_s;
    if (cfg_dur_s < 3 || cfg_dur_s > 30) cfg_dur_s = 8;
    return cfg_dur_s * 1000;
}

/** Compute lifetime for a given severity. ERROR/WARNING get 2x. */
static int lifetime_for_severity(toast_severity_t sev) {
    int base = base_duration_ms();
    return (sev == TOAST_ERROR || sev == TOAST_WARNING) ? (base * 2) : base;
}

/** Resolve the lifetime a slot should use: an explicit override (clamped to
 *  TOAST_OVERRIDE_MIN_MS..TOAST_OVERRIDE_MAX_MS), or 0 for the severity
 *  default derived from config. Single clamp point for every code path. */
static int resolve_lifetime_ms(toast_severity_t sev, uint32_t override_ms) {
    if (override_ms == 0) return lifetime_for_severity(sev);
    if (override_ms < TOAST_OVERRIDE_MIN_MS) return TOAST_OVERRIDE_MIN_MS;
    if (override_ms > TOAST_OVERRIDE_MAX_MS) return TOAST_OVERRIDE_MAX_MS;
    return (int)override_ms;
}

/* ── Animation callbacks ───────────────────────────────────────────── */
static void anim_opa_cb(void *obj, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void anim_y_cb(void *obj, int32_t v) {
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

/** Called when a fade-out animation completes — hide the bar. */
static void exit_anim_done_cb(lv_anim_t *a) {
    lv_obj_t *bar = (lv_obj_t *)a->var;
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(bar, LV_OPA_COVER, 0);
}

/* ── Backlog ring buffer operations (LVGL context only) ─────────────── */
static void backlog_push(toast_severity_t sev, const char *msg, uint32_t lifetime_ms) {
    if (s_bl_count >= BACKLOG_SIZE) {
        /* Overflow: drop oldest entry */
        ESP_LOGW(TAG, "Backlog overflow, dropping oldest: %s", s_backlog[s_bl_head].message);
        s_bl_head = (s_bl_head + 1) % BACKLOG_SIZE;
        s_bl_count--;
    }
    s_backlog[s_bl_tail].sev = sev;
    strncpy(s_backlog[s_bl_tail].message, msg, sizeof(s_backlog[s_bl_tail].message) - 1);
    s_backlog[s_bl_tail].message[sizeof(s_backlog[s_bl_tail].message) - 1] = '\0';
    s_backlog[s_bl_tail].lifetime_ms = lifetime_ms;
    s_bl_tail = (s_bl_tail + 1) % BACKLOG_SIZE;
    s_bl_count++;
}

/** Put an entry back at the head, so it is the next one shown. */
static void backlog_push_front(toast_severity_t sev, const char *msg, uint32_t lifetime_ms) {
    if (s_bl_count >= BACKLOG_SIZE) {
        /* Same policy as backlog_push(): the oldest goes, and that is this one.
         * It has been on screen already. */
        ESP_LOGW(TAG, "Backlog full, not showing again: %s", msg);
        return;
    }
    s_bl_head = (s_bl_head + BACKLOG_SIZE - 1) % BACKLOG_SIZE;
    backlog_entry_t *e = &s_backlog[s_bl_head];
    e->sev = sev;
    strncpy(e->message, msg, sizeof(e->message) - 1);
    e->message[sizeof(e->message) - 1] = '\0';
    e->lifetime_ms = lifetime_ms;
    s_bl_count++;
}

/** A waiting notification about the same setting takes the new value. */
static bool backlog_replace_setting(const char *msg) {
    for (int n = 0; n < s_bl_count; n++) {
        backlog_entry_t *e = &s_backlog[(s_bl_head + n) % BACKLOG_SIZE];
        if (!same_setting(e->message, msg)) continue;
        snprintf(e->message, sizeof(e->message), "%s", msg);
        return true;
    }
    return false;
}

static bool backlog_pop(toast_severity_t *sev, char *msg, size_t msg_sz, uint32_t *lifetime_ms) {
    if (s_bl_count <= 0) return false;
    *sev = s_backlog[s_bl_head].sev;
    strncpy(msg, s_backlog[s_bl_head].message, msg_sz - 1);
    msg[msg_sz - 1] = '\0';
    *lifetime_ms = s_backlog[s_bl_head].lifetime_ms;
    s_bl_head = (s_bl_head + 1) % BACKLOG_SIZE;
    s_bl_count--;
    return true;
}

/* ── Apply severity colors to a pool slot ───────────────────────────── */
static void apply_colors(toast_state_t *ts) {
    bool red_night = theme_is_red_night(current_theme);
    toast_severity_t sev = ts->sev;

    /* Background: -950 shade, fully opaque */
    lv_obj_set_style_bg_color(ts->bar,
        lv_color_hex(red_night ? sev_bg_red[sev] : sev_bg_colors[sev]), 0);
    lv_obj_set_style_bg_opa(ts->bar, LV_OPA_COVER, 0);

    /* Border: -900 shade at 50% opacity */
    lv_obj_set_style_border_color(ts->bar,
        lv_color_hex(red_night ? sev_border_red[sev] : sev_border_colors[sev]), 0);
    lv_obj_set_style_border_opa(ts->bar, red_night ? LV_OPA_COVER : 128, 0); /* 50% */

    /* Dot: -500 shade with glow */
    lv_obj_set_style_bg_color(ts->dot,
        lv_color_hex(red_night ? sev_dot_red[sev] : sev_dot_colors[sev]), 0);
    lv_obj_set_style_shadow_color(ts->dot,
        lv_color_hex(red_night ? sev_dot_red[sev] : sev_dot_colors[sev]), 0);
    lv_obj_set_style_shadow_width(ts->dot, red_night ? 0 : 12, 0);
    lv_obj_set_style_shadow_spread(ts->dot, red_night ? 0 : 2, 0);
    lv_obj_set_style_shadow_opa(ts->dot, LV_OPA_60, 0);

    /* Message text: zinc-100 (#f4f4f5) — bright neutral white */
    lv_obj_set_style_text_color(ts->lbl_msg,
        lv_color_hex(red_night ? 0xcc0000 : 0xf4f4f5), 0);

    /* Age/countdown: -200 shade at 40% opacity */
    lv_obj_set_style_text_color(ts->lbl_age,
        lv_color_hex(red_night ? 0x991b1b : sev_age_colors[sev]), 0);
    lv_obj_set_style_text_opa(ts->lbl_age, red_night ? LV_OPA_COVER : 102, 0); /* 40% = 102/255 */

    /* Slider of a percentage setting: track in the border colour, fill in the
     * dot colour, knob and number in the message colour */
    lv_obj_set_style_bg_color(ts->slider,
        lv_color_hex(red_night ? sev_border_red[sev] : sev_border_colors[sev]), LV_PART_MAIN);
    lv_obj_set_style_bg_color(ts->slider,
        lv_color_hex(red_night ? sev_dot_red[sev] : sev_dot_colors[sev]), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(ts->slider,
        lv_color_hex(red_night ? 0xcc0000 : 0xf4f4f5), LV_PART_KNOB);
    lv_obj_set_style_text_color(ts->lbl_val,
        lv_color_hex(red_night ? 0xcc0000 : 0xf4f4f5), 0);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* Border in the dot colour: thin at 60%, thick and solid for an error */
    const bool error = sev == TOAST_ERROR;
    lv_obj_set_style_border_color(ts->bar,
        lv_color_hex(red_night ? sev_dot_red[sev] : sev_dot_colors[sev]), 0);
    lv_obj_set_style_border_opa(ts->bar, error ? LV_OPA_COVER : LV_OPA_60, 0);
    lv_obj_set_style_text_color(ts->lbl_host,
        lv_color_hex(red_night ? 0xcc0000 : 0xf4f4f5), 0);
    /* The Red Night countdown colour is already dimmed */
    lv_obj_set_style_text_opa(ts->lbl_age, red_night ? LV_OPA_COVER : LV_OPA_70, 0);
#endif
}

/* ── Status keywords for recolor accent (longest first for greedy match) ── */
static const char *s_status_keywords[] = {
    "unexpectedly disconnected",
    "disconnected", "Disconnected",
    "connected", "Connected",
    "devices connected",
    "started", "Started",
    "stopped", "Stopped",
    "failed", "Failed",
    "complete", "Complete",
    "UNSAFE", "SAFE",
    "timeout", "Timeout",
    NULL
};

#if CONFIG_NINA_FAMILY_LANDSCAPE
/** Width a bar needs beside its text: dot, seconds left, gaps, padding, border. */
static int bar_chrome_w(bool error) {
    return DOT_SIZE + TL_AGE_W
         + 2 * (error ? TL_PAD_X_ERROR + TL_BORDER_ERROR + TL_COL_GAP_ERROR
                      : TL_PAD_X + TL_BORDER + TL_COL_GAP);
}

/** Size a bar for its content and set it against the right edge of the region.
 *  @p w and @p h are the message (or slider row) alone; @p host is the line
 *  above it, or "" when there is none. */
static void size_bar(toast_state_t *ts, const char *host, int w, int h) {
    const bool error = ts->sev == TOAST_ERROR;
    const int  border = error ? TL_BORDER_ERROR : TL_BORDER;

    if (host[0] != '\0') {
        const lv_font_t *face = &lv_font_montserrat_20;
        lv_point_t size;
        lv_text_get_size(&size, host, face, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x > w) w = size.x;
        h += lv_font_get_line_height(face);
    }
    w += TL_TEXT_SLACK + bar_chrome_w(error);
    if (w < TL_MIN_W) w = TL_MIN_W;
    if (w > s_region->w) w = s_region->w;
    ts->h = h + 2 * (TL_PAD_Y + border);

    lv_obj_set_size(ts->bar, w, ts->h);
    lv_obj_set_x(ts->bar, s_region->left ? s_region->x : s_region->x + s_region->w - w);
    lv_obj_set_style_border_width(ts->bar, border, 0);
    lv_obj_set_style_pad_hor(ts->bar, error ? TL_PAD_X_ERROR : TL_PAD_X, 0);
    lv_obj_set_style_pad_column(ts->bar, error ? TL_COL_GAP_ERROR : TL_COL_GAP, 0);
}

/** Pick the message face and height, then size the bar. @p plain is the text
 *  without colour tags. An error stays on one line and steps down in size; any
 *  other message keeps 22 px and may take a second line. What still does not fit
 *  ends in dots. */
static void fit_message(toast_state_t *ts, const char *host, const char *plain) {
    const bool error = ts->sev == TOAST_ERROR;
    const int  avail = s_region->w - bar_chrome_w(error);
    const lv_font_t *face = &lv_font_montserrat_22;
    lv_point_t size;
    int lines = 1;

    if (error) {
        for (int i = 0; i < TL_ERROR_LADDER_N; i++) {
            face = TL_ERROR_LADDER[i];
            lv_text_get_size(&size, plain, face, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (size.x <= avail) break;
        }
    } else {
        lv_text_get_size(&size, plain, face, 0, 0, avail, LV_TEXT_FLAG_NONE);
        if (size.y > lv_font_get_line_height(face)) lines = 2;
    }

    const int height = lines * lv_font_get_line_height(face);
    lv_obj_set_style_text_font(ts->lbl_msg, face, 0);
    lv_obj_set_style_text_line_space(ts->lbl_msg, 0, 0);
    lv_obj_set_height(ts->lbl_msg, height);
    size_bar(ts, host, size.x, height);
}
#endif

/** Show the slider and its number in place of the message text, or back. */
static void set_slider_mode(toast_state_t *ts, bool on) {
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_flag(ts->sl_row, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(ts->lbl_msg, LV_OBJ_FLAG_HIDDEN, on);
#else
    /* The name keeps its own width, the slider takes the rest, and the number
     * stands where the seconds left stand on every other bar. */
    lv_obj_set_flag(ts->slider, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(ts->lbl_val, LV_OBJ_FLAG_HIDDEN, !on);
    lv_obj_set_flag(ts->lbl_age, LV_OBJ_FLAG_HIDDEN, on);
    lv_obj_set_width(ts->lbl_msg, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ts->lbl_msg, on ? 0 : 1);
    lv_obj_set_style_pad_right(ts->lbl_msg, on ? 10 : 0, 0);   /* knob at 0% */
    /* Round bars are narrow: a smaller name leaves the slider some length */
    lv_obj_set_style_text_font(ts->lbl_msg,
        (on && screen_safe_inset() > 0) ? &lv_font_montserrat_22 : &lv_font_montserrat_28, 0);
#endif
}

/* ── Update displayed message with recolor tags ─────────────────────── */
static void update_label(toast_state_t *ts) {
    bool red_night = theme_is_red_night(current_theme);
    toast_severity_t sev = ts->sev;
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    uint32_t host_clr = red_night ? 0x991b1b : sev_hostname_colors[sev];
#endif
    uint32_t accent_clr = red_night ? 0xcc0000 : sev_accent_colors[sev];

    const char *msg = ts->message;
    char buf[256];
    int pos = 0;

    if (is_setting(msg)) msg++;
    int pct = setting_percent(ts->message);
    set_slider_mode(ts, pct >= 0);
    if (pct >= 0) {
        const char *name_end = strchr(msg, ':');   /* setting_percent() found it */
        lv_slider_set_value(ts->slider, pct, LV_ANIM_OFF);
        lv_label_set_text_fmt(ts->lbl_val, "%d%%", pct);
#if CONFIG_NINA_FAMILY_LANDSCAPE
        snprintf(buf, sizeof(buf), "%.*s", (int)(name_end - msg), msg);
        lv_label_set_text(ts->lbl_host, buf);
        lv_obj_clear_flag(ts->lbl_host, LV_OBJ_FLAG_HIDDEN);
        size_bar(ts, buf, TL_SLIDER_W, TL_SLIDER_H);
#else
        snprintf(buf, sizeof(buf), "#%06x %.*s#", (unsigned)host_clr, (int)(name_end - msg), msg);
        lv_label_set_text(ts->lbl_msg, buf);
#endif
        return;
    }

    /* 1. Find hostname prefix (before first ':') */
    const char *colon = strchr(msg, ':');
    const char *rest = msg;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    char host[sizeof(ts->message)] = "";
#endif

    if (colon && colon > msg) {
#if CONFIG_NINA_FAMILY_LANDSCAPE
        /* Host on its own line */
        snprintf(host, sizeof(host), "%.*s", (int)(colon - msg), msg);
        lv_label_set_text(ts->lbl_host, host);
#else
        /* Hostname in muted severity color */
        pos += snprintf(buf + pos, sizeof(buf) - pos, "#%06x %.*s:#  ",
                        (unsigned)host_clr, (int)(colon - msg), msg);
#endif
        rest = colon + 1;
        while (*rest == ' ') rest++;
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_flag(ts->lbl_host, LV_OBJ_FLAG_HIDDEN, rest == msg);
#endif

    /* 2. Find status keyword in remaining text */
    const char *kw_start = NULL;
    const char *kw = NULL;
    for (int i = 0; s_status_keywords[i]; i++) {
        const char *found = strstr(rest, s_status_keywords[i]);
        if (found) {
            kw_start = found;
            kw = s_status_keywords[i];
            break;
        }
    }

    if (kw_start) {
        /* Text before keyword (equipment name) — stays default label color (zinc-100) */
        if (kw_start > rest) {
            pos += snprintf(buf + pos, sizeof(buf) - pos, "%.*s",
                            (int)(kw_start - rest), rest);
        }
        /* Status keyword in accent color */
        pos += snprintf(buf + pos, sizeof(buf) - pos, "#%06x %s#",
                        (unsigned)accent_clr, kw);
        /* Any text after keyword */
        const char *after = kw_start + strlen(kw);
        if (*after) {
            pos += snprintf(buf + pos, sizeof(buf) - pos, "%s", after);
        }
    } else {
        /* No keyword found — output rest as-is in default color */
        pos += snprintf(buf + pos, sizeof(buf) - pos, "%s", rest);
    }

    /* 3. Append dedup count */
    if (ts->dedup_count > 1) {
        snprintf(buf + pos, sizeof(buf) - pos, " (x%d)", ts->dedup_count);
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    char plain[sizeof(ts->message) + 16];
    if (ts->dedup_count > 1) {
        snprintf(plain, sizeof(plain), "%s (x%d)", rest, ts->dedup_count);
    } else {
        snprintf(plain, sizeof(plain), "%s", rest);
    }
    fit_message(ts, host, plain);
#endif
    lv_label_set_text(ts->lbl_msg, buf);
}

/* ── Show a toast in a specific pool slot (LVGL context) ────────────── */
/* lifetime_ms: explicit override in ms, or 0 for the severity default. */
static void show_in_slot(int idx, toast_severity_t sev, const char *msg, int visual_pos,
                         uint32_t lifetime_ms) {
    toast_state_t *ts = &s_pool[idx];

    /* Cancel any running animations on this bar */
    lv_anim_delete(ts->bar, anim_opa_cb);
    lv_anim_delete(ts->bar, anim_y_cb);

    /* Configure state */
    ts->sev = sev;
    strncpy(ts->message, msg, sizeof(ts->message) - 1);
    ts->message[sizeof(ts->message) - 1] = '\0';
    ts->shown_ms = now_ms();
    ts->lifetime_ms = resolve_lifetime_ms(sev, lifetime_ms);
    ts->dedup_count = 1;
    ts->safety = false;             /* add_toast() marks a safety one */
    ts->active = true;

    /* Apply colors and label */
    apply_colors(ts);
    update_label(ts);

    /* Set countdown */
    char countdown_buf[16];
    snprintf(countdown_buf, sizeof(countdown_buf), "%ds", ts->lifetime_ms / 1000);
    lv_label_set_text(ts->lbl_age, countdown_buf);

    /* Position at visual stack position */
#if CONFIG_NINA_FAMILY_LANDSCAPE
    int32_t target_y = y_above(height_of_others(idx));
#else
    int32_t target_y = y_for_position(visual_pos);
#endif

    /* Show and bring to front */
    lv_obj_clear_flag(ts->bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(ts->bar);

    /* Enter animation: slide down from above + fade in.
     * New toasts drop into the top slot from above, which avoids conflicting
     * with the shift-down animation of existing toasts below. */
    lv_obj_set_style_opa(ts->bar, LV_OPA_TRANSP, 0);
    lv_obj_set_style_translate_y(ts->bar, target_y - 30, 0);

    lv_anim_t a_opa;
    lv_anim_init(&a_opa);
    lv_anim_set_var(&a_opa, ts->bar);
    lv_anim_set_values(&a_opa, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a_opa, ANIM_ENTER_MS);
    lv_anim_set_path_cb(&a_opa, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a_opa, anim_opa_cb);
    lv_anim_start(&a_opa);

    lv_anim_t a_y;
    lv_anim_init(&a_y);
    lv_anim_set_var(&a_y, ts->bar);
    lv_anim_set_values(&a_y, target_y - 30, target_y);
    lv_anim_set_duration(&a_y, ANIM_ENTER_MS);
    lv_anim_set_path_cb(&a_y, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a_y, anim_y_cb);
    lv_anim_start(&a_y);

    ESP_LOGI(TAG, "Toast shown [slot %d, pos %d]: [%d] %s", idx, visual_pos, sev,
             msg + (is_setting(msg) ? 1 : 0));
}

/* ── Dismiss a pool slot (fade-out, mark inactive) ──────────────────── */
static void dismiss_slot(int idx) {
    toast_state_t *ts = &s_pool[idx];
    if (!ts->active || !ts->bar) return;

    ts->active = false;

    /* Cancel any running animations */
    lv_anim_delete(ts->bar, anim_opa_cb);
    lv_anim_delete(ts->bar, anim_y_cb);

    /* Fade out */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ts->bar);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, ANIM_EXIT_MS);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_set_completed_cb(&a, exit_anim_done_cb);
    lv_anim_start(&a);

    ESP_LOGD(TAG, "Toast dismissed [slot %d]", idx);
}

/* ── Compact pool and promote from backlog ──────────────────────────── */
/**
 * After one or more toasts are dismissed, rebuild the visual positions:
 * - Collect all active slots, sorted by shown_ms (oldest first = pos 0).
 * - Animate each to its correct Y position.
 * - If backlog has items and there's a free slot, promote into top position.
 */
static void compact_and_promote(void) {
    /* Gather active slot indices sorted by shown_ms (oldest first) */
    int order[TOAST_POOL_SIZE];
    int n = 0;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (s_pool[i].active) order[n++] = i;
    }
    /* Simple insertion sort by shown_ms ascending */
    for (int i = 1; i < n; i++) {
        int key = order[i];
        int j = i - 1;
        while (j >= 0 && s_pool[order[j]].shown_ms > s_pool[key].shown_ms) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }

    /* Animate each active toast to its correct visual position */
#if CONFIG_NINA_FAMILY_LANDSCAPE
    int below = 0;
#endif
    for (int pos = 0; pos < n; pos++) {
        toast_state_t *ts = &s_pool[order[pos]];
#if CONFIG_NINA_FAMILY_LANDSCAPE
        int32_t target_y = y_above(below);
        below += ts->h + TL_GAP;
#else
        int32_t target_y = y_for_position(pos);
#endif

        /* Cancel any running Y animation */
        lv_anim_delete(ts->bar, anim_y_cb);

        lv_anim_t a_y;
        lv_anim_init(&a_y);
        lv_anim_set_var(&a_y, ts->bar);
        lv_anim_set_values(&a_y, lv_obj_get_style_translate_y(ts->bar, 0), target_y);
        lv_anim_set_duration(&a_y, ANIM_SHIFT_MS);
        lv_anim_set_path_cb(&a_y, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a_y, anim_y_cb);
        lv_anim_start(&a_y);

        /* Ensure visible and in front */
        lv_obj_move_foreground(ts->bar);
    }

    /* Promote from backlog to fill all free slots */
    while (n < TOAST_POOL_SIZE && s_bl_count > 0) {
        toast_severity_t sev;
        char msg[128];
        uint32_t lifetime_ms = 0;
        if (!backlog_pop(&sev, msg, sizeof(msg), &lifetime_ms)) break;
        /* Find a free pool slot */
        for (int i = 0; i < TOAST_POOL_SIZE; i++) {
            if (!s_pool[i].active) {
                show_in_slot(i, sev, msg, n, lifetime_ms); /* n = next visual position (top) */
                n++;
                break;
            }
        }
    }
}

/* ── Click handler for tap-to-dismiss ───────────────────────────────── */
static void toast_click_cb(lv_event_t *e) {
    lv_obj_t *bar = lv_event_get_target(e);

    /* Find which pool slot this bar belongs to */
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (s_pool[i].bar == bar && s_pool[i].active) {
            ESP_LOGI(TAG, "Toast tapped [slot %d], dismissing", i);
            dismiss_slot(i);
            compact_and_promote();
            return;
        }
    }
}

/** New text on a bar that is on screen. On landscape the bar may change height,
 *  and then the stack closes up around it. */
static void relabel_visible(toast_state_t *ts) {
#if CONFIG_NINA_FAMILY_LANDSCAPE
    const int old_h = ts->h;
    update_label(ts);
    if (ts->h != old_h) compact_and_promote();
#else
    update_label(ts);
#endif
}

/* ── Dedup: check all active pool slots for matching message+severity ── */
/* On a match the newest request's lifetime wins, so a timed toast that
 * collapses onto an identical visible one re-arms with its own duration. */
static bool try_dedup(toast_severity_t sev, const char *msg, uint32_t lifetime_ms) {
    if (is_setting(msg)) {
        /* One bar per setting: a new value takes over the bar showing the old
         * one. The next tick writes its countdown. */
        for (int i = 0; i < TOAST_POOL_SIZE; i++) {
            toast_state_t *ts = &s_pool[i];
            if (!ts->active || !same_setting(ts->message, msg)) continue;
            snprintf(ts->message, sizeof(ts->message), "%s", msg);
            ts->shown_ms = now_ms();
            ts->lifetime_ms = resolve_lifetime_ms(sev, lifetime_ms);
            relabel_visible(ts);
            return true;
        }
        return false;
    }

    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        toast_state_t *ts = &s_pool[i];
        if (!ts->active) continue;

        if (ts->sev == sev && strcmp(ts->message, msg) == 0) {
            /* Bump count and reset timer */
            ts->dedup_count++;
            ts->shown_ms = now_ms();
            ts->lifetime_ms = resolve_lifetime_ms(sev, lifetime_ms);
            relabel_visible(ts);
            /* Update countdown */
            char countdown_buf[16];
            snprintf(countdown_buf, sizeof(countdown_buf), "%ds", ts->lifetime_ms / 1000);
            lv_label_set_text(ts->lbl_age, countdown_buf);
            ESP_LOGD(TAG, "Toast dedup [slot %d]: %s (x%d)", i, msg, ts->dedup_count);
            return true;
        }
    }
    return false;
}

/** All bars are taken: show a safety notification in place of the oldest other
 *  bar. That bar waits at the head of the backlog for the rest of its time.
 *  Returns false when every bar is a safety one. */
static bool show_safety_now(toast_severity_t sev, const char *msg, uint32_t lifetime_ms) {
    int oldest = -1;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (s_pool[i].safety) continue;
        if (oldest < 0 || s_pool[i].shown_ms < s_pool[oldest].shown_ms) oldest = i;
    }
    if (oldest < 0) return false;

    const toast_state_t *old = &s_pool[oldest];
    int64_t left_ms = old->lifetime_ms - (now_ms() - old->shown_ms);
    if (left_ms > 0) {
        backlog_push_front(old->sev, old->message, (uint32_t)left_ms);
    }
    show_in_slot(oldest, sev, msg, TOAST_POOL_SIZE - 1, lifetime_ms);
    s_pool[oldest].safety = true;
    compact_and_promote();   /* pool is full: only moves the bars to their places */
    return true;
}

/* ── Add a toast to pool or backlog (LVGL context) ──────────────────── */
static void add_toast(toast_severity_t sev, const char *msg, uint32_t lifetime_ms, bool safety) {
    /* Try dedup first */
    if (try_dedup(sev, msg, lifetime_ms)) return;

    /* Find an inactive pool slot */
    int n_active = active_count();
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (!s_pool[i].active) {
            /* Visual pos = current active count (top) */
            show_in_slot(i, sev, msg, n_active, lifetime_ms);
            s_pool[i].safety = safety;
            return;
        }
    }

    if (safety && show_safety_now(sev, msg, lifetime_ms)) return;

    if (is_setting(msg) && backlog_replace_setting(msg)) return;

    /* All pool slots full — add to backlog (override travels with the entry) */
    backlog_push(sev, msg, lifetime_ms);
    ESP_LOGD(TAG, "Toast queued to backlog (%d items): %s", s_bl_count, msg);
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/** Follow the page on screen: when its region differs, move the visible bars
 *  there and let the shift animation settle their height. */
static void update_region(void) {
    const toast_region_t *region = region_for_page();
    if (region == s_region) return;
    s_region = region;
    if (active_count() == 0) return;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (!s_pool[i].active) continue;
        update_label(&s_pool[i]);   /* fits the message and sizes the bar again */
    }
    compact_and_promote();
}
#endif

/* ── LVGL timer callback: drain pending, manage pool, expire ────────── */
static void tick_cb(lv_timer_t *timer) {
    (void)timer;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    update_region();
#endif

    /* 1. Drain pending queue under spinlock (copy out) */
    pending_toast_t local[PENDING_QUEUE_SIZE];
    int pending_count = 0;

    portENTER_CRITICAL(&s_pending_lock);
    for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
        if (s_pending[i].valid) {
            local[pending_count++] = s_pending[i];
            s_pending[i].valid = false;
        }
    }
    portEXIT_CRITICAL(&s_pending_lock);

    /* 2. Process pending toasts → add to pool or backlog */
    for (int i = 0; i < pending_count; i++) {
        add_toast(local[i].sev, local[i].message, local[i].lifetime_ms, local[i].safety);
    }

    /* 3. Check lifetimes, expire any that exceeded their lifetime */
    int64_t t = now_ms();
    bool any_expired = false;
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        toast_state_t *ts = &s_pool[i];
        if (!ts->active) continue;

        int64_t elapsed = t - ts->shown_ms;
        if (elapsed >= ts->lifetime_ms) {
            dismiss_slot(i);
            any_expired = true;
        }
    }

    /* 4. If anything expired, compact the pool and promote from backlog */
    if (any_expired) {
        compact_and_promote();
    }

    /* 5. Update countdown labels for all active toasts */
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        toast_state_t *ts = &s_pool[i];
        if (!ts->active || !ts->lbl_age) continue;

        int64_t elapsed = now_ms() - ts->shown_ms;
        int remaining_s = (int)((ts->lifetime_ms - elapsed + 999) / 1000);
        if (remaining_s < 0) remaining_s = 0;
        char buf[16];
        snprintf(buf, sizeof(buf), "%ds", remaining_s);
#if CONFIG_NINA_FAMILY_LANDSCAPE
        /* Any label write repaints the whole panel: once a second is enough */
        if (strcmp(lv_label_get_text(ts->lbl_age), buf) == 0) continue;
#endif
        lv_label_set_text(ts->lbl_age, buf);
    }
}

/* ── Create a single toast bar widget (hidden initially) ────────────── */
static void create_bar(int idx) {
    toast_state_t *ts = &s_pool[idx];

    lv_obj_t *bar = lv_obj_create(s_screen);
    lv_obj_remove_style_all(bar);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* Size, x, border and padding come from size_bar() each time it is shown */
    lv_obj_set_align(bar, LV_ALIGN_BOTTOM_LEFT);
#else
    /* 696 on square (720 - 2 * 12), 486 at 720 round, 540 at 800 round. */
    lv_obj_set_width(bar, screen_w() - 2 * (TOAST_MARGIN_X + screen_safe_inset()));
    lv_obj_set_height(bar, TOAST_BAR_HEIGHT);
    lv_obj_set_align(bar, LV_ALIGN_BOTTOM_MID);
    lv_obj_set_style_translate_y(bar, TOAST_BOTTOM_Y, 0);
#endif
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x022c22), 0);
    lv_obj_set_style_radius(bar, TOAST_RADIUS, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(0x064e3b), 0);
    lv_obj_set_style_border_opa(bar, 128, 0);  /* 50% opacity */
    lv_obj_add_flag(bar, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    /* Row layout: dot | message | age */
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_pad_left(bar, 16, 0);
    lv_obj_set_style_pad_right(bar, 16, 0);
    lv_obj_set_style_pad_top(bar, 16, 0);
    lv_obj_set_style_pad_bottom(bar, 16, 0);
    lv_obj_set_style_pad_column(bar, 10, 0);
#endif
    ts->bar = bar;

    /* Tap-to-dismiss click event */
    lv_obj_add_event_cb(bar, toast_click_cb, LV_EVENT_CLICKED, NULL);

    /* Severity dot */
    lv_obj_t *dot = lv_obj_create(bar);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, DOT_SIZE, DOT_SIZE);
    lv_obj_set_style_radius(dot, DOT_RADIUS, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(0x4CAF50), 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    ts->dot = dot;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* Host line above the message. Not clickable: a tap anywhere dismisses. */
    lv_obj_t *col = lv_obj_create(bar);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl_host = lv_label_create(col);
    lv_obj_set_style_text_font(lbl_host, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_opa(lbl_host, LV_OPA_80, 0);
    lv_label_set_long_mode(lbl_host, LV_LABEL_LONG_DOT);
    lv_label_set_text(lbl_host, "");
    lv_obj_set_size(lbl_host, LV_PCT(100), lv_font_get_line_height(&lv_font_montserrat_20));
    ts->lbl_host = lbl_host;

    lv_obj_t *lbl_msg = lv_label_create(col);
    lv_obj_set_width(lbl_msg, LV_PCT(100));
#else
    /* Message label (grows to fill available space, recolor enabled) */
    lv_obj_t *lbl_msg = lv_label_create(bar);
    lv_obj_set_style_text_font(lbl_msg, &lv_font_montserrat_28, 0);
    lv_obj_set_flex_grow(lbl_msg, 1);
#endif
    lv_obj_set_style_text_color(lbl_msg, lv_color_hex(0xf4f4f5), 0); /* zinc-100 default */
    lv_label_set_recolor(lbl_msg, true);
    lv_label_set_text(lbl_msg, "");
    lv_label_set_long_mode(lbl_msg, LV_LABEL_LONG_DOT);
    ts->lbl_msg = lbl_msg;

    /* Slider and number of a percentage setting, hidden on every other toast.
     * Display only: not clickable, so a tap still reaches the bar. */
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_t *sl_row = lv_obj_create(col);
    lv_obj_remove_style_all(sl_row);
    lv_obj_set_size(sl_row, LV_PCT(100), TL_SLIDER_H);
    lv_obj_set_flex_flow(sl_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sl_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(sl_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sl_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sl_row, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_left(sl_row, 10, 0);           /* knob at 0% */
    ts->sl_row = sl_row;
    lv_obj_t *sl_parent = sl_row;
    const lv_font_t *val_font = &lv_font_montserrat_22;
#else
    lv_obj_t *sl_parent = bar;
    const lv_font_t *val_font = &lv_font_montserrat_28;
#endif
    lv_obj_t *slider = lv_slider_create(sl_parent);     /* range 0..100 by default */
    lv_obj_remove_style_all(slider);
    lv_obj_set_height(slider, 8);
    lv_obj_set_flex_grow(slider, 1);
    lv_obj_set_style_radius(slider, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(slider, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 6, LV_PART_KNOB);  /* 8 + 2 * 6 = 20 px knob */
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_CLICKABLE);
    ts->slider = slider;

    lv_obj_t *lbl_val = lv_label_create(sl_parent);
    lv_obj_set_style_text_font(lbl_val, val_font, 0);
    /* The knob reaches 10 px past each end of the slider. Room for it comes
     * from padding on the neighbours: a margin on a growing item is not taken
     * off its length. */
    lv_obj_set_style_pad_left(lbl_val, 12, 0);
    lv_obj_set_style_min_width(lbl_val, 76, 0);         /* room for "100%" */
    lv_obj_set_style_text_align(lbl_val, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(lbl_val, "");
    ts->lbl_val = lbl_val;
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_add_flag(slider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lbl_val, LV_OBJ_FLAG_HIDDEN);
#endif

    /* Age label (right-aligned, fixed minimum width) */
    lv_obj_t *lbl_age = lv_label_create(bar);
    lv_obj_set_style_text_font(lbl_age, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(lbl_age, lv_color_hex(0xBBBBBB), 0);
    lv_label_set_text(lbl_age, "");
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_width(lbl_age, TL_AGE_W);    /* fixed, so the message width is known */
#else
    lv_obj_set_style_min_width(lbl_age, 48, 0);
#endif
    lv_obj_set_style_text_align(lbl_age, LV_TEXT_ALIGN_RIGHT, 0);
    ts->lbl_age = lbl_age;

    /* Initialize state */
    ts->active = false;
    ts->dedup_count = 0;
    ts->message[0] = '\0';
}

/* ── Public API ─────────────────────────────────────────────────────── */

void nina_toast_init(lv_obj_t *screen) {
    if (!screen) return;
    s_screen = screen;

    /* Create 3 toast bar widgets (hidden initially) */
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        create_bar(i);
    }

    /* Clear pending queue */
    memset(s_pending, 0, sizeof(s_pending));

    /* Clear backlog */
    s_bl_head = 0;
    s_bl_tail = 0;
    s_bl_count = 0;

    /* Tick timer: 200 ms interval, runs in LVGL context */
    s_tick_timer = lv_timer_create(tick_cb, TICK_INTERVAL_MS, NULL);

    ESP_LOGI(TAG, "Toast system initialized (pool=%d, backlog=%d)", TOAST_POOL_SIZE, BACKLOG_SIZE);
}

/** Shared enqueue path for every public show_* entry point.  Thread-safe.
 *  lifetime_ms: explicit override in ms, or 0 for the severity default. */
static void toast_enqueue(toast_severity_t sev, const char *msg, uint32_t lifetime_ms, bool safety) {
    if (!msg || !s_pool[0].bar) return;

    /* Write to pending queue under spinlock — zero LVGL calls */
    portENTER_CRITICAL(&s_pending_lock);
    int slot = -1;
    for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
        if (!s_pending[i].valid) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        /* Queue full — drop the new toast. The pending array is not a FIFO
         * ring, so there is no reliable "oldest" slot to overwrite; clobbering
         * slot 0 would destroy an arbitrary valid entry. Dropping under backlog
         * is acceptable backpressure (the queue drains on the next tick). */
        portEXIT_CRITICAL(&s_pending_lock);
        return;
    }

    s_pending[slot].sev = sev;
    strncpy(s_pending[slot].message, msg, sizeof(s_pending[slot].message) - 1);
    s_pending[slot].message[sizeof(s_pending[slot].message) - 1] = '\0';
    s_pending[slot].lifetime_ms = lifetime_ms;
    s_pending[slot].safety = safety;
    s_pending[slot].valid = true;
    portEXIT_CRITICAL(&s_pending_lock);
}

void nina_toast_show(toast_severity_t sev, const char *msg) {
    toast_enqueue(sev, msg, 0, false);
}

void nina_toast_show_fmt(toast_severity_t sev, const char *fmt, ...) {
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    nina_toast_show(sev, buf);
}

void nina_toast_show_timed(toast_severity_t sev, uint32_t duration_ms, const char *fmt, ...) {
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    /* duration_ms is clamped at resolve time (resolve_lifetime_ms); 0 = default */
    toast_enqueue(sev, buf, duration_ms, false);
}

void nina_toast_show_setting(const char *name, const char *value) {
    if (!name || !value) return;
    char buf[128];
    snprintf(buf, sizeof(buf), "%c%s: %s", TOAST_SETTING_MARK, name, value);
    toast_enqueue(TOAST_INFO, buf, TOAST_SETTING_MS, false);
}

void nina_toast_show_safety(const char *fmt, ...) {
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    toast_enqueue(TOAST_ERROR, buf, 0, true);
}

void nina_toast_apply_theme(void) {
    for (int i = 0; i < TOAST_POOL_SIZE; i++) {
        if (s_pool[i].active && s_pool[i].bar) {
            apply_colors(&s_pool[i]);
            update_label(&s_pool[i]); /* Re-render recolor tags for new theme */
        }
    }
}
