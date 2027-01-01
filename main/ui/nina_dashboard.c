/**
 * @file nina_dashboard.c
 * @brief NINA dashboard UI - grid layout, page creation, theme application, gestures
 *
 * Each NINA instance gets its own page. Swipe left/right to switch pages.
 * Data updates and thumbnail overlay are in separate files.
 */

#include "nina_dashboard.h"
#include "nina_dashboard_internal.h"
#include "nina_layout_alt.h"
#include "nina_sky_scene.h"
#if CONFIG_NINA_FAMILY_ROUND
#include "nina_round_overlay.h"
#endif
#include "nina_empty_state.h"
#include "nina_thumbnail.h"
#include "nina_graph_overlay.h"
#include "nina_info_overlay.h"
#include "nina_net_debug.h"
#include "nina_sysinfo.h"
#include "nina_summary.h"
#include "nina_allsky.h"
#include "nina_json.h"
#include "nina_ha.h"
#include "nina_octoprint.h"
#include "nina_adsb.h"
#include "nina_tonight.h"
#include "nina_spotify.h"
#include "nina_clock.h"
#include "page_registry.h"
#include "nina_image_page.h"
#include "moon_interaction.h"
#include "settings_hub.h"
#include "nina_toast.h"
#include "nina_alerts.h"
#include "nina_safety.h"
#include "nina_idle_indicator.h"
#include "nina_nav_arbiter.h"
#include "nina_ota_prompt.h"
#include "nina_wait_overlay.h"
#include "ui_styles.h"
#include "ui_round.h"
#include "app_config.h"
#include "themes.h"
#include "tasks.h"
#include "lvgl.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>

/* Shared state — accessed by nina_dashboard_update.c and nina_thumbnail.c */
dashboard_page_t pages[MAX_NINA_INSTANCES];
int page_count = 0;
int active_page = 0;
const theme_t *current_theme = NULL;
bool nina_slot_available[MAX_NINA_INSTANCES] = { false, false, false };
int  nina_available_count = 0;

/* AllSky page — always at PAGE_IDX_ALLSKY (0), excluded from indicators */
lv_obj_t *allsky_obj = NULL;
static lv_obj_t *allsky_page_created = NULL;  /* NULL until the feature is first enabled */

/* ── AllSky page registry ops (Task 4.7 wave P7b) ──
 * get_obj reads allsky_obj (NOT allsky_page_created): allsky_obj is NULL
 * whenever the page is disabled, so is_available=NULL (derive from
 * get_obj()!=NULL) reproduces the enabled-AND-created guard used throughout
 * this file without a separate availability check. The page is created lazily
 * on first enable and never destroyed afterwards (only hidden/tracked — see
 * optional_page_set_enabled), so destroy stays NULL. */
static lv_obj_t *allsky_ops_get_obj(void) { return allsky_obj; }

static const page_ops_t s_allsky_page_ops = {
    .create       = allsky_page_create,
    .destroy      = NULL,
    .get_obj      = allsky_ops_get_obj,
    .show         = NULL,
    .hide         = NULL,
    .apply_theme  = allsky_page_apply_theme,
    .is_available = NULL,
};

/* JSON Display page — always at PAGE_IDX_JSON (4), excluded from indicators.
 * json_obj is NULL when disabled (same NULL-when-disabled pattern as AllSky). */
static lv_obj_t *json_obj = NULL;
static lv_obj_t *json_page_created = NULL;  /* NULL until the feature is first enabled */

static lv_obj_t *json_ops_get_obj(void) { return json_obj; }

static const page_ops_t s_json_page_ops = {
    .create       = json_page_create,
    .destroy      = NULL,
    .get_obj      = json_ops_get_obj,
    .show         = NULL,
    .hide         = NULL,
    .apply_theme  = json_page_apply_theme,
    .is_available = NULL,
};

/* Home Assistant page — always at PAGE_IDX_HA (5), excluded from indicators.
 * ha_obj is NULL when disabled (same NULL-when-disabled pattern as JSON). */
static lv_obj_t *ha_obj = NULL;
static lv_obj_t *ha_page_created = NULL;  /* NULL until the feature is first enabled */

static lv_obj_t *ha_ops_get_obj(void) { return ha_obj; }

static const page_ops_t s_ha_page_ops = {
    .create       = ha_page_create,
    .destroy      = NULL,
    .get_obj      = ha_ops_get_obj,
    .show         = NULL,
    .hide         = NULL,
    .apply_theme  = ha_page_apply_theme,
    .is_available = NULL,
};

/* OctoPrint 3D Printer page — always at PAGE_IDX_OCTOPRINT (6), excluded from
 * indicators. octoprint_obj is NULL when disabled (same NULL-when-disabled
 * pattern as JSON). */
static lv_obj_t *octoprint_obj = NULL;
static lv_obj_t *octoprint_page_created = NULL;  /* NULL until the feature is first enabled */

static lv_obj_t *octoprint_ops_get_obj(void) { return octoprint_obj; }

static const page_ops_t s_octoprint_page_ops = {
    .create       = octoprint_page_create,
    .destroy      = NULL,
    .get_obj      = octoprint_ops_get_obj,
    .show         = NULL,
    .hide         = NULL,
    .apply_theme  = octoprint_page_apply_theme,
    .is_available = NULL,
};

/* ADS-B page — always at PAGE_IDX_ADSB, excluded from indicators. The page
 * module owns its own root pointer and its own is_available (root exists AND
 * flights_enabled), so adsb_obj here is only the optional_page_set_enabled
 * bookkeeping slot; every dispatcher reads the ops instead. */
static lv_obj_t *adsb_obj = NULL;
static lv_obj_t *adsb_page_created = NULL;  /* NULL until the feature is first enabled */
/* Tonight page, at PAGE_IDX_ASTRO; same lifecycle as the ADS-B page. */
static lv_obj_t *astro_obj = NULL;
static lv_obj_t *astro_page_created = NULL;

/* Spotify page — always at PAGE_IDX_SPOTIFY (1), excluded from indicators */
lv_obj_t *spotify_obj = NULL;
static lv_obj_t *spotify_page_created = NULL;  /* NULL until the feature is first enabled */

/* ── Spotify page registry ops (Task 4.7 wave P7b) ──
 * Same NULL-when-disabled pattern as AllSky above; show/hide route to the
 * existing idle-timer lifecycle callbacks. */
static lv_obj_t *spotify_ops_get_obj(void) { return spotify_obj; }

static const page_ops_t s_spotify_page_ops = {
    .create       = spotify_page_create,
    .destroy      = NULL,
    .get_obj      = spotify_ops_get_obj,
    .show         = nina_spotify_on_show,
    .hide         = nina_spotify_on_hide,
    .apply_theme  = spotify_page_apply_theme,
    .is_available = NULL,
};

/* Clock page — always at PAGE_IDX_CLOCK (2), always present */
lv_obj_t *clock_obj = NULL;

/* ── Clock page registry ops (Task 4.7 / retro 4.7, wave P7a proof) ──
 * Thunks over the existing clock_page_* functions; get_obj reads the
 * clock_obj global above (clock_obj lives here, not in nina_clock.c). */
static lv_obj_t *clock_ops_get_obj(void) { return clock_obj; }

static const page_ops_t s_clock_page_ops = {
    .create       = clock_page_create,
    .destroy      = NULL,   /* clock page is never destroyed, always present */
    .get_obj      = clock_ops_get_obj,
    .show         = clock_page_on_show,
    .hide         = clock_page_on_hide,
    .apply_theme  = clock_page_apply_theme,
    .is_available = NULL,   /* NULL = derive from get_obj() != NULL (always available) */
};

/* ── Image pages — PAGE_IDX_IMG_GOES..PAGE_IDX_IMG_CLOUDS, one spine, six
 * instances (ui/nina_image_page.h). Same NULL-when-disabled pattern as the
 * other optional pages: img_obj[s] is NULL while the source is disabled,
 * img_created[s] is NULL until its first enable. The registry ops show/hide
 * hooks are the page-gate for that instance's poller (image_page_set_active). */
static lv_obj_t *img_obj[IMG_SRC_COUNT];
static lv_obj_t *img_created[IMG_SRC_COUNT];

/* Custom Image is navigable only with a URL configured: the registry says so
 * (page_ref_is_available) and the dashboard/swipe/BOOT/arbiter must agree, or
 * a swipe lands on a page that toasts "Failed to load image" every interval. */
static bool img_custom_available(void) {
    return img_obj[IMG_SRC_CUSTOM] != NULL && app_config_get()->custom_image_url[0] != '\0';
}

#define IMG_PAGE_OPS(fn, SRC, AVAIL) \
    static lv_obj_t *fn##_create(lv_obj_t *parent) { return image_page_create(image_page_get(SRC), parent); } \
    static lv_obj_t *fn##_get_obj(void) { return img_obj[SRC]; } \
    static void fn##_show(void) { image_page_set_active(image_page_get(SRC), true); } \
    static void fn##_hide(void) { image_page_set_active(image_page_get(SRC), false); } \
    static void fn##_theme(void) { image_page_apply_theme(image_page_get(SRC)); } \
    static const page_ops_t fn##_ops = { fn##_create, NULL, fn##_get_obj, fn##_show, fn##_hide, fn##_theme, AVAIL };
IMG_PAGE_OPS(img_goes,   IMG_SRC_GOES,   NULL)
IMG_PAGE_OPS(img_moon,   IMG_SRC_MOON,   NULL)
IMG_PAGE_OPS(img_solar,  IMG_SRC_SOLAR,  NULL)
IMG_PAGE_OPS(img_custom, IMG_SRC_CUSTOM, img_custom_available)
IMG_PAGE_OPS(img_radar,  IMG_SRC_RADAR,  NULL)
IMG_PAGE_OPS(img_clouds, IMG_SRC_CLOUDS, NULL)
#undef IMG_PAGE_OPS

static const page_ops_t *const s_img_ops[IMG_SRC_COUNT] = {
    &img_goes_ops, &img_moon_ops, &img_solar_ops, &img_custom_ops, &img_radar_ops,
    &img_clouds_ops
};
static const page_ref_t s_img_ref[IMG_SRC_COUNT] = {
    PAGE_REF_IMG_GOES, PAGE_REF_IMG_MOON, PAGE_REF_IMG_SOLAR, PAGE_REF_IMG_CUSTOM,
    PAGE_REF_RADAR, PAGE_REF_CLOUDS
};

/* Summary page — at PAGE_IDX_SUMMARY, excluded from indicators */
static lv_obj_t *summary_obj = NULL;

/* ── Summary page registry ops (Task 4.7 wave P7b) ──
 * Summary is always present (never disabled/NULL'd), so get_obj simply
 * returns summary_obj and is_available derives to "always true" once created.
 * show/hide route to the bar-interpolation timer lifecycle (the 200 ms timer
 * must not run off-screen); summary_page_update() still runs from
 * data_update_task on its own poll cadence, not on page-show.
 * Declared here rather than in nina_summary.h: this file is the only caller. */
void summary_page_on_show(void);
void summary_page_on_hide(void);

static lv_obj_t *summary_ops_get_obj(void) { return summary_obj; }

static const page_ops_t s_summary_page_ops = {
    .create       = summary_page_create,
    .destroy      = NULL,
    .get_obj      = summary_ops_get_obj,
    .show         = summary_page_on_show,
    .hide         = summary_page_on_hide,
    .apply_theme  = summary_page_apply_theme,
    .is_available = NULL,
};

/* Settings page — at SETTINGS_PAGE_IDX(page_count), excluded from indicators */
static lv_obj_t *settings_obj = NULL;

/* System info page — at SYSINFO_PAGE_IDX(page_count), excluded from indicators */
static lv_obj_t *sysinfo_obj = NULL;

/* ── System info page registry ops (Task 4.7 wave P7b) ──
 * The pre-ops show_page_at() branch refreshed stats every time the page
 * became visible (sysinfo_page_refresh()); fold that into the show thunk so
 * ops-driven show reproduces the exact same on-show behavior. */
static lv_obj_t *sysinfo_ops_get_obj(void) { return sysinfo_obj; }
static void sysinfo_ops_show(void) { sysinfo_page_refresh(); }

static const page_ops_t s_sysinfo_page_ops = {
    .create       = sysinfo_page_create,
    .destroy      = NULL,
    .get_obj      = sysinfo_ops_get_obj,
    .show         = sysinfo_ops_show,
    .hide         = NULL,
    .apply_theme  = sysinfo_page_apply_theme,
    .is_available = NULL,
};
int total_page_count = 0;   /* page_count + EXTRA_PAGES (allsky + spotify + clock + 6 image pages + json + ha + octoprint + adsb + summary + settings + sysinfo) */

/* Private state */
static lv_obj_t *scr_dashboard = NULL;
static lv_obj_t *main_cont = NULL;

// Page dots
static lv_obj_t *indicator_cont = NULL;
static lv_obj_t *indicator_dots[MAX_NINA_INSTANCES];

// Swipe callback
static nina_page_change_cb_t page_change_cb = NULL;

/* Defined in nina_dashboard_update.c (no shared header for it; this file is
 * the only caller). Clears that file's disconnect-repaint edge gate for a slot
 * whose widgets were just recreated. */
void nina_dashboard_invalidate_disconnect_gate(int instance);

static void update_indicators(void);
static void layout_cycle_tick_cb(lv_timer_t *t);
static void fade_anim_cb(void *obj, int32_t v);
static bool layout_uses_round_overlay(uint8_t layout);
static void rms_click_cb(lv_event_t *e);
static void hfr_click_cb(lv_event_t *e);
static void exposure_arc_click_cb(lv_event_t *e);
static void flip_click_cb(lv_event_t *e);
static void stars_click_cb(lv_event_t *e);   /* square bento grid + NINA_TAP_STARS seam */
static void sequence_click_cb(lv_event_t *e);
static void filter_click_cb(lv_event_t *e);
static void autofocus_long_press_cb(lv_event_t *e);
static void session_stats_click_cb(lv_event_t *e);

/* Strip http(s)://, path, and domain from URL, then sentence case */
void extract_host_from_url(const char *url, char *out, size_t out_size) {
    if (out_size == 0) return;

    const char *start = url;
    if (strncmp(start, "https://", 8) == 0) start += 8;
    else if (strncmp(start, "http://", 7) == 0) start += 7;

    const char *end = start;
    while (*end && *end != '/' && *end != ':' && *end != '.') end++;

    int len = (int)(end - start);
    if (len <= 0) { out[0] = '\0'; return; }
    if ((size_t)len >= out_size) len = (int)(out_size - 1);

    memcpy(out, start, (size_t)len);
    out[len] = '\0';

    if (out[0] >= 'a' && out[0] <= 'z') out[0] -= 32;
    for (int i = 1; i < len; i++) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] += 32;
    }
}

/* (Re)init styles from the active theme */
static void update_styles(void) {
    ui_styles_update(current_theme);
}

lv_obj_t *create_bento_box(lv_obj_t *parent) {
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_add_style(box, &style_bento_box, 0);
    ui_styles_set_widget_draw_cbs(box);
    return box;
}

lv_obj_t *create_small_label(lv_obj_t *parent, const char *text) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_add_style(label, &style_label_small, 0);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t *create_value_label(lv_obj_t *parent) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_add_style(label, &style_value_large, 0);
    lv_label_set_text(label, "--");
    return label;
}

/*
 * Page index convention (see PAGE_IDX_* / NINA_PAGE_OFFSET / EXTRA_PAGES in nina_dashboard_internal.h):
 *   PAGE_IDX_ALLSKY        (0)                  = AllSky page
 *   PAGE_IDX_SPOTIFY       (1)                  = Spotify page
 *   PAGE_IDX_CLOCK         (2)                  = Clock page (always present)
 *   PAGE_IDX_IMG_GOES      (3)                  = Image page: GOES
 *   PAGE_IDX_IMG_MOON      (4)                  = Image page: Moon
 *   PAGE_IDX_IMG_SOLAR     (5)                  = Image page: Solar
 *   PAGE_IDX_IMG_CUSTOM    (6)                  = Image page: Custom Image
 *   PAGE_IDX_IMG_RADAR     (7)                  = Image page: Weather Radar
 *   PAGE_IDX_IMG_CLOUDS    (8)                  = Image page: Clouds (GOES GeoColor)
 *   PAGE_IDX_JSON          (9)                  = JSON Display page
 *   PAGE_IDX_HA            (10)                 = Home Assistant page
 *   PAGE_IDX_OCTOPRINT     (11)                 = OctoPrint 3D Printer page
 *   PAGE_IDX_ADSB          (12)                 = ADS-B aircraft page
 *   PAGE_IDX_ASTRO         (13)                 = Tonight page
 *   PAGE_IDX_SUMMARY       (14)                 = summary page
 *   NINA_PAGE_OFFSET .. NINA_PAGE_OFFSET+pc-1   = NINA instance pages  (pages[idx - NINA_PAGE_OFFSET])
 *   SETTINGS_PAGE_IDX(pc)                       = settings page
 *   SYSINFO_PAGE_IDX(pc)                        = sysinfo page
 *   total_page_count                            = page_count + EXTRA_PAGES
 */

/* Absolute page index -> NINA instance index, or -1 if not a NINA page.
 * Fixed identity: page NINA_PAGE_OFFSET + i is always instance i. */
static int abs_page_to_instance(int idx) {
    int inst = idx - NINA_PAGE_OFFSET;
    if (inst < 0 || inst >= MAX_NINA_INSTANCES) return -1;
    return inst;
}

/* Absolute page index -> registry page_ref id, or PAGE_REF_ID_MAX if the page
 * has not (yet) opted into ops-based dispatch. Only pages registered via
 * page_registry_set_ops() need an entry here; unmapped indices fall through
 * to the hardcoded branches below unchanged. */
static page_ref_t page_idx_to_ref_id(int idx) {
    if (idx == PAGE_IDX_CLOCK) return PAGE_REF_CLOCK;
    if (idx == PAGE_IDX_SUMMARY) return PAGE_REF_SUMMARY;
    if (idx == PAGE_IDX_ALLSKY) return PAGE_REF_ALLSKY;
    if (idx == PAGE_IDX_SPOTIFY) return PAGE_REF_SPOTIFY;
    if (idx == PAGE_IDX_JSON) return PAGE_REF_JSON;
    if (idx == PAGE_IDX_HA) return PAGE_REF_HA;
    if (idx == PAGE_IDX_OCTOPRINT) return PAGE_REF_OCTOPRINT;
    if (idx == PAGE_IDX_ADSB) return PAGE_REF_ADSB;
    if (idx == PAGE_IDX_ASTRO) return PAGE_REF_ASTRO;
    if (PAGE_IDX_IS_IMAGE(idx)) return s_img_ref[PAGE_IDX_TO_IMG_SRC(idx)];
    if (idx == SYSINFO_PAGE_IDX(page_count)) return PAGE_REF_SYSINFO;
    return PAGE_REF_ID_MAX;
}

/* Ops-driven variants of the get_obj/hide/show dispatchers. Returns true if
 * the page at idx has registered ops and was handled; false to fall back to
 * the hardcoded branches. */
static bool ops_get_obj(int idx, lv_obj_t **obj_out) {
    page_ref_t rid = page_idx_to_ref_id(idx);
    if (rid >= PAGE_REF_ID_MAX) return false;
    const page_ops_t *ops = page_registry_get_ops(rid);
    if (!ops) return false;
    /* Optional availability veto (page_registry.h): a page may exist but be
     * un-navigable right now (Custom Image with no URL configured). */
    if (ops->is_available && !ops->is_available()) {
        *obj_out = NULL;
        return true;
    }
    *obj_out = ops->get_obj();
    return true;
}

static bool ops_hide(int idx) {
    page_ref_t rid = page_idx_to_ref_id(idx);
    if (rid >= PAGE_REF_ID_MAX) return false;
    const page_ops_t *ops = page_registry_get_ops(rid);
    if (!ops) return false;
    /* Matches the pre-ops branch shape exactly: both the hide flag and the
     * on-hide callback are gated on the object actually existing. */
    lv_obj_t *obj = ops->get_obj();
    if (obj) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        if (ops->hide) ops->hide();
    }
    return true;
}

static bool ops_show(int idx) {
    page_ref_t rid = page_idx_to_ref_id(idx);
    if (rid >= PAGE_REF_ID_MAX) return false;
    const page_ops_t *ops = page_registry_get_ops(rid);
    if (!ops) return false;
    /* Matches the pre-ops branch shape exactly: both the clear-hidden flag
     * and the on-show callback are gated on the object actually existing. */
    lv_obj_t *obj = ops->get_obj();
    if (obj) {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
        if (ops->show) ops->show();
    }
    return true;
}

/* Ops-driven apply_theme dispatcher helper. Returns true (handled) if @p idx
 * has registered ops, calling ops->apply_theme() unconditionally — the
 * per-page apply_theme functions already NULL-guard their own module-level
 * page pointer internally, so re-theming a currently-disabled/hidden page is
 * a safe no-op, matching how summary/sysinfo already re-theme unconditionally
 * today. Returns false (not handled) if @p idx has no registered ops, so the
 * caller can fall back to its hardcoded branch. */
static bool ops_apply_theme(int idx) {
    page_ref_t rid = page_idx_to_ref_id(idx);
    if (rid >= PAGE_REF_ID_MAX) return false;
    const page_ops_t *ops = page_registry_get_ops(rid);
    if (!ops) return false;
    if (ops->apply_theme) ops->apply_theme();
    return true;
}

/* Hide the page object at the given index */
static void hide_page_at(int idx) {
    /* Ported pages (AllSky, Spotify, Clock, Image Display, Summary, Sysinfo)
     * are handled entirely by their registered ops. Only the NINA instance
     * band and the Settings modal remain as hardcoded fallback branches. */
    if (ops_hide(idx)) return;
    if (abs_page_to_instance(idx) >= 0) {
        int inst = abs_page_to_instance(idx);
        if (nina_slot_available[inst] && pages[inst].page) {
            lv_obj_add_flag(pages[inst].page, LV_OBJ_FLAG_HIDDEN);
            /* Stop the 200 ms arc interpolation while the page is off-screen
             * (same rule as the clock/spotify/summary timers). */
            if (pages[inst].arc_timer) lv_timer_pause(pages[inst].arc_timer);
            /* A capture layout keeps its decoded picture alive only while
             * visible. */
            if (nina_layout_uses_capture(pages[inst].layout)) {
                nina_layout_image_release_capture(inst);
            }
            /* The sky scene (layouts 8 and 9) bakes its sky again on the next draw. */
            if (pages[inst].layout == 8 || pages[inst].layout == 9) {
                nina_sky_scene_release(pages[inst].alt.sky);
            }
        }
    }
    else if (idx == SETTINGS_PAGE_IDX(page_count) && settings_obj) {
        settings_hub_destroy();
        settings_obj = NULL;
        /* Settings is a modal surface — unfreeze the arbiter on destroy. */
        nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
    }
}

/* Show the page object at the given index */
static void show_page_at(int idx) {
    /* Ported pages route through ops (see hide_page_at note above). */
    if (ops_show(idx)) return;
    if (abs_page_to_instance(idx) >= 0) {
        int inst = abs_page_to_instance(idx);
        if (nina_slot_available[inst] && pages[inst].page) {
            lv_obj_clear_flag(pages[inst].page, LV_OBJ_FLAG_HIDDEN);
            /* Resume + fire now: an exposure that advanced while the page was
             * hidden re-anchors on this tick instead of after up to 200 ms. */
            if (pages[inst].arc_timer) {
                lv_timer_resume(pages[inst].arc_timer);
                lv_timer_ready(pages[inst].arc_timer);
            }
        }
    }
    else if (idx == SETTINGS_PAGE_IDX(page_count)) {
        if (!settings_obj) {
            settings_obj = settings_hub_create(main_cont);
            /* Settings is a modal surface — freeze the arbiter on create.
             * Paired with the close in hide_page_at()'s destroy branch. */
            nav_arbiter_notify_modal_open();
        }
        lv_obj_clear_flag(settings_obj, LV_OBJ_FLAG_HIDDEN);
        settings_hub_refresh();
    }
}

static lv_obj_t *get_page_obj(int idx) {
    /* Ported pages route through ops (see hide_page_at note above); the ops
     * get_obj itself returns NULL when an optional page is disabled. */
    lv_obj_t *ops_obj = NULL;
    if (ops_get_obj(idx, &ops_obj)) return ops_obj;
    if (abs_page_to_instance(idx) >= 0) {
        int inst = abs_page_to_instance(idx);
        return (nina_slot_available[inst] && pages[inst].page) ? pages[inst].page : NULL;
    }
    if (idx == SETTINGS_PAGE_IDX(page_count) && settings_obj) return settings_obj;
    return NULL;
}

/* True if @p idx can be navigated to right now, i.e. its backing LVGL object
 * exists. Covers every unavailable case with one test: an optional feature page
 * that is disabled (or not yet created), an unavailable NINA slot, and any index
 * with no object at all. Settings is the sole exception — it is created on
 * demand by show_page_at(), so it is always navigable. */
static bool page_is_navigable(int idx) {
    if (idx == SETTINGS_PAGE_IDX(page_count)) return true;
    return get_page_obj(idx) != NULL;
}

bool nina_dashboard_page_is_available(int page_idx) {
    /* A page is available iff its backing object exists. Optional pages
     * (AllSky/Spotify/image pages) have NULL objects when disabled, and NINA
     * indices beyond page_count resolve to NULL as well. */
    return get_page_obj(page_idx) != NULL;
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* The dimmer and the backdrop of the offline page take the page background. */
static void theme_page_overlays(dashboard_page_t *p) {
    if (!current_theme) return;
    const lv_color_t bg = lv_color_hex(current_theme->bg_main);
    if (p->stale_overlay)    lv_obj_set_style_bg_color(p->stale_overlay, bg, 0);
    if (p->empty_state_cont) lv_obj_set_style_bg_color(p->empty_state_cont, bg, 0);
}
#endif

/* Set theme colors on all widgets in a page */
static void apply_theme_to_page(dashboard_page_t *p) {
    if (!p->page || !current_theme) return;

    int gb = app_config_get()->color_brightness;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    theme_page_overlays(p);
    if (p->layout == 0) {
        nina_layout_dashboard_landscape_apply_theme(p);
        if (p->empty_state_cont) {
            nina_empty_state_apply_theme(p->empty_state_cont, current_theme, gb);
        }
        return;
    }
#endif

    /* Layout 1 has none of the arc-path widgets below. Re-theme the
     * layout body plus the shared empty state, then stop. */
    if (p->layout != 0) {
        nina_layout_alt_apply_theme(p);
        nina_subbar_apply_theme(&p->subbar);
        if (p->empty_state_cont) {
            nina_empty_state_apply_theme(p->empty_state_cont, current_theme, gb);
        }
        return;
    }

#if CONFIG_NINA_FAMILY_ROUND
    /* Round layout 0 keeps every classic widget below AND carries the shared
     * picture overlay, so it needs both re-toned. The square bento grid never
     * reaches this call: layout_uses_round_overlay() is false on that family. */
    if (layout_uses_round_overlay(p->layout)) nina_round_overlay_apply_theme(p);
#endif

    if (p->lbl_instance_name) {
        uint32_t glow_color;
        if (theme_is_red_night(current_theme)) {
            glow_color = app_config_apply_brightness(
                p->nina_connected ? current_theme->text_color : current_theme->label_color, gb);
        } else {
            glow_color = app_config_apply_brightness(
                p->nina_connected ? 0x4ade80 : 0xf87171, gb);
        }
        lv_obj_set_style_text_color(p->lbl_instance_name, lv_color_hex(glow_color), 0);
    }

    if (p->lbl_target_name) lv_obj_set_style_text_color(p->lbl_target_name, lv_color_hex(app_config_apply_brightness(current_theme->target_name_color, gb)), 0);

    if (p->lbl_seq_container) lv_obj_set_style_text_color(p->lbl_seq_container, lv_color_hex(app_config_apply_brightness(current_theme->header_text_color, gb)), 0);
    /* The radial board draws the step in the header colour (mockup); the bento
     * grid draws it in the text colour. ring_exposure is the round marker. */
    if (p->lbl_seq_step) lv_obj_set_style_text_color(p->lbl_seq_step, lv_color_hex(app_config_apply_brightness(p->ring_exposure ? current_theme->header_text_color : current_theme->text_color, gb)), 0);

    if (p->arc_exposure) {
        /* The bento arc hides its track against the card; the rim ring shows
         * one, so it keeps the flat dark track the board draws. */
        uint32_t track = p->ring_exposure ? 0x161616 : current_theme->bg_main;
        lv_obj_set_style_arc_color(p->arc_exposure, lv_color_hex(track), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(p->arc_exposure, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(p->arc_exposure, 0, LV_PART_INDICATOR);
    }

    if (p->lbl_loop_count) lv_obj_set_style_text_color(p->lbl_loop_count, lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    if (p->lbl_filter_done_header) lv_obj_set_style_text_color(p->lbl_filter_done_header, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);

    if (p->lbl_rms_title) lv_obj_set_style_text_color(p->lbl_rms_title, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    if (p->lbl_hfr_title) lv_obj_set_style_text_color(p->lbl_hfr_title, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    if (p->lbl_flip_title) lv_obj_set_style_text_color(p->lbl_flip_title, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    if (p->lbl_stars_header) lv_obj_set_style_text_color(p->lbl_stars_header, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    if (p->lbl_target_time_header) lv_obj_set_style_text_color(p->lbl_target_time_header, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);

    if (p->lbl_rms_value) lv_obj_set_style_text_color(p->lbl_rms_value, lv_color_hex(app_config_apply_brightness(current_theme->rms_color, gb)), 0);
    if (p->lbl_hfr_value) lv_obj_set_style_text_color(p->lbl_hfr_value, lv_color_hex(app_config_apply_brightness(current_theme->hfr_color, gb)), 0);

    for (int i = 0; i < MAX_POWER_WIDGETS; i++) {
        if (p->lbl_pwr_title[i]) lv_obj_set_style_text_color(p->lbl_pwr_title[i], lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    }

    /* Round shape handles (radial board 1). All NULL on square. */
    if (p->subbar.cont) nina_subbar_apply_theme(&p->subbar);
    if (p->alt.lbl_target) {
        lv_obj_set_style_text_color(p->alt.lbl_target,
            lv_color_hex(app_config_apply_brightness(current_theme->target_name_color, gb)), 0);
    }
    if (p->alt.lbl_elapsed) {
        lv_obj_set_style_text_color(p->alt.lbl_elapsed,
            lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    }
    if (p->alt.lbl_unit) {
        lv_obj_set_style_text_color(p->alt.lbl_unit,
            lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    }
    if (p->ring_flip_tick) {
        lv_obj_set_style_arc_color(p->ring_flip_tick,
            lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), LV_PART_MAIN);
    }
    if (p->rms_chart && p->rms_ser) {
        lv_chart_set_series_color(p->rms_chart, p->rms_ser,
            lv_color_hex(app_config_apply_brightness(current_theme->rms_color, gb)));
    }
    if (p->hfr_chart && p->hfr_ser) {
        lv_chart_set_series_color(p->hfr_chart, p->hfr_ser,
            lv_color_hex(app_config_apply_brightness(current_theme->hfr_color, gb)));
    }

    if (p->empty_state_cont) {
        nina_empty_state_apply_theme(p->empty_state_cont, current_theme, gb);
    }
}

const theme_t *nina_dashboard_get_current_theme(void) {
    return current_theme;
}

const theme_t *nina_dashboard_get_theme(void) {
    return nina_dashboard_get_current_theme();
}

void nina_dashboard_apply_theme(int theme_index) {
    current_theme = themes_get(theme_index);
    update_styles();

    if (!scr_dashboard) return;

    if (main_cont) {
        lv_obj_set_style_bg_color(main_cont, lv_color_hex(current_theme->bg_main), 0);
    }

    lv_obj_report_style_change(&style_bento_box);
    lv_obj_report_style_change(&style_label_small);
    lv_obj_report_style_change(&style_value_large);
    lv_obj_report_style_change(&style_header_gradient);

    for (int i = 0; i < page_count; i++) {
        apply_theme_to_page(&pages[i]);
    }

    /* Ported pages re-theme through registry ops. Each page's apply_theme
     * NULL-guards its own module state internally, so re-theming a currently
     * disabled optional page (AllSky/Spotify/image pages) is safe — and
     * keeps the hidden-but-created page current so a later re-enable shows
     * the correct theme. Settings stays hand-dispatched (modal, lazy). */
    ops_apply_theme(PAGE_IDX_ALLSKY);
    ops_apply_theme(PAGE_IDX_JSON);
    ops_apply_theme(PAGE_IDX_HA);
    ops_apply_theme(PAGE_IDX_OCTOPRINT);
    ops_apply_theme(PAGE_IDX_ADSB);
    ops_apply_theme(PAGE_IDX_ASTRO);
    ops_apply_theme(PAGE_IDX_SPOTIFY);
    ops_apply_theme(PAGE_IDX_CLOCK);
    for (int s = 0; s < IMG_SRC_COUNT; s++) ops_apply_theme(PAGE_IDX_IMG_GOES + s);
    ops_apply_theme(PAGE_IDX_SUMMARY);
    if (settings_obj) settings_hub_apply_theme();
    ops_apply_theme(SYSINFO_PAGE_IDX(page_count));
    nina_graph_overlay_apply_theme();
    nina_info_overlay_apply_theme();
    nina_net_debug_apply_theme();
    nina_thumbnail_apply_theme();
    nina_toast_apply_theme();
    nina_alerts_apply_theme();
    nina_safety_apply_theme();
    nina_ota_prompt_apply_theme();
    nina_wait_overlay_apply_theme();

    update_indicators();

    lv_obj_invalidate(scr_dashboard);
}

/* Go back to summary page when bottom row is clicked. Bound directly on the
 * square power row and, via nina_dashboard_bind_tap(NINA_TAP_POWER), on any
 * other layout's own power/status row on either family. */
static void bottom_row_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    /* Task 4.1 / 6.1: route this USER tap through the arbiter like the other
     * USER-nav sites (swipe, button, /api/page, summary card). Commit
     * immediately for instant feedback AND record a USER claim so the grace
     * window protects it from being overridden by the next resolve(). */
    nina_dashboard_show_page_animated(PAGE_IDX_SUMMARY, 0, 0);
    nav_arbiter_submit_user(PAGE_IDX_SUMMARY, esp_timer_get_time() / 1000);
}

/* Shared page furniture every layout gets: the amber "Last update" stale label,
 * the >2 min dim overlay and the branded disconnected empty state. Built after
 * the layout body so it floats above it. */
static void create_page_overlays(dashboard_page_t *p, int page_index);

/* Resolve a stored nina_layout to one this binary can actually draw.
 *
 * Layouts 2 and 4 exist only in the round build, so the square and landscape
 * builds resolve them to the Dashboard HERE, at page-build time, and never
 * rewrite the stored value: a board moved back to a round panel gets the user's
 * choice again. Layouts 8 and 9 draw on every family. */
static uint8_t layout_for_family(uint8_t stored) {
#if CONFIG_NINA_FAMILY_ROUND
    /* Round draws 0, 2, 4, 5, 7, 8 and 9. Image-forward (1) is a square board
     * and 3 and 6 are retired ids, so all three fall back to the Dashboard here. */
    return (stored == 2 || stored == 4 || stored == 5 || stored == 7 ||
            stored == 8 || stored == 9) ? stored : 0;
#elif CONFIG_NINA_FAMILY_LANDSCAPE
    /* Landscape draws 0, 1, 5, 7, 8 and 9. Halo (2) and Orbit (4) are round
     * only and 3 and 6 are retired ids. */
    return (stored == 1 || stored == 5 || stored == 7 ||
            stored == 8 || stored == 9) ? stored : 0;
#else
    /* Square draws 0, 1, 5, 7, 8 and 9. */
    return (stored == 1 || stored == 5 || stored == 7 ||
            stored == 8 || stored == 9) ? stored : 0;
#endif
}

/* Layout cycle: per-instance position in nina_layout_list[] and the seconds
 * that layout has been on screen. RAM only, 0 at boot, never saved. Touched
 * only under the LVGL lock (the cycle timer, rebuild_slot and the reset). */
static uint8_t  s_cycle_pos[MAX_NINA_INSTANCES];
static uint16_t s_cycle_elapsed_s[MAX_NINA_INSTANCES];
static lv_timer_t *s_cycle_timer = NULL;

/* Fill @p out with the list entries this family can draw, in list order, and
 * return how many there are. An entry is drawable when layout_for_family()
 * keeps it as is; 0xFF (empty) never is. */
static int layout_cycle_drawable(const app_config_t *cfg, int inst,
                                 uint8_t out[NINA_LAYOUT_LIST_MAX]) {
    int n = 0;
    for (int k = 0; k < NINA_LAYOUT_LIST_MAX; k++) {
        uint8_t e = cfg->nina_layout_list[inst][k];
        if (e == NINA_LAYOUT_LIST_EMPTY) continue;
        if (layout_for_family(e) == e) out[n++] = e;
    }
    return n;
}

/* The one place that decides which layout an instance page is built with. */
static uint8_t layout_for_instance(int inst) {
    const app_config_t *cfg = app_config_get();
    if (!cfg || inst < 0 || inst >= MAX_NINA_INSTANCES) return 0;
    uint8_t d[NINA_LAYOUT_LIST_MAX];
    int n = layout_cycle_drawable(cfg, inst, d);
    if (n == 0) return layout_for_family(cfg->nina_layout_list[inst][0]);
    return d[s_cycle_pos[inst] % n];
}

void nina_dashboard_layout_cycle_reset(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return;
    s_cycle_pos[instance] = 0;
    s_cycle_elapsed_s[instance] = 0;
}

/* True for a layout the shared round picture overlay is built for. Always false
 * on the square family, which has no overlay module. */
static bool layout_uses_round_overlay(uint8_t layout) {
#if CONFIG_NINA_FAMILY_ROUND
    /* Every round NINA board is a picture board, the Dashboard included. */
    return (layout == 0 || layout == 2 || layout == 4 || layout == 5 || layout == 7);
#else
    LV_UNUSED(layout);
    return false;
#endif
}

/* Build all widgets for one dashboard page.
 *
 * The per-instance layout (app_config_t::nina_layout[page_index]) decides what
 * goes inside the page root: 0 builds the arc bento grid below, 1 hands
 * the root to nina_layout_alt.h and returns. The arc-path widget pointers stay
 * NULL on layout 1 — every consumer must NULL-guard them. */
static void create_dashboard_page(dashboard_page_t *p, lv_obj_t *parent, int page_index) {
    memset(p, 0, sizeof(dashboard_page_t));

    p->layout = layout_for_instance(page_index);

    p->page = lv_obj_create(parent);
    lv_obj_remove_style_all(p->page);
    lv_obj_set_size(p->page, screen_w() - 2 * OUTER_PADDING, screen_h() - 2 * OUTER_PADDING);
    lv_obj_set_style_pad_gap(p->page, GRID_GAP, 0);

    /* A full-bleed layout negates the parent's padding, whatever it is (16 on
     * both families today). */
    const int parent_pad = lv_obj_get_style_pad_left(parent, 0);

    if (p->layout != 0) {
        /* Every capture layout is full-bleed: the picture reaches the screen
         * edge. Negate the parent main_cont's OUTER_PADDING, the same way the
         * six image pages do it (nina_image_page.c). Must happen before the
         * layout body so it builds against the real full-panel root. The
         * shared overlays created below inherit the full-screen size, which
         * is what a full-bleed page wants. */
        lv_obj_set_size(p->page, screen_w(), screen_h());
        lv_obj_set_pos(p->page, -parent_pad, -parent_pad);

        /* On a round capture layout the SPINE owns the picture: it has to exist
         * before the layout builds anything, so the layout's own objects and
         * the shared overlay both land on top of it, and it is the one object
         * that carries the view-cycle tap and the long-press preview. The
         * picture is never hidden, only made transparent, so the tap target
         * survives every view mode. */
        const bool round_ov = layout_uses_round_overlay(p->layout);
        if (round_ov) {
            p->alt.inst = page_index;
            p->alt.cap_img = lv_image_create(p->page);
            lv_obj_set_size(p->alt.cap_img, screen_size(), screen_size());
            lv_obj_center(p->alt.cap_img);
            lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
            lv_image_set_src(p->alt.cap_img, NULL);
            nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_VIEW_CYCLE);
            nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE_LONG);
        }

        switch (p->layout) {
            case 1: nina_layout_image_create(p, p->page, page_index); break;
#if CONFIG_NINA_FAMILY_ROUND
            case 2: nina_layout_halo_create(p, p->page, page_index); break;
            case 4: nina_layout_orbit_create(p, p->page, page_index); break;
#endif
            case 5: nina_layout_rail_create(p, p->page, page_index); break;
            case 7: nina_layout_rings_create(p, p->page, page_index); break;
            case 8: nina_layout_ground_create(p, p->page, page_index); break;
            case 9: nina_layout_skywords_create(p, p->page, page_index); break;
            default: break;   /* layout_for_family() cannot produce this */
        }

#if CONFIG_NINA_FAMILY_ROUND
        /* After the layout, so the crown, the rim arc and the readings plate
         * draw over the layout's readings-only page rather than under it. */
        if (round_ov) nina_round_overlay_create(p, p->page, page_index);
#endif
        create_page_overlays(p, page_index);
        /* A rebuild that kept the retained frame shows it again; the layouts
         * that own their own picture do this inside their create(). */
        if (round_ov) nina_layout_image_reattach_capture(page_index);
        /* A page with no picture yet opens on its readings composition. */
        nina_dashboard_refresh_view(page_index);
        return;
    }

#if CONFIG_NINA_FAMILY_ROUND
    /* Round Dashboard (radial board 1): full-bleed like every other round
     * board, because the rim rings reach past the inset square, and a picture
     * board like them since the user asked for one. Same sequencing as layouts
     * 2 and 4: the picture first so everything else lands on top of it, then
     * the board, then the shared overlay, then the shared furniture. The square
     * bento grid below is not compiled into the round binary. */
    lv_obj_set_size(p->page, screen_size(), screen_size());
    lv_obj_set_pos(p->page, -parent_pad, -parent_pad);
    p->alt.inst = page_index;
    p->alt.cap_img = lv_image_create(p->page);
    lv_obj_set_size(p->alt.cap_img, screen_size(), screen_size());
    lv_obj_center(p->alt.cap_img);
    lv_image_set_inner_align(p->alt.cap_img, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_src(p->alt.cap_img, NULL);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_VIEW_CYCLE);
    nina_dashboard_bind_tap(p->alt.cap_img, NINA_TAP_CAPTURE_LONG);
    nina_layout_dashboard_round_create(p, p->page, page_index);
    nina_round_overlay_create(p, p->page, page_index);
    create_page_overlays(p, page_index);
    nina_layout_image_reattach_capture(page_index);
    nina_dashboard_refresh_view(page_index);
    return;
#elif CONFIG_NINA_FAMILY_LANDSCAPE
    /* Landscape Dashboard: full-bleed, with a small picture of its own. */
    lv_obj_set_size(p->page, screen_w(), screen_h());
    lv_obj_set_pos(p->page, -parent_pad, -parent_pad);
    p->alt.inst = page_index;
    nina_layout_dashboard_landscape_create(p, p->page, page_index);
    create_page_overlays(p, page_index);
    nina_layout_image_reattach_capture(page_index);
    nina_dashboard_refresh_view(page_index);
#else
    static lv_coord_t col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
    static lv_coord_t row_dsc[] = {
        LV_GRID_FR(2), LV_GRID_FR(1), LV_GRID_FR(2),
        LV_GRID_FR(2), LV_GRID_FR(2), LV_GRID_FR(2),
        LV_GRID_TEMPLATE_LAST
    };
    lv_obj_set_layout(p->page, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(p->page, col_dsc, row_dsc);

    // Header (row 0, spans 2 cols)
    p->header_box = create_bento_box(p->page);
    lv_obj_set_grid_cell(p->header_box, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 0, 1);
    lv_obj_set_flex_flow(p->header_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p->header_box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(p->header_box, 12, 0);

    lv_obj_t *top_row = lv_obj_create(p->header_box);
    lv_obj_remove_style_all(top_row);
    lv_obj_clear_flag(top_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(top_row, LV_PCT(100));
    lv_obj_set_height(top_row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    p->instance_name_glow = NULL;
    p->lbl_instance_name = lv_label_create(top_row);
    {
        uint32_t glow_color = 0xf87171;
        if (theme_is_red_night(current_theme)) {
            glow_color = current_theme->label_color;
        }
        lv_obj_set_style_text_color(p->lbl_instance_name, lv_color_hex(glow_color), 0);
    }
    lv_obj_set_style_text_font(p->lbl_instance_name, &lv_font_montserrat_20, 0);
    {
        const char *init_url = app_config_get_instance_url(page_index);
        char host[64] = {0};
        extract_host_from_url(init_url, host, sizeof(host));
        if (host[0] != '\0') {
            char buf[96];
            snprintf(buf, sizeof(buf), "%s - Not Connected", host);
            lv_label_set_text(p->lbl_instance_name, buf);
        } else {
            lv_label_set_text(p->lbl_instance_name, "N.I.N.A.");
        }
    }

    p->lbl_target_name = lv_label_create(p->header_box);
    lv_obj_add_style(p->lbl_target_name, &style_value_large, 0);
    lv_obj_set_width(p->lbl_target_name, LV_PCT(100));
    lv_label_set_long_mode(p->lbl_target_name, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(p->lbl_target_name, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(p->lbl_target_name, "----");

    // Sequence info (row 1, spans 2 cols)
    lv_obj_t *box_seq = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_seq, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 1, 1);
    lv_obj_set_flex_flow(box_seq, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box_seq, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(box_seq, 12, 0);
    lv_obj_add_flag(box_seq, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_seq, sequence_click_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *seq_left = lv_obj_create(box_seq);
    lv_obj_remove_style_all(seq_left);
    lv_obj_clear_flag(seq_left, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_height(seq_left, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(seq_left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(seq_left, 1);

    lv_obj_t *lbl_seq_title = create_small_label(seq_left, "SEQUENCE");
    lv_obj_set_style_text_font(lbl_seq_title, &lv_font_montserrat_14, 0);

    p->lbl_seq_container = lv_label_create(seq_left);
    lv_obj_set_style_text_color(p->lbl_seq_container, lv_color_hex(theme_is_red_night(current_theme) ? current_theme->header_text_color : 0x4FC3F7), 0);
    lv_obj_set_style_text_font(p->lbl_seq_container, &lv_font_montserrat_24, 0);
    lv_label_set_text(p->lbl_seq_container, "----");

    // Safety monitor icon (centered in sequence row)
    extern const lv_font_t lv_font_material_safety;
    p->safety_icon = lv_label_create(box_seq);
    lv_obj_set_style_text_font(p->safety_icon, &lv_font_material_safety, 0);
    lv_obj_set_style_text_color(p->safety_icon, lv_color_hex(theme_is_red_night(current_theme) ? current_theme->label_color : 0x999999), 0);
    lv_label_set_text(p->safety_icon, "");
    lv_obj_clear_flag(p->safety_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(p->safety_icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p->safety_icon, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *seq_right = lv_obj_create(box_seq);
    lv_obj_remove_style_all(seq_right);
    lv_obj_clear_flag(seq_right, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_height(seq_right, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(seq_right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(seq_right, 1);
    lv_obj_set_flex_align(seq_right, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

    lv_obj_t *lbl_step_title = create_small_label(seq_right, "STEP");
    lv_obj_set_style_text_font(lbl_step_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(lbl_step_title, LV_TEXT_ALIGN_RIGHT, 0);

    p->lbl_seq_step = lv_label_create(seq_right);
    lv_obj_set_style_text_color(p->lbl_seq_step, lv_color_hex(current_theme->text_color), 0);
    lv_obj_set_style_text_font(p->lbl_seq_step, &lv_font_montserrat_24, 0);
    lv_label_set_text(p->lbl_seq_step, "----");

    // Exposure arc (col 0, rows 2-4)
    lv_obj_t *box_exposure = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_exposure, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 2, 3);
    lv_obj_set_flex_flow(box_exposure, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_exposure, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box_exposure, 0, 0);
    lv_obj_add_flag(box_exposure, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_exposure, exposure_arc_click_cb, LV_EVENT_CLICKED, NULL);

    p->arc_exposure = lv_arc_create(box_exposure);
    lv_obj_set_size(p->arc_exposure, 300, 300);
    lv_arc_set_rotation(p->arc_exposure, 270);
    lv_arc_set_bg_angles(p->arc_exposure, 0, 360);
    lv_arc_set_value(p->arc_exposure, 0);
    lv_arc_set_range(p->arc_exposure, 0, ARC_RANGE);
    lv_obj_remove_style(p->arc_exposure, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_color(p->arc_exposure, lv_color_hex(current_theme->bg_main), LV_PART_MAIN);
    lv_obj_set_style_arc_width(p->arc_exposure, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_color(p->arc_exposure, lv_color_hex(current_theme->progress_color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(p->arc_exposure, 12, LV_PART_INDICATOR);
    lv_obj_set_style_shadow_color(p->arc_exposure, lv_color_hex(current_theme->progress_color), LV_PART_INDICATOR);
    lv_obj_set_style_shadow_width(p->arc_exposure, 16, LV_PART_INDICATOR);
    lv_obj_set_style_shadow_spread(p->arc_exposure, 10, LV_PART_INDICATOR);
    lv_obj_set_style_shadow_opa(p->arc_exposure, LV_OPA_30, LV_PART_INDICATOR);
    lv_obj_clear_flag(p->arc_exposure, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *arc_center = lv_obj_create(p->arc_exposure);
    lv_obj_remove_style_all(arc_center);
    lv_obj_clear_flag(arc_center, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(arc_center, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_center(arc_center);
    lv_obj_set_flex_flow(arc_center, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(arc_center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(arc_center, 10, 0);

    // Line 1: Filter name × cycle progress (horizontal row)
    lv_obj_t *row_filter_cycle = lv_obj_create(arc_center);
    lv_obj_remove_style_all(row_filter_cycle);
    lv_obj_set_size(row_filter_cycle, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row_filter_cycle, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row_filter_cycle, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row_filter_cycle, 6, 0);
    lv_obj_set_style_margin_bottom(row_filter_cycle, -4, 0);

    p->lbl_exposure_total = lv_label_create(row_filter_cycle);
    lv_obj_set_style_text_color(p->lbl_exposure_total, lv_color_hex(current_theme->filter_text_color), 0);
    lv_obj_set_style_text_font(p->lbl_exposure_total, &lv_font_montserrat_32, 0);
    lv_label_set_text(p->lbl_exposure_total, "");
    lv_obj_add_flag(p->lbl_exposure_total, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p->lbl_exposure_total, filter_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_clear_flag(p->lbl_exposure_total, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    p->lbl_loop_count = lv_label_create(row_filter_cycle);
    lv_obj_set_style_text_color(p->lbl_loop_count, lv_color_hex(current_theme->label_color), 0);
    lv_obj_set_style_text_font(p->lbl_loop_count, &lv_font_montserrat_28, 0);
    lv_label_set_text(p->lbl_loop_count, "-- / --");

    // Line 2: Exposure duration
    p->lbl_exposure_current = lv_label_create(arc_center);
    lv_obj_add_style(p->lbl_exposure_current, &style_value_large, 0);
    lv_label_set_text(p->lbl_exposure_current, "----s");

    // Lines 3-4: Completed header + count/integration time
    p->row_filter_total = lv_obj_create(arc_center);
    lv_obj_remove_style_all(p->row_filter_total);
    lv_obj_set_size(p->row_filter_total, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(p->row_filter_total, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p->row_filter_total, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(p->row_filter_total, 0, 0);
    lv_obj_set_style_margin_top(p->row_filter_total, 4, 0);
    lv_obj_add_flag(p->row_filter_total, LV_OBJ_FLAG_HIDDEN);

    p->lbl_filter_done_header = lv_label_create(p->row_filter_total);
    lv_obj_set_style_text_color(p->lbl_filter_done_header, lv_color_hex(current_theme->text_color), 0);
    lv_obj_set_style_text_font(p->lbl_filter_done_header, &lv_font_montserrat_16, 0);
    lv_label_set_text(p->lbl_filter_done_header, "COMPLETED");

    p->lbl_filter_done_value = lv_label_create(p->row_filter_total);
    lv_obj_set_style_text_color(p->lbl_filter_done_value, lv_color_hex(current_theme->filter_text_color), 0);
    lv_obj_set_style_text_font(p->lbl_filter_done_value, &lv_font_montserrat_32, 0);
    lv_label_set_text(p->lbl_filter_done_value, "");

    // RMS + HFR (col 1, row 2)
    lv_obj_t *box_rms_hfr = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_rms_hfr, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 2, 1);
    lv_obj_set_flex_flow(box_rms_hfr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box_rms_hfr, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box_rms_hfr, 8, 0);

    lv_obj_t *box_rms = lv_obj_create(box_rms_hfr);
    lv_obj_remove_style_all(box_rms);
    lv_obj_set_size(box_rms, LV_PCT(50), LV_PCT(100));
    lv_obj_set_flex_flow(box_rms, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_rms, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(box_rms, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_rms, rms_click_cb, LV_EVENT_CLICKED, NULL);

    p->lbl_rms_title = create_small_label(box_rms, "RMS");
    lv_obj_set_width(p->lbl_rms_title, LV_PCT(100));
    lv_obj_set_style_text_align(p->lbl_rms_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->lbl_rms_title, lv_color_hex(current_theme->text_color), 0);

    p->lbl_rms_value = create_value_label(box_rms);
    lv_obj_set_style_text_color(p->lbl_rms_value, lv_color_hex(current_theme->rms_color), 0);
    lv_label_set_text(p->lbl_rms_value, "--");

    lv_obj_t *box_hfr = lv_obj_create(box_rms_hfr);
    lv_obj_remove_style_all(box_hfr);
    lv_obj_set_size(box_hfr, LV_PCT(50), LV_PCT(100));
    lv_obj_set_flex_flow(box_hfr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_hfr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(box_hfr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_hfr, hfr_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(box_hfr, autofocus_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);

    p->lbl_hfr_title = create_small_label(box_hfr, "HFR");
    lv_obj_set_width(p->lbl_hfr_title, LV_PCT(100));
    lv_obj_set_style_text_align(p->lbl_hfr_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->lbl_hfr_title, lv_color_hex(current_theme->text_color), 0);

    p->lbl_hfr_value = create_value_label(box_hfr);
    lv_obj_set_style_text_color(p->lbl_hfr_value, lv_color_hex(current_theme->hfr_color), 0);
    lv_label_set_text(p->lbl_hfr_value, "--");

    // Time to flip (col 1, row 3)
    lv_obj_t *box_flip = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_flip, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 3, 1);
    lv_obj_set_flex_flow(box_flip, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_flip, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(box_flip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_flip, flip_click_cb, LV_EVENT_CLICKED, NULL);

    p->lbl_flip_title = create_small_label(box_flip, "TIME UNTIL FLIP");
    lv_obj_set_width(p->lbl_flip_title, LV_PCT(100));
    lv_obj_set_style_text_align(p->lbl_flip_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->lbl_flip_title, lv_color_hex(current_theme->text_color), 0);

    p->lbl_flip_value = create_value_label(box_flip);
    lv_label_set_text(p->lbl_flip_value, "--");

    // Target time + stars (col 1, row 4)
    lv_obj_t *box_sat_stars = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_sat_stars, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 4, 1);
    lv_obj_set_flex_flow(box_sat_stars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box_sat_stars, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box_sat_stars, 8, 0);
    lv_obj_set_style_pad_all(box_sat_stars, 10, 0);

    lv_obj_t *box_target_time = lv_obj_create(box_sat_stars);
    lv_obj_remove_style_all(box_target_time);
    lv_obj_set_size(box_target_time, LV_PCT(50), LV_PCT(100));
    lv_obj_set_flex_flow(box_target_time, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_target_time, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(box_target_time, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_target_time, session_stats_click_cb, LV_EVENT_CLICKED, NULL);

    p->lbl_target_time_header = create_small_label(box_target_time, "TIME LIMIT");
    lv_obj_set_width(p->lbl_target_time_header, LV_PCT(100));
    lv_obj_set_style_text_align(p->lbl_target_time_header, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->lbl_target_time_header, lv_color_hex(current_theme->text_color), 0);

    p->lbl_target_time_value = create_value_label(box_target_time);
    lv_label_set_text(p->lbl_target_time_value, "--");

    lv_obj_t *box_stars = lv_obj_create(box_sat_stars);
    lv_obj_remove_style_all(box_stars);
    lv_obj_set_size(box_stars, LV_PCT(50), LV_PCT(100));
    lv_obj_set_flex_flow(box_stars, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box_stars, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(box_stars, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_stars, stars_click_cb, LV_EVENT_CLICKED, NULL);

    p->lbl_stars_header = create_small_label(box_stars, "STARS");
    lv_obj_set_width(p->lbl_stars_header, LV_PCT(100));
    lv_obj_set_style_text_align(p->lbl_stars_header, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->lbl_stars_header, lv_color_hex(current_theme->text_color), 0);

    p->lbl_stars_value = create_value_label(box_stars);
    lv_label_set_text(p->lbl_stars_value, "--");

    // Power row (row 5, spans 2 cols)
    lv_obj_t *box_power = create_bento_box(p->page);
    lv_obj_set_grid_cell(box_power, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 5, 1);
    lv_obj_add_flag(box_power, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box_power, bottom_row_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_flex_flow(box_power, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box_power, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box_power, 8, 0);

    for (int i = 0; i < MAX_POWER_WIDGETS; i++) {
        p->box_pwr[i] = lv_obj_create(box_power);
        lv_obj_remove_style_all(p->box_pwr[i]);
        lv_obj_clear_flag(p->box_pwr[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_grow(p->box_pwr[i], 1);
        lv_obj_set_height(p->box_pwr[i], LV_PCT(100));
        lv_obj_set_flex_flow(p->box_pwr[i], LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(p->box_pwr[i], LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        p->lbl_pwr_title[i] = create_small_label(p->box_pwr[i], "--");
        lv_obj_set_width(p->lbl_pwr_title[i], LV_PCT(100));
        lv_obj_set_style_text_align(p->lbl_pwr_title[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(p->lbl_pwr_title[i], lv_color_hex(current_theme->text_color), 0);

        p->lbl_pwr_value[i] = create_value_label(p->box_pwr[i]);
        lv_label_set_text(p->lbl_pwr_value[i], "--");
#ifdef LV_FONT_MONTSERRAT_36
        lv_obj_set_style_text_font(p->lbl_pwr_value[i], &lv_font_montserrat_36, 0);
#elif defined(LV_FONT_MONTSERRAT_28)
        lv_obj_set_style_text_font(p->lbl_pwr_value[i], &lv_font_montserrat_28, 0);
#elif defined(LV_FONT_MONTSERRAT_24)
        lv_obj_set_style_text_font(p->lbl_pwr_value[i], &lv_font_montserrat_24, 0);
#endif

        lv_obj_add_flag(p->box_pwr[i], LV_OBJ_FLAG_HIDDEN);
    }

    create_page_overlays(p, page_index);
#endif
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Where each landscape layout has room for the "Last update" badge. @c x is the
 * badge's right edge when @c right is set, else its left edge. */
typedef struct {
    int16_t x, y;
    bool right;
    bool plain;                 /* no background, no padding */
    uint8_t pad_ver;
    const lv_font_t *font;
} stale_badge_pos_t;

static void place_stale_badge(lv_obj_t *lbl, uint8_t layout) {
    static const stale_badge_pos_t POS[] = {
        [0] = { .x = 987,  .y = 23,  .right = true,  .plain = true, .font = &lv_font_montserrat_20 },
        [1] = { .x = 798,  .y = 45,  .right = false, .pad_ver = 2,  .font = &lv_font_montserrat_16 },
        [5] = { .x = 648,  .y = 146, .right = true,  .pad_ver = 4,  .font = &lv_font_montserrat_20 },
        [7] = { .x = 8,    .y = 4,   .right = false, .pad_ver = 4,  .font = &lv_font_montserrat_16 },
        [8] = { .x = 474,  .y = 8,   .right = false, .pad_ver = 4,  .font = &lv_font_montserrat_20 },
        [9] = { .x = 1008, .y = 12,  .right = true,  .pad_ver = 4,  .font = &lv_font_montserrat_20 },
    };
    if (layout >= sizeof(POS) / sizeof(POS[0]) || !POS[layout].font) layout = 0;
    const stale_badge_pos_t *b = &POS[layout];

    lv_obj_set_style_text_font(lbl, b->font, 0);
    lv_obj_set_style_pad_ver(lbl, b->pad_ver, 0);
    if (b->plain) {
        lv_obj_set_style_pad_hor(lbl, 0, 0);
        lv_obj_set_style_bg_opa(lbl, LV_OPA_TRANSP, 0);
    }
    if (b->right) {
        lv_obj_align(lbl, LV_ALIGN_TOP_RIGHT, b->x - screen_w(), b->y);
    } else {
        lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, b->x, b->y);
    }
}
#endif

static void create_page_overlays(dashboard_page_t *p, int page_index) {
    /* Stale data indicator — floating label in upper-right corner */
    p->lbl_stale = lv_label_create(p->page);
    lv_obj_add_flag(p->lbl_stale, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_style_text_color(p->lbl_stale, lv_color_hex(theme_is_red_night(current_theme) ? current_theme->text_color : 0xfbbf24), 0);  /* amber; bright red under Red Night */
    lv_obj_set_style_text_font(p->lbl_stale, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_color(p->lbl_stale, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(p->lbl_stale, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(p->lbl_stale, 8, 0);
    lv_obj_set_style_pad_ver(p->lbl_stale, 4, 0);
    lv_obj_set_style_radius(p->lbl_stale, 6, 0);
    /* The page root is the whole square panel, so a top-right corner badge
     * lands outside the glass on a round panel. Put it under the top of the
     * disc instead, where it is readable on both shapes.
     *
     * A capture layout puts the safety shield at twelve, top of the glyph on
     * the rim inset, so it fills roughly the first 44 px of that axis. The
     * badge has to clear it: stale is exactly when the user looks, and the
     * shield is the one glyph that must never be covered. This runs after the
     * layout and the overlay have been built, so p->layout is final here. */
    if (SCREEN_ROUND) {
        const int drop = layout_uses_round_overlay(p->layout) ? 64 : 34;
        lv_obj_align(p->lbl_stale, LV_ALIGN_TOP_MID, 0,
                     screen_center() - ui_rim_radius() + drop);
    } else {
        lv_obj_align(p->lbl_stale, LV_ALIGN_TOP_RIGHT, -4, 4);
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    place_stale_badge(p->lbl_stale, p->layout);
#endif
    lv_obj_add_flag(p->lbl_stale, LV_OBJ_FLAG_HIDDEN);

    /* Stale overlay — semi-transparent dim for heavily stale data (> 2 min) */
    p->stale_overlay = lv_obj_create(p->page);
    lv_obj_remove_style_all(p->stale_overlay);
    lv_obj_add_flag(p->stale_overlay, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(p->stale_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(p->stale_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(p->stale_overlay, LV_OPA_40, 0);
    lv_obj_add_flag(p->stale_overlay, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* The badge stays readable over the dimmed page. Done before the offline
     * page exists, which must still cover the badge. */
    lv_obj_move_foreground(p->lbl_stale);
#endif

    /* Disconnected full-screen branded overlay (IDLE-04, Plan 02).
     * Floats over the bento grid; hidden initially; shown by update_disconnected_state.
     * Title includes the configured hostname so the user knows which node is offline. */
    {
        char host[64] = {0};
        extract_host_from_url(app_config_get_instance_url(page_index), host, sizeof(host));
        char offline_title[96];
        if (host[0]) {
            snprintf(offline_title, sizeof(offline_title), "%s Offline", host);
        } else {
            snprintf(offline_title, sizeof(offline_title), "Node %d Offline", page_index + 1);
        }
        p->empty_state_cont = nina_empty_state_create(p->page,
                                                       ICON_CLOUD_OFF,
                                                       offline_title,
                                                       "Verify NINA is running on host",
                                                       0);
        if (p->empty_state_cont) {
            /* Make it a full-coverage floating sibling (mirrors stale_overlay pattern). */
            lv_obj_add_flag(p->empty_state_cont, LV_OBJ_FLAG_FLOATING);
            lv_obj_set_size(p->empty_state_cont, LV_PCT(100), LV_PCT(100));
            lv_obj_set_pos(p->empty_state_cont, 0, 0);
            /* Opaque black backdrop so the bento grid does not bleed through
             * (BUG-1 fix: mirrors stale_overlay bg_color/bg_opa pattern). */
            lv_obj_set_style_bg_color(p->empty_state_cont, lv_color_hex(0x000000), 0);
            lv_obj_set_style_bg_opa(p->empty_state_cont, LV_OPA_COVER, 0);
            /* Must not consume bento-grid info-overlay taps on reconnect. */
            lv_obj_remove_flag(p->empty_state_cont, LV_OBJ_FLAG_CLICKABLE);
        }
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    theme_page_overlays(p);
#endif
}

/* Page indicator dots at the bottom */
static void create_page_indicator(lv_obj_t *parent, int count) {
    /* Idempotent on re-call: tear down any prior strip first so repeated
     * enable/disable cycles do not leak internal heap. Deleting indicator_cont
     * deletes its child dots in one call. */
    if (indicator_cont) {
        lv_obj_delete(indicator_cont);   /* deletes children dots too */
        indicator_cont = NULL;
        for (int i = 0; i < MAX_NINA_INSTANCES; i++) indicator_dots[i] = NULL;
    }

    if (count <= 1) return;

    indicator_cont = lv_obj_create(parent);
    lv_obj_remove_style_all(indicator_cont);
    lv_obj_set_size(indicator_cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    /* Square: 6 px off the bottom edge. Round: seated in the gap between the
     * exposure ring and the sub ring, which is where radial board 1 draws them.
     * SCREEN_ROUND is a compile-time 0 or 1, so one branch folds away. */
    if (SCREEN_ROUND) {
        lv_obj_align(indicator_cont, LV_ALIGN_CENTER, 0, ui_rim_radius() - 26);
    } else {
        lv_obj_align(indicator_cont, LV_ALIGN_BOTTOM_MID, 0, -6);
    }
    lv_obj_set_flex_flow(indicator_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(indicator_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(indicator_cont, 8, 0);

    /* Start hidden — summary page (PAGE_IDX_SUMMARY) is the default boot page */
    lv_obj_add_flag(indicator_cont, LV_OBJ_FLAG_HIDDEN);

    int gb = app_config_get()->color_brightness;

    for (int i = 0; i < count; i++) {
        indicator_dots[i] = lv_obj_create(indicator_cont);
        lv_obj_remove_style_all(indicator_dots[i]);
        lv_obj_set_size(indicator_dots[i], 10, 10);
        lv_obj_set_style_radius(indicator_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(indicator_dots[i], LV_OPA_COVER, 0);

        /* All dots start inactive (no NINA page selected) */
        uint32_t dot_color = app_config_apply_brightness(current_theme->label_color, gb);
        lv_obj_set_style_bg_color(indicator_dots[i], lv_color_hex(dot_color), 0);
    }
}

void nina_dashboard_set_page_change_cb(nina_page_change_cb_t cb) {
    page_change_cb = cb;
}

/* Any touch on the screen — sets flag to wake from screen sleep */
static void screen_press_cb(lv_event_t *e) {
    LV_UNUSED(e);
    screen_touch_wake = true;
}

/* Swipe left/right to change pages (cycles through NINA + sysinfo) */
static void gesture_event_cb(lv_event_t *e) {
    if (total_page_count <= 1) return;
    /* If the wait/loading overlay is visible, a swipe cancels the load and
     * returns to the prior page via the arbiter.  Return immediately so the
     * normal page-swipe computation does not also run. */
    if (nina_wait_overlay_visible()) {
        nina_wait_overlay_cancel();
        return;
    }
    if (thumbnail_overlay && !lv_obj_has_flag(thumbnail_overlay, LV_OBJ_FLAG_HIDDEN)) return;
    if (nina_graph_visible()) return;
    if (nina_info_overlay_visible()) return;

    /* On the Moon page, a deliberate drag-to-rotate must not also flip pages.
     * The Moon touch handlers only exist on the Moon instance, so
     * moon_drag_was_rotate() can only be true there. A clean quick flick
     * (little finger travel) leaves was_rotate false and still navigates. */
    if (active_page == PAGE_IDX_IMG_MOON && moon_drag_was_rotate()) {
        return;
    }

    /* Block screen-level swipe on settings page — sliders need horizontal drag.
     * Only the header widget on the settings page handles page-switch gestures. */
    if (active_page == SETTINGS_PAGE_IDX(page_count)) return;

    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
    int new_page = active_page;

    if (dir == LV_DIR_LEFT) {
        for (int step = 1; step < total_page_count; step++) {
            int candidate = (active_page + step) % total_page_count;
            if (candidate == SETTINGS_PAGE_IDX(page_count)) continue;
            /* Skip any page with no backing object: a disabled optional feature
             * page (AllSky/Spotify/image pages/JSON/HA/OctoPrint) or an unavailable
             * NINA slot. Index positions stay reserved either way. */
            if (!page_is_navigable(candidate)) continue;
            new_page = candidate;
            break;
        }
    } else if (dir == LV_DIR_RIGHT) {
        for (int step = 1; step < total_page_count; step++) {
            int candidate = (active_page - step + total_page_count) % total_page_count;
            if (candidate == SETTINGS_PAGE_IDX(page_count)) continue;
            if (!page_is_navigable(candidate)) continue;
            new_page = candidate;
            break;
        }
    } else {
        return;
    }

    /* Task 4.1: route USER nav through the arbiter. Commit immediately for
     * instant swipe feedback AND record a USER claim so the grace window
     * (nav_grace_s) protects this page from lower-priority sources until the
     * next resolve(). */
    nina_dashboard_show_page_animated(new_page, 0, 0);
    nav_arbiter_submit_user(new_page, esp_timer_get_time() / 1000);

    /* Swallow the rest of this press. LVGL raises one gesture per press, then
     * still delivers the release to whatever object sits under the finger,
     * which is now the DESTINATION page: on a capture layout that object is the
     * picture, whose short click cycles the view. Waiting for the release keeps
     * a swipe a swipe. The button and web navigation paths never come through
     * here, and a second swipe needs a new press anyway. */
    lv_indev_wait_release(lv_indev_active());
}

/* Target name: click to request thumbnail */
static void target_name_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_thumbnail_request();
}

/* RMS widget: click to open RMS graph overlay */
static void rms_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_graph_show(GRAPH_TYPE_RMS, active_page);
}

/* HFR widget: click to open HFR graph overlay */
static void hfr_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_graph_show(GRAPH_TYPE_HFR, active_page);
}

/* Exposure arc: click to open camera + weather info overlay */
static void exposure_arc_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_CAMERA, active_page);
}

/* Flip time box: click to open mount position info overlay */
static void flip_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_MOUNT, active_page);
}

/* Stars box: click to open image statistics info overlay. Bound directly on
 * the square STARS tile and, via nina_dashboard_bind_tap(NINA_TAP_STARS), on
 * any other layout's own stars tile on either family. */
static void stars_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_IMAGESTATS, active_page);
}

/* Sequence box: click to open sequence details info overlay */
static void sequence_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_SEQUENCE, active_page);
}

/* Filter label: click to open filter wheel info overlay */
static void filter_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_FILTER, active_page);
}

/* HFR box: long-press to open autofocus V-curve overlay */
static void autofocus_long_press_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_AUTOFOCUS, active_page);
}

/* Time remaining box: click to open session statistics overlay */
static void session_stats_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_show(INFO_OVERLAY_SESSION_STATS, active_page);
}

/* ── Alternate-layout seam (nina_layout_alt.h) ──
 * The overlay callbacks above are static to this file; the layout modules live
 * in their own translation units. These two functions are the entire surface
 * they reach nina_dashboard.c through. */

/* Per-instance view mode, RAM only: it survives a slot rebuild, resets to FULL
 * on boot and is never written to NVS. The effective mode is computed in
 * nina_dashboard_refresh_view() so a page with no picture yet shows its
 * readings composition on its own. */
static uint8_t s_view_mode[MAX_NINA_INSTANCES];

/* Page background tap: step to the next composition. A page with no picture has
 * nothing to cycle, so the tap does nothing there. */
static void view_cycle_click_cb(lv_event_t *e) {
    LV_UNUSED(e);
    int inst = abs_page_to_instance(active_page);
    if (inst < 0) return;
    if (!nina_layout_image_has_capture(inst)) return;
    s_view_mode[inst] = (uint8_t)((s_view_mode[inst] + 1) % 4);
    nina_dashboard_refresh_view(inst);
}

/* What that instance is actually showing: the stored mode once it holds a
 * picture, the readings-only page until then and again after the picture is
 * released on leave. */
static nina_view_mode_t effective_view_mode(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return NINA_VIEW_NUMBERS;
    return nina_layout_image_has_capture(instance)
         ? (nina_view_mode_t)s_view_mode[instance]
         : NINA_VIEW_NUMBERS;
}

void nina_dashboard_refresh_view(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return;
    dashboard_page_t *p = &pages[instance];
    if (!p->page || !nina_layout_uses_capture(p->layout)) return;
    nina_layout_alt_set_view(p, effective_view_mode(instance));
    /* The dot strip is part of the composition on a round board, so it has to
     * be re-decided whenever the mode moves, not only on a page change. */
    update_indicators();
}

void nina_layout_alt_set_view(dashboard_page_t *p, nina_view_mode_t mode) {
    if (!p || !p->page) return;

    /* The picture itself, at the one choke point every view change goes
     * through. NUMBERS draws it fully transparent; every other mode draws it
     * solid. It is NEVER hidden: cap_img is what carries the view-cycle tap and
     * the long-press preview, LVGL's input search skips a hidden object, and a
     * hidden picture would strand the page in NUMBERS with no way back. A
     * transparent image is still hit-testable. Only the round boards get this:
     * the square Image-forward page keeps its text over the picture in every
     * mode. Set-if-changed, because a local style write invalidates the object
     * and every invalidation on this panel is a full-frame redraw. */
    if (layout_uses_round_overlay(p->layout) && p->alt.cap_img) {
        lv_opa_t want = (mode == NINA_VIEW_NUMBERS) ? LV_OPA_TRANSP : LV_OPA_COVER;
        if (lv_obj_get_style_image_opa(p->alt.cap_img, 0) != want) {
            lv_obj_set_style_image_opa(p->alt.cap_img, want, 0);
        }
    }

#if CONFIG_NINA_FAMILY_ROUND
    /* The overlay next: the layout's own set_view reads what the overlay is
     * showing (its readings-only ring replaces the rim arc, for one). */
    if (layout_uses_round_overlay(p->layout)) nina_round_overlay_set_view(p, mode);
#endif
    switch (p->layout) {
        case 1: nina_layout_image_set_view(p, mode); break;
#if CONFIG_NINA_FAMILY_ROUND
        case 0: nina_layout_dashboard_round_set_view(p, mode); break;
        case 2: nina_layout_halo_set_view(p, mode); break;
        case 4: nina_layout_orbit_set_view(p, mode); break;
#elif CONFIG_NINA_FAMILY_LANDSCAPE
        case 0: nina_layout_dashboard_landscape_set_view(p, mode); break;
#endif
        case 5: nina_layout_rail_set_view(p, mode); break;
        case 7: nina_layout_rings_set_view(p, mode); break;
        default: break;
    }
}

void nina_dashboard_bind_tap(lv_obj_t *obj, nina_tap_target_t which) {
    if (!obj) return;
    if (which == NINA_TAP_VIEW_CYCLE) {
        /* SHORT_CLICKED, not CLICKED: the same object also carries the long
         * press that opens the full-screen picture, and LVGL raises CLICKED on
         * the release of a long press too. */
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(obj, view_cycle_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
        return;
    }
    if (which == NINA_TAP_CAPTURE_LONG) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(obj, target_name_click_cb, LV_EVENT_LONG_PRESSED, NULL);
        return;
    }
    if (which == NINA_TAP_HFR) {
        /* Same pair the square HFR box carries: short click opens the HFR
         * graph, long press opens the autofocus curve. */
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(obj, hfr_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_add_event_cb(obj, autofocus_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
        return;
    }
    lv_event_cb_t cb;
    switch (which) {
        case NINA_TAP_CAPTURE:  cb = target_name_click_cb;   break;
        case NINA_TAP_SEQUENCE: cb = sequence_click_cb;      break;
        case NINA_TAP_RMS:      cb = rms_click_cb;           break;
        case NINA_TAP_FLIP:     cb = flip_click_cb;          break;
        case NINA_TAP_SESSION:  cb = session_stats_click_cb; break;
        case NINA_TAP_FILTER:   cb = filter_click_cb;        break;
        case NINA_TAP_EXPOSURE: cb = exposure_arc_click_cb; break;
        case NINA_TAP_STARS:    cb = stars_click_cb;         break;
        case NINA_TAP_POWER:    cb = bottom_row_click_cb;    break;
        default:                return;
    }
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, NULL);
}

void nina_layout_alt_apply_theme(dashboard_page_t *p) {
    if (!p || !p->page) return;
    switch (p->layout) {
        case 1: nina_layout_image_apply_theme(p); break;
#if CONFIG_NINA_FAMILY_ROUND
        case 2: nina_layout_halo_apply_theme(p); break;
        case 4: nina_layout_orbit_apply_theme(p); break;
#endif
        case 5: nina_layout_rail_apply_theme(p); break;
        case 7: nina_layout_rings_apply_theme(p); break;
        case 8: nina_layout_ground_apply_theme(p); break;
        case 9: nina_layout_skywords_apply_theme(p); break;
        default: break;
    }
#if CONFIG_NINA_FAMILY_ROUND
    if (layout_uses_round_overlay(p->layout)) nina_round_overlay_apply_theme(p);
#endif
}

/* True iff NINA instance has a non-empty URL and is enabled in config */
static bool slot_is_available_cfg(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return false;
    const char *url = app_config_get_instance_url(instance);
    return (url[0] != '\0') && app_config_is_instance_enabled(instance);
}

/* ── Lazy optional-page lifecycle ──
 * The optional feature pages (AllSky, Spotify, Image Display, JSON, HA, OctoPrint)
 * are created on FIRST ENABLE, not at boot: a feature that is off costs no
 * PSRAM and no boot latency. Index positions stay reserved either way — the
 * nav pointer is NULL while the feature is off, and every consumer already
 * NULL-checks it, exactly like an unavailable NINA slot.
 *
 * Disable hides the tree and drops the nav pointer but does NOT destroy the
 * widgets: nina_idle_indicator holds raw child pointers into the AllSky and
 * Spotify pages with no removal API, and none of the page modules has a deinit
 * that would clear its own statics, so a delete would leave dangling pointers.
 * Re-enable reuses the existing tree.
 *
 * @param ops      Page ops (create + apply_theme are used here).
 * @param created  Storage for the created object; NULL until first enable.
 * @param nav      Navigation pointer; NULL whenever the feature is disabled.
 * @param page_idx Absolute page index, used to bail off a page being disabled.
 * @param enabled  Desired state.
 *
 * Caller must hold the LVGL display lock.
 */
static void optional_page_set_enabled(const page_ops_t *ops, lv_obj_t **created,
                                      lv_obj_t **nav, int page_idx, bool enabled) {
    /* The web server starts before create_nina_dashboard(), so an httpd worker
     * can reach this through a live config apply while main_cont is still NULL.
     * Without this guard the enable path would ops->create(NULL), which builds a
     * stray LVGL screen that create_nina_dashboard() then orphans when it clears
     * the *_created pointers. Boot reads the same config a moment later, so
     * dropping the call loses nothing. */
    if (!main_cont) return;
    if (enabled) {
        if (!*created) {
            *created = ops->create(main_cont);
            if (!*created) return;              /* create failed: stay disabled */
            lv_obj_add_flag(*created, LV_OBJ_FLAG_HIDDEN);
            /* Boot-created pages get themed by the apply_theme sweep at the end
             * of create_nina_dashboard(); a page created later needs it here. */
            if (ops->apply_theme) ops->apply_theme();
        }
        *nav = *created;
    } else {
        /* Currently viewing it: move to Summary before it leaves navigation. */
        if (active_page == page_idx && *nav) {
            nina_dashboard_show_page(PAGE_IDX_SUMMARY, total_page_count);
        }
        if (*created) lv_obj_add_flag(*created, LV_OBJ_FLAG_HIDDEN);
        *nav = NULL;
    }
}

/* Set up the dashboard with one page per NINA instance */
void create_nina_dashboard(lv_obj_t *parent, int instance_count) {
    app_config_t *cfg = app_config_get();
    current_theme = themes_get(cfg->theme_index);
    update_styles();

    scr_dashboard = parent;

    /* Clear stale idle indicator pointers before creating new pages */
    nina_idle_indicator_reset();

    /* Same reason as the idle-indicator reset above: this function builds a
     * fresh screen, so any object a previous build recorded is gone. Clearing
     * the lazy-creation records keeps "created == non-NULL means live object"
     * true; without it a re-entry would hand out a dangling pointer instead of
     * creating the page again. */
    allsky_page_created = NULL;
    allsky_obj = NULL;
    json_page_created = NULL;
    json_obj = NULL;
    ha_page_created = NULL;
    ha_obj = NULL;
    octoprint_page_created = NULL;
    octoprint_obj = NULL;
    adsb_page_created = NULL;
    adsb_obj = NULL;
    astro_page_created = NULL;
    astro_obj = NULL;
    spotify_page_created = NULL;
    spotify_obj = NULL;
    memset(img_created, 0, sizeof(img_created));
    memset(img_obj, 0, sizeof(img_obj));

    /* Reserved fixed NINA index band: the band is always MAX_NINA_INSTANCES wide.
     * Slot i always maps to instance i at absolute index NINA_PAGE_OFFSET + i.
     * page_count is the constant band width so SETTINGS_PAGE_IDX / SYSINFO_PAGE_IDX
     * never shift with the enabled count. There is NO floor to 1; a disabled or
     * URL-less instance simply has an unavailable (NULL) slot. */
    page_count = MAX_NINA_INSTANCES;        /* constant band width */
    nina_available_count = 0;
    for (int i = 0; i < MAX_NINA_INSTANCES; i++) {
        nina_slot_available[i] = slot_is_available_cfg(i);
        if (nina_slot_available[i]) nina_available_count++;
    }
    active_page = PAGE_IDX_SUMMARY;         /* Summary is the boot default */

    main_cont = lv_obj_create(scr_dashboard);
    lv_obj_remove_style_all(main_cont);
    lv_obj_set_size(main_cont, screen_w(), screen_h());
    lv_obj_set_style_bg_color(main_cont, lv_color_hex(current_theme->bg_main), 0);
    lv_obj_set_style_bg_opa(main_cont, LV_OPA_COVER, 0);
    /* Every page now carries its own round composition, so the universal page
     * parent keeps the historical 16 px pad on both families. Pages that want
     * the inscribed square ask ui_page_inset() for it; pages that want the whole
     * disc negate this pad the way the image page always has. */
    lv_obj_set_style_pad_all(main_cont, OUTER_PADDING, 0);
    /* Never a scroll host. A full-bleed page (image pages, Image-forward,
     * OctoPrint Immersive) negates that pad and overhangs the content box by
     * 16 px on the right and bottom; with the default SCROLLABLE flag a swipe
     * chains up here, drags the whole page by that overhang and the throw
     * settles at the limit, not at 0, so the page stays shifted after the
     * gesture (bench B10 on the 3.4C). Pages switch by HIDDEN + translate_x. */
    lv_obj_remove_flag(main_cont, LV_OBJ_FLAG_SCROLLABLE);

    /* Optional feature pages — created here ONLY if the feature is enabled in
     * config; otherwise on the first runtime enable (see
     * optional_page_set_enabled above). Ops are registered unconditionally and
     * BEFORE any create, so ops-based dispatch is live for every subsequent
     * reference to the page whether or not it exists yet. */

    /* AllSky page — PAGE_IDX_ALLSKY */
    page_registry_set_ops(PAGE_REF_ALLSKY, &s_allsky_page_ops);
    optional_page_set_enabled(&s_allsky_page_ops, &allsky_page_created,
                              &allsky_obj, PAGE_IDX_ALLSKY, cfg->allsky_enabled);

    /* JSON Display page — PAGE_IDX_JSON */
    page_registry_set_ops(PAGE_REF_JSON, &s_json_page_ops);
    optional_page_set_enabled(&s_json_page_ops, &json_page_created,
                              &json_obj, PAGE_IDX_JSON, cfg->json_enabled);

    /* Home Assistant page — PAGE_IDX_HA */
    page_registry_set_ops(PAGE_REF_HA, &s_ha_page_ops);
    optional_page_set_enabled(&s_ha_page_ops, &ha_page_created,
                              &ha_obj, PAGE_IDX_HA, cfg->ha_enabled);

    /* OctoPrint 3D Printer page — PAGE_IDX_OCTOPRINT */
    page_registry_set_ops(PAGE_REF_OCTOPRINT, &s_octoprint_page_ops);
    optional_page_set_enabled(&s_octoprint_page_ops, &octoprint_page_created,
                              &octoprint_obj, PAGE_IDX_OCTOPRINT, cfg->octoprint_enabled);

    /* ADS-B page — PAGE_IDX_ADSB */
    page_registry_set_ops(PAGE_REF_ADSB, nina_adsb_page_ops());
    optional_page_set_enabled(nina_adsb_page_ops(), &adsb_page_created,
                              &adsb_obj, PAGE_IDX_ADSB, cfg->flights_enabled);

    /* Tonight page — PAGE_IDX_ASTRO */
    page_registry_set_ops(PAGE_REF_ASTRO, nina_tonight_page_ops());
    optional_page_set_enabled(nina_tonight_page_ops(), &astro_page_created,
                              &astro_obj, PAGE_IDX_ASTRO, cfg->astro_enabled);

    /* Spotify page — PAGE_IDX_SPOTIFY */
    page_registry_set_ops(PAGE_REF_SPOTIFY, &s_spotify_page_ops);
    optional_page_set_enabled(&s_spotify_page_ops, &spotify_page_created,
                              &spotify_obj, PAGE_IDX_SPOTIFY, cfg->spotify_enabled);

    /* Clock page — PAGE_IDX_CLOCK, always present, hidden initially. */
    page_registry_set_ops(PAGE_REF_CLOCK, &s_clock_page_ops);
    clock_obj = s_clock_page_ops.create(main_cont);
    lv_obj_add_flag(clock_obj, LV_OBJ_FLAG_HIDDEN);

    /* Image pages — PAGE_IDX_IMG_GOES..PAGE_IDX_IMG_CLOUDS. One ops table per
     * instance, registered under its own frozen id; created only if enabled. */
    for (int s = 0; s < IMG_SRC_COUNT; s++) {
        page_registry_set_ops(s_img_ref[s], s_img_ops[s]);
        optional_page_set_enabled(s_img_ops[s], &img_created[s], &img_obj[s],
                                  PAGE_IDX_IMG_GOES + s,
                                  image_page_config_enabled(cfg, (image_src_t)s));
    }

    /* Summary page — PAGE_IDX_SUMMARY, visible by default */
    page_registry_set_ops(PAGE_REF_SUMMARY, &s_summary_page_ops);
    summary_obj = s_summary_page_ops.create(main_cont);

    /* NINA instance pages — absolute index NINA_PAGE_OFFSET + i, hidden initially.
     * Slot i maps to instance i (fixed identity). Index positions are reserved,
     * but the LVGL page object is created ONLY for an available slot; an
     * unavailable slot is left NULL so the internal-heap footprint stays
     * proportional to enabled instances. The arc timer is created only when the
     * page exists. */
    for (int i = 0; i < MAX_NINA_INSTANCES; i++) {
        if (!nina_slot_available[i]) {
            pages[i].page = NULL;
            pages[i].arc_timer = NULL;
            continue;
        }
        create_dashboard_page(&pages[i], main_cont, i);
        lv_obj_add_flag(pages[i].page, LV_OBJ_FLAG_HIDDEN);
        pages[i].arc_timer = lv_timer_create(arc_interp_timer_cb, ARC_TIMER_MS, &pages[i]);
        /* Runs only while the page is visible; show_page_at() resumes it. */
        if (active_page != NINA_PAGE_OFFSET + i) lv_timer_pause(pages[i].arc_timer);
    }

    /* Settings page — lazy-loaded on demand (SETTINGS_PAGE_IDX).
     * NOT created at boot to save internal heap for OTA task. */
    settings_obj = NULL;

    /* System info page — always last (SYSINFO_PAGE_IDX), hidden initially */
    page_registry_set_ops(PAGE_REF_SYSINFO, &s_sysinfo_page_ops);
    sysinfo_obj = s_sysinfo_page_ops.create(main_cont);
    lv_obj_add_flag(sysinfo_obj, LV_OBJ_FLAG_HIDDEN);
    total_page_count = page_count + EXTRA_PAGES;  /* allsky + spotify + clock + 6 image pages + json + ha + octoprint + adsb + summary + NINA pages + settings + sysinfo */

    /* Page indicator dots — one dot per available NINA slot (not allsky, spotify, summary, settings, or sysinfo) */
    create_page_indicator(scr_dashboard, nina_available_count);

    /* Always enable swipe gestures */
    lv_obj_add_event_cb(scr_dashboard, gesture_event_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(scr_dashboard, screen_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_clear_flag(scr_dashboard, LV_OBJ_FLAG_GESTURE_BUBBLE);

    // Graph overlay (on top of pages, below thumbnail)
    nina_graph_overlay_create(scr_dashboard);

    // Info overlay (on top of pages, below thumbnail)
    nina_info_overlay_create(scr_dashboard);

    // Thumbnail overlay (on top of pages)
    nina_thumbnail_create(scr_dashboard);

    // OTA update prompt overlay (on top of everything)
    nina_ota_prompt_create(scr_dashboard);

    // Generic wait/loading overlay (created last so it sits on top)
    nina_wait_overlay_create(scr_dashboard);

    // Make header box clickable on available pages to open thumbnail
    for (int i = 0; i < MAX_NINA_INSTANCES; i++) {
        if (pages[i].page && pages[i].header_box) {
            lv_obj_add_flag(pages[i].header_box, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(pages[i].header_box, target_name_click_cb, LV_EVENT_CLICKED, NULL);
        }
    }

    /* One layout-cycle timer for every instance page, created once: an LVGL
     * timer is not tied to any object, so a re-entry keeps the first one. */
    if (!s_cycle_timer) s_cycle_timer = lv_timer_create(layout_cycle_tick_cb, 1000, NULL);

    nina_dashboard_apply_theme(cfg->theme_index);
}

bool nina_dashboard_slot_available(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return false;
    return nina_slot_available[instance];
}

void nina_dashboard_rebuild_slot(int instance) {
    if (instance < 0 || instance >= MAX_NINA_INSTANCES) return;
    bool want = slot_is_available_cfg(instance);
    bool have = nina_slot_available[instance];
    /* Layout change on the page being shown: rebuild in place and fade the new
     * layout in, with no detour through the Summary page. */
    bool swap_in_place = false;
    /* Layout swap on a slot that stays available: the dot count and the
     * Summary card set do not change. */
    bool layout_swap = false;

    /* A nina_layout change keeps the slot available but replaces the whole
     * widget tree, so it has to tear down and rebuild rather than no-op.
     * Recurse once through the destroy path, then fall through to create. */
    if (want && have) {
        const uint8_t old_layout = pages[instance].layout;
        uint8_t want_layout = layout_for_instance(instance);
        if (want_layout == old_layout) return;   /* nothing to do */
        have = false;
        layout_swap = true;
        swap_in_place = (active_page == NINA_PAGE_OFFSET + instance);
        /* Keep the retained picture when the new layout can show the same
         * buffer, so it appears at once. The store owns only the buffer and its
         * descriptor, no widget pointer, and the new tree reattaches it inside
         * create_dashboard_page() (nina_layout_image_reattach_capture()). */
        if (nina_layout_uses_capture(old_layout) &&
            !nina_layout_capture_same(old_layout, want_layout)) {
            nina_layout_image_release_capture(instance);
        }
        if (pages[instance].arc_timer) {
            lv_timer_delete(pages[instance].arc_timer);
            pages[instance].arc_timer = NULL;
        }
        if (pages[instance].page) {
            lv_obj_delete(pages[instance].page);
            pages[instance].page = NULL;
        }
        /* Mirror the destroy branch: the create path below re-increments. */
        nina_slot_available[instance] = false;
        if (nina_available_count > 0) nina_available_count--;
    } else if (want == have) {
        return;                               /* nothing to do */
    }

    if (want && !have) {
        /* Create the slot's page + arc timer. The fresh widgets carry creation
         * defaults, so force the next poll to repaint the offline layout. */
        nina_dashboard_invalidate_disconnect_gate(instance);
        create_dashboard_page(&pages[instance], main_cont, instance);
        pages[instance].arc_timer =
            lv_timer_create(arc_interp_timer_cb, ARC_TIMER_MS, &pages[instance]);
        if (swap_in_place) {
            /* Same frame as the old tree's delete, so nothing else is ever
             * drawn in between: the new layout fades in from black. */
            lv_obj_set_style_opa(pages[instance].page, LV_OPA_TRANSP, 0);
            lv_timer_ready(pages[instance].arc_timer);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_exec_cb(&a, fade_anim_cb);
            lv_anim_set_var(&a, pages[instance].page);
            lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
            lv_anim_set_duration(&a, 300);
            lv_anim_start(&a);
        } else {
            lv_obj_add_flag(pages[instance].page, LV_OBJ_FLAG_HIDDEN);
            /* Runs only while the page is visible; show_page_at() resumes it. */
            if (active_page != NINA_PAGE_OFFSET + instance)
                lv_timer_pause(pages[instance].arc_timer);
        }
        if (pages[instance].header_box) {
            lv_obj_add_flag(pages[instance].header_box, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(pages[instance].header_box,
                                target_name_click_cb, LV_EVENT_CLICKED, NULL);
        }
        nina_slot_available[instance] = true;
        nina_available_count++;
        apply_theme_to_page(&pages[instance]);
    } else {
        /* Destroy the slot's page + arc timer */
        if (nina_layout_uses_capture(pages[instance].layout)) {
            nina_layout_image_release_capture(instance);
        }
        if (active_page == NINA_PAGE_OFFSET + instance) {
            /* Pre-move off the dying page; the arbiter re-resolves next tick. */
            nina_dashboard_show_page(PAGE_IDX_SUMMARY, total_page_count);
        }
        if (pages[instance].arc_timer) {
            lv_timer_delete(pages[instance].arc_timer);
            pages[instance].arc_timer = NULL;
        }
        if (pages[instance].page) {
            lv_obj_delete(pages[instance].page);
            pages[instance].page = NULL;
        }
        nina_slot_available[instance] = false;
        if (nina_available_count > 0) nina_available_count--;
    }

    /* page_count (band width) and total_page_count are CONSTANT under the
     * reserved band, so SETTINGS/SYSINFO indices do not move. Only the dot
     * strip (sized to the available count) and the summary need a refresh.
     * A layout swap changes neither, only whether the dots show. */
    if (!layout_swap) {
        create_page_indicator(scr_dashboard, nina_available_count);  /* rebuilds dots */
        summary_page_rebuild();                                      /* Task 1.3c */
    }
    update_indicators();
}

void nina_dashboard_show_page(int page_index, int instance_count) {
    if (page_index < 0 || page_index >= total_page_count) return;
    /* Reject navigation to a page with no backing object: a disabled optional
     * feature page or an unavailable NINA slot. */
    if (!page_is_navigable(page_index)) return;
    if (page_index == active_page) return;

    hide_page_at(active_page);
    active_page = page_index;
    show_page_at(active_page);

    update_indicators();

    if (page_change_cb) {
        page_change_cb(active_page);
    }
}

int nina_dashboard_get_active_page(void) {
    return active_page;
}

bool nina_dashboard_is_allsky_page(void) {
    return allsky_obj != NULL && active_page == PAGE_IDX_ALLSKY;
}

void nina_dashboard_set_allsky_enabled(bool enabled) {
    optional_page_set_enabled(&s_allsky_page_ops, &allsky_page_created,
                              &allsky_obj, PAGE_IDX_ALLSKY, enabled);
}

bool nina_dashboard_is_json_page(void) {
    return json_obj != NULL && active_page == PAGE_IDX_JSON;
}

void nina_dashboard_set_json_enabled(bool enabled) {
    optional_page_set_enabled(&s_json_page_ops, &json_page_created,
                              &json_obj, PAGE_IDX_JSON, enabled);
}

bool nina_dashboard_is_ha_page(void) {
    return ha_obj != NULL && active_page == PAGE_IDX_HA;
}

void nina_dashboard_set_ha_enabled(bool enabled) {
    optional_page_set_enabled(&s_ha_page_ops, &ha_page_created,
                              &ha_obj, PAGE_IDX_HA, enabled);
}

bool nina_dashboard_is_octoprint_page(void) {
    return octoprint_obj != NULL && active_page == PAGE_IDX_OCTOPRINT;
}

void nina_dashboard_set_octoprint_enabled(bool enabled) {
    optional_page_set_enabled(&s_octoprint_page_ops, &octoprint_page_created,
                              &octoprint_obj, PAGE_IDX_OCTOPRINT, enabled);
}

bool nina_dashboard_is_adsb_page(void) {
    return active_page == PAGE_IDX_ADSB && get_page_obj(PAGE_IDX_ADSB) != NULL;
}

void nina_dashboard_set_astro_enabled(bool enabled) {
    optional_page_set_enabled(nina_tonight_page_ops(), &astro_page_created,
                              &astro_obj, PAGE_IDX_ASTRO, enabled);
}

void nina_dashboard_set_adsb_enabled(bool enabled) {
    optional_page_set_enabled(nina_adsb_page_ops(), &adsb_page_created,
                              &adsb_obj, PAGE_IDX_ADSB, enabled);
}

bool nina_dashboard_is_spotify_page(void) {
    return spotify_obj != NULL && active_page == PAGE_IDX_SPOTIFY;
}

void nina_dashboard_set_spotify_enabled(bool enabled) {
    optional_page_set_enabled(&s_spotify_page_ops, &spotify_page_created,
                              &spotify_obj, PAGE_IDX_SPOTIFY, enabled);
}

void nina_dashboard_set_image_page_enabled(int src, bool enabled) {
    if (src < 0 || src >= IMG_SRC_COUNT) return;
    optional_page_set_enabled(s_img_ops[src], &img_created[src], &img_obj[src],
                              PAGE_IDX_IMG_GOES + src, enabled);
}

bool nina_dashboard_is_clock_page(void) {
    return active_page == PAGE_IDX_CLOCK;
}

bool nina_dashboard_is_settings_page(void) {
    return active_page == SETTINGS_PAGE_IDX(page_count);
}

bool nina_dashboard_is_sysinfo_page(void) {
    return active_page == SYSINFO_PAGE_IDX(page_count);
}

bool nina_dashboard_is_summary_page(void) {
    return active_page == PAGE_IDX_SUMMARY;
}

int nina_dashboard_get_total_page_count(void) {
    return total_page_count;
}

/* Pure-offset inverse of instance_to_page. Input is an ABSOLUTE page index.
 * Availability is a SEPARATE query (nina_slot_available[]); this maps the index
 * even for an unavailable slot so callers can map then test availability. */
int nina_dashboard_page_to_instance(int abs_page_idx) {
    int inst = abs_page_idx - NINA_PAGE_OFFSET;
    if (inst < 0 || inst >= MAX_NINA_INSTANCES) return -1;
    return inst;
}

/* True when this rig may notify you right now: always when notifications are
 * for every online rig, else only while its page or the Summary is on screen. */
bool nina_dashboard_instance_notifies(int instance) {
    if (app_config_get()->nina_notify_scope == 0) return true;
    return active_page == PAGE_IDX_SUMMARY ||
           nina_dashboard_page_to_instance(active_page) == instance;
}

/* Pure-offset inverse of page_to_instance. Returns the ABSOLUTE page index for
 * an instance, or -1 only for an out-of-range instance index. */
int nina_dashboard_instance_to_page(int instance_idx) {
    if (instance_idx < 0 || instance_idx >= MAX_NINA_INSTANCES) return -1;
    return NINA_PAGE_OFFSET + instance_idx;
}

static int next_page_index = -1;
static int slide_old_page_idx = -1;

static void fade_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void slide_x_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_x((lv_obj_t *)obj, v, 0);
}

/* A touch this recent restarts the dwell of the layout on screen. */
#define LAYOUT_CYCLE_TOUCH_MS 1500

/* 1 s layout-cycle tick, LVGL lock held. Counts only while a NINA instance page
 * is the page on screen with no page transition and no modal surface open, so
 * the dwell pauses off screen and resumes with the time it had left. */
static void layout_cycle_tick_cb(lv_timer_t *t) {
    LV_UNUSED(t);
    int inst = abs_page_to_instance(active_page);
    if (inst < 0 || !nina_slot_available[inst] || !pages[inst].page) return;
    /* Never rebuild a page an in-flight transition is still animating. */
    if (next_page_index >= 0 || slide_old_page_idx >= 0) return;
    if (nina_wait_overlay_visible()) return;
    if (thumbnail_overlay && !lv_obj_has_flag(thumbnail_overlay, LV_OBJ_FLAG_HIDDEN)) return;
    if (nina_graph_visible()) return;
    if (nina_info_overlay_visible()) return;
    if (nina_ota_prompt_visible()) return;

    const app_config_t *cfg = app_config_get();
    if (!cfg) return;
    uint8_t d[NINA_LAYOUT_LIST_MAX];
    int n = layout_cycle_drawable(cfg, inst, d);
    if (n < 2) return;

    if (lv_display_get_inactive_time(NULL) < LAYOUT_CYCLE_TOUCH_MS) {
        s_cycle_elapsed_s[inst] = 0;
        return;
    }
    uint16_t dwell = cfg->nina_layout_cycle_s[inst];
    if (dwell < 15) dwell = 15;
    if (++s_cycle_elapsed_s[inst] < dwell) return;

    s_cycle_elapsed_s[inst] = 0;
    s_cycle_pos[inst] = (uint8_t)((s_cycle_pos[inst] + 1) % n);
    nina_dashboard_rebuild_slot(inst);   /* rebuilds in place with a fade */
}

static void update_indicators(void)
{
    if (!indicator_cont) return;

    int gb = app_config_get()->color_brightness;
    /* Dots are created one per AVAILABLE NINA slot (nina_available_count). Walk
     * the fixed-identity slots and map each created dot to its instance. */
    int dot = 0;
    for (int inst = 0; inst < MAX_NINA_INSTANCES; inst++) {
        if (!nina_slot_available[inst]) continue;
        if (indicator_dots[dot]) {
            uint32_t dot_color = (active_page == NINA_PAGE_OFFSET + inst)
                ? app_config_apply_brightness(current_theme->text_color, gb)
                : app_config_apply_brightness(current_theme->label_color, gb);
            lv_obj_set_style_bg_color(indicator_dots[dot], lv_color_hex(dot_color), 0);
        }
        dot++;
    }
    /* The dots live where a picture board puts its readings stack, so they can
     * only show when nothing is drawn over that band.
     *
     * Square: unchanged. The bento Dashboard (0) shows them, Image-forward (1)
     * hides them, and layout_uses_round_overlay() is false on that family, so
     * neither goes near the branch below.
     *
     * Round: the Dashboard shows them ONLY in the readings-only view, where the
     * stack is gone. Halo and Orbit fill that band with their own readings in
     * every view, so they never show them. */
    int inst_now = abs_page_to_instance(active_page);
    bool show = false;
    if (inst_now >= 0) {
        const uint8_t lay = pages[inst_now].layout;
        if (!layout_uses_round_overlay(lay)) {
            show = (lay == 0);
        } else if (lay == 0) {
            show = (effective_view_mode(inst_now) == NINA_VIEW_NUMBERS);
        }
    }
    if (show) lv_obj_clear_flag(indicator_cont, LV_OBJ_FLAG_HIDDEN);
    else      lv_obj_add_flag(indicator_cont, LV_OBJ_FLAG_HIDDEN);
}

static void fade_out_ready_cb(lv_anim_t * a)
{
    /* Hide the old page (which just finished fading out) */
    hide_page_at(active_page);

    /* Ensure opacity is reset for the old page so it's ready for next time */
    lv_obj_t *old_obj = get_page_obj(active_page);
    if (old_obj) lv_obj_set_style_opa(old_obj, LV_OPA_COVER, 0);

    /* Switch to the new page */
    if (next_page_index >= 0) {
        active_page = next_page_index;
        next_page_index = -1;
    }

    /* Update indicators for the new page */
    update_indicators();

    if (page_change_cb) page_change_cb(active_page);

    /* Fade-in the new page */
    lv_obj_t *new_obj = get_page_obj(active_page);
    if (new_obj) {
        lv_obj_set_style_opa(new_obj, LV_OPA_TRANSP, 0);
        show_page_at(active_page);

        lv_anim_t a_in;
        lv_anim_init(&a_in);
        lv_anim_set_exec_cb(&a_in, fade_anim_cb);
        lv_anim_set_var(&a_in, new_obj);
        lv_anim_set_values(&a_in, LV_OPA_TRANSP, LV_OPA_COVER);
        lv_anim_set_duration(&a_in, 500); /* 500ms fade in */
        lv_anim_start(&a_in);
    }
}

static void slide_new_ready_cb(lv_anim_t *a)
{
    /* New page has arrived at x=0 — clean up the old page.
     * Route through hide_page_at() (not a bare HIDDEN flag) so the leaving
     * page's on-hide hook runs on this path too: without it the slide
     * transition left the clock/summary/arc interpolation timers running on an
     * off-screen page, and left the Settings modal alive with the arbiter
     * frozen. */
    if (slide_old_page_idx >= 0) {
        /* Reset the transform BEFORE hiding: hide_page_at() destroys the
         * Settings page object, so touching old_obj afterwards would be a
         * use-after-free. */
        lv_obj_t *old_obj = get_page_obj(slide_old_page_idx);
        if (old_obj) {
            lv_obj_set_style_translate_x(old_obj, 0, 0);
        }
        hide_page_at(slide_old_page_idx);
        slide_old_page_idx = -1;
    }

    /* Ensure new page transform is fully reset */
    lv_obj_t *new_obj = (lv_obj_t *)a->var;
    if (new_obj) {
        lv_obj_set_style_translate_x(new_obj, 0, 0);
    }

    update_indicators();

    if (page_change_cb) page_change_cb(active_page);
}

void nina_dashboard_show_page_animated(int page_index, int instance_count, int effect)
{
    if (page_index < 0 || page_index >= total_page_count) return;
    /* Reject navigation to a page with no backing object (same condition as
     * nina_dashboard_show_page above). */
    if (!page_is_navigable(page_index)) return;
    if (page_index == active_page) return;

    lv_obj_t *old_obj = get_page_obj(active_page);
    lv_obj_t *upcoming_obj = get_page_obj(page_index);

    /* Cancel any in-progress animations on both pages to prevent stacking */
    if (old_obj) lv_anim_delete(old_obj, NULL);
    if (upcoming_obj) lv_anim_delete(upcoming_obj, NULL);

    /* Also cancel animation on a previously sliding-out page if still in flight */
    if (slide_old_page_idx >= 0 && slide_old_page_idx != active_page) {
        lv_obj_t *prev_old = get_page_obj(slide_old_page_idx);
        if (prev_old) {
            lv_anim_delete(prev_old, NULL);
            lv_obj_set_style_translate_x(prev_old, 0, 0);
        }
        /* Via hide_page_at() so the interrupted page's on-hide hook still runs
         * (pauses its timers). Must follow the transform reset: hide_page_at()
         * can destroy the object (Settings). */
        hide_page_at(slide_old_page_idx);
        slide_old_page_idx = -1;
    }

    /* Reset opacity/translate on both objects in case a prior animation was interrupted */
    if (old_obj) {
        lv_obj_set_style_opa(old_obj, LV_OPA_COVER, 0);
        lv_obj_set_style_translate_x(old_obj, 0, 0);
    }
    if (upcoming_obj) {
        lv_obj_set_style_opa(upcoming_obj, LV_OPA_COVER, 0);
        lv_obj_set_style_translate_x(upcoming_obj, 0, 0);
    }

    if (effect == 1 && old_obj) {
        /* Fade-out: start opaque, animate to transparent */
        next_page_index = page_index;

        /* Ensure opacity is correct before starting */
        lv_obj_set_style_opa(old_obj, LV_OPA_COVER, 0);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_exec_cb(&a, fade_anim_cb);
        lv_anim_set_var(&a, old_obj);
        lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
        lv_anim_set_duration(&a, 500); /* 500ms fade out */
        lv_anim_set_ready_cb(&a, fade_out_ready_cb);
        lv_anim_start(&a);
    } else if ((effect == 2 || effect == 3) && old_obj) {
        /* Slide left (2) or slide right (3) */
        int slide_dist = screen_w();
        /* effect 2 = slide-left: old goes left, new enters from right
         * effect 3 = slide-right: old goes right, new enters from left */
        int old_end_x   = (effect == 2) ? -slide_dist : slide_dist;
        int new_start_x = (effect == 2) ? slide_dist  : -slide_dist;

        lv_obj_t *new_obj = get_page_obj(page_index);
        if (!new_obj) {
            /* Fallback to instant if page doesn't exist */
            goto instant;
        }

        slide_old_page_idx = active_page;
        active_page = page_index;

        /* Position new page off-screen BEFORE showing it (avoids flash) */
        lv_obj_set_style_translate_x(new_obj, new_start_x, 0);
        show_page_at(page_index);

        /* Animate old page out */
        lv_anim_t a_old;
        lv_anim_init(&a_old);
        lv_anim_set_var(&a_old, old_obj);
        lv_anim_set_exec_cb(&a_old, slide_x_anim_cb);
        lv_anim_set_values(&a_old, 0, old_end_x);
        lv_anim_set_duration(&a_old, 500);
        lv_anim_set_path_cb(&a_old, lv_anim_path_ease_in_out);
        lv_anim_start(&a_old);

        /* Animate new page in */
        lv_anim_t a_new;
        lv_anim_init(&a_new);
        lv_anim_set_var(&a_new, new_obj);
        lv_anim_set_exec_cb(&a_new, slide_x_anim_cb);
        lv_anim_set_values(&a_new, new_start_x, 0);
        lv_anim_set_duration(&a_new, 500);
        lv_anim_set_path_cb(&a_new, lv_anim_path_ease_in_out);
        lv_anim_set_ready_cb(&a_new, slide_new_ready_cb);
        lv_anim_start(&a_new);
    } else {
instant:
        /* Instant switch */
        hide_page_at(active_page);
        active_page = page_index;
        show_page_at(active_page);

        /* Ensure opacity and translate are reset if we switched back from a halfway animation */
        lv_obj_t *new_obj = get_page_obj(active_page);
        if (new_obj) {
             lv_obj_set_style_opa(new_obj, LV_OPA_COVER, 0);
             lv_obj_set_style_translate_x(new_obj, 0, 0);
        }

        update_indicators();

        if (page_change_cb) page_change_cb(active_page);
    }
}
