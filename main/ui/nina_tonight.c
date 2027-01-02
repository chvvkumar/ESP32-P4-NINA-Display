/* nina_tonight.c - see nina_tonight.h. The page itself: its root object, the
 * 1 s timer, the status and message choice and the view model. What is drawn
 * under the root belongs to the layout chosen by astro_layout (tonight_layout.h). */

#include "nina_tonight.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_config.h"
#include "astro_client.h"
#include "esp_heap_caps.h"
#include "moon_ephemeris.h"
#include "moon_night.h"
#include "screen_geom.h"
#include "tonight_layout.h"
#include "tonight_view.h"
#include "ui_helpers.h"
#include "ui_round.h"

#define REFRESH_MS      1000
#define MAIN_PAD        16          /* main_cont's own padding (OUTER_PADDING) */

#define CLOCK_VALID_UTC 1704067200  /* 2024-01-01; earlier means time not set */

/* The view model and the night's Moon, each over 1 KB: one PSRAM block. */
typedef struct {
    tonight_view_t view;
    moon_night_t   moon;
} tonight_model_t;

static lv_obj_t   *s_root;
static int         s_root_w;
static const tonight_layout_ops_t *s_lay;   /* NULL when the layout failed to build */
static lv_timer_t *s_timer;
static astro_forecast_t *s_fc;      /* PSRAM, owned by the page */
static tonight_model_t  *s_model;   /* PSRAM, owned by the page */
static uint32_t    s_shown_gen;
static time_t      s_shown_minute;

/* A graph asked for over the web, held until the page is on screen with a
 * night to draw it over. The navigation that brings the page up is applied
 * later by the data task, so the request cannot be served at once.
 * ponytail: dropped after PENDING_MS so a request whose navigation never
 * happened does not pop up on a later visit; raise it if navigation is slow. */
#define PENDING_MS      10000
static int         s_pending = -1;  /* metric, or -1 for none */
static uint32_t    s_pending_tick;

/* Raw colour -> screen colour: night red, then the brightness setting. */
lv_color_t nina_tonight_color(uint32_t rgb)
{
    if (theme_is_red_night(current_theme)) {
        rgb = theme_red_luma(rgb);
    }
    return lv_color_hex(app_config_apply_brightness(rgb, app_config_get()->color_brightness));
}

void tonight_limits_from_config(const app_config_t *cfg, tonight_limits_t *out)
{
    out->cloud_good    = (float)cfg->astro_lim_cloud_good;
    out->cloud_fair    = (float)cfg->astro_lim_cloud_fair;
    out->seeing_good   = (float)cfg->astro_lim_seeing_good / 10.0f;
    out->seeing_fair   = (float)cfg->astro_lim_seeing_fair / 10.0f;
    out->transp_good   = (float)cfg->astro_lim_transp_good;
    out->transp_fair   = (float)cfg->astro_lim_transp_fair;
    out->wind_good_mph = (float)cfg->astro_lim_wind_good;
    out->wind_fair_mph = (float)cfg->astro_lim_wind_fair;
}

static lv_obj_t *plain_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static const tonight_layout_ops_t *layout_for(uint8_t layout)
{
    return layout == 1 ? tonight_layout_new() : tonight_layout_classic();
}

/* Automatic downloads stopped for low credits, with nothing downloaded yet. */
static bool is_paused(const astro_status_t *st)
{
    return st->guard == ASTRO_GUARD_STOPPED && !st->have_data && !st->demo;
}

/* Nothing to refresh without a key or a location. */
bool nina_tonight_can_refresh(const astro_status_t *st)
{
    const bool paused = is_paused(st);
    return !st->demo &&
           (st->have_data || st->state == ASTRO_STATE_OK || st->state >= ASTRO_STATE_NO_COVERAGE ||
            (paused && st->state != ASTRO_STATE_NO_KEY && st->state != ASTRO_STATE_NO_LOCATION));
}

static const char *message_for(astro_state_t state)
{
    switch (state) {
    case ASTRO_STATE_NO_KEY:
        return "Add your Astrospheric API key\nin the web settings, under\nPages > Astrospheric.";
    case ASTRO_STATE_NO_LOCATION:
        return "Set your location in the web settings,\nunder Device > System.";
    case ASTRO_STATE_NO_COVERAGE:
        return "Astrospheric has no forecast\nfor this location.";
    case ASTRO_STATE_REFUSED:
#if CONFIG_NINA_FAMILY_LANDSCAPE
        return "Astrospheric refused the request.\nCheck the API key and your remaining monthly credits.";
#else
        return "Astrospheric refused the request.\nCheck the API key and your\nremaining monthly credits.";
#endif
    case ASTRO_STATE_ERROR:
        return "Could not get the forecast.\nTrying again later.";
    default:
        return "Getting the forecast...";
    }
}

/* The view model every layout receives, and the night's Moon, computed once
 * here and shared with the graph screen. Needs the clock set (local times). */
static void build_model(const astro_status_t *st, const astro_night_t *n, const astro_dew_t *dew,
                        uint32_t now)
{
    const app_config_t *cfg = app_config_get();
    const uint32_t mid = s_fc->hours[n->night_start].utc + (uint32_t)n->night_count * 1800u;
    moon_night_compute(mid, st->lat, st->lon, tonight_dark_deg(n), &s_model->moon);

    moon_state_t phase;
    moon_compute((time_t)mid, (double)st->lat, (double)st->lon, &phase);

    const tonight_units_t units = {
        .metric    = cfg->weather_units != 0,
        .clock_24h = cfg->weather_time_format == 1,
        .compact   = SCREEN_ROUND,
    };
    tonight_limits_t lim;
    tonight_limits_from_config(cfg, &lim);
    tonight_view_build(s_fc, n, dew, phase.illum * 100.0f, &s_model->moon, &units, &lim, now,
                       &s_model->view);
}

static void render(void)
{
    astro_status_t st;
    if (!s_root || !s_lay || !astro_client_get(&st, s_fc)) {
        return;                             /* busy: the next tick retries */
    }
    const time_t now = time(NULL);
    s_shown_gen = st.generation;
    s_shown_minute = now / 60;

    if (!st.have_data) {
        if (is_paused(&st) && !st.busy && st.state == ASTRO_STATE_LOADING) {
            s_lay->show_message("Automatic downloads are paused: credits are low.\nPress refresh to download anyway.", &st);
            return;
        }
        s_lay->show_message(message_for(st.busy ? ASTRO_STATE_LOADING : st.state), &st);
        return;
    }
    if (now < CLOCK_VALID_UTC) {
        s_lay->show_message("Waiting for the clock to be set...", &st);
        return;
    }
    astro_night_t n;
    astro_analyze_night(s_fc, st.lat, st.lon, (uint32_t)now, &n);
    if (n.verdict == ASTRO_VERDICT_NO_DATA) {
        s_lay->show_message("No dark hours in the forecast.", &st);
        return;
    }
    astro_dew_t dew;
    astro_analyze_dew(s_fc, n.night_start, n.night_count, &dew);
    build_model(&st, &n, &dew, (uint32_t)now);
    s_lay->update(&s_model->view, s_fc, &n, &dew, &s_model->moon, &st, (uint32_t)now);
}

/* Serve the pending graph request once a night is drawn; retried every tick
 * until it opens or expires. */
static void apply_pending(void)
{
    if (s_pending < 0 || !s_lay || !astro_page_active) {
        return;
    }
    if (lv_tick_elaps(s_pending_tick) > PENDING_MS) {
        s_pending = -1;
        return;
    }
    s_lay->open_graph((tonight_metric_t)s_pending);
    if (s_lay->graph_visible()) {
        s_pending = -1;
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    astro_status_t st;
    if (astro_client_get(&st, NULL) &&
        (st.generation != s_shown_gen || time(NULL) / 60 != s_shown_minute)) {
        render();
    }
    apply_pending();
}

static lv_obj_t *tonight_create(lv_obj_t *parent)
{
    if (!s_fc) {
        s_fc = heap_caps_calloc(1, sizeof(*s_fc), MALLOC_CAP_SPIRAM);
        if (!s_fc) {
            return NULL;
        }
    }
    if (!s_model) {
        s_model = heap_caps_calloc(1, sizeof(*s_model), MALLOC_CAP_SPIRAM);
        if (!s_model) {
            return NULL;
        }
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* The whole panel: the layouts place at absolute pixels. */
    s_root_w = screen_w();
    const int root_h = screen_h();
#else
    /* Square panels use all of main_cont. Round ones use the whole panel, with
     * the body in the inscribed square. */
    const int inset = ui_page_inset() > MAIN_PAD ? ui_page_inset() : MAIN_PAD;
    const int w = screen_size() - 2 * inset;
    s_root_w = SCREEN_ROUND ? screen_size() : w;
    const int root_h = s_root_w;
#endif

    s_root = plain_box(parent, s_root_w, root_h);
    lv_obj_center(s_root);

    s_lay = layout_for(app_config_get()->astro_layout);
    if (!s_lay->create(s_root, s_root_w)) {
        s_lay = NULL;
        lv_obj_delete(s_root);
        s_root = NULL;
        return NULL;
    }

    s_lay->show_message(message_for(ASTRO_STATE_LOADING), NULL);
    s_timer = lv_timer_create(timer_cb, REFRESH_MS, NULL);
    if (s_timer) {
        lv_timer_pause(s_timer);
    }
    return s_root;
}

static void tonight_apply_theme(void)
{
    if (!s_root || !s_lay) {
        return;
    }
    s_lay->apply_theme();
    render();       /* restores the verdict and cell colours */
}

static lv_obj_t *tonight_get_obj(void)
{
    return s_root;
}

static void tonight_show(void)
{
    astro_page_active = true;
    render();
    apply_pending();
    if (s_timer) {
        lv_timer_resume(s_timer);
    }
}

static void tonight_hide(void)
{
    astro_page_active = false;
    s_pending = -1;
    if (s_lay) {
        s_lay->close_graph();
    }
    if (s_timer) {
        lv_timer_pause(s_timer);
    }
}

static bool tonight_is_available(void)
{
    return s_root != NULL && app_config_get()->astro_enabled;
}

void nina_tonight_config_changed(void)
{
    render();
}

void nina_tonight_set_layout(uint8_t layout)
{
    if (!s_root) {
        return;                     /* not built yet: create reads the setting */
    }
    if (s_lay) {
        s_lay->destroy();
    }
    s_lay = layout_for(layout);
    if (!s_lay->create(s_root, s_root_w)) {
        s_lay = NULL;
        lv_obj_clean(s_root);
        return;
    }
    s_lay->show_message(message_for(ASTRO_STATE_LOADING), NULL);
    /* Forget what was shown, so the next timer tick repaints if the render
     * below finds the client busy and leaves the loading message up. */
    s_shown_gen = UINT32_MAX;
    s_shown_minute = (time_t)-1;
    tonight_apply_theme();          /* colours, then the current night */
}

bool nina_tonight_show_graph(int metric)
{
    if (!s_root || metric >= TONIGHT_METRICS) {
        return false;
    }
    if (metric < 0) {
        s_pending = -1;
        if (s_lay) {
            s_lay->close_graph();
        }
        return true;
    }
    s_pending = metric;
    s_pending_tick = lv_tick_get();
    apply_pending();                /* at once when the page is already on screen */
    return true;
}

static const page_ops_t s_ops = {
    .create       = tonight_create,
    .get_obj      = tonight_get_obj,
    .show         = tonight_show,
    .hide         = tonight_hide,
    .apply_theme  = tonight_apply_theme,
    .is_available = tonight_is_available,
};

const page_ops_t *nina_tonight_page_ops(void)
{
    return &s_ops;
}
