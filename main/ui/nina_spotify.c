/**
 * @file nina_spotify.c
 * @brief Spotify immersive player page — full-screen album art, playback controls, idle management.
 *
 * Layers (bottom to top):
 *   1. lv_image: Album art (720x720 or 640x640 scaled to fill)
 *   2. lv_obj:   Dim overlay (semi-transparent black, animated opacity 0..190)
 *   3. lv_obj:   Track info container (title, artist, album — center-upper)
 *   4. lv_bar:   Progress bar + time labels (lower area)
 *   5. lv_obj:   Button row (prev/play-pause/next — bottom, no card)
 *
 * Idle timer hides overlay after 5s of inactivity; tap anywhere to show.
 * Playback controls send actions via xQueueSend to spotify_action_queue.
 * LVGL refresh rate is throttled to 5000ms when idle, 33ms when active.
 */

#include "nina_spotify.h"
#include "nina_dashboard_internal.h"
#include "display_defs.h"
#include "themes.h"
#include "app_config.h"
#include "spotify_auth.h"
#include "nina_empty_state.h"
#include "image_red_remap.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nina_idle_indicator.h"

#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "cover_tint.h"
#include "nina_spotify_internal.h"
#endif

static const char *TAG = "spotify_ui";

/* ── Layout constants ────────────────────────────────────────────────── */

#define IDLE_TIMEOUT_MS_DEFAULT 5000
#define DIM_OPACITY_ACTIVE  190       /* ~75% black overlay when controls shown */
#define DIM_OPACITY_IDLE    0         /* No overlay when idle (just album art) */
/* Left and right margin for the progress bar and its two time labels. 60 on
 * square, 165 at 720 round, 178 at 800 round: the bar and the labels are the
 * only chord-width content on this page. */
#define SIDE_MARGIN         (60 + screen_safe_inset())
#define BTN_BOTTOM_MARGIN   48        /* Bottom margin for button row */
/* Y of the progress bar, and through it the whole control stack: the
 * click-absorbing zone starts 16 px above and is 236 px tall, and the button
 * row is aligned to that zone's bottom. 500 on square; on round the stack
 * lifts by the safe inset so the zone ends no lower than the inscribed
 * square: 395 at 720 gives a zone of 379..615, which is exactly the 615
 * bottom edge, and 382 at 800 gives 366..602 against a 682 edge. */
#define PROGRESS_Y          (500 - screen_safe_inset())
#define REFR_PERIOD_IDLE_MS 5000      /* Slow LVGL refresh when showing static art */
#define REFR_PERIOD_ACTIVE_MS 33      /* Normal ~30fps refresh when controls visible */

/* ── Static widget pointers ──────────────────────────────────────────── */

static lv_obj_t *spotify_page = NULL;
static lv_obj_t *img_album_art = NULL;
static lv_obj_t *dim_overlay = NULL;
static lv_obj_t *track_info_cont = NULL;
static lv_obj_t *lbl_track_title = NULL;
static lv_obj_t *lbl_track_subtitle = NULL;
static lv_obj_t *lbl_artist_name = NULL;
static lv_obj_t *lbl_album_name = NULL;
static lv_obj_t *controls_zone = NULL;  /* Transparent click-absorber for bottom area */
#if !CONFIG_NINA_FAMILY_LANDSCAPE
static lv_obj_t *btn_row = NULL;
#endif
static lv_obj_t *btn_prev = NULL;
static lv_obj_t *btn_play_pause = NULL;
static lv_obj_t *btn_next = NULL;
static lv_obj_t *bar_progress = NULL;
static lv_obj_t *lbl_time_elapsed = NULL;
static lv_obj_t *lbl_time_total = NULL;

/* Minimal mode widgets (overlay content shown instead of controls when tapped) */
static lv_obj_t *minimal_info_cont = NULL;     /* Centered flex container */
static lv_obj_t *minimal_track_title = NULL;
static lv_obj_t *minimal_track_subtitle = NULL;
static lv_obj_t *minimal_artist_name = NULL;
static lv_obj_t *minimal_album_name = NULL;
static lv_obj_t *minimal_progress = NULL;      /* Optional thin progress bar */

/* Status panel — text-based setup/connecting indicator (replaces logo).
 * Page-owned so it persists as the empty/connecting state; drawn on top. */
static lv_obj_t *status_panel = NULL;
static lv_obj_t *status_title = NULL;
static lv_obj_t *status_subtitle = NULL;

/* Shared empty-state overlay for the nothing-playing idle state (IDLE-03, Plan 01). */
static lv_obj_t *idle_empty_state = NULL;

static lv_timer_t *idle_timer = NULL;
static bool is_idle = true;
static bool is_playing = false;
static bool has_art = false;               /* True once album art has been set */
static bool has_received_data = false;     /* True once first API response received */
static uint8_t *current_art_buf = NULL;    /* Owned RGB565 buffer */
static lv_image_dsc_t art_dsc;             /* Persistent image descriptor */
static bool art_is_red = false;            /* current_art_buf is remapped for Red Night */
static uint8_t *art_colour_copy = NULL;    /* Full-colour cover, held only while art_is_red */

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Colour picked from the cover on screen. Kept through a theme change, so that
 * leaving Red Night brings the background back without a new cover. */
static bool s_have_tint = false;
static uint32_t s_tint_rgb = 0;
#endif

/* Chrome colours of every theme except Red Night, 0xRRGGBB. */
typedef struct {
    uint32_t title;
    uint32_t subtitle, artist, album;
    uint32_t min_subtitle, min_artist, min_album;
    uint32_t time;
    uint32_t track, min_track;      /* unfilled part of the progress bars */
    uint32_t btn, btn_icon;         /* previous and next */
    uint32_t play, play_icon;
    lv_opa_t btn_opa;
} spotify_palette_t;

static const spotify_palette_t s_brand_palette = {
#if CONFIG_NINA_FAMILY_LANDSCAPE
    .title = 0xFFFFFF,
    .subtitle = 0xC4C4C4, .artist = 0xC4C4C4, .album = 0xA3A3A3,
    .min_subtitle = 0xC4C4C4, .min_artist = 0xC4C4C4, .min_album = 0xA3A3A3,
    .time = 0xB0B0B0,
    .track = 0x4A4A4A, .min_track = 0x4A4A4A,
    .btn_opa = LV_OPA_COVER,
#else
    .title = 0xFFFFFF,
    .subtitle = 0xAAAAAA, .artist = 0xAAAAAA, .album = 0x777777,
    .min_subtitle = 0xAAAAAA, .min_artist = 0xD1D5DB, .min_album = 0x9CA3AF,
    .time = 0x888888,
    .track = 0x444444, .min_track = 0x1F2937,
    .btn_opa = LV_OPA_70,
#endif
    .btn = 0x333333, .btn_icon = 0xFFFFFF,
    .play = 0xFFFFFF, .play_icon = 0x000000,
};

/* ── Forward declarations ────────────────────────────────────────────── */

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static void create_track_info_container(void);
static void create_controls(void);
static void create_minimal_widgets(void);
#endif
static void create_status_panel(void);
static void spotify_status_set(const char *title, const char *subtitle);
static void spotify_status_hide(void);
static void spotify_status_refresh(void);
static void set_idle_state(bool idle);
static void dim_anim_cb(void *var, int32_t value);
static void idle_timer_cb(lv_timer_t *timer);
static void page_touch_cb(lv_event_t *e);
static void play_pause_click_cb(lv_event_t *e);
static void prev_click_cb(lv_event_t *e);
static void next_click_cb(lv_event_t *e);
static void set_refr_period(uint32_t period_ms);

/* ── Helpers ─────────────────────────────────────────────────────────── */

static void set_refr_period(uint32_t period_ms)
{
    lv_timer_t *timer = lv_display_get_refr_timer(lv_display_get_default());
    if (timer) {
        lv_timer_set_period(timer, period_ms);
    }
}

/* ── Status panel (setup / connecting state) ─────────────────────────── */

/** Show the status panel with the given title and (optional) subtitle.
 *  A NULL/empty subtitle hides the subtitle label. Panel is brought to the
 *  foreground so it draws above album art and the dim overlay. */
static void spotify_status_set(const char *title, const char *subtitle)
{
    if (!status_panel) return;
    if (status_title) lv_label_set_text(status_title, title ? title : "");
    if (status_subtitle) {
        if (subtitle && subtitle[0]) {
            lv_label_set_text(status_subtitle, subtitle);
            lv_obj_remove_flag(status_subtitle, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(status_subtitle, "");
            lv_obj_add_flag(status_subtitle, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_remove_flag(status_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(status_panel);
}

static void spotify_status_hide(void)
{
    if (status_panel) lv_obj_add_flag(status_panel, LV_OBJ_FLAG_HIDDEN);
}

/** Compute the current setup/connection state from auth + config and either
 *  show the matching status text or hide the panel (when art is showing or
 *  authorized playback data has arrived). */
static void spotify_status_refresh(void)
{
    if (!status_panel) return;

    /* Art present, or data received while playing -> nothing to announce. */
    if (has_art) {
        spotify_status_hide();
        return;
    }

    const app_config_t *cfg = app_config_get();
    spotify_auth_state_t state = spotify_auth_get_state();

    if (cfg->spotify_client_id[0] == '\0') {
        spotify_status_set("Spotify Not Set Up", "Add your Client ID in the web UI");
        return;
    }

    switch (state) {
        case SPOTIFY_AUTH_NONE:
            spotify_status_set("Spotify Not Connected", "Link your account in the web UI");
            return;
        case SPOTIFY_AUTH_ERROR:
            spotify_status_set("Spotify Sign-In Needed", "Re-link your account in the web UI");
            return;
        case SPOTIFY_AUTH_AUTHORIZED:
        default:
            if (!has_received_data) {
                spotify_status_set("Connecting to Spotify...", "");
                return;
            }
            /* Authorized and data has arrived (nothing-playing handled by the
             * existing track_info_cont path) — keep the panel hidden. */
            spotify_status_hide();
            return;
    }
}

/** Update label text only if it changed — avoids restarting scroll animation. */
static void label_set_text_if_changed(lv_obj_t *label, const char *text)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    spotify_landscape_set_text(label, text);
#else
    const char *cur = lv_label_get_text(label);
    if (cur && strcmp(cur, text) == 0) return;
    lv_label_set_text(label, text);
#endif
}

/** Check if text inside parentheses/brackets contains a version/edition keyword.
 *  Case-insensitive substring match against common Spotify metadata suffixes. */
static bool is_version_keyword(const char *start, size_t len)
{
    static const char *keywords[] = {
        "remaster", "remix", "live", "edit", "version", "deluxe", "mix",
        "acoustic", "demo", "mono", "stereo", "anniversary", "bonus",
        "extended", "radio", "single", "original", "alternate", "session",
        "stripped", "instrumental", "explicit", "clean", "feat", "from", NULL
    };
    /* Build a lowercase copy for case-insensitive search */
    char lower[128];
    size_t clen = len < sizeof(lower) - 1 ? len : sizeof(lower) - 1;
    for (size_t i = 0; i < clen; i++) {
        lower[i] = (start[i] >= 'A' && start[i] <= 'Z') ? start[i] + 32 : start[i];
    }
    lower[clen] = '\0';

    for (const char **kw = keywords; *kw; kw++) {
        if (strstr(lower, *kw)) return true;
    }
    return false;
}

/** Split track title at " - " or before "("/"[" (only if it contains a version keyword)
 *  into main + subtitle buffers.  Parentheses that are part of the song name
 *  (e.g., "Don't You (Forget About Me)") are left in the title. */
static void split_track_title(const char *raw, char *main_out, size_t main_size,
                               char *sub_out, size_t sub_size)
{
    if (!raw || !main_out || main_size == 0) return;
    if (sub_out && sub_size > 0) sub_out[0] = '\0';

    /* Rule 1: split at " - " (version/remaster separator) */
    const char *sep = strstr(raw, " - ");
    if (sep) {
        size_t prefix_len = (size_t)(sep - raw);
        if (prefix_len < main_size) {
            memcpy(main_out, raw, prefix_len);
            main_out[prefix_len] = '\0';
            const char *after = sep + 3; /* skip " - " */
            if (sub_out && sub_size > 0) {
                strncpy(sub_out, after, sub_size - 1);
                sub_out[sub_size - 1] = '\0';
            }
            return;
        }
    }

    /* Rule 2: split before '(' or '[' only if contents match a version keyword */
    const char *p = raw;
    while (*p) {
        if (*p == '(' || *p == '[') {
            char close = (*p == '(') ? ')' : ']';
            const char *end = strchr(p + 1, close);
            size_t inner_len = end ? (size_t)(end - p - 1) : strlen(p + 1);
            if (is_version_keyword(p + 1, inner_len)) {
                size_t prefix_len = (size_t)(p - raw);
                while (prefix_len > 0 && raw[prefix_len - 1] == ' ') prefix_len--;
                if (prefix_len < main_size) {
                    memcpy(main_out, raw, prefix_len);
                    main_out[prefix_len] = '\0';
                    if (sub_out && sub_size > 0) {
                        strncpy(sub_out, p, sub_size - 1);
                        sub_out[sub_size - 1] = '\0';
                    }
                    return;
                }
            }
        }
        p++;
    }

    /* Fallback: copy as-is, no subtitle */
    strncpy(main_out, raw, main_size - 1);
    main_out[main_size - 1] = '\0';
}

/** Split album name before "(" or "[" for wrapped display. */
static void split_album_name(const char *raw, char *out, size_t out_size)
{
    if (!raw || !out || out_size == 0) return;

    const char *p = raw;
    while (*p && *p != '(' && *p != '[') p++;
    if (*p) {
        size_t prefix_len = (size_t)(p - raw);
        while (prefix_len > 0 && raw[prefix_len - 1] == ' ') prefix_len--;
        if (prefix_len + 1 < out_size) {
            memcpy(out, raw, prefix_len);
            out[prefix_len] = '\n';
            size_t tail_len = strlen(p);
            size_t remain = out_size - prefix_len - 1;
            if (tail_len >= remain) tail_len = remain - 1;
            memcpy(out + prefix_len + 1, p, tail_len);
            out[prefix_len + 1 + tail_len] = '\0';
            return;
        }
    }

    strncpy(out, raw, out_size - 1);
    out[out_size - 1] = '\0';
}

/** Apply scroll or wrap mode to all track info labels based on config. */
static void apply_label_long_mode(void)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    spotify_landscape_fit_text();
#else
    bool scroll = app_config_get()->spotify_scroll_text;

    lv_label_long_mode_t mode = scroll ? LV_LABEL_LONG_SCROLL_CIRCULAR
                                       : LV_LABEL_LONG_WRAP;

    if (lbl_track_title) {
        lv_label_set_long_mode(lbl_track_title, mode);
        if (scroll) lv_obj_set_style_anim_duration(lbl_track_title,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (lbl_track_subtitle) {
        lv_label_set_long_mode(lbl_track_subtitle, mode);
        if (scroll) lv_obj_set_style_anim_duration(lbl_track_subtitle,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (lbl_artist_name) {
        lv_label_set_long_mode(lbl_artist_name, mode);
        if (scroll) lv_obj_set_style_anim_duration(lbl_artist_name,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (lbl_album_name) {
        lv_label_set_long_mode(lbl_album_name, mode);
        if (scroll) lv_obj_set_style_anim_duration(lbl_album_name,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }

    if (minimal_track_title) {
        lv_label_set_long_mode(minimal_track_title, mode);
        if (scroll) lv_obj_set_style_anim_duration(minimal_track_title,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (minimal_track_subtitle) {
        lv_label_set_long_mode(minimal_track_subtitle, mode);
        if (scroll) lv_obj_set_style_anim_duration(minimal_track_subtitle,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (minimal_artist_name) {
        lv_label_set_long_mode(minimal_artist_name, mode);
        if (scroll) lv_obj_set_style_anim_duration(minimal_artist_name,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }
    if (minimal_album_name) {
        lv_label_set_long_mode(minimal_album_name, mode);
        if (scroll) lv_obj_set_style_anim_duration(minimal_album_name,
            lv_anim_speed_clamped(60, 1000, 20000), 0);
    }

    /* Height overflow protection */
    if (track_info_cont) {
        if (scroll)
            lv_obj_set_style_max_height(track_info_cont, LV_SIZE_CONTENT, 0);
        else
            lv_obj_set_style_max_height(track_info_cont, 300, 0);
    }
    if (minimal_info_cont) {
        if (scroll)
            lv_obj_set_style_max_height(minimal_info_cont, LV_SIZE_CONTENT, 0);
        else
            lv_obj_set_style_max_height(minimal_info_cont, 400, 0);
    }
#endif
}

/* ── Page creation ───────────────────────────────────────────────────── */

lv_obj_t *spotify_page_create(lv_obj_t *parent)
{
    spotify_page = lv_obj_create(parent);
    lv_obj_set_size(spotify_page, screen_w(), screen_h());
    /* Full bleed: the album art fills the panel edge to edge. Centring rather
     * than negating a literal pad, so the root stays on the panel centre
     * whatever main_cont's pad is. On square a 720 root centred in the 688
     * content box lands at (-16,-16), exactly what the literal produced. */
    lv_obj_center(spotify_page);
    lv_obj_set_style_pad_all(spotify_page, 0, 0);
    lv_obj_set_style_border_width(spotify_page, 0, 0);
    lv_obj_set_style_radius(spotify_page, 0, 0);
    lv_obj_set_style_bg_color(spotify_page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(spotify_page, LV_OPA_COVER, 0);
    lv_obj_remove_flag(spotify_page, LV_OBJ_FLAG_SCROLLABLE);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    const spotify_slots_t slots = {
        .art = &img_album_art,
        .title = &lbl_track_title, .subtitle = &lbl_track_subtitle,
        .artist = &lbl_artist_name, .album = &lbl_album_name,
        .min_title = &minimal_track_title, .min_subtitle = &minimal_track_subtitle,
        .min_artist = &minimal_artist_name, .min_album = &minimal_album_name,
        .min_progress = &minimal_progress,
        .progress = &bar_progress, .elapsed = &lbl_time_elapsed, .total = &lbl_time_total,
        .prev = &btn_prev, .play = &btn_play_pause, .next = &btn_next,
        .info_box = &track_info_cont, .controls_box = &controls_zone,
        .min_box = &minimal_info_cont,
    };
    if (!spotify_landscape_build(spotify_page, &slots)) {
        ESP_LOGW(TAG, "No memory for the background gradient, using a flat colour");
    }
    has_art = false;
#else
    /* 1. Album art image (full-screen, scaled from top-left to fill 720x720) */
    img_album_art = lv_image_create(spotify_page);
    lv_obj_set_pos(img_album_art, 0, 0);
    lv_image_set_pivot(img_album_art, 0, 0);
    lv_obj_add_flag(img_album_art, LV_OBJ_FLAG_HIDDEN); /* Hidden until art arrives */

    has_art = false;

    /* 2. Dim overlay (semi-transparent black, animated) */
    dim_overlay = lv_obj_create(spotify_page);
    lv_obj_set_size(dim_overlay, screen_size(), screen_size());
    lv_obj_set_style_bg_color(dim_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dim_overlay, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(dim_overlay, 0, 0);
    lv_obj_set_style_radius(dim_overlay, 0, 0);
    lv_obj_remove_flag(dim_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(dim_overlay, LV_OBJ_FLAG_CLICKABLE);

    /* 3. Track info container (centered upper area) */
    create_track_info_container();

    /* 4. Progress bar + time labels + buttons */
    create_controls();

    /* 5. Minimal mode widgets (hidden by default) */
    create_minimal_widgets();
#endif

    lv_obj_add_event_cb(btn_prev, prev_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(btn_play_pause, play_pause_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(btn_next, next_click_cb, LV_EVENT_CLICKED, NULL);

    /* 6. Status panel — text-based setup/connecting indicator, created last so
     * it draws above album art and the dim overlay. Hidden until needed. */
    create_status_panel();

    /* 7. Nothing-playing idle empty-state (IDLE-03).  Created after the status
     * panel so it layers on top.  Hidden until nina_spotify_set_idle() fires. */
    idle_empty_state = nina_empty_state_create(spotify_page,
                                               ICON_MUSIC_OFF,
                                               "Nothing Playing",
                                               "Start playback in Spotify",
                                               0);
    if (idle_empty_state) {
        lv_obj_move_foreground(idle_empty_state);
        lv_obj_add_flag(idle_empty_state, LV_OBJ_FLAG_FLOATING);
        lv_obj_set_size(idle_empty_state, LV_PCT(100), LV_PCT(100));
        lv_obj_set_pos(idle_empty_state, 0, 0);
        /* Opaque black backdrop so the status panel does not bleed through
         * (BUG-1 fix: mirrors stale_overlay bg_color/bg_opa pattern). */
        lv_obj_set_style_bg_color(idle_empty_state, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(idle_empty_state, LV_OPA_COVER, 0);
    }

    /* Touch handler on entire page */
    lv_obj_add_event_cb(spotify_page, page_touch_cb, LV_EVENT_CLICKED, NULL);

    /* Idle timer (paused initially, started when page shown).
     * Timeout comes from config; 0 = never auto-hide. */
    uint8_t timeout_s = app_config_get()->spotify_overlay_timeout_s;
    uint32_t timeout_ms = timeout_s > 0 ? (uint32_t)timeout_s * 1000 : IDLE_TIMEOUT_MS_DEFAULT;
    idle_timer = lv_timer_create(idle_timer_cb, timeout_ms, NULL);
    lv_timer_pause(idle_timer);

    /* Start in idle state (overlay hidden, just album art) */
    set_idle_state(true);

    nina_idle_indicator_create(spotify_page, LV_ALIGN_BOTTOM_MID, false);

    /* Show the correct setup/connecting status immediately. */
    spotify_status_refresh();

    return spotify_page;
}

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* ── Track info container (center-upper area) ────────────────────────── */

static void create_track_info_container(void)
{
    track_info_cont = lv_obj_create(spotify_page);
    lv_obj_set_size(track_info_cont, 600, LV_SIZE_CONTENT);
    lv_obj_align(track_info_cont, LV_ALIGN_CENTER, 0, -80);
    lv_obj_set_flex_flow(track_info_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(track_info_cont, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(track_info_cont, 12, 0);
    lv_obj_set_style_bg_opa(track_info_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(track_info_cont, 0, 0);
    lv_obj_remove_flag(track_info_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(track_info_cont, LV_OBJ_FLAG_CLICKABLE);

    /* Track title (large, white) */
    lbl_track_title = lv_label_create(track_info_cont);
    lv_label_set_text(lbl_track_title, "");
    lv_obj_set_style_text_font(lbl_track_title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(lbl_track_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(lbl_track_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(lbl_track_title, 580);

    /* Track subtitle (smaller, for remaster/edition info in wrap mode) */
    lbl_track_subtitle = lv_label_create(track_info_cont);
    lv_label_set_text(lbl_track_subtitle, "");
    lv_obj_set_style_text_font(lbl_track_subtitle, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(lbl_track_subtitle, lv_color_make(0xAA, 0xAA, 0xAA), 0);
    lv_obj_set_style_text_align(lbl_track_subtitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(lbl_track_subtitle, 580);
    lv_obj_add_flag(lbl_track_subtitle, LV_OBJ_FLAG_HIDDEN);  /* Hidden until needed */

    /* Artist name (medium, light gray) */
    lbl_artist_name = lv_label_create(track_info_cont);
    lv_label_set_text(lbl_artist_name, "");
    lv_obj_set_style_text_font(lbl_artist_name, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl_artist_name, lv_color_make(0xAA, 0xAA, 0xAA), 0);
    lv_obj_set_style_text_align(lbl_artist_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(lbl_artist_name, 580);

    /* Album name (same size as artist, dim gray, letter-spaced) */
    lbl_album_name = lv_label_create(track_info_cont);
    lv_label_set_text(lbl_album_name, "");
    lv_obj_set_style_text_font(lbl_album_name, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl_album_name, lv_color_make(0x77, 0x77, 0x77), 0);
    lv_obj_set_style_text_align(lbl_album_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(lbl_album_name, 2, 0);
    lv_obj_set_width(lbl_album_name, 580);

    apply_label_long_mode();
}

/* ── Progress bar + time labels + buttons ────────────────────────────── */

static void create_controls(void)
{
    /* Transparent click-absorbing zone covering the bottom controls area.
     * Prevents taps on progress bar, time labels, buttons, or gaps between
     * them from bubbling up to the page touch handler (which toggles overlay). */
    int zone_y = PROGRESS_Y - 16;   /* Start slightly above progress bar */
    int zone_h = 236;              /* Enough for: progress bar + time labels + buttons */
    controls_zone = lv_obj_create(spotify_page);
    lv_obj_set_pos(controls_zone, 0, zone_y);
    lv_obj_set_size(controls_zone, screen_size(), zone_h);
    lv_obj_set_style_bg_opa(controls_zone, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(controls_zone, 0, 0);
    lv_obj_set_style_pad_all(controls_zone, 0, 0);
    lv_obj_remove_flag(controls_zone, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(controls_zone, LV_OBJ_FLAG_CLICKABLE);

    /* Progress bar — full-width thin line */
    bar_progress = lv_bar_create(controls_zone);
    lv_obj_set_size(bar_progress, screen_size() - (SIDE_MARGIN * 2), 4);
    lv_obj_set_pos(bar_progress, SIDE_MARGIN, 16);  /* 16px below zone top */
    lv_obj_set_style_bg_color(bar_progress, lv_color_make(0x44, 0x44, 0x44), 0);
    lv_obj_set_style_bg_color(bar_progress, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar_progress, 2, 0);
    lv_obj_set_style_radius(bar_progress, 2, LV_PART_INDICATOR);
    lv_bar_set_range(bar_progress, 0, 1000);
    lv_bar_set_value(bar_progress, 0, LV_ANIM_OFF);

    /* Time labels below progress bar */
    lbl_time_elapsed = lv_label_create(controls_zone);
    lv_obj_set_style_text_font(lbl_time_elapsed, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl_time_elapsed, lv_color_make(0x88, 0x88, 0x88), 0);
    lv_label_set_text(lbl_time_elapsed, "0:00");
    lv_obj_align_to(lbl_time_elapsed, bar_progress, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);

    lbl_time_total = lv_label_create(controls_zone);
    lv_obj_set_style_text_font(lbl_time_total, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl_time_total, lv_color_make(0x88, 0x88, 0x88), 0);
    lv_label_set_text(lbl_time_total, "0:00");
    lv_obj_align_to(lbl_time_total, bar_progress, LV_ALIGN_OUT_BOTTOM_RIGHT, 0, 6);

    /* Button row — centered at bottom of zone, no background card */
    btn_row = lv_obj_create(controls_zone);
    lv_obj_set_size(btn_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(btn_row, LV_ALIGN_BOTTOM_MID, 0, -BTN_BOTTOM_MARGIN);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btn_row, 32, 0);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btn_row, 0, 0);
    lv_obj_set_style_pad_all(btn_row, 0, 0);
    lv_obj_remove_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);

    /* Previous button */
    btn_prev = lv_button_create(btn_row);
    lv_obj_set_size(btn_prev, 64, 64);
    lv_obj_set_style_radius(btn_prev, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_prev, lv_color_make(0x33, 0x33, 0x33), 0);
    lv_obj_set_style_bg_opa(btn_prev, LV_OPA_70, 0);
    lv_obj_t *lbl_prev = lv_label_create(btn_prev);
    lv_label_set_text(lbl_prev, LV_SYMBOL_PREV);
    lv_obj_set_style_text_color(lbl_prev, lv_color_white(), 0);
    lv_obj_center(lbl_prev);

    /* Play/Pause button (larger, white circle) */
    btn_play_pause = lv_button_create(btn_row);
    lv_obj_set_size(btn_play_pause, 88, 88);
    lv_obj_set_style_radius(btn_play_pause, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_play_pause, lv_color_white(), 0);
    lv_obj_t *lbl_pp = lv_label_create(btn_play_pause);
    lv_label_set_text(lbl_pp, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_color(lbl_pp, lv_color_black(), 0);
    lv_obj_set_style_text_font(lbl_pp, &lv_font_montserrat_22, 0);
    lv_obj_center(lbl_pp);

    /* Next button */
    btn_next = lv_button_create(btn_row);
    lv_obj_set_size(btn_next, 64, 64);
    lv_obj_set_style_radius(btn_next, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_next, lv_color_make(0x33, 0x33, 0x33), 0);
    lv_obj_set_style_bg_opa(btn_next, LV_OPA_70, 0);
    lv_obj_t *lbl_nxt = lv_label_create(btn_next);
    lv_label_set_text(lbl_nxt, LV_SYMBOL_NEXT);
    lv_obj_set_style_text_color(lbl_nxt, lv_color_white(), 0);
    lv_obj_center(lbl_nxt);
}

/* ── Minimal mode widgets ────────────────────────────────────────────── */

static void create_minimal_widgets(void)
{
    /* Centered flex container for track info (shown on tap in minimal mode) */
    minimal_info_cont = lv_obj_create(spotify_page);
    lv_obj_set_size(minimal_info_cont, 600, LV_SIZE_CONTENT);
    lv_obj_align(minimal_info_cont, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_flex_flow(minimal_info_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(minimal_info_cont, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(minimal_info_cont, 0, 0);
    lv_obj_set_style_bg_opa(minimal_info_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(minimal_info_cont, 0, 0);
    lv_obj_remove_flag(minimal_info_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(minimal_info_cont, LV_OBJ_FLAG_CLICKABLE);

    /* Track title — large, white, tight tracking */
    minimal_track_title = lv_label_create(minimal_info_cont);
    lv_label_set_text(minimal_track_title, "");
    lv_obj_set_style_text_font(minimal_track_title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(minimal_track_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(minimal_track_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(minimal_track_title, -2, 0);
    lv_obj_set_width(minimal_track_title, 600);

    /* Track subtitle (smaller, for remaster/edition info in wrap mode) */
    minimal_track_subtitle = lv_label_create(minimal_info_cont);
    lv_label_set_text(minimal_track_subtitle, "");
    lv_obj_set_style_text_font(minimal_track_subtitle, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(minimal_track_subtitle, lv_color_make(0xAA, 0xAA, 0xAA), 0);
    lv_obj_set_style_text_align(minimal_track_subtitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(minimal_track_subtitle, -2, 0);
    lv_obj_set_width(minimal_track_subtitle, 600);
    lv_obj_add_flag(minimal_track_subtitle, LV_OBJ_FLAG_HIDDEN);

    /* Artist name — medium, light gray, slight letter spacing */
    minimal_artist_name = lv_label_create(minimal_info_cont);
    lv_label_set_text(minimal_artist_name, "");
    lv_obj_set_style_text_font(minimal_artist_name, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(minimal_artist_name, lv_color_make(0xD1, 0xD5, 0xDB), 0);
    lv_obj_set_style_text_align(minimal_artist_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(minimal_artist_name, 1, 0);
    lv_obj_set_style_margin_top(minimal_artist_name, 20, 0);
    lv_obj_set_width(minimal_artist_name, 600);

    /* Album name — small, medium gray, very wide letter spacing, uppercase */
    minimal_album_name = lv_label_create(minimal_info_cont);
    lv_label_set_text(minimal_album_name, "");
    lv_obj_set_style_text_font(minimal_album_name, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(minimal_album_name, lv_color_make(0x9C, 0xA3, 0xAF), 0);
    lv_obj_set_style_text_align(minimal_album_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(minimal_album_name, 7, 0);
    lv_obj_set_style_margin_top(minimal_album_name, 15, 0);
    lv_obj_set_width(minimal_album_name, 600);

    apply_label_long_mode();

    /* Progress bar — pill-shaped, vibrant blue fill, below text block */
    minimal_progress = lv_bar_create(spotify_page);
    lv_obj_set_size(minimal_progress, 432, 10);
    lv_obj_align_to(minimal_progress, minimal_info_cont, LV_ALIGN_OUT_BOTTOM_MID, 0, 50);
    lv_obj_set_style_radius(minimal_progress, 5, 0);
    lv_obj_set_style_radius(minimal_progress, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(minimal_progress, lv_color_hex(0x1F2937), 0);
    lv_obj_set_style_bg_color(minimal_progress, lv_color_hex(0x2563EB), LV_PART_INDICATOR);
    lv_bar_set_range(minimal_progress, 0, 1000);
    lv_bar_set_value(minimal_progress, 0, LV_ANIM_OFF);

    /* Start minimal widgets hidden — shown by set_idle_state when tapped */
    lv_obj_add_flag(minimal_info_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(minimal_progress, LV_OBJ_FLAG_HIDDEN);
}
#endif /* !CONFIG_NINA_FAMILY_LANDSCAPE */

/* ── Status panel (setup / connecting) creation ──────────────────────── */

static void create_status_panel(void)
{
    /* Full-screen centered container, themed background so it isn't a blank
     * black screen. Mirrors the wait-overlay layout (centered title/subtitle). */
    status_panel = lv_obj_create(spotify_page);
    lv_obj_remove_style_all(status_panel);
    lv_obj_set_size(status_panel, screen_w(), screen_h());
    lv_obj_set_pos(status_panel, 0, 0);
    lv_obj_set_style_bg_color(status_panel,
        lv_color_hex(current_theme ? current_theme->bg_main : 0x000000), 0);
    lv_obj_set_style_bg_opa(status_panel, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(status_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(status_panel, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_pad_row(status_panel, 12, 0);
    lv_obj_set_style_pad_bottom(status_panel, 50, 0);
#else
    lv_obj_set_style_pad_row(status_panel, 16, 0);
#endif
    lv_obj_remove_flag(status_panel, LV_OBJ_FLAG_SCROLLABLE);
    /* Let taps/swipes pass through to the page so navigation still works. */
    lv_obj_remove_flag(status_panel, LV_OBJ_FLAG_CLICKABLE);

    status_title = lv_label_create(status_panel);
    lv_label_set_text(status_title, "");
    lv_obj_set_style_text_font(status_title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(status_title,
        lv_color_hex(current_theme ? current_theme->text_color : 0xFFFFFF), 0);
    lv_obj_set_style_text_align(status_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(status_title, LV_PCT(85));

    status_subtitle = lv_label_create(status_panel);
    lv_label_set_text(status_subtitle, "");
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_text_font(status_subtitle, &lv_font_montserrat_26, 0);
#else
    lv_obj_set_style_text_font(status_subtitle, &lv_font_montserrat_24, 0);
#endif
    lv_obj_set_style_text_color(status_subtitle,
        lv_color_hex(current_theme ? current_theme->label_color : 0x999999), 0);
    lv_obj_set_style_text_align(status_subtitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(status_subtitle, LV_PCT(85));

    lv_obj_add_flag(status_panel, LV_OBJ_FLAG_HIDDEN);
}

/* ── Idle / active state management ──────────────────────────────────── */

static void dim_anim_cb(void *var, int32_t value)
{
    lv_obj_set_style_bg_opa((lv_obj_t *)var, (lv_opa_t)value, 0);
}

/* Called when the idle fade-out animation finishes — safe to throttle now */
static void idle_anim_done_cb(lv_anim_t *a)
{
    (void)a;
    if (is_idle && (has_art || has_received_data)) {
        set_refr_period(REFR_PERIOD_IDLE_MS);
    }
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/** Show the view that matches the overlay state, the settings and whether there
 *  is a cover. Without a cover the texts stay up, as on the other panels. */
static void landscape_apply_view(void)
{
    const app_config_t *cfg = app_config_get();
    spotify_view_t view = SPOTIFY_VIEW_ARTWORK;

    /* "Nothing Playing" covers the page but lets taps through: keep the buttons
     * from sitting under it unseen. */
    bool nothing = idle_empty_state && !lv_obj_has_flag(idle_empty_state, LV_OBJ_FLAG_HIDDEN);

    if (!is_idle || (!has_art && has_received_data && !nothing)) {
        view = cfg->spotify_minimal_mode ? SPOTIFY_VIEW_TRACK_INFO : SPOTIFY_VIEW_PLAYING;
    }
    spotify_landscape_set_view(view);
    lv_obj_set_flag(minimal_progress, LV_OBJ_FLAG_HIDDEN, !cfg->spotify_show_progress_bar);

    /* A settings change or a late cover can land here while another page is up:
     * the refresh rate is that page's then. */
    if (lv_obj_has_flag(spotify_page, LV_OBJ_FLAG_HIDDEN)) return;

    if (view != SPOTIFY_VIEW_ARTWORK) {
        set_refr_period(REFR_PERIOD_ACTIVE_MS);
    } else if (has_art || has_received_data) {
        /* There is no fade to wait for. The long period would hold back the
         * change to Artwork itself for up to 5 s, so draw once right away. */
        set_refr_period(REFR_PERIOD_IDLE_MS);
        lv_timer_t *timer = lv_display_get_refr_timer(lv_display_get_default());
        if (timer) {
            lv_timer_ready(timer);
        }
    }
}

/** Background colour: the cover's own, darkened, or the theme's panel colour in
 *  Red Night, without a cover and for a cover without a colour. */
static uint32_t background_color(void)
{
    if (!current_theme) return 0x000000;
    if (!current_art_buf || !s_have_tint || theme_is_red_night(current_theme)) {
        return current_theme->bento_bg;
    }
    return cover_tint_darken(s_tint_rgb);
}
#endif

static void set_idle_state(bool idle)
{
    if (is_idle == idle) return;
    is_idle = idle;

    if (dim_overlay) {      /* not created on landscape */
        lv_opa_t target_opa = idle ? DIM_OPACITY_IDLE : DIM_OPACITY_ACTIVE;

        /* Animate dim overlay opacity */
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, dim_overlay);
        lv_anim_set_values(&a, lv_obj_get_style_bg_opa(dim_overlay, 0), target_opa);
        lv_anim_set_time(&a, 400);
        lv_anim_set_exec_cb(&a, dim_anim_cb);
        if (idle) {
            /* Defer refresh throttle until fade-out animation finishes,
             * otherwise the 5 s idle period kills the smooth transition. */
            lv_anim_set_completed_cb(&a, idle_anim_done_cb);
        }
        lv_anim_start(&a);
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    landscape_apply_view();
#else
    bool minimal = app_config_get()->spotify_minimal_mode;

    /* Show/hide UI elements based on mode */
    if (idle) {
        /* Hide all overlay content */
        lv_obj_add_flag(track_info_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(controls_zone, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(minimal_info_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(minimal_progress, LV_OBJ_FLAG_HIDDEN);

        /* If nothing is playing (no art, API already responded), show the
         * "Nothing Playing" text so the user doesn't see a blank screen. */
        if (!has_art && has_received_data) {
            if (app_config_get()->spotify_minimal_mode) {
                lv_obj_remove_flag(minimal_info_cont, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_remove_flag(track_info_cont, LV_OBJ_FLAG_HIDDEN);
            }
        }
    } else if (minimal) {
        /* Minimal overlay: centered track info, optional progress bar */
        lv_obj_add_flag(track_info_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(controls_zone, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(minimal_info_cont, LV_OBJ_FLAG_HIDDEN);
        if (app_config_get()->spotify_show_progress_bar) {
            lv_obj_remove_flag(minimal_progress, LV_OBJ_FLAG_HIDDEN);
        }
        set_refr_period(REFR_PERIOD_ACTIVE_MS);
    } else {
        /* Immersive overlay: full controls */
        lv_obj_add_flag(minimal_info_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(minimal_progress, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(track_info_cont, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(controls_zone, LV_OBJ_FLAG_HIDDEN);
        set_refr_period(REFR_PERIOD_ACTIVE_MS);
    }
#endif
}

static void idle_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    set_idle_state(true);
    lv_timer_pause(idle_timer);
}

static void page_touch_cb(lv_event_t *e)
{
    (void)e;
    if (is_idle) {
        /* Tap to show overlay */
        set_idle_state(false);
        /* Start idle timer (skip if timeout is 0 = always visible) */
        uint8_t timeout_s = app_config_get()->spotify_overlay_timeout_s;
        if (timeout_s > 0) {
            lv_timer_set_period(idle_timer, (uint32_t)timeout_s * 1000);
            lv_timer_reset(idle_timer);
            lv_timer_resume(idle_timer);
        }
    } else {
        /* Tap to dismiss overlay */
        set_idle_state(true);
        lv_timer_pause(idle_timer);
    }
}

/* ── Playback control callbacks ──────────────────────────────────────── */

static void play_pause_click_cb(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    spotify_action_t action = is_playing ? SPOTIFY_ACTION_PAUSE : SPOTIFY_ACTION_PLAY;
    xQueueSend(spotify_action_queue, &action, 0); /* Don't block LVGL thread */

    /* Toggle local state immediately for responsive UI */
    is_playing = !is_playing;
    lv_obj_t *pp_label = lv_obj_get_child(btn_play_pause, 0);
    if (pp_label) {
        lv_label_set_text(pp_label, is_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
}

static void prev_click_cb(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    spotify_action_t action = SPOTIFY_ACTION_PREV;
    xQueueSend(spotify_action_queue, &action, 0);
}

static void next_click_cb(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    spotify_action_t action = SPOTIFY_ACTION_NEXT;
    xQueueSend(spotify_action_queue, &action, 0);
}

/* ── Public API: update ──────────────────────────────────────────────── */

void nina_spotify_update(const spotify_playback_t *data)
{
    if (!spotify_page || !data) return;

    has_received_data = true;
    is_playing = data->is_playing;

    /* Real track data has arrived — hide the nothing-playing empty state (IDLE-03). */
    nina_empty_state_hide(idle_empty_state);

    bool minimal = app_config_get()->spotify_minimal_mode;

    if (minimal) {
        /* Minimal mode: update minimal labels */
        bool scroll = app_config_get()->spotify_scroll_text;
        if (scroll) {
            label_set_text_if_changed(minimal_track_title, data->track_title);
            if (minimal_track_subtitle) {
                label_set_text_if_changed(minimal_track_subtitle, "");
                lv_obj_add_flag(minimal_track_subtitle, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            char main_buf[256], sub_buf[256];
            split_track_title(data->track_title, main_buf, sizeof(main_buf),
                              sub_buf, sizeof(sub_buf));
            label_set_text_if_changed(minimal_track_title, main_buf);
            if (minimal_track_subtitle) {
                if (sub_buf[0]) {
                    label_set_text_if_changed(minimal_track_subtitle, sub_buf);
                    lv_obj_remove_flag(minimal_track_subtitle, LV_OBJ_FLAG_HIDDEN);
                } else {
                    label_set_text_if_changed(minimal_track_subtitle, "");
                    lv_obj_add_flag(minimal_track_subtitle, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
        label_set_text_if_changed(minimal_artist_name, data->artist_name);

        /* Album name: split first (if wrap mode), then uppercase for minimal mode */
        char album_buf[256];
        if (scroll) {
            strncpy(album_buf, data->album_name, sizeof(album_buf) - 1);
            album_buf[sizeof(album_buf) - 1] = '\0';
        } else {
            split_album_name(data->album_name, album_buf, sizeof(album_buf));
        }
        /* Uppercase transform */
        for (int i = 0; album_buf[i]; i++) {
            if (album_buf[i] >= 'a' && album_buf[i] <= 'z') album_buf[i] -= 32;
        }
        label_set_text_if_changed(minimal_album_name, album_buf);

        /* Update minimal progress bar if enabled */
        if (app_config_get()->spotify_show_progress_bar && data->duration_ms > 0) {
            int64_t now_ms = esp_timer_get_time() / 1000;
            int64_t elapsed_since_fetch = now_ms - data->fetched_at_ms;
            int current_progress = data->progress_ms;
            if (data->is_playing && elapsed_since_fetch > 0) {
                current_progress += (int)elapsed_since_fetch;
                if (current_progress > data->duration_ms) {
                    current_progress = data->duration_ms;
                }
            }
            int bar_val = (int)((int64_t)current_progress * 1000 / data->duration_ms);
            lv_bar_set_value(minimal_progress, bar_val, LV_ANIM_ON);
        }
    } else {
        /* Immersive mode: update immersive labels */
        bool scroll = app_config_get()->spotify_scroll_text;
        if (scroll) {
            label_set_text_if_changed(lbl_track_title, data->track_title);
            if (lbl_track_subtitle) {
                label_set_text_if_changed(lbl_track_subtitle, "");
                lv_obj_add_flag(lbl_track_subtitle, LV_OBJ_FLAG_HIDDEN);
            }
            label_set_text_if_changed(lbl_album_name, data->album_name);
        } else {
            char main_buf[256], sub_buf[256];
            split_track_title(data->track_title, main_buf, sizeof(main_buf),
                              sub_buf, sizeof(sub_buf));
            label_set_text_if_changed(lbl_track_title, main_buf);
            if (lbl_track_subtitle) {
                if (sub_buf[0]) {
                    label_set_text_if_changed(lbl_track_subtitle, sub_buf);
                    lv_obj_remove_flag(lbl_track_subtitle, LV_OBJ_FLAG_HIDDEN);
                } else {
                    label_set_text_if_changed(lbl_track_subtitle, "");
                    lv_obj_add_flag(lbl_track_subtitle, LV_OBJ_FLAG_HIDDEN);
                }
            }
            char split_buf[256];
            split_album_name(data->album_name, split_buf, sizeof(split_buf));
            label_set_text_if_changed(lbl_album_name, split_buf);
        }
        label_set_text_if_changed(lbl_artist_name, data->artist_name);

        /* Update play/pause icon */
        lv_obj_t *pp_label = lv_obj_get_child(btn_play_pause, 0);
        if (pp_label) {
            label_set_text_if_changed(pp_label, data->is_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        }

        /* Update progress bar and time labels */
        if (data->duration_ms > 0) {
            int64_t now_ms = esp_timer_get_time() / 1000;
            int64_t elapsed_since_fetch = now_ms - data->fetched_at_ms;
            int current_progress = data->progress_ms;
            if (data->is_playing && elapsed_since_fetch > 0) {
                current_progress += (int)elapsed_since_fetch;
                if (current_progress > data->duration_ms) {
                    current_progress = data->duration_ms;
                }
            }

            int bar_val = (int)((int64_t)current_progress * 1000 / data->duration_ms);
            lv_bar_set_value(bar_progress, bar_val, LV_ANIM_ON);

            char buf[16];
            int elapsed_s = current_progress / 1000;
            snprintf(buf, sizeof(buf), "%d:%02d", elapsed_s / 60, elapsed_s % 60);
            label_set_text_if_changed(lbl_time_elapsed, buf);

            int total_s = data->duration_ms / 1000;
            snprintf(buf, sizeof(buf), "%d:%02d", total_s / 60, total_s % 60);
            label_set_text_if_changed(lbl_time_total, buf);
        }
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    spotify_landscape_fit_text();
#endif
}

/* ── Public API: album art ───────────────────────────────────────────── */

static void art_release(void)
{
    free(current_art_buf);
    current_art_buf = NULL;
    free(art_colour_copy);
    art_colour_copy = NULL;
    art_is_red = false;
}

/** Bring the held cover into line with the theme: red shades in Red Night, its
 *  own colours otherwise. No-op when it already matches. The remap loses the
 *  colours, so Red Night keeps a copy to go back to. Without memory for the
 *  copy the cover still turns red and gets its colours back with the next one.
 *  Display lock held by the caller. */
static void art_match_theme(void)
{
    if (!current_art_buf || image_red_remap_active() == art_is_red) return;

    const size_t px = (size_t)art_dsc.header.w * art_dsc.header.h;
    if (!art_is_red) {
        art_colour_copy = heap_caps_malloc(px * 2, MALLOC_CAP_SPIRAM);
        if (art_colour_copy) {
            memcpy(art_colour_copy, current_art_buf, px * 2);
        }
        image_red_remap_rgb565_force((uint16_t *)current_art_buf, px);
        art_is_red = true;
    } else if (art_colour_copy) {
        memcpy(current_art_buf, art_colour_copy, px * 2);
        free(art_colour_copy);
        art_colour_copy = NULL;
        art_is_red = false;
    }
}

void nina_spotify_set_album_art(const uint8_t *rgb565_data, uint32_t w, uint32_t h,
                                 uint32_t data_size)
{
    if (!img_album_art) return;

    art_release();

    if (!rgb565_data || data_size == 0) {
        /* Don't pass NULL to lv_image_set_src -- hide the widget instead */
        lv_obj_add_flag(img_album_art, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_NINA_FAMILY_LANDSCAPE
        spotify_landscape_set_tint(background_color());
#endif
        return;
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    if (w > SPOTIFY_LAND_COVER || h > SPOTIFY_LAND_COVER) {
        /* The hardware pass failed. Drawing the picture as it is would crop it,
         * so carry on as if there were no cover. */
        ESP_LOGW(TAG, "Album art %lux%lu not fitted, dropped", (unsigned long)w,
                 (unsigned long)h);
        free((void *)rgb565_data);
        has_art = false;
        lv_obj_add_flag(img_album_art, LV_OBJ_FLAG_HIDDEN);
        spotify_landscape_set_tint(background_color());
        landscape_apply_view();
        return;
    }
#endif
    lv_obj_remove_flag(img_album_art, LV_OBJ_FLAG_HIDDEN);

    /* Take ownership of the buffer */
    current_art_buf = (uint8_t *)rgb565_data;

    /* Set up LVGL image descriptor */
    memset(&art_dsc, 0, sizeof(art_dsc));
    art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    art_dsc.header.w = w;
    art_dsc.header.h = h;
    art_dsc.header.stride = w * 2; /* RGB565 = 2 bytes per pixel */
    art_dsc.data = current_art_buf;
    art_dsc.data_size = data_size;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* The colour was picked by spotify_landscape_stage_cover(), outside the
     * display lock and before the remap below turns the picture red. */
    s_have_tint = spotify_landscape_staged_tint(&s_tint_rgb);
    spotify_landscape_show_staged(background_color());
    spotify_landscape_set_tint(background_color());
#endif

    /* No-op outside Red Night, so Spotify branding is untouched otherwise. */
    art_match_theme();

    lv_image_set_src(img_album_art, &art_dsc);

    /* Hide status panel now that we have album art */
    if (!has_art) {
        spotify_status_hide();
        has_art = true;
#if !CONFIG_NINA_FAMILY_LANDSCAPE   /* landscape_apply_view() below does it */
        /* Now safe to throttle refresh if idle */
        if (is_idle) {
            set_refr_period(REFR_PERIOD_IDLE_MS);
        }
#endif
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* Already fitted: drawn 1:1, centred in its box. */
    lv_image_set_scale(img_album_art, 256);
    landscape_apply_view();
#else
    /* Scale to fill 720x720 screen from top-left corner.
     * Pivot is (0,0) so scaling expands right and down, filling the screen.
     * lv_image_set_scale uses 256 = 1.0x. */
    if (w > 0 && w < screen_size()) {
        uint32_t scale = (screen_size() * 256 + w / 2) / w;  /* round to nearest */
        lv_image_set_scale(img_album_art, scale);
    } else {
        lv_image_set_scale(img_album_art, 256);
    }
#endif

    ESP_LOGI(TAG, "Album art set: %lux%lu (%lu bytes)", (unsigned long)w,
             (unsigned long)h, (unsigned long)data_size);
}

/* ── Public API: idle / nothing playing ──────────────────────────────── */

void nina_spotify_set_idle(void)
{
    if (!spotify_page) return;

    /* Clear track info */
    label_set_text_if_changed(lbl_track_title, "Not Playing");
    if (lbl_track_subtitle) {
        label_set_text_if_changed(lbl_track_subtitle, "");
        lv_obj_add_flag(lbl_track_subtitle, LV_OBJ_FLAG_HIDDEN);
    }
    label_set_text_if_changed(lbl_artist_name, "");
    label_set_text_if_changed(lbl_album_name, "");

    /* Also clear minimal mode labels */
    if (minimal_track_title) label_set_text_if_changed(minimal_track_title, "Nothing Playing");
    if (minimal_track_subtitle) {
        label_set_text_if_changed(minimal_track_subtitle, "");
        lv_obj_add_flag(minimal_track_subtitle, LV_OBJ_FLAG_HIDDEN);
    }
    if (minimal_artist_name) label_set_text_if_changed(minimal_artist_name, "");
    if (minimal_album_name) label_set_text_if_changed(minimal_album_name, "");
    if (minimal_progress) lv_bar_set_value(minimal_progress, 0, LV_ANIM_OFF);

    /* Reset progress */
    lv_bar_set_value(bar_progress, 0, LV_ANIM_OFF);
    label_set_text_if_changed(lbl_time_elapsed, "0:00");
    label_set_text_if_changed(lbl_time_total, "0:00");

    /* Update play button to show play icon */
    is_playing = false;
    lv_obj_t *pp_label = lv_obj_get_child(btn_play_pause, 0);
    if (pp_label) {
        label_set_text_if_changed(pp_label, LV_SYMBOL_PLAY);
    }

    /* Hide album art */
    art_release();
    has_art = false;
    lv_obj_add_flag(img_album_art, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    spotify_landscape_fit_text();
    spotify_landscape_set_tint(background_color());
#endif

    /* Hide the status panel — we've heard from the API, nothing is playing.
     * The branded empty-state overlay (IDLE-03) now provides the idle message;
     * the old track_info_cont / minimal_info_cont paths remain as fallback. */
    has_received_data = true;
    spotify_status_hide();

    /* Show the shared empty-state component (Plan 01, IDLE-03). */
    nina_empty_state_show(idle_empty_state);
}

/* ── Public API: theme ───────────────────────────────────────────────── */

static void set_text_color(lv_obj_t *label, uint32_t rgb)
{
    if (label) lv_obj_set_style_text_color(label, lv_color_hex(rgb), 0);
}

static void set_track_color(lv_obj_t *bar, uint32_t rgb)
{
    if (bar) lv_obj_set_style_bg_color(bar, lv_color_hex(rgb), LV_PART_MAIN);
}

static void set_button_colors(lv_obj_t *btn, uint32_t fill, uint32_t icon_rgb)
{
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, lv_color_hex(fill), 0);
    set_text_color(lv_obj_get_child(btn, 0), icon_rgb);
}

static void apply_palette(const spotify_palette_t *p)
{
    set_text_color(lbl_track_title, p->title);
    set_text_color(minimal_track_title, p->title);
    set_text_color(lbl_track_subtitle, p->subtitle);
    set_text_color(lbl_artist_name, p->artist);
    set_text_color(lbl_album_name, p->album);
    set_text_color(minimal_track_subtitle, p->min_subtitle);
    set_text_color(minimal_artist_name, p->min_artist);
    set_text_color(minimal_album_name, p->min_album);
    set_text_color(lbl_time_elapsed, p->time);
    set_text_color(lbl_time_total, p->time);
    set_track_color(bar_progress, p->track);
    set_track_color(minimal_progress, p->min_track);

    set_button_colors(btn_prev, p->btn, p->btn_icon);
    set_button_colors(btn_next, p->btn, p->btn_icon);
    set_button_colors(btn_play_pause, p->play, p->play_icon);
    if (btn_prev) lv_obj_set_style_bg_opa(btn_prev, p->btn_opa, 0);
    if (btn_next) lv_obj_set_style_bg_opa(btn_next, p->btn_opa, 0);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* The button outline has the colour of the empty progress bar. */
    if (btn_prev) lv_obj_set_style_border_color(btn_prev, lv_color_hex(p->track), 0);
    if (btn_next) lv_obj_set_style_border_color(btn_next, lv_color_hex(p->track), 0);
#endif
}

void spotify_page_apply_theme(void)
{
    if (!spotify_page || !current_theme) return;

    /* Red Night (star-party) only: recolor the player chrome that is normally
     * left in Spotify-branded fixed colors (white/gray text, white buttons,
     * blue progress). Every chrome pixel becomes a red shade or black. All
     * other themes keep the branded colors.
     */
    if (theme_is_red_night(current_theme)) {
        const uint32_t text = current_theme->text_color;     /* bright red */
        const uint32_t label = current_theme->label_color;   /* dim red */
        const uint32_t dark = current_theme->bento_border;   /* dark red */
        const spotify_palette_t red = {
            .title = text,
            .subtitle = label, .artist = label, .album = label,
            .min_subtitle = label, .min_artist = label, .min_album = label,
            .time = label,
            .track = dark, .min_track = dark,
            .btn = current_theme->bento_bg, .btn_icon = text,
            .play = dark, .play_icon = text,
            .btn_opa = LV_OPA_COVER,
        };
        apply_palette(&red);
    } else {
        apply_palette(&s_brand_palette);
    }
    art_match_theme();
#if CONFIG_NINA_FAMILY_LANDSCAPE
    spotify_landscape_set_tint(background_color());
#endif

    /* The Spotify page uses mostly fixed dark colors (white text on album art),
     * so theme application is minimal. Apply theme accent to progress bar. */
    if (bar_progress) {
        lv_obj_set_style_bg_color(bar_progress,
            lv_color_hex(current_theme->progress_color), LV_PART_INDICATOR);
    }

    if (minimal_progress) {
        lv_obj_set_style_bg_color(minimal_progress,
            lv_color_hex(current_theme->progress_color), LV_PART_INDICATOR);
    }

    /* Status panel inherits theme colors (themed background + title/subtitle). */
    if (status_panel) {
        lv_obj_set_style_bg_color(status_panel,
            lv_color_hex(current_theme->bg_main), 0);
    }
    if (status_title) {
        lv_obj_set_style_text_color(status_title,
            lv_color_hex(current_theme->text_color), 0);
    }
    if (status_subtitle) {
        lv_obj_set_style_text_color(status_subtitle,
            lv_color_hex(current_theme->label_color), 0);
    }

    /* Apply theme to the nothing-playing empty state (IDLE-03). */
    if (idle_empty_state) {
        nina_empty_state_apply_theme(idle_empty_state, current_theme,
                                     app_config_get()->color_brightness);
    }

    lv_obj_invalidate(spotify_page);
}

/* ── Public API: show / hide lifecycle ───────────────────────────────── */

void nina_spotify_on_show(void)
{
    if (!spotify_page) return;

    ESP_LOGI(TAG, "Spotify page shown");

    bool force_overlay = app_config_get()->spotify_overlay_visible;
    if (force_overlay) {
        /* Config says show overlay — start with minimal overlay visible */
        is_idle = true; /* Force transition */
        set_idle_state(false);
    } else {
        /* Start in idle state (just album art, no overlay) — works for both modes.
         * set_idle_state will show the correct widgets when user taps. */
        is_idle = false; /* Force transition */
        set_idle_state(true);
    }

    /* Show the correct setup/connecting status (or hide it if art/data present)
     * so the right state appears immediately when landing on the page. */
    spotify_status_refresh();
}

void nina_spotify_on_hide(void)
{
    if (!spotify_page) return;

    ESP_LOGI(TAG, "Spotify page hidden");

    /* Stop idle timer */
    if (idle_timer) {
        lv_timer_pause(idle_timer);
    }

    /* Restore normal refresh rate when leaving Spotify page */
    set_refr_period(REFR_PERIOD_ACTIVE_MS);
}

void nina_spotify_refresh_layout(void)
{
    if (!spotify_page) return;
    /* Update label long modes in case scroll/wrap config changed */
    apply_label_long_mode();

    bool force_overlay = app_config_get()->spotify_overlay_visible;
    if (force_overlay && is_idle) {
        /* Config says show overlay but we're idle — force overlay on */
        set_idle_state(false);
    } else if (!force_overlay && !is_idle) {
        /* Config says hide overlay but it's showing — force idle */
        set_idle_state(true);
    } else if (!is_idle) {
        /* Overlay visible, re-run to swap widgets (e.g. minimal mode changed) */
        is_idle = true;  /* Force re-transition */
        set_idle_state(false);
    }
}

void nina_spotify_free_art(void)
{
    if (current_art_buf) {
        if (img_album_art) {
            lv_image_set_src(img_album_art, NULL);
            lv_obj_add_flag(img_album_art, LV_OBJ_FLAG_HIDDEN);
        }
        art_release();
        has_art = false;
#if CONFIG_NINA_FAMILY_LANDSCAPE
        spotify_landscape_set_tint(background_color());
#endif
        ESP_LOGI(TAG, "Album art buffer freed");
    }

    /* Re-evaluate the status panel: if no API data yet, show the
     * setup/connecting state; otherwise it stays hidden. */
    spotify_status_refresh();
}

/* ── Public API: status panel refresh ────────────────────────────────── */

void nina_spotify_refresh_status(void)
{
    if (!spotify_page) return;
    spotify_status_refresh();
}
