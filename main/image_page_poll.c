/**
 * @file image_page_poll.c
 * @brief Pollers for the six image pages, on the poll_task spine. One task
 *        per ENABLED source ("img_goes" .. "img_clouds", 16384 B PSRAM stack,
 *        prio 3, Core 0), gated by image_page_t.poll_gate (active || warm).
 *        GOES/Solar/Custom/Radar/Clouds share net_poll_once(); the Moon renders locally in
 *        moon_poll_once() (ported from the former goes_poll_task moon branch)
 *        and releases its texture/scratch in moon_on_park().
 */

#include "ui/nina_image_page.h"
#include "ui/nina_wait_overlay.h"
#include "ui/nina_toast.h"
#include "poll_task.h"
#include "radar_play.h"            /* radar_frame_is_stale (ring generation) */
#include "radar_wms.h"             /* styles 1/2: GeoServer WMS URL builder + caps TIME parser */
#include "rainviewer.h"            /* worldwide radar: frame list, window and tile composite */
#include "clouds_wms.h"            /* Clouds: GIBS GetMap URL, DescribeDomains parser, UTC time helpers */
#include "radar_sites.h"           /* radar_site_coords (WMS site bbox centre) */
#include "http_fetch.h"            /* http_fetch_text (WMS GetCapabilities / WMTS DescribeDomains) */
#include "net_diag.h"              /* net_sta_has_ip (placeholder wording before the link is up) */
#include "tasks.h"                 /* s_wifi_event_group, WIFI_CONNECTED_BIT, ota_in_progress */
#include "app_config.h"
#include "display_defs.h"
#include "moon_sphere.h"
#include "moon_ephemeris.h"
#include "moon_interaction.h"
#include "jpeg_utils.h"            /* ppa_scale_rgb565_into_noclear */
#include "image_red_remap.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_cache.h"             /* esp_cache_msync - flush the PPA-source guard rows once */
#include "esp_timer.h"
#include <math.h>                  /* expf, fmod, lround */
#include <stdio.h>                 /* snprintf */
#include <string.h>
#include <time.h>

static const char *TAG = "image_poll";

/* Moon state, drag scratch, caption, rise/set cache, overlay info.
 * Moved verbatim from main/tasks.c (the block that ran on goes_poll_task),
 * minus the retired image_display_manual_fetch flag (per-instance now) and the
 * s_moon_release_req ownership hand-off (replaced by moon_on_park() below). */

/* Last-computed moon state, written only by goes_poll_task (single writer) and
 * read by moon_caption() from the UI task. The fields are slow-changing and the
 * read is benign (pointer + float), so a lock is intentionally omitted. */
static moon_state_t s_moon_state;

/* One-shot tap-animation request. Set by the moon-page tap handler (UI/Core 1),
 * consumed once by goes_poll_task via atomic_exchange. Declared extern in tasks.h. */
_Atomic bool moon_anim_request = false;

/* ── Moon drag-to-rotate scratch + PPA output buffers ────────────────────────
 * Persistent PSRAM buffers reused across every drag frame so the realtime loop
 * does ZERO per-frame heap alloc. Lazily allocated on the first drag of a moon-
 * page visit and freed on page leave via moon_drag_buffers_free(). Owned solely
 * by goes_poll_task.
 *
 * Touch-frame pipeline (per frame):
 *   1. moon_sphere_render_into() the sphere at moon_drag_sz() (240) into the
 *      small color/z scratch (s_drag_color / s_drag_zbuf), CPU-written;
 *   2. ppa_scale_rgb565_into_noclear() hardware-upscales 240->720 (an EXACT 3.0x
 *      ratio: 720/240=3, representable on PPA's 1/16 scale grid so the whole 720
 *      output is filled with no edge-streak remainder, and no per-frame memset)
 *      into the ping-pong output buffer s_ppa_out[ping];
 *   3. image_page_show_borrowed(p, s_ppa_out[ping], moon_fit_sz(), moon_fit_sz()) points
 *      the LVGL descriptor straight at it (no copy) at scale 1.0; then flip ping.
 * The PPA driver handles cache coherency for the BLOCKING transfer in BOTH
 * directions, so the output is coherent for LVGL read when the call returns — no
 * manual esp_cache_msync. The output is DOUBLE-BUFFERED (s_ppa_out[0]/[1]); PPA
 * writes the buffer NOT currently on screen so it never tears with the LVGL flush.
 *
 * 240->720 is the SINGLE touch render size for the whole interaction (active drag
 * AND the post-release settle ease). 240 was chosen because 720/240 = 3.0x is an
 * exact integer ratio on PPA (11520 % 240 == 0); 300 (the prior settle size) maps
 * to 2.40x which PPA truncates to 2.375x, leaving a ~8px unfilled streak.
 *
 * GUARD ROWS (required): SRM bilinear UPSCALE over-reads the source bottom edge.
 * At 3.0x the last output row (719) maps to source y≈239.67, so the sampler reads
 * source row 240 — one past the 240 valid rows. The driver does NOT clamp or
 * bounds-check the INPUT sampling, so without padding that read lands in adjacent
 * heap and renders as a colored garbage band along the bottom of the disc. This is
 * INDEPENDENT of the exact-ratio fix: 3.0x kills the fill STREAK (Gotcha 4), the
 * guard rows kill this OVER-READ. Allocating MOON_DRAG_GUARD_ROWS extra zeroed rows
 * below the valid region makes that boundary sample read our own black memory. The
 * rows are zeroed + flushed to PSRAM (C2M) ONCE at alloc; the per-frame render
 * writes only rows 0..239, so they stay zeroed (no per-frame memset/msync). PPA
 * in.pic_h/block_h stay 240 (the buffer is just taller). The right edge needs no
 * guard (col 240 wraps to col 0 of the next row, in-bounds; the last row's wrap
 * lands in the guard). This matches existing project practice — the GOES/decode PPA
 * paths in this file already memset their PPA source ("Zero buffer so PPA edge
 * interpolation reads black, not heap garbage"). See reference_lvgl_ppa_scale_limitation.md
 * (Gotcha 3/4): a clean PPA upscale needs BOTH the exact n/16 ratio AND guard rows.
 *
 *   - s_drag_color: (moon_drag_sz() + GUARD_ROWS) * moon_drag_sz() * 2  (CPU-written + guard)
 *   - s_drag_zbuf:  moon_drag_sz()^2 * 2  depth buffer (not DMA-read by PPA; no guard needed)
 *   - s_ppa_out[2]: 720*720*2 each            PPA upscale output, ping-pong
 * If PPA scale fails or a buffer didn't allocate, the loop falls back to the
 * software-scale path (moon_sphere_render + image_page_show_scaled) so it
 * degrades gracefully instead of crashing. */
/* Render size for the whole touch interaction. The upscale to the DISPLAYED
 * disc must land on the PPA n/16 grid exactly, so the divisor is chosen to
 * divide the fitted width: 720/3 = 240 and 800/4 = 200 when the disc fills the
 * panel, 432/3 = 144 when a round builder shrank it. */
static inline int moon_fit_sz(void)
{
    return image_page_fit_px(image_page_get(IMG_SRC_MOON));
}

static inline int moon_drag_sz(void)
{
    int fit = moon_fit_sz();
    return (fit % 3 == 0) ? fit / 3 : fit / 4;
}
#define MOON_DRAG_GUARD_ROWS 8           /* zeroed rows below s_drag_color: catch PPA upscale bottom over-read */
#define MOON_DRAG_SECTORS   96           /* tessellation: longitude bands (kills quad faceting) */
#define MOON_DRAG_STACKS    48           /* tessellation: latitude bands */
/* Active-drag easing is per-frame exponential (responsive to the finger). The
 * release settle uses a TIME-based ease (see below) so it reads smooth regardless
 * of the achieved framerate (~14-19fps) instead of finishing in 2-3 jumpy frames. */
#define MOON_DRAG_EASE_A    0.35f        /* per-frame easing alpha while dragging */
#define MOON_DRAG_SETTLE_MS 450          /* target duration of the release ease-back */
#define MOON_DRAG_FRAME_US  22000        /* target frame period (cap; render usually dominates) */
#define MOON_DRAG_REST_GRACE_MS 250      /* idle hold after settle before committing the crisp resting render; a new touch within this window re-enters the drag instead (avoids the eager reset / blocking-render stall on rapid re-swipe) */
#define MOON_LIGHT_FADE_MS  300          /* explore lighting crossfade: 0->1 on touch-down, 1->0 once the disc is home */
/* Explore lighting mix (0 = true phase, 1 = fully lit) carried across drag
 * frames, outer-loop iterations and free-spin holds so the fade never restarts
 * mid-interaction. Written only by goes_poll_task; reset on page leave. */
static float     s_moon_light_mix = 0.0f;
static uint16_t *s_drag_color  = NULL;
static uint16_t *s_drag_zbuf   = NULL;
static uint16_t *s_ppa_out[2]  = { NULL, NULL };   /* 720x720 PPA-output ping-pong */
static int       s_ppa_ping    = 0;                /* index PPA writes next (flips each frame) */

/* Free the moon-drag scratch and PPA output buffers and NULL them. Called ONLY
 * from the Moon poll task at its parked point (moon_on_park() below), where no
 * render can be in flight -- the buffers are read/written by renders that run
 * only on that task, so no other task may free them. Safe to call when the
 * buffers were never allocated (NULL frees are no-ops). The page's own
 * software-scale copy buffers are freed separately in image_page_release_lvgl(). */
static void moon_drag_buffers_free(void)
{
    if (s_drag_color) { heap_caps_free(s_drag_color); s_drag_color = NULL; }
    if (s_drag_zbuf)  { heap_caps_free(s_drag_zbuf);  s_drag_zbuf  = NULL; }
    if (s_ppa_out[0]) { heap_caps_free(s_ppa_out[0]); s_ppa_out[0] = NULL; }
    if (s_ppa_out[1]) { heap_caps_free(s_ppa_out[1]); s_ppa_out[1] = NULL; }
    s_ppa_ping = 0;
}

/* Provide the caption text for the Image Display page when the Moon source is
 * active. Declared in ui/nina_image_page.h. */
void moon_caption(char *name_out, size_t name_sz, char *pct_out, size_t pct_sz)
{
    /* Lock-free read is acceptable here (slow-changing, single writer). */
    snprintf(name_out, name_sz, "%s", s_moon_state.phase_name ? s_moon_state.phase_name : "Moon");
    snprintf(pct_out, pct_sz, "%d%%", (int)(s_moon_state.illum * 100.0f + 0.5f));
}

/* Cached rise/set results — recomputed at most once per 30 s or on location
 * change. moon_rise_set() is a 457-sample double-precision scan (~22k soft-float
 * fmod on this FPU), so it runs ONLY on goes_poll_task (Core 0, no display lock);
 * moon_overlay_info() on the UI path (Core 1, display lock held) reads the cache.
 * The spinlock keeps the six fields a consistent set across the two cores. */
static portMUX_TYPE s_rs_mux = portMUX_INITIALIZER_UNLOCKED;
static time_t s_rs_calc_at  = 0;
static time_t s_rs_rise     = 0;
static time_t s_rs_set      = 0;
static bool   s_rs_rise_v   = false;
static bool   s_rs_set_v    = false;
static double s_rs_lat      = 1e9;
static double s_rs_lon      = 1e9;

#if CONFIG_NINA_FAMILY_LANDSCAPE
static moon_path_t s_rs_path;            /* sky path of the cached rise and set, guarded by s_rs_mux */

bool moon_path_get(moon_path_t *out)
{
    portENTER_CRITICAL(&s_rs_mux);
    *out = s_rs_path;
    portEXIT_CRITICAL(&s_rs_mux);
    return out->valid;
}

float moon_cycle_get(void)
{
    /* Lock-free like moon_caption(). */
    return s_moon_state.phase_name ? s_moon_state.cycle : -1.0f;
}
#endif

/* Refresh the rise/set cache when stale (>= 30 s) or the location changed.
 * Call from goes_poll_task only — never with the display lock held. */
static void moon_rise_set_refresh(void)
{
    const app_config_t *cfg = app_config_get();
    double lat = cfg->moon_lat, lon = cfg->moon_lon;
    if (lat == 0.0 && lon == 0.0) { lat = cfg->weather_lat; lon = cfg->weather_lon; }

    time_t now;
    time(&now);

    portENTER_CRITICAL(&s_rs_mux);
    bool stale = (s_rs_calc_at == 0 || (now - s_rs_calc_at) >= 30 ||
                  lat != s_rs_lat || lon != s_rs_lon);
    portEXIT_CRITICAL(&s_rs_mux);
    if (!stale) return;

    time_t rise_t = 0, set_t = 0;
    bool   rise_v = false, set_v = false;
    moon_rise_set(now, lat, lon, &rise_t, &rise_v, &set_t, &set_v);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* This task is the only writer, so its own unlocked reads are safe. */
    moon_path_t path = s_rs_path;
    if (!rise_v || !set_v || set_t <= rise_t) {
        memset(&path, 0, sizeof(path));
    } else if (!path.valid || path.rise != (int64_t)rise_t || path.set != (int64_t)set_t ||
               lat != s_rs_lat || lon != s_rs_lon) {
        path.valid = true;
        path.rise  = (int64_t)rise_t;
        path.set   = (int64_t)set_t;
        for (int i = 0; i < MOON_PATH_N; i++) {
            time_t t = rise_t + (time_t)((int64_t)(set_t - rise_t) * i / (MOON_PATH_N - 1));
            path.alt[i] = moon_altitude_deg(t, lat, lon);
        }
    }
#endif

    portENTER_CRITICAL(&s_rs_mux);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    s_rs_path    = path;
#endif
    s_rs_rise    = rise_t;
    s_rs_rise_v  = rise_v;
    s_rs_set     = set_t;
    s_rs_set_v   = set_v;
    s_rs_lat     = lat;
    s_rs_lon     = lon;
    s_rs_calc_at = now;
    portEXIT_CRITICAL(&s_rs_mux);
}

/* Return the signed difference in LOCAL calendar days between evt and now.
 * Normalises both instants to local noon before subtracting so DST transitions
 * within the interval do not produce off-by-one errors. */
static int local_day_delta(time_t evt, time_t ref)
{
    struct tm ta, tb;
    localtime_r(&evt, &ta);
    localtime_r(&ref, &tb);
    ta.tm_hour = 12; ta.tm_min = 0; ta.tm_sec = 0; ta.tm_isdst = -1;
    tb.tm_hour = 12; tb.tm_min = 0; tb.tm_sec = 0; tb.tm_isdst = -1;
    time_t na = mktime(&ta);
    time_t nb = mktime(&tb);
    return (int)lround((double)(na - nb) / 86400.0);
}

/* Format a single moon event (rise or set) into `out[sz]`.
 * Output examples (all fit within 20 bytes including NUL):
 *   "Rise 14:32"       24h, same day
 *   "Rise 2:34am +1"   12h, next day
 *   "Set 09:02 -1"     24h, previous day
 *   "Rise --:--"       invalid */
static void fmt_moon_event(char *out, size_t sz, const char *label,
                           time_t evt, bool valid, time_t now_t, bool use_24h)
{
    if (!valid) {
        snprintf(out, sz, "%s --:--", label);
        return;
    }

    struct tm lt;
    localtime_r(&evt, &lt);

    /* Time string: 5 chars for 24h "HH:MM", up to 7 for 12h "12:34pm". */
    char tbuf[10];
    if (use_24h) {
        strftime(tbuf, sizeof(tbuf), "%H:%M", &lt);
    } else {
        int hr = lt.tm_hour % 12;
        if (hr == 0) hr = 12;
        snprintf(tbuf, sizeof(tbuf), "%d:%02d%s",
                 hr, lt.tm_min, lt.tm_hour < 12 ? "am" : "pm");
    }

    /* Day-offset suffix: "" / " +N" / " -N". Sized for the full int range so
     * -Werror=format-truncation is satisfied (delta is realistically +/-1..2). */
    char sfx[16] = "";
    int  delta   = local_day_delta(evt, now_t);
    if (delta > 0) {
        snprintf(sfx, sizeof(sfx), " +%d", delta);
    } else if (delta < 0) {
        snprintf(sfx, sizeof(sfx), " %d", delta);   /* "-N" via %d with negative */
    }

    /* Longest possible result: "Rise 12:34pm +1\0" = 16 chars — fits in 20. */
    snprintf(out, sz, "%s %s%s", label, tbuf, sfx);
}

/* Fills the four moon-overlay corner strings.  All buffers must be non-NULL.
 *   age:  "Age 11.2d"
 *   next: "Full in 3d" or "New in 18d" (whichever lunar event is sooner);
 *         "Full <1d" / "New <1d" when less than one day away.
 *   rise: "Rise 14:32"  or  "Rise --:--" (24h when cfg->weather_time_format==1,
 *         12h e.g. "Rise 2:34am" otherwise).  A day-offset suffix " +N" / " -N"
 *         is appended when the event falls on a different local calendar day.
 *   set:  same format as rise.
 * Reads cached s_moon_state (lock-free, single writer) for age/next; the rise/set
 * times come from the cache filled by moon_rise_set_refresh() on the poll task —
 * this function never runs the ephemeris scan, it is called under the display lock. */
void moon_overlay_info(char *age,  size_t age_sz,
                       char *next, size_t next_sz,
                       char *rise, size_t rise_sz,
                       char *set,  size_t set_sz)
{
    const double SYNODIC = 29.530588853;

    /* --- Age --- */
    double cycle = (double)s_moon_state.cycle;
    double age_days = cycle * SYNODIC;
    snprintf(age, age_sz, "Age %.1fd", age_days);

    /* --- Next phase (Full or New, whichever is sooner) --- */
    double days_to_full = fmod(0.5 - cycle + 1.0, 1.0) * SYNODIC;
    double days_to_new  = fmod(1.0 - cycle,        1.0) * SYNODIC;
    /* fmod(1.0 - 0.0, 1.0) == 0.0, which means "already new"; push to a full
     * cycle so we report "New in 29.5d" rather than "New in 0d". */
    if (days_to_new < 0.01) days_to_new = SYNODIC;

    if (days_to_full <= days_to_new) {
        if (days_to_full < 1.0)
            snprintf(next, next_sz, "Full <1d");
        else
            snprintf(next, next_sz, "Full in %.0fd", days_to_full);
    } else {
        if (days_to_new < 1.0)
            snprintf(next, next_sz, "New <1d");
        else
            snprintf(next, next_sz, "New in %.0fd", days_to_new);
    }

    /* --- Rise / Set (cache read only; the scan runs on the poll task) --- */
    const app_config_t *cfg = app_config_get();

    time_t now;
    time(&now);

    portENTER_CRITICAL(&s_rs_mux);
    time_t rise_t = s_rs_rise, set_t = s_rs_set;
    bool   rise_v = s_rs_rise_v, set_v = s_rs_set_v;
    portEXIT_CRITICAL(&s_rs_mux);

    bool use_24h = (cfg->weather_time_format == 1);

    /* The day-offset suffix is derived from `now` on every call, so a cache up to
     * ~60 s old still renders the correct "+1"/"-1" across a local day rollover. */
    fmt_moon_event(rise, rise_sz, "Rise", rise_t, rise_v, now, use_24h);
    fmt_moon_event(set,  set_sz,  "Set",  set_t,  set_v,  now, use_24h);
}

/* ---- shared helpers ---- */

/* Sleep until the frame's next due time. For the network sources the early
 * return in net_poll_once() ("frame still fresh") must NOT restart a full
 * interval, or a page-entry/config wake could drift a frame to ~2x its
 * interval; sleep only the remaining age. Moon renders on every call, so it
 * always sleeps its full cadence. */
static uint32_t interval_cb(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    uint32_t interval = image_page_interval_ms(p);
    /* Moon renders every call; the animated pages keep their frames in the ring
     * rather than p->frame, so none has a p->frame age to shorten the sleep by. */
    if (p->src == IMG_SRC_MOON || image_src_is_animated(p->src)) return interval;
    int64_t age_ms = -1;
    if (xSemaphoreTake(p->frame_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (p->frame.buf) age_ms = esp_timer_get_time() / 1000 - p->frame.stamp_ms;
        xSemaphoreGive(p->frame_mux);
    }
    if (age_ms < 0) return interval;                    /* no frame: full interval (failure backoff handles retries) */
    if (age_ms >= (int64_t)interval) return 1000;       /* overdue: re-poll almost immediately */
    return interval - (uint32_t)age_ms;                 /* remaining */
}

/* One image download+decode in flight across ALL six pollers (today's single
 * goes task never ran two fetches at once; two concurrent 1 MB JPEG + 2 MB
 * decode transients would exceed the PSRAM budget and double the outbound
 * TLS sockets). A mutex is the right binary gate here (only the taker gives).
 * Created by image_page_poll_init(), which image_page_init() calls from
 * app_main (single-threaded), so no lazy-create race. The warm poller simply
 * waits, which is exactly what prefetch means. */
static SemaphoreHandle_t s_fetch_gate = NULL;

void image_page_poll_init(void)
{
    if (!s_fetch_gate) s_fetch_gate = xSemaphoreCreateMutex();
}

/* PAGE-SCOPED KEEP-ALIVE, one slot per animated page. Every frame of one visit
 * -- the newest, the 0..2 re-fetches and the whole history backfill, up to
 * clouds_frames / radar_frames of them -- goes to the SAME host, and a one-shot
 * client paid a fresh TCP+TLS handshake for each: Cloud Cover to GIBS or
 * EUMETView (both halves of a date-line split included), radar map styles 1/2
 * to the NCEP GeoServer, radar style 0 to radar.weather.gov (a fixed literal in
 * radar_frame_url()). One slot per page covers all of them, because
 * esp_http_client_set_url() closes the parked socket by itself when the host or
 * port changes, so a satellite or map-style change just reconnects once.
 *
 * The worldwide radar source never reaches here (rainviewer_build_frame()
 * returns earlier in anim_fetch_frame) and keeps its own tile-host slot inside
 * rainviewer.c, closed by rainviewer_release() at the same park seam.
 *
 * OWNERSHIP: each page's own poll task only. It creates its slot inside
 * anim_fetch_frame() and destroys it in anim_on_park(), which poll_loop_run()
 * calls on that same task -- a drained-parked slot holds an OPEN socket, so it
 * must not outlive the page's fetching against the ~9 connection ceiling. */
static http_fetch_conn_t *s_anim_conn[IMG_SRC_COUNT];

static http_fetch_conn_t *anim_conn_get(const image_page_t *p)
{
    if (s_anim_conn[p->src] == NULL) {
        s_anim_conn[p->src] = http_fetch_conn_create();
        if (s_anim_conn[p->src] != NULL) ESP_LOGI(TAG, "%s: keep-alive connection opened", p->name);
    }
    return s_anim_conn[p->src];   /* NULL on alloc failure = one-shot, still correct */
}

static void anim_conn_close(const image_page_t *p)
{
    if (s_anim_conn[p->src] == NULL) return;
    http_fetch_conn_destroy(s_anim_conn[p->src]);
    s_anim_conn[p->src] = NULL;
    ESP_LOGI(TAG, "%s: keep-alive connection closed", p->name);
}

/* Hand a locally rendered Moon frame to the page (instant swap). */
static void moon_commit(image_page_t *p, uint16_t *img, int w, int h)
{
    image_frame_t f = {0};
    f.buf = (uint8_t *)img;
    f.w = (uint16_t)w;
    f.h = (uint16_t)h;
    f.stamp_ms = esp_timer_get_time() / 1000;
    image_page_commit_frame(p, &f, true);
}

/* ---- GOES / Solar / Custom / Radar / Clouds ---- */

/* Build a RIDGE still URL (radar_map_style 0). `token` is a char[16] and
 * `frame` is 0..9, so the longest possible result is 41 + 15 + 1 + 6 + NUL = 64
 * bytes; the callers' url[RADAR_WMS_URL_MAX] (512, sized for the WMS request
 * that styles 1/2 build in the same buffer) cannot truncate and satisfies
 * -Werror=format-truncation on its own array bounds.
 *
 * HARD BAN: `frame` is an int index 0..9 and MUST STAY ONE. Never widen this
 * to a string suffix and never let a caller pass "loop": {TOKEN}_loop.gif is
 * an animated GIF that stb decodes by allocating all ten frames at once
 * (12.59 MiB + 2.83 MiB scratch, reallocated up to a 26.75 MiB double-peak =
 * intermittent OOM), and its frames are inter-frame optimised so they cannot be
 * split apart afterwards either. The numbered stills below ARE that loop, one
 * frame of memory at a time. The token half is held to A-Z0-9 by
 * radar_token_valid() (radar_play.h) so it cannot smuggle "_loop.gif?" in
 * through a query string. */
static void radar_frame_url(char *url, size_t sz, const char token[16], int frame)
{
    snprintf(url, sz, "https://radar.weather.gov/ridge/standard/%s_%d.gif", token, frame);
}

/* Per-stamp HOLES-rejection tally. One entry per frame time the gate has
 * rejected without that time having since been accepted; ANIM_HOLES_TRACK is 4
 * because the poller has at most three stamps in flight (indices 0..2 are
 * re-fetched every poll) plus one aging out, and the table is overwritten
 * oldest-stamp-first when it fills.
 *
 * IT HAS TO BE PER STAMP. A single "last rejected stamp + count" cannot break a
 * dusk latch at the default 900 s Clouds poll: three DIFFERENT stamps are
 * rejected each poll (0, 1, 2), the sequence is S, S+1, S, S+2, S+1, S, ... so
 * two consecutive rejections are never the same stamp, the count restarts every
 * time and never reaches the bar. With its own entry each stamp reaches the bar
 * on its own second rejection, which for index 1 or 2 is the very next poll. */
typedef struct {
    uint32_t stamp;
    uint8_t  n;
} anim_holes_t;
#define ANIM_HOLES_TRACK 4

/* Per-instance poller state for the ANIMATED sources (image_src_is_animated),
 * indexed by src; the single-frame sources' entries are never touched.
 *   last_push_ms  time of the last successful newest-frame push, so the
 *                 freshness check can skip a download;
 *   times[]       advertised TIME stamps NEWEST FIRST, verbatim as the radar
 *                 WMS caps list them (styles 1/2; empty on style 0);
 *   stamps[]      the same list as UTC seconds for a source whose stamps are
 *                 parsed (Clouds; 0 for radar = unknown, hash-only dedupe);
 *   retry_backfill Clouds: a history slot was fetched but rejected as
 *                 incomplete (anim_drop_incomplete), so run the backfill
 *                 again on the next poll even without an activation request.
 *   holes[]       small per-stamp rejection table (see ANIM_HOLES_TRACK), so a
 *                 rejection cannot latch;
 *   judged_stamp  the head stamp anim_rejudge_head() has already acted on, so
 *                 the re-judge drops a given frame at most once.
 * Touched only by that page's poll task (net_poll_once and anim_backfill run on
 * it sequentially). File-scope on purpose: the string table is 320 B per source
 * and does not belong on the 16384 B poller stack. */
typedef struct {
    int64_t  last_push_ms;
    int      ntimes;
    char     times[RADAR_WMS_TIMES_MAX][RADAR_WMS_TIME_MAX];
    uint32_t stamps[RADAR_WMS_TIMES_MAX];
    bool     retry_backfill;
    anim_holes_t holes[ANIM_HOLES_TRACK];
    uint32_t judged_stamp;
} anim_state_t;
static anim_state_t s_anim[IMG_SRC_COUNT];
/* The ring indexes stamps[]/times[] up to its capacity, so the two times lists
 * must be at least as long as the largest ring. */
_Static_assert(RADAR_WMS_TIMES_MAX >= RADAR_RING_MAX, "radar times list shorter than the ring");
_Static_assert(CLOUDS_TIMES_MAX >= RADAR_RING_MAX, "clouds times list shorter than the ring");

static inline uint32_t anim_stamp(image_page_t *p, int i)
{
    anim_state_t *a = &s_anim[p->src];
    return (i >= 0 && i < a->ntimes) ? a->stamps[i] : 0;
}

/* Which product frame @p i is drawn from, as a ring role byte. Clouds resolves
 * it from the channel and the sun at that frame's own stamp (a GeoColor-role
 * loop through dusk mixes visible and infrared slots); every other source has
 * exactly one product, so 0. */
static inline uint8_t anim_role(image_page_t *p, const app_config_t *cfg, int i)
{
    if (p->src != IMG_SRC_CLOUDS) return 0;
    uint32_t stamp = anim_stamp(p, i);
    if (stamp == 0) return 0;
    return (uint8_t)clouds_role(cfg->clouds_channel, cfg->weather_lat,
                                cfg->weather_lon, stamp);
}

/* Build the WMS GetMap URL for `token` under styles 1/2. `token` has already
 * passed image_page_radar_token() (A-Z0-9 only) and radar_wms_frame_url_win()
 * re-checks the alphabet, so the _loop.gif ban above cannot be bypassed here.
 * false when the token is neither a region/mosaic nor a known site (the page
 * caption names it). */
static bool radar_wms_url_for(char *url, size_t sz, const app_config_t *cfg,
                              const char *token, const char *stamp)
{
    float lat = 0.0f, lon = 0.0f;
    if (!radar_wms_region(token) && !radar_site_coords(token, &lat, &lon)) return false;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    const int win_w = screen_w(), win_h = screen_h();
#else
    const int win_w = 0, win_h = 0;             /* the 600 px frame */
#endif
    return radar_wms_frame_url_win(url, sz, cfg->radar_map_style, token, lat, lon, stamp,
                                   win_w, win_h);
}

/* One small text document (WMS caps / WMTS DescribeDomains), TLS bundle, capped
 * at @p cap bytes. Body is PSRAM, caller frees. */
static bool anim_fetch_small(const char *url, size_t cap, char **body, size_t *len)
{
    http_fetch_opts_t opts = {
        .timeout_ms = 10000,
        .use_tls_bundle = true,
        .max_response_bytes = cap,
        .user_agent = "NINA-Display/1.0 (ESP32-P4 dashboard)",
    };
    return http_fetch_text(url, &opts, body, len) == ESP_OK;
}

/* One advertised WMS TIME -> UTC seconds, 0 when it is not a time we trust.
 * NCEP writes milliseconds ("2026-08-17T20:50:22.000Z"), which the strict
 * clouds_time_parse() rejects on the trailing junk after the seconds; drop the
 * fraction and re-terminate rather than grow a second ISO parser. Everything
 * else — the calendar, the range checks, the bare-date rejection — stays in the
 * one host-tested helper (clouds_wms.h). */
static uint32_t radar_wms_time_stamp(const char *t)
{
    char buf[RADAR_WMS_TIME_MAX];
    size_t n = strlen(t);
    const char *dot = memchr(t, '.', n);
    if (dot != NULL) {
        size_t keep = (size_t)(dot - t);
        if (keep + 2 > sizeof(buf)) return 0;
        memcpy(buf, t, keep);
        buf[keep]     = 'Z';
        buf[keep + 1] = '\0';
        t = buf;
        n = keep + 1;
    }
    uint32_t s = 0;
    return clouds_time_parse(t, n, &s) ? s : 0;
}

/* Refresh the radar times list from the namespace-scoped GetCapabilities
 * document (styles 1/2). Blind time stepping does not work (the newest frame
 * lags wall clock by a variable amount and out-of-range TIME returns a valid
 * near-black GIF), so the advertised list is the only safe source of stamps.
 * Empty on any failure: the newest fetch then omits TIME (server default =
 * newest) and backfill stops. KHDC is the standing case: its namespace
 * GetCapabilities advertises zero layers (so no time list) although its GetMap
 * serves a live picture, so on styles 1/2 it shows the newest picture only,
 * with no history. */
static void radar_wms_refresh_times(anim_state_t *a, const char *token)
{
    char url[128];
    char layer[32];
    a->ntimes = 0;
    if (!radar_wms_caps_url(url, sizeof(url), token) ||
        !radar_wms_layer_name(layer, sizeof(layer), token)) return;
    char *body = NULL;
    size_t len = 0;
    if (!anim_fetch_small(url, 65536, &body, &len)) {
        ESP_LOGW(TAG, "radar caps fetch failed for %s; newest only", token);
        return;
    }
    a->ntimes = radar_wms_parse_times(body, len, layer, a->times, RADAR_WMS_TIMES_MAX);
    heap_caps_free(body);
    /* Real stamps for styles 1/2: they are what puts a radar frame on the ring's
     * stamped path (insert by time, same-stamp replace when a partly rendered
     * mosaic heals), what makes the partial-frame gates able to find a
     * neighbour, and what puts the frame's OWN time in the caption instead of
     * the wall clock. ALL OR NOTHING: one unparsable entry zeroes the list, so a
     * ring is never half stamped (an unstamped slot sorts to the oldest end and
     * would reorder the loop). A site whose caps advertise no list (KHDC) keeps
     * ntimes 0 and shows its single newest frame unstamped, exactly as before. */
    memset(a->stamps, 0, sizeof(a->stamps));
    for (int i = 0; i < a->ntimes; i++) {
        a->stamps[i] = radar_wms_time_stamp(a->times[i]);
        if (a->stamps[i] == 0) {
            ESP_LOGW(TAG, "unparsable radar time \"%s\"; stamps off for %s", a->times[i], token);
            memset(a->stamps, 0, sizeof(a->stamps));
            break;
        }
    }
    if (a->ntimes == 0) ESP_LOGW(TAG, "no advertised radar times for %s; newest only", token);
}

/* GIBS half: refresh the Clouds times list from WMTS DescribeDomains (~320 B): the slots
 * GIBS actually holds for the picked satellite over the last three hours,
 * newest first, at most clouds_frames. A missing or empty answer falls back to
 * floor(now,10min)-50min as the single newest slot (frames land 30-47 min
 * behind wall clock; -50 keeps the guess at or behind the real newest, so it
 * is healed rather than stranded ahead of every real stamp), so the page still
 * shows a picture during a GIBS wobble. */
static void clouds_refresh_times_gibs(image_page_t *p, anim_state_t *a,
                                      const app_config_t *cfg, uint32_t now)
{
    int cap = image_page_ring_capacity(p);

    char url[CLOUDS_URL_MAX];
    if (clouds_domains_url(url, sizeof(url),
                           clouds_layer(cfg->clouds_channel, cfg->weather_lat, cfg->weather_lon, now),
                           now)) {
        char *body = NULL;
        size_t len = 0;
        if (anim_fetch_small(url, 4096, &body, &len)) {
            a->ntimes = clouds_parse_domains(body, len, a->stamps, cap);
            heap_caps_free(body);
        }
    }
    if (a->ntimes == 0) {
        ESP_LOGW(TAG, "clouds: no GIBS time list; assuming newest = now - 50 min");
        a->stamps[0] = clouds_fallback_newest(now);
        a->ntimes = 1;
    }
}

/* EUMETView: the newest advertised slot is the default="..." of the layer's
 * time dimension in the workspace-scoped GetCapabilities (35-55 KB); history is
 * a plain step back on the LAYER's own period, which the service's
 * nearestValue=1 snaps to a real slot. A failed fetch falls back to now - 30 min
 * floored to that same period, mirroring the GIBS fallback.
 *
 * The period comes from clouds_layer_period_s(), NOT the row: the MTG row's own
 * two layers are on 10 minutes, but its air-mass channel is borrowed from the
 * 15-minute msg_fes workspace, and stepping that back on 600 s would repeat two
 * of every three frames.
 *
 * `layer` is passed as the TABLE name, prefix and all. It is the right string
 * for the GetMap layers= parameter, and clouds_eumet_default_time() drops the
 * prefix itself for the workspace-scoped lookup, where names are bare.
 *
 * The ROLE IS RESOLVED AT `now`, not per frame: one capabilities document
 * covers one layer, and around dusk the frames either side of the flip live on
 * the same publishing grid, so the stamps are right for both. Only the layer
 * whose newest slot is read can differ, by at most one period. */
static void clouds_refresh_times_eumet(image_page_t *p, anim_state_t *a,
                                       const app_config_t *cfg, uint32_t now)
{
    const clouds_sat_t *sat = clouds_sat_for_lon(cfg->weather_lon);
    clouds_role_t role = clouds_role(cfg->clouds_channel, cfg->weather_lat,
                                     cfg->weather_lon, now);
    const char *layer = clouds_sat_layer(sat, role);
    const char *ws    = clouds_sat_workspace(sat, role);
    uint32_t period = clouds_layer_period_s(sat, role);
    int cap = image_page_ring_capacity(p);
    uint32_t newest = 0;

    char url[CLOUDS_URL_MAX];
    if (ws != NULL && clouds_eumet_caps_url(url, sizeof(url), ws)) {
        char *body = NULL;
        size_t len = 0;
        if (anim_fetch_small(url, CLOUDS_EUMET_CAPS_MAX, &body, &len)) {
            if (!clouds_eumet_default_time(body, len, layer, &newest)) {
                newest = 0;
            }
            heap_caps_free(body);
        }
    }
    if (newest == 0) {
        ESP_LOGW(TAG, "clouds: no EUMETView time for %s; assuming now - 30 min", layer);
        newest = clouds_eumet_fallback_newest(now, period);
    }
    if (cap > CLOUDS_TIMES_MAX) cap = CLOUDS_TIMES_MAX;
    for (int i = 0; i < cap; i++) {
        a->stamps[i] = clouds_time_step(newest, i, period);
    }
    a->ntimes = cap;
}

/* Refresh the Clouds times list from whichever provider owns the satellite
 * nearest the weather longitude, then format them for the caption path. */
static void clouds_refresh_times(image_page_t *p, anim_state_t *a, const app_config_t *cfg)
{
    time_t now_t;
    time(&now_t);
    uint32_t now = (uint32_t)now_t;
    a->ntimes = 0;
    if (clouds_sat_for_lon(cfg->weather_lon)->provider == CLOUDS_PROV_EUMET) {
        clouds_refresh_times_eumet(p, a, cfg, now);
    } else {
        clouds_refresh_times_gibs(p, a, cfg, now);
    }
    for (int i = 0; i < a->ntimes; i++) {
        clouds_time_format(a->times[i], sizeof(a->times[i]), a->stamps[i]);
    }
}

/* Per-source hook: refresh the advertised times list before the newest fetch.
 * A network op, so it runs inside s_fetch_gate with the frame fetch. */
static void anim_refresh_times(image_page_t *p, const app_config_t *cfg, const char *token)
{
    anim_state_t *a = &s_anim[p->src];
    if (p->src == IMG_SRC_CLOUDS) {
        clouds_refresh_times(p, a, cfg);
    } else if (radar_use_rainviewer(cfg)) {
        /* RainViewer publishes its own frame times in weather-maps.json, so the
         * stamps come from there rather than from a WMS capabilities document.
         * times[] stays empty: nothing builds a URL from it on this path. */
        int cap = image_page_ring_capacity(p);
        if (cap > RADAR_WMS_TIMES_MAX) cap = RADAR_WMS_TIMES_MAX;
        memset(a->stamps, 0, sizeof(a->stamps));
        a->ntimes = rainviewer_refresh(cfg, a->stamps, cap);
    } else if (cfg->radar_map_style != 0) {
        radar_wms_refresh_times(a, token);
    } else {
        a->ntimes = 0;                          /* RIDGE stills: indexed, no time list */
    }
}

/* Per-source hook: URL of history frame @p i (0 = newest). false when there is
 * no such frame (list exhausted, unknown radar token) — the history ends there.
 * Radar style 0 indexes RIDGE's _i.gif; styles 1/2 and Clouds index the times
 * list newest-first, so frame i is the i-th newest, which is what _i.gif means. */
static bool anim_frame_url(image_page_t *p, const app_config_t *cfg, const char *token,
                           int i, char *url, size_t sz)
{
    anim_state_t *a = &s_anim[p->src];
    if (p->src == IMG_SRC_CLOUDS) {
        if (i >= a->ntimes) return false;
        return clouds_frame_url(url, sz, cfg->weather_lat, cfg->weather_lon,
                                cfg->clouds_zoom, cfg->clouds_channel,
                                cfg->clouds_basemap, a->stamps[i]);
    }
    if (cfg->radar_map_style == 0) {
        radar_frame_url(url, sz, token, i);
        return true;
    }
    /* Newest = advertised stamp [0], or the server default (= newest) when none
     * were advertised (KHDC). Older frames need a stamp. */
    if (i > 0 && i >= a->ntimes) return false;
    return radar_wms_url_for(url, sz, cfg, token, a->ntimes > 0 ? a->times[i] : NULL);
}

/* A WMS origin answers 200 for a TIME it advertises but has not finished
 * rendering (the vector overlay over black, or black tile rectangles), and such
 * a frame must never reach the ring. Tests the raw decoded pixels; on a hit
 * frees the frame and its retained source exactly as a failed decode is freed,
 * logs once, and returns true so the caller skips the insert. The stamp is not
 * held, so the existing paths re-fetch it on the next poll (times[0]/[1] every
 * poll; older slots via retry_backfill). Not a failure: no caption, no toast,
 * no spine backoff.
 *
 * Applies to Clouds (GIBS and EUMETView) and to radar styles 1/2 (NCEP
 * GeoServer), which can
 * serve a partly rendered mosaic for the same structural reason. Two gates:
 *   - BLANK (clouds_frame_incomplete, > CLOUDS_BLANK_PCT near black): Clouds on a
 *     GIBS satellite only. A styles-1/2 radar frame is state lines on black BY
 *     DESIGN and sits at 94-98 % near black with no precipitation on it, and a
 *     real EUMETView infrared frame sits at 82-98 % because EUMETSAT paints warm
 *     ground near black, so on either the gate would reject every good frame.
 *     Radar and the two Meteosat rows are gated on holes only.
 *   - HOLES (clouds_frame_holes, per cell vs the neighbouring frame): both. Its
 *     per-cell lit floor means it can only speak about cells the neighbour
 *     actually lit, so on a line-only radar map it stays quiet unless real
 *     reflectivity vanished -- quiet is the correct answer there.
 * Radar style 0 (one RIDGE _i.gif still, not a tile mosaic) and a NULL frame
 * always return false. */
static uint32_t anim_stamp(image_page_t *p, int i);
/* image_page_ring_with_neighbour / _judge_head adapter: @p arg is the frame
 * UNDER TEST (the fresh one at insert, a view of the head slot at re-judge). */
static bool anim_holes_cb(const uint16_t *ref, int w, int h, void *arg)
{
    const image_frame_t *f = arg;
    if (w != f->w || h != f->h) return false;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    return clouds_frame_holes_grid((const uint16_t *)f->buf, ref, w, h, w, 10, 6);
#else
    return clouds_frame_holes((const uint16_t *)f->buf, ref, w, h, w);
#endif
}

/* The sources whose frames the partial-frame gates judge. */
static inline bool anim_partial_gated(const image_page_t *p, const app_config_t *cfg)
{
    /* A rain overlay is legitimately mostly empty and its coverage moves in and
     * out of a cell every frame, so the per-cell holes rule would reject good
     * worldwide frames constantly. It is off for that source by design. */
    return p->src == IMG_SRC_CLOUDS ||
           (p->src == IMG_SRC_RADAR && cfg->radar_map_style != 0 &&
            !radar_use_rainviewer(cfg));
}

/* Consecutive HOLES rejections of one stamp after which it is accepted anyway.
 *
 * WITHOUT THIS BOUND A DUSK FALSE POSITIVE LATCHES THE PAGE. The holes rule
 * fires when a cell's ref-lit samples go near black, and a rural or ocean cell
 * crossing the terminator does exactly that legitimately (at zoom 7 the
 * crossing band is ~1.5 cells per 10-minute step). A rejected frame never
 * enters the ring, so the reference stays the pre-dusk frame and every later
 * stamp is judged against it and rejected too — the loop would freeze one frame
 * behind until the page is left or dawn re-lights the cell.
 *
 * 2 is the right bar because the two failure modes have different lifetimes: a
 * genuinely partial origin slot completes within 10-20 minutes, so a SECOND
 * fetch of the same stamp still showing holes is far more likely a real scene
 * change than a still-missing tile. If it was partial after all, the head
 * re-judge (anim_rejudge_head) and the newest-three re-fetch still repair it.
 * The blank gate has no such bound: a blank slot is unambiguous. */
#define ANIM_HOLES_MAX_REJECTS 2

/* Count one HOLES rejection of @p stamp and return its running total. A stamp
 * with no entry takes a free slot, or evicts the entry with the OLDEST stamp:
 * that is the one the poller can no longer re-fetch (only indices 0..2 are
 * retried), so its tally can never grow again. */
static uint8_t anim_holes_bump(anim_state_t *a, uint32_t stamp)
{
    int free_i = -1, oldest = 0;
    for (int k = 0; k < ANIM_HOLES_TRACK; k++) {
        if (a->holes[k].stamp == stamp) {
            if (a->holes[k].n < 255) a->holes[k].n++;
            return a->holes[k].n;
        }
        if (a->holes[k].stamp == 0 && free_i < 0) free_i = k;
        if (a->holes[k].stamp < a->holes[oldest].stamp) oldest = k;
    }
    int k = (free_i >= 0) ? free_i : oldest;
    a->holes[k].stamp = stamp;
    a->holes[k].n = 1;
    return 1;
}

/* Forget @p stamp's rejection streak: it just passed the gate, so the streak is
 * over and a later rejection starts from one again. */
static void anim_holes_clear(anim_state_t *a, uint32_t stamp)
{
    if (stamp == 0) return;
    for (int k = 0; k < ANIM_HOLES_TRACK; k++) {
        if (a->holes[k].stamp == stamp) {
            a->holes[k].stamp = 0;
            a->holes[k].n = 0;
            return;
        }
    }
}

static bool anim_drop_incomplete(image_page_t *p, const app_config_t *cfg,
                                 image_frame_t *f, uint8_t **src, int i)
{
    if (!anim_partial_gated(p, cfg) || f->buf == NULL) return false;
    /* Blank gate: GIBS Clouds rows only. See CLOUDS_BLANK_PCT in clouds_wms.h --
     * EUMETSAT infrared frames are legitimately 82-98 % near black, so the bar
     * would reject every one of them and the ring would never fill. */
    bool blank_gated = (p->src == IMG_SRC_CLOUDS) &&
                       clouds_sat_for_lon(cfg->weather_lon)->provider == CLOUDS_PROV_GIBS;
    anim_state_t *a = &s_anim[p->src];
    const char *why = NULL;
    if (blank_gated && clouds_frame_incomplete((const uint16_t *)f->buf, f->w, f->h, f->w)) {
        why = "blank";
    } else if (image_page_ring_with_neighbour(p, anim_stamp(p, i), anim_role(p, cfg, i), anim_holes_cb, f)) {
        /* Missing tiles: a cell that is near black here and lit in the
         * neighbouring frame. Seen after a channel change, and on the newest
         * slot or two while the origin is still ingesting them. */
        uint8_t n = anim_holes_bump(a, anim_stamp(p, i));
        if (n >= ANIM_HOLES_MAX_REJECTS) {
            ESP_LOGI(TAG, "%s: %s accepted after %u holes rejections (terminator?)",
                     p->name, (i >= 0 && i < a->ntimes) ? a->times[i] : "?", (unsigned)n);
            return false;                       /* entry kept: a later re-fetch of it stays accepted */
        }
        why = "has missing tiles";
    }
    if (why == NULL) {
        anim_holes_clear(a, anim_stamp(p, i));  /* it passed: the streak is over */
        return false;
    }
    ESP_LOGI(TAG, "%s: slot %s %s, will retry", p->name,
             (i >= 0 && i < a->ntimes) ? a->times[i] : "?", why);
    heap_caps_free(f->buf);
    f->buf = NULL;
    if (*src) {
        heap_caps_free(*src);
        *src = NULL;
    }
    return true;
}

/* Fetch a Cloud Cover frame whose CENTRED window crosses +-180, as TWO GetMaps
 * pasted side by side into one panel-sized RGB565 buffer.
 *
 * The parts are fetched and decoded STRICTLY IN SEQUENCE and each transient is
 * freed before the next one is asked for, so only one decode transient is ever
 * alive alongside the canvas (see ANIM_DECODE_TRANSIENT_SPLIT_BYTES below).
 *
 * A part whose returned size is not the one that was asked for would misalign
 * the seam, so it counts as a failure, the same rule the worldwide radar
 * basemap applies. AND SO DOES A FAILURE OF EITHER PART: half a satellite
 * picture over black is exactly the missing-tile artifact the holes gate exists
 * to catch, the gate would reject it one step later anyway (after a ring slot,
 * a bake and an insert had been spent on it), and dropping the whole frame is
 * the existing contract -- anim_fetch_frame() returning false. The newest stamp
 * is re-fetched on the next poll; history frames are optional by design.
 *
 * No compressed source is retained (there is no single document to retain).
 * image_page_ring_add() hashes the pixels for dedupe instead, and the ring's
 * no_src flag turns a later re-transform request into a refetch. */
static bool clouds_fetch_split(image_page_t *p, const app_config_t *cfg,
                               int i, const clouds_split_t *sp, image_frame_t *out)
{
    const int cw = CLOUDS_PX_W;
    const int ch = CLOUDS_PX_H;
    /* 1024x600x2 and both square sizes are multiples of 128. */
    uint8_t *canvas = heap_caps_aligned_calloc(128, 1, (size_t)cw * (size_t)ch * 2,
                                               MALLOC_CAP_SPIRAM);
    if (canvas == NULL) {
        ESP_LOGW(TAG, "%s: no PSRAM for the split canvas", p->name);
        return false;
    }
    for (int k = 0; k < sp->parts; k++) {
        char url[CLOUDS_URL_MAX];
        if (!clouds_frame_url_part(url, sizeof(url), cfg->weather_lat, cfg->weather_lon,
                                   cfg->clouds_zoom, cfg->clouds_channel, cfg->clouds_basemap,
                                   s_anim[p->src].stamps[i], sp, k)) {
            heap_caps_free(canvas);
            return false;
        }
        image_frame_t part = {0};
        esp_err_t err = image_fetch_custom(url, NULL, &part, anim_conn_get(p));
        if (err != ESP_OK || part.buf == NULL ||
            part.w != (uint16_t)sp->px_w[k] || part.h != (uint16_t)ch) {
            if (part.buf) heap_caps_free(part.buf);
            heap_caps_free(canvas);
            return false;
        }
        const size_t row = (size_t)sp->px_w[k] * 2;
        for (int y = 0; y < ch; y++) {
            memcpy(canvas + ((size_t)y * (size_t)cw + (size_t)sp->px_x[k]) * 2,
                   part.buf + (size_t)y * row, row);
        }
        heap_caps_free(part.buf);            /* before the NEXT part is fetched */
    }
    out->buf      = canvas;
    out->w        = (uint16_t)cw;
    out->h        = (uint16_t)ch;
    out->stamp_ms = esp_timer_get_time() / 1000;
    return true;
}

/* Fetch history frame @p i as decoded pixels, whichever source serves this
 * configuration. The worldwide source composes its own frame from tiles and has
 * no single compressed document, so it hands back no retained source bytes:
 * image_page_ring_add() falls back to hashing the pixels for dedupe, and a
 * crop / dark-mode change is a no-op on this source anyway (ring_bake skips
 * both), so nothing is lost by not retaining. Caller owns out->buf and *src on
 * success. */
static bool anim_fetch_frame(image_page_t *p, const app_config_t *cfg, const char *token,
                             int i, image_frame_t *out, uint8_t **src, size_t *src_len)
{
    *src = NULL;
    *src_len = 0;
    if (p->src == IMG_SRC_RADAR && radar_use_rainviewer(cfg)) {
        uint8_t *buf = NULL;
        uint16_t w = 0, h = 0;
        if (!rainviewer_build_frame(cfg, i, &buf, &w, &h)) {
            /* NAME the reason here: the caller's generic radar caption is
             * "Unknown radar area", which points a user with a dead network at
             * the Area setting. Same "only when empty" rule the caller uses, so
             * a more specific reason already written wins. An empty frame list
             * is the network being down or the document being unusable; past
             * that, the frame could not be composed. */
            if (out->error_msg[0] == '\0') {
                strlcpy(out->error_msg,
                        s_anim[p->src].ntimes <= 0 ? "No rain map frames"
                                                   : "Rain map fetch failed",
                        sizeof(out->error_msg));
            }
            return false;
        }
        out->buf = buf;
        out->w = w;
        out->h = h;
        out->stamp_ms = esp_timer_get_time() / 1000;
        return true;
    }
    if (p->src == IMG_SRC_CLOUDS) {
        /* A CENTRED Cloud Cover window that crosses +-180 cannot be served by
         * one GetMap: the request would ask for pixels off the end of the
         * world. Two requests, stitched at the antimeridian. Every other
         * location reports one part and falls through to the single-request
         * path below, byte for byte unchanged. */
        clouds_split_t sp;
        clouds_split(cfg->weather_lat, cfg->weather_lon, cfg->clouds_zoom, &sp);
        if (sp.parts == 2) {
            if (i >= s_anim[p->src].ntimes) return false;   /* same bound anim_frame_url applies */
            return clouds_fetch_split(p, cfg, i, &sp, out);
        }
    }
    char url[RADAR_WMS_URL_MAX];
    if (!anim_frame_url(p, cfg, token, i, url, sizeof(url))) return false;
    /* Both animated pages: every frame of this visit is another request to the
     * host this URL already named, so the page's slot skips the handshake. */
    return image_fetch_custom_retain(url, out, src, src_len, anim_conn_get(p)) == ESP_OK;
}

/* Fetch history frame @p i under generation @p gen and hand it to the ring
 * (accepted or rejected, the ring owns both buffers). Serialised on the fetch
 * gate. false when the fetch failed (older frames are optional). A Clouds frame
 * rejected as incomplete counts as fetched (true) so the backfill walks on to
 * the older, usually complete, slots; it flags retry_backfill so the slot is
 * tried again next poll. */
static bool anim_fetch_index(image_page_t *p, const app_config_t *cfg, const char *token,
                             int i, uint32_t gen)
{
    image_frame_t old = {0};
    uint8_t *src = NULL;
    size_t   src_len = 0;
    xSemaphoreTake(s_fetch_gate, portMAX_DELAY);
    bool ok = anim_fetch_frame(p, cfg, token, i, &old, &src, &src_len);
    xSemaphoreGive(s_fetch_gate);
    if (!ok) {
        if (old.buf) heap_caps_free(old.buf);
        /* src is NULL on every failure path of both producers. */
        return false;
    }
    if (anim_drop_incomplete(p, cfg, &old, &src, i)) {
        s_anim[p->src].retry_backfill = true;
        return true;
    }
    image_page_ring_add(p, &old, false, gen, src, src_len, anim_stamp(p, i), anim_role(p, cfg, i));
    return true;
}

/* Re-judge the ring's head (newest) slot once the ring has a settled neighbour
 * to judge it against, and drop it if it is partial.
 *
 * WHY THE HEAD NEEDS ITS OWN PASS: every page entry frees the ring, so the
 * newest frame — the one slot the origin is most likely to be still ingesting —
 * goes into an EMPTY ring, where anim_drop_incomplete() can find no neighbour
 * and waves it through. Nothing else ever looks at a frame again after it is
 * inserted, so that unverified frame stays for its whole ~1 h life in the loop.
 * Dropping it is enough to repair it: the stamp is no longer held, so the next
 * poll's unconditional newest fetch re-downloads it and the ring's
 * same-stamp/different-hash path installs the completed frame.
 *
 * AT MOST ONE DROP PER STAMP (judged_stamp). A check that keeps disagreeing
 * with a genuine frame then costs one re-fetch rather than a drop-and-refetch
 * loop for as long as that frame is newest; the counter is cleared on the next
 * activation, where the ring is rebuilt from empty and the head is unjudged
 * again. Runs on the page's poll task, where no insert is in flight, exactly
 * like image_page_ring_retransform_if_requested(). Costs no network. */
static void anim_rejudge_head(image_page_t *p, const app_config_t *cfg, uint32_t gen)
{
    anim_state_t *a = &s_anim[p->src];
    if (!anim_partial_gated(p, cfg)) return;
    if (image_page_ring_count(p) < 2) return;                    /* nothing to judge against */
    if (radar_frame_is_stale(gen, image_page_ring_gen(p))) return;
    uint32_t bad = image_page_ring_judge_head(p, anim_holes_cb);
    if (bad == 0 || bad == a->judged_stamp) return;
    a->judged_stamp = bad;                                       /* one attempt per stamp, hit or miss */
    if (!image_page_ring_drop_stamp(p, bad)) return;
    char ts[32];
    if (!clouds_time_format(ts, sizeof(ts), bad)) strlcpy(ts, "?", sizeof(ts));
    ESP_LOGI(TAG, "%s: head %s re-judged partial, dropped; refetch next poll", p->name, ts);
    /* The freshness early-return in net_poll_once() keys off this: zeroing it
     * removes any dependence on the ring also having become not-full. */
    a->last_push_ms = 0;
}

/* Rebuild the history behind the newest frame after a page activation: fetch
 * frame 1 upward through the frame_url hook and hand each to the ring (tail
 * append for radar; placed by stamp for Clouds), so the ring stays newest-first
 * without ever reordering. Frames are STAGGERED ~1 s apart rather than run back
 * to back: this board glitches the panel under sustained radio transmission
 * (see wifi_max_tx_dbm), and nine rapid TLS downloads are exactly that profile.
 * Stops early when the ring fills, a fetch fails (older frames are optional),
 * or the page is left mid-backfill. @p first is the first history index to
 * fetch: 1, or 2 for Clouds, whose caller has just fetched index 1 itself (one
 * attempt per stamp per poll). */
#define RADAR_BACKFILL_GAP_MS 1000

/* Transient PSRAM one frame decode needs on top of the frame itself: the stb
 * software path holds an RGB888 buffer (~1.55 MB) plus the RGB565 output
 * (~1.04 MB) at the same time. The hardware JPEG path needs only the latter;
 * the conservative figure is the one that has to hold. */
#define ANIM_DECODE_TRANSIENT_BYTES ((size_t)2600 * 1024)
/* Cloud Cover frames are baseline JPEG and decode on the hardware engine, which
 * now writes RGB888 (1.5x the frame) that is packed to RGB565 in place and
 * trimmed, so the extra over the frame itself is half a frame (~520 KB at
 * 720x720) plus the compressed download (~150-300 KB). 2.6 MB here was the
 * stb figure, and with the three 1 MB playback scratch buffers resident it
 * left the largest free block (~3.3 MB on dash4) permanently under the bar:
 * every optional fetch was refused, the newest slot was a GIBS blank, and the
 * page froze on one frame. */
#define ANIM_DECODE_TRANSIENT_HW_BYTES ((size_t)1024 * 1024)
/* A DATE-LINE SPLIT frame is different again: the panel-sized canvas is already
 * allocated and held while one part decodes, so the transient over the frame is
 * a near-panel-wide RGB888 buffer (up to 1.5x a frame, since a part can be
 * CLOUDS_PX_W-1 wide) plus that part's compressed download, not half a frame. The
 * two parts never coexist -- clouds_fetch_split() frees each before fetching
 * the next -- so this is one part, not two. Do NOT raise
 * ANIM_DECODE_TRANSIENT_HW_BYTES to cover it: that figure was lowered
 * deliberately (see above) and raising it would re-break every non-split
 * location. */
#define ANIM_DECODE_TRANSIENT_SPLIT_BYTES ((size_t)1900 * 1024)

/* PSRAM headroom for one more animated frame, and the ONE place the ring is
 * allowed to shrink. Without it the ring grows until the largest free block no
 * longer fits a decode; the decode then fails every poll, the spine backs off,
 * and the newest frame never updates again while the old ones keep animating.
 *
 * @p newest true = the frame the page exists to show: evict one frame from the
 * oldest end when the decode would not fit, and attempt it regardless (if it
 * still fails the existing backoff applies). false = an optional history frame:
 * check only, never evict — freeing history to fetch history just re-fills the
 * slot, and every extra download is radio time this panel pays for.
 * ponytail: `need` is the stb worst case (3.64 MB); the HW JPEG path needs
 * ~2.2 MB, so this can evict one frame more than strictly necessary. Tighten
 * per source if a shorter loop is ever noticed on a healthy heap. */
static bool anim_decode_headroom(image_page_t *p, bool newest)
{
    /* A panel-sized frame is the SAFE UPPER BOUND, not the typical slot: a
     * clouds frame is exactly 720x720x2, a radar slot is stored at its native
     * size (~660 KB for a cropped RIDGE tile, but ~1.04 MB for a worldwide
     * RainViewer composite, which is built at the panel size and so already
     * sits at this bound) and the panel-width scale happens per playback step
     * in the page, not per fetched frame. Erring high here is
     * deliberate — it makes the headroom check reject slightly early rather than
     * let a decode fail. */
    size_t transient = ANIM_DECODE_TRANSIENT_BYTES;
    if (p->src == IMG_SRC_CLOUDS) {
        /* Same pure call the fetch makes (no allocation, no network), so the
         * reserve and the fetch can never disagree about which shape this
         * location is. */
        const app_config_t *cfg = app_config_get();
        clouds_split_t sp;
        clouds_split(cfg->weather_lat, cfg->weather_lon, cfg->clouds_zoom, &sp);
        transient = (sp.parts == 2) ? ANIM_DECODE_TRANSIENT_SPLIT_BYTES
                                    : ANIM_DECODE_TRANSIENT_HW_BYTES;
    }
#if CONFIG_NINA_FAMILY_LANDSCAPE
    transient = anim_transient_scaled(transient, screen_w(), screen_h());
#endif
    const size_t need = (size_t)screen_w() * screen_h() * 2 + transient;
    if (!newest) {
        if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= need) return true;
        ESP_LOGW(TAG, "%s backfill stopped: PSRAM headroom", p->name);
        return false;
    }
    /* At most ONE drop per poll: freed holes rarely coalesce into one block, so
     * a loop could collapse a 10-frame ring in a single poll. If one drop is not
     * enough the decode fails, the spine backs off, and the next poll drops the
     * next frame; the ring converges over a few intervals instead of at once. */
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < need &&
        image_page_ring_drop_oldest(p)) {
        ESP_LOGI(TAG, "%s ring: dropped oldest frame for decode headroom, %d left",
                 p->name, image_page_ring_count(p));
    }
    return true;
}

static void anim_backfill(image_page_t *p, const app_config_t *cfg, int first)
{
    int cap = image_page_ring_capacity(p);
    if (cap <= 1) return;                       /* frames == 1: a still, no ring */

    /* Generation FIRST, token second: the config write lands before the ring
     * reset bumps the generation, so this order can never pair an old token
     * with the new generation (see radar_frame_is_stale in radar_play.h). */
    uint32_t gen = image_page_ring_gen(p);
    char token[16];
    image_page_radar_token(cfg, token, sizeof(token));

    for (int i = first; i < cap; i++) {
        if (!atomic_load(&p->poll_gate)) break;             /* page left / un-warmed */
        /* A stamped frame the ring already holds costs no download -- EXCEPT
         * for the newest three, which the origin may still have been ingesting
         * when they were accepted. Re-fetching lets the ring's
         * same-stamp/different-hash path replace such a slot in place; an
         * unchanged slot hashes equal and is dropped as a duplicate. The
         * ring-full break is what ENDS this loop, so it is asked second: a
         * replacement does not grow the ring and must not be blocked by it.
         *
         * This exemption only ever runs when a backfill runs (activation, or a
         * rejected slot), so it is NOT what covers a steady-state poll —
         * net_poll_once() re-fetches indices 1..2 itself for the same reason,
         * and anim_rejudge_head() covers the head. Here it just keeps a
         * rebuild from re-using a slot the last visit left unverified. */
        bool held = image_page_ring_has_stamp(p, anim_stamp(p, i));
        if (held && i > 2) continue;
        if (!held && image_page_ring_count(p) >= cap) break;   /* ring full */
        /* Times list exhausted (short clouds list, KHDC on styles 1/2): the
         * history simply ends here. Checked BEFORE the delay, no warning.
         * Radar style 0 (RIDGE _i.gif) has no list and is never exhausted --
         * but the worldwide source IS list-driven and the automatic distance
         * rule can select it at style 0 too (rainviewer_selected()), so it is
         * excluded from the exemption or the loop would burn a gap delay per
         * missing frame and log a spurious stop. */
        if (!(p->src == IMG_SRC_RADAR && cfg->radar_map_style == 0 &&
              !radar_use_rainviewer(cfg)) &&
            i >= s_anim[p->src].ntimes) break;
        vTaskDelay(pdMS_TO_TICKS(RADAR_BACKFILL_GAP_MS));
        /* Superseded mid-backfill (region/frame-count/crop change, page leave).
         * image_page_ring_add() would reject these frames anyway; bailing here
         * stops us DOWNLOADING them. This loop lives ~9 s, so without it a
         * region switch costs up to eight more TLS fetches for a region nobody
         * is looking at — and sustained radio transmission is what glitches
         * this panel (see wifi_max_tx_dbm). Placed after the delay so it gates
         * every fetch, including the first. */
        if (radar_frame_is_stale(gen, image_page_ring_gen(p))) {
            ESP_LOGI(TAG, "%s backfill superseded at frame %d", p->name, i);
            return;
        }

        /* Service a crop / dark-mode / Red-Night change BETWEEN frames rather
         * than after the whole backfill. This loop lives ~9 s for ten frames and
         * far longer when fetches are slow; the request used to wait for the
         * next net_poll_once(), which is why a logged change took 18.4 s to
         * reach the ring. Here it converges within one backfill gap.
         *
         * No second flag and no early exit: this is the SAME request the poll
         * entry consumes, taken with an atomic exchange so it cannot be serviced
         * twice or dropped, and the loop simply continues afterwards — every
         * remaining frame is still fetched, in order, and each is baked live
         * under the settings that just won. Safe to call from here: it runs on
         * this task, and no insert is in flight at this point in the loop. */
        image_page_ring_retransform_if_requested(p);

        /* Optional history frame: only fetch it if its decode can actually land
         * (one WARN per backfill attempt, and polls are interval-spaced). */
        if (!anim_decode_headroom(p, false)) break;

        if (!anim_fetch_index(p, cfg, token, i, gen)) {
            ESP_LOGW(TAG, "%s backfill stopped at frame %d", p->name, i);
            break;
        }
    }
    ESP_LOGI(TAG, "%s ring: %d/%d frames", p->name, image_page_ring_count(p), cap);
}

static bool net_poll_once(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    const app_config_t *cfg = app_config_get();
    bool manual = atomic_exchange(&p->manual_fetch, false);
    bool animated = image_src_is_animated(p->src);

    /* Animated pages, in this order and BEFORE anything can insert a frame this
     * pass:
     *   1. a ring teardown image_page_ring_invalidate() had to defer because the
     *      display lock was busy (the generation bump already landed, so the ring
     *      is only stale, never mixed) — running it here, ahead of the fetch
     *      below, is what keeps a frame under the NEW settings from joining old
     *      ones. A no-op unless a lock timeout actually happened;
     *   2. a pending crop / dark-mode / Red-Night change, which re-derives the
     *      ring from each frame's retained compressed bytes. Runs BEFORE the
     *      freshness early-return below (a full, fresh ring is exactly when it is
     *      needed) and costs no network.
     * Both are no-ops for the single-frame sources. */
    image_page_ring_reset_if_requested(p);
    image_page_ring_retransform_if_requested(p);

    /* A frame that is still within its interval (a warm/prefetched frame on
     * page entry, or a wake that was not a manual/config request) needs no
     * download. */
    int64_t now_ms = esp_timer_get_time() / 1000;
    int64_t age_ms = 0;
    bool have = false;
    if (animated) {
        /* Ring frames live in the ring, not p->frame. "Have" means the ring is
         * FULL: a partly-built ring must keep polling so the backfill below
         * gets its chance, whatever the interval says. */
        have = image_page_ring_count(p) >= image_page_ring_capacity(p);
        age_ms = now_ms - s_anim[p->src].last_push_ms;
    } else if (xSemaphoreTake(p->frame_mux, pdMS_TO_TICKS(200)) == pdTRUE) {
        have = (p->frame.buf != NULL);
        age_ms = now_ms - p->frame.stamp_ms;
        xSemaphoreGive(p->frame_mux);
    }
    if (have && !manual && age_ms < (int64_t)image_page_interval_ms(p)) return true;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* A new attempt the user asked for: the reason of the last one is spent.
     * Clearing it takes the "Could not load" state down. */
    if (manual && image_page_shows_error(p->src)) image_page_set_error(p, "");
#endif

    /* Loading overlay: manual request, or nothing on screen yet (page entry
     * without a warm frame). Periodic refreshes over a good frame never flash it. */
    char label[48];
    image_page_label(p, label, sizeof(label));
    bool show_wait = false;
    if (atomic_load(&p->active) && bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
        if (manual || !image_page_has_image(p)) {
            nina_wait_overlay_show("Loading image...", label[0] ? label : NULL);
            nina_wait_overlay_set_progress(-1);
            show_wait = true;
        }
        bsp_display_unlock();
    }

    image_frame_t fresh = {0};
    esp_err_t err;
    /* Ring generation for an animated fetch, captured BEFORE the token/times
     * are resolved below and handed to image_page_ring_add() so a frame that
     * finishes downloading after a region switch is rejected instead of mixed
     * into the new ring. Unused by the single-frame sources. */
    uint32_t ring_gen = image_page_ring_gen(p);
    /* Animated pages retain their compressed source bytes so the ring can be
     * re-derived locally on a crop/dark-mode/theme change. Ownership passes to
     * image_page_ring_add(); NULL on every other path and on any error. */
    uint8_t *ring_src = NULL;
    size_t   ring_src_len = 0;
    /* Token resolved per fetch and never written back to config (a poll task
     * must not persist config). Radar only; "" for the others. */
    char token[16] = "";
    if (p->src == IMG_SRC_RADAR) image_page_radar_token(cfg, token, sizeof(token));
    /* Make room for THIS decode before taking the fetch gate (the drop takes the
     * display lock, which must never be held under the gate). The newest frame
     * is attempted either way; the ring gives up its oldest slots to let it. */
    if (animated) anim_decode_headroom(p, true);
    /* Serialize the fetch+decode across the six pollers (see s_fetch_gate).
     * A page that was left/un-warmed while we waited needs no extra test here:
     * image_page_commit_frame() retains the frame either way, and the resident
     * cap frees it if the budget is exceeded. */
    xSemaphoreTake(s_fetch_gate, portMAX_DELAY);
    switch (p->src) {
        case IMG_SRC_GOES:
            err = cfg->goes_region[0] ? image_fetch_goes(cfg->goes_region, &fresh) : ESP_FAIL;
            break;
        case IMG_SRC_SOLAR:
            err = image_fetch_solar(image_page_solar_band(cfg), &fresh);
            break;
        case IMG_SRC_RADAR:
        case IMG_SRC_CLOUDS: {
            /* The times refresh is a network op, so it stays inside s_fetch_gate
             * with the frame fetch. Frame 0 is the newest. The radar token
             * passed image_page_radar_token() and radar_wms_frame_url()
             * re-checks its alphabet, so the _loop.gif ban holds on this path. */
            /* Clouds stamps are derived from wall clock; before SNTP has
             * answered the DescribeDomains window and the fallback would both
             * be 1970 and GIBS would serve a blank frame filed as unstamped.
             * Fail the poll instead (the spine backoff retries). Same
             * threshold as the Moon page's clock test. */
            if (p->src == IMG_SRC_CLOUDS && time(NULL) <= (time_t)1577836800) {
                strlcpy(fresh.error_msg, "Waiting for clock", sizeof(fresh.error_msg));
                err = ESP_ERR_INVALID_STATE;
                break;
            }
            anim_refresh_times(p, cfg, token);
            if (!anim_fetch_frame(p, cfg, token, 0, &fresh, &ring_src, &ring_src_len)) {
                /* Only NAME the failure when the producer did not: a URL that
                 * could not be built, or a RainViewer frame that was not
                 * composed, leave error_msg empty. image_fetch_custom_retain()
                 * writes its own reason ("Fetch failed", "Decode failed", "Out
                 * of memory") and that is the more useful caption, so it wins. */
                if (fresh.error_msg[0] == '\0') {
                    strlcpy(fresh.error_msg, p->src == IMG_SRC_RADAR ? "Unknown radar area"
                                                                      : "No satellite frames",
                            sizeof(fresh.error_msg));
                }
                err = ESP_ERR_INVALID_ARG;
            } else {
                err = ESP_OK;
            }
            break;
        }
        default:   /* IMG_SRC_CUSTOM */
            /* image_fetch_custom() rejects an empty URL without filling in a
             * reason, so name it here; image_page_set_error() below stores it
             * and the page renders it as the caption. */
            if (cfg->custom_image_url[0] == '\0') {
                strlcpy(fresh.error_msg, "No URL configured", sizeof(fresh.error_msg));
                err = ESP_ERR_INVALID_ARG;
            } else {
                /* Optional user-supplied request header (empty = none), for a
                 * source behind an API key or bearer token. */
                err = image_fetch_custom(cfg->custom_image_url, cfg->custom_image_header, &fresh, NULL);
            }
            break;
    }
    xSemaphoreGive(s_fetch_gate);

    if (err == ESP_OK) {
        if (animated) {
            /* Newest frame at the head; a re-served identical still is deduped
             * inside _add. Only then rebuild the history (outside the fetch
             * gate, which the backfill re-takes per download). A Clouds slot
             * GIBS has not finished ingesting is dropped instead of inserted:
             * expected while the newest slot fills in, so no caption, no toast,
             * and the poll still counts as a success (no backoff); last_push_ms
             * is left alone so the next poll re-fetches it. */
            anim_state_t *a = &s_anim[p->src];
            if (anim_drop_incomplete(p, cfg, &fresh, &ring_src, 0)) {
                if (show_wait && bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
                    nina_wait_overlay_hide();
                    bsp_display_unlock();
                }
            } else {
                image_page_ring_add(p, &fresh, true, ring_gen, ring_src, ring_src_len, anim_stamp(p, 0), anim_role(p, cfg, 0));
                a->last_push_ms = esp_timer_get_time() / 1000;
            }
            /* Ring pages never go through image_page_commit_frame(), which is
             * what clears p->frame.error_msg for every other source (it assigns
             * the whole zeroed `fresh`). Without this, one transient failure
             * latches the error caption forever: image_page_render_frame()
             * checks the error branch BEFORE the ring branch, so every later
             * activation repaints the stale reason until the first frame lands. */
            image_page_set_error(p, "");
            /* Consume the incomplete-slot retry BEFORE this pass's fetches so a
             * slot rejected below is retried on the NEXT poll, never twice now. */
            bool retry = a->retry_backfill;
            a->retry_backfill = false;
            /* THE NEWEST THREE, ON EVERY POLL — CLOUDS ONLY. GIBS serves the
             * newest one or two slots partially at first (black rectangles
             * until every tile is ingested), and index 0 above is the only one
             * re-fetched unconditionally; the backfill's matching exemption
             * runs only after an activation or a rejection, so on a
             * steady-state poll with a full ring nothing used to re-examine
             * indices 1 and 2 and a partial that aged past index 0 stayed for
             * its whole life in the loop. The ring replaces a held stamp whose
             * bytes changed and drops it when identical.
             *
             * NOT extended to radar styles 1/2, deliberately. A re-fetch is NOT
             * cheap — image_fetch_custom_retain() downloads AND decodes, and
             * image_page_ring_add() bakes, before the hash comparison that
             * drops the duplicate — so each one costs a full 2.6 MB decode
             * transient. At the Clouds interval floor (300 s) three of those
             * per poll is affordable; at the radar floor (120 s) it is not, and
             * NCEP partials are cosmetic on a map that is black by design.
             * Radar keeps index 0 plus the backfill exemption and the head
             * re-judge. See the report's ESCALATION on making this hash-first.
             *
             * Headroom-gated exactly like the backfill: an optional re-fetch
             * must never be the decode that fails on a fragmented heap.
             * Staggered the same way too — sustained radio transmission is what
             * glitches this panel. */
            if (p->src == IMG_SRC_CLOUDS) {
                for (int i = 1; i <= 2 && atomic_load(&p->poll_gate); i++) {
                    if (i >= a->ntimes) break;             /* short times list */
                    /* Index 1 is the frame that actually shows while GIBS still
                     * serves index 0 blank, so it may evict like the newest
                     * fetch; index 2 stays optional (check only). */
                    if (!anim_decode_headroom(p, i == 1)) break;
                    vTaskDelay(pdMS_TO_TICKS(RADAR_BACKFILL_GAP_MS));
                    anim_fetch_index(p, cfg, token, i, ring_gen);
                }
            }
            bool take = image_page_ring_backfill_take(p);
            /* An activation means the ring was rebuilt from empty: the last
             * visit's head verdict and every rejection streak are spent. */
            if (take) {
                a->judged_stamp = 0;
                memset(a->holes, 0, sizeof(a->holes));
            }
            if (take || retry) {
                /* Clouds fetched 1 and 2 just above (one attempt per stamp per
                 * poll), so its history starts at 3; radar still starts at 1. */
                anim_backfill(p, cfg, p->src == IMG_SRC_CLOUDS ? 3 : 1);
            }
            /* Last, with the ring at its most complete this pass: give the head
             * the neighbour it never had at insert. */
            anim_rejudge_head(p, cfg, ring_gen);
            image_page_ring_settle(p, ring_gen);
        } else {
            image_page_commit_frame(p, &fresh, false);
        }
        return true;
    }
    /* No link yet means no fetch could have worked; naming the source would
     * blame the wrong thing. Moon never reaches here (it renders locally on
     * moon_poll_once), so this only ever covers network sources. */
    image_page_set_error(p, !net_sta_has_ip() ? "Waiting for WiFi"
                            : (fresh.error_msg[0] ? fresh.error_msg : "Fetch failed"));
    if (show_wait) {
        if (bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
            nina_wait_overlay_hide();
            bsp_display_unlock();
        }
        /* A not-yet-synced clock is expected right after boot, not a failure
         * worth a toast; the caption already says "Waiting for clock". */
        if (err != ESP_ERR_INVALID_STATE) {
            nina_toast_show(TOAST_WARNING, "Failed to load image");
        }
    }
    return false;
}

/* Animated-page park point. The other consumption site for a deferred ring
 * teardown is the top of net_poll_once(), which only runs while the page is
 * gated ON — and the invalidate that had to defer often comes from
 * image_page_disable(), which closes that gate immediately. Without this hook a
 * lock timeout on the disable path would hold the whole ring (6-10 MB of PSRAM)
 * until the page was enabled again. Blocking here is free: nothing renders on
 * this task while parked, and no insert can be in flight (image_page_ring_add
 * runs only on this task, and only from net_poll_once). */
static void anim_on_park(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    image_page_ring_reset_if_requested(p);
    /* The cached coastline map is another panel-sized PSRAM buffer, held for as
     * long as the ring is. Free it at the same seam. */
    if (p->src == IMG_SRC_RADAR) rainviewer_release();
    /* A drained keep-alive slot parks its socket OPEN, so this page's frame
     * connection must not survive the page going away. */
    anim_conn_close(p);
}

/* ---- Moon ---- */

/* Safe release point: nothing renders on this task while parked. The gate
 * also closes for ota_in_progress while the Moon page is still ACTIVE; in
 * that case the LVGL descriptor may still borrow s_ppa_out[] (only
 * image_page_release_lvgl on page HIDE drops it), so the drag/PPA scratch has
 * to stay. The tgx texture is never handed to LVGL, so it is dropped either
 * way -- and it MUST be, because on_park fires only on running->parked, so a
 * page leave that happens later in the same OTA park would never re-fire it
 * and the ~1 MB would stay allocated for the whole update. */
static void moon_on_park(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    /* OTA park on a visible Moon page: free the texture (moon_sphere_init() at
     * the top of moon_poll_once re-decodes it lazily), keep the scratch. */
    if (atomic_load(&p->active)) { moon_sphere_deinit(); return; }
    moon_sphere_deinit();       /* ~1MB cached lunar texture */
    moon_drag_buffers_free();   /* drag color/z + PPA ping-pong */
    moon_drag_reset();
    s_moon_light_mix = 0.0f;
    ESP_LOGI(TAG, "Moon page parked: freed texture + drag buffers");
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Stars and glow across the whole panel, behind the square picture of the Moon.
 * Drawn here, off the display lock, and only when the style, the place of the
 * Moon or Red Night changed. Also tells the renderer which part of this sky its
 * picture covers, so the two join without an edge. */
static void moon_sky_update(image_page_t *p, uint8_t style)
{
    if (!bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) return;
    const image_rect_t box = p->box;
    const uint32_t shown = p->back_key;
    bsp_display_unlock();

    const int w = screen_w(), h = screen_h();
    moon_sphere_set_sky(w, h, box.x, box.y, box.w);
    const uint32_t key = 0x80000000u | (image_red_remap_active() ? 0x40000000u : 0u) |
                         ((uint32_t)style << 16) | (uint16_t)box.x;
    if (key == shown || !atomic_load(&p->active)) return;

    uint16_t *px = NULL;
    if (style != 0) {
        px = heap_caps_aligned_alloc(128, (size_t)w * h * 2, MALLOC_CAP_SPIRAM);
        if (!px) {
            ESP_LOGW(TAG, "no PSRAM for the full-screen Moon sky");
            return;
        }
        moon_sphere_draw_sky(px, style);
        image_red_remap_rgb565(px, (size_t)w * h);
    }
    if (bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
        if (atomic_load(&p->active)) {
            image_page_backdrop_set(p, px, w, h, key);
            px = NULL;                       /* the page owns it now */
        }
        bsp_display_unlock();
    }
    if (px) heap_caps_free(px);
}
#endif

static bool moon_poll_once(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    const app_config_t *cfg = app_config_get();

    /* The Moon renders locally; a manual request just means "render now". */
    atomic_exchange(&p->manual_fetch, false);
    /* Disc size for every render below (drag frames included). */
    moon_sphere_set_ortho(image_page_moon_ortho(p));

    time_t now;
    time(&now);
    bool time_valid = (now > (time_t)1577836800);   /* >= 2020-01-01 UTC */
    bool moon_ready = moon_sphere_init();
#if CONFIG_NINA_FAMILY_LANDSCAPE
    moon_sky_update(p, cfg->moon_bg_style);
#endif
    if (!time_valid || !moon_ready) return true;    /* interval_cb sleeps 3 s while the clock is invalid */

    double lat = cfg->moon_lat, lon = cfg->moon_lon;
    if (lat == 0.0 && lon == 0.0) { lat = cfg->weather_lat; lon = cfg->weather_lon; }
    moon_state_t live;
    moon_compute(now, lat, lon, &live);
    /* Keep the overlay's rise/set cache warm here - Core 0, no display lock
     * held. moon_overlay_info() must never run this scan itself. */
    moon_rise_set_refresh();

    /* Interactive drag-to-rotate: while a finger is down OR the disc is
     * still easing back to the live sky orientation after release, render
     * small frames in realtime and PPA hardware-upscale them to fill the
     * panel. The touch handlers in ui/nina_image_page.c notify this task on
     * press/release, so the outer ulTaskNotifyTake wakes us; this inner
     * loop owns the realtime frames and SELF-SPINS (it does not wait on
     * notifications) until moon_drag_settled() — i.e. the finger is up AND
     * the eased orientation is home — then falls through to the crisp
     * full-res resting render (crossfaded in for a smooth handoff).
     *
     * Architecture (per-frame, zero heap alloc):
     *   1. ease current orientation toward the finger target (per-frame
     *      exp while dragging; TIME-based ease-out during the settle so it
     *      reads smooth at any framerate instead of jumping home);
     *   2. render the sphere at the single touch size (240px, 96x48
     *      tessellation) into PERSISTENT scratch (no alloc);
     *   3. PPA hardware-upscale 240->720 (exact 3.0x) into a ping-pong
     *      output buffer, then show_borrowed it at scale 1.0 (no copy),
     *      taking the display lock only around the LVGL swap.
     * The render + PPA run OUTSIDE the display lock so the UI task is
     * blocked for the minimum time. Every drag frame (active, hold, and
     * settle) uses the configured drag lighting mode; EXPLORE is
     * crossfaded in over MOON_LIGHT_FADE_MS on touch-down and back out
     * once the disc is home (see step 2 below), so the final crisp
     * native-720 resting frame (true phase) matches the last drag frame.
     * If PPA or the buffers are unavailable, the loop falls
     * back to a software-scaled render so it degrades instead of crashing. */
    /* Whether the drag loop body actually ran. Sampling moon_drag_settled()
     * up front is unreliable: a press+release can complete before this task
     * wakes, leaving settled() already true so the loop never executes. We
     * set this inside the loop instead, so the post-settle resting commit
     * fires whenever a drag frame was actually put on screen. Declared
     * OUTSIDE the for(;;) below so it intentionally persists across outer
     * iterations: once any drag frame has run it stays true, so the grace
     * window fires after every drag including re-grabs. */
    bool ran_drag = false;
    /* Set when the inner render loop breaks because a free-spin hold is
     * active (finger up, disc held at its spun orientation). Drives the
     * dedicated hold-wait block below instead of the normal resting commit.
     * Re-evaluated each outer iteration. */
    bool freespin_hold = false;
    if (!moon_drag_settled()) {
        /* Lazy one-time allocation of the drag scratch + PPA output
         * (PSRAM, 128-byte aligned for the cache line). The color buffer
         * is 240+GUARD_ROWS tall (the guard rows absorb the SRM bottom-edge
         * upscale over-read; see the buffer-block comment above); the zbuf
         * is plain 240px (not DMA-read by PPA). The two 720x720 PPA-output
         * buffers ping-pong. All freed on page leave via
         * moon_drag_buffers_free(). This runs ONCE on entry (before the
         * for(;;) below); the inner "if any buffer NULL" guard makes it a
         * no-op when the buffers already exist, so a re-grab that loops back
         * into the drag while-loop never re-allocates. */
        if (!s_drag_color || !s_drag_zbuf || !s_ppa_out[0] || !s_ppa_out[1]) {
            size_t row_bytes  = (size_t)moon_drag_sz() * 2;
            size_t color_sz   = ((size_t)moon_drag_sz() + MOON_DRAG_GUARD_ROWS) * row_bytes;
            color_sz = (color_sz + 127) & ~(size_t)127;   /* 248*480=119040, already 128-aligned */
            size_t zbuf_sz    = (size_t)moon_drag_sz() * row_bytes;
            zbuf_sz  = (zbuf_sz + 127) & ~(size_t)127;
            size_t out_sz     = (size_t)screen_size() * screen_size() * 2;   /* 720*720*2 = 128-aligned */
            moon_drag_buffers_free();   /* drop any partial alloc first */
            s_drag_color = (uint16_t *)heap_caps_aligned_alloc(128, color_sz, MALLOC_CAP_SPIRAM);
            s_drag_zbuf  = (uint16_t *)heap_caps_aligned_alloc(128, zbuf_sz, MALLOC_CAP_SPIRAM);
            s_ppa_out[0] = (uint16_t *)heap_caps_aligned_alloc(128, out_sz, MALLOC_CAP_SPIRAM);
            s_ppa_out[1] = (uint16_t *)heap_caps_aligned_alloc(128, out_sz, MALLOC_CAP_SPIRAM);
            if (!s_drag_color || !s_drag_zbuf || !s_ppa_out[0] || !s_ppa_out[1]) {
                ESP_LOGE(TAG, "moon drag buffer alloc failed; falling back to software scale");
                moon_drag_buffers_free();   /* drop the partial set; loop uses the SW fallback */
            } else {
                /* Zero the guard rows below the 240 valid rows and flush
                 * them to PSRAM ONCE (C2M) so the SRM bottom-edge over-read
                 * samples our own black memory, not adjacent heap. The
                 * per-frame render writes only rows 0..239, so the guard
                 * rows stay zeroed and this never repeats. Offset/length
                 * are both 128-aligned (115200 / 3840). */
                uint8_t *guard = (uint8_t *)s_drag_color +
                                 (size_t)moon_drag_sz() * row_bytes;
                size_t   guard_bytes = (size_t)MOON_DRAG_GUARD_ROWS * row_bytes;
                memset(guard, 0, guard_bytes);
                esp_cache_msync(guard, guard_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
            }
        }
    }

    /* Outer loop wraps the drag/settle while-loop and a post-settle GRACE
     * window. The grace hold (MOON_DRAG_REST_GRACE_MS) makes the reset less
     * eager: after the disc eases home we wait briefly, and if the user
     * starts a NEW touch within that window we `continue` to re-enter the
     * drag while-loop and track the finger immediately, SKIPPING the
     * expensive crisp resting render + crossfade entirely. Only when the
     * full grace window elapses with no re-touch do we break out to commit
     * the resting frame (genuine rest -> smooth eased settle + crossfade is
     * preserved). A new touch makes moon_drag_settled() false again, so
     * re-entering the while-loop resumes tracking with no special-casing. */
    for (;;) {
    /* Seed the per-frame dt clock for the time-based settle ease. Keep
     * this immediately before the loop (after the scratch alloc above) so
     * the first settle frame's dt is a true frame interval and never folds
     * in one-time alloc latency. Re-seeded each outer iteration so a
     * re-touch's first settle frame gets a true dt. */
    int64_t prev_frame_us = esp_timer_get_time();
    freespin_hold = false;   /* re-evaluated for this outer iteration */
    /* Loop while the disc is away from home OR the explore lighting is
     * still fading out: once the disc is home, EXPLORE mode keeps
     * rendering a few frames at yaw=pitch=0 with the mix easing to 0 so
     * the lit->true-phase handoff is a crossfade, not a switch. The
     * resting render below is then identical to the last frame. */
    while (!moon_drag_settled() || s_moon_light_mix > 0.0f) {
        if (!atomic_load(&p->active)) break;
        ran_drag = true;   /* a drag frame is about to be shown */
        int64_t frame_t0 = esp_timer_get_time();
        float dt_ms = (float)(frame_t0 - prev_frame_us) / 1000.0f;
        prev_frame_us = frame_t0;

        /* 1. Ease current orientation toward the finger target. While the
         * finger is down, use the responsive per-frame alpha. After release
         * (settle), derive a framerate-independent ease-out alpha from the
         * frame dt so the snap-back always takes ~MOON_DRAG_SETTLE_MS and
         * reads smooth even at ~14fps (a fixed per-frame alpha would finish
         * in 2-3 frames and look like a jump). */
        bool active = moon_drag_active();
        float alpha;
        if (active) {
            alpha = MOON_DRAG_EASE_A;
        } else {
            /* tau so ~95% of the distance is covered in SETTLE_MS:
             * alpha = 1 - exp(-dt/tau), tau = SETTLE_MS/3. */
            float tau   = (float)MOON_DRAG_SETTLE_MS / 3.0f;
            alpha = 1.0f - expf(-dt_ms / tau);
            if (alpha < 0.02f) alpha = 0.02f;   /* never fully stall */
            if (alpha > 1.0f)  alpha = 1.0f;
        }
        moon_drag_advance(alpha);
        float yaw, pitch; moon_drag_get(&yaw, &pitch);

        /* 2. Lighting for this frame. The configured drag mode applies to
         * EVERY frame of the interaction (finger down, follow-through, hold,
         * ease home). EXPLORE is not switched on/off but CROSSFADED: the
         * mix ramps 0->1 over MOON_LIGHT_FADE_MS on touch-down, holds at 1
         * while the disc is away from home (so it stays fully lit through
         * release, hold and the return), and ramps back to 0 once the disc
         * is home, dissolving the terminator back in before the resting
         * commit. TRUE_PHASE and SURFACE_LOCKED render their own mode with
         * mix 0 (SURFACE_LOCKED's sun = R_drag*R_sky*sun_body equals true
         * phase at yaw=pitch=0, so it converges with no pop). The render
         * SIZE is the single touch size (240) for the whole interaction —
         * active and settle — because 240->720 is an exact 3.0x PPA ratio. */
        moon_light_mode_t cfg_light = (moon_light_mode_t)cfg->moon_drag_light_mode;
        bool  explore  = (cfg_light == MOON_LIGHT_EXPLORE);
        bool  want_lit = explore && !moon_drag_settled();
        float mix_step = dt_ms / (float)MOON_LIGHT_FADE_MS;
        s_moon_light_mix += want_lit ? mix_step : -mix_step;
        if (s_moon_light_mix < 0.0f) s_moon_light_mix = 0.0f;
        if (s_moon_light_mix > 1.0f) s_moon_light_mix = 1.0f;
        /* Base mode for the mixed render: EXPLORE fades over TRUE_PHASE. */
        moon_light_mode_t light = explore ? MOON_LIGHT_TRUE_PHASE : cfg_light;

        /* Free-spin hold: after a rotate-release in free-spin mode the
         * disc holds its spun orientation, so moon_drag_settled() never
         * becomes true and this loop would busy-render an identical frame
         * for the whole hold window. Wait until the eased CURRENT has
         * actually converged onto the spun TARGET (moon_drag_advance, run
         * above each frame, is still easing it there) before breaking;
         * otherwise we would lock in a half-eased orientation as the crisp
         * held frame and the disc would visibly snap after lift. In EXPLORE
         * also wait for the lighting fade-in to finish, since the crisp held
         * frame is rendered at full explore (mix 1) and must not pop. Once
         * converged, break to the hold-wait below (which sleeps instead of
         * re-rendering). */
        if (!active && moon_drag_freespin_converged() &&
            (!explore || s_moon_light_mix >= 1.0f)) {
            freespin_hold = true;
            break;
        }

        bool shown = false;
        if (s_drag_color && s_drag_zbuf && s_ppa_out[0] && s_ppa_out[1]) {
            /* Render 240px into persistent scratch — NO per-frame alloc. */
            uint16_t *fimg = moon_sphere_render_into(
                moon_drag_sz(), moon_drag_sz(), &live,
                MOON_DRAG_SECTORS, MOON_DRAG_STACKS, cfg->moon_bg_style,
                yaw, pitch, light, s_moon_light_mix, s_drag_color, s_drag_zbuf);
            if (fimg) {
                /* Red Night: recolour the 240px SOURCE, not the 720 PPA
                 * output. The remap is per-pixel and the upscale linear, so
                 * they commute — same result for 1/9th the pixels (57,600 vs
                 * 518,400) every drag frame. The scratch is fully re-rendered
                 * each frame, so this never compounds. */
                bool red = image_red_remap_active();
                if (red) {
                    image_red_remap_rgb565_force(
                        fimg, (size_t)moon_drag_sz() * moon_drag_sz());
                }

                /* PPA hardware-upscale 240->720 (exact 3.0x) into the
                 * ping-pong output buffer NOT currently on screen. No
                 * memset (every output pixel is written) and the blocking
                 * PPA handles cache coherency both ways, so the buffer is
                 * coherent for LVGL read on return. */
                int ping = s_ppa_ping;
                uint8_t *out = ppa_scale_rgb565_into_noclear(
                    (const uint8_t *)fimg, moon_drag_sz(), moon_drag_sz(),
                    moon_drag_sz() /* stride in pixels */,
                    moon_fit_sz(), moon_fit_sz(),
                    (uint8_t *)s_ppa_out[ping],
                    (size_t)screen_size() * screen_size() * 2, NULL);
                if (out) {
                    /* Point the LVGL descriptor straight at the 720 buffer
                     * (no copy) at scale 1.0. Lock held only around the
                     * swap. The ping-pong guarantees we never overwrite the
                     * buffer LVGL is flushing. */
                    if (bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
                        image_page_show_borrowed(p, s_ppa_out[ping], moon_fit_sz(), moon_fit_sz());
                        bsp_display_unlock();
                    }
                    s_ppa_ping ^= 1;   /* flip: PPA writes the other buffer next frame */
                    shown = true;
                }
                /* PPA failed: fall through to the software-scale fallback
                 * below using the SAME already-rendered 240px scratch.
                 * Skipped under red night — the scratch is already remapped
                 * and show_scaled() remaps its own copy again, which would
                 * double-darken it; leaving `shown` false hands the frame to
                 * the fresh-render fallback below, which remaps exactly once. */
                if (!shown && !red && bsp_display_lock(LVGL_LOCK_TIMEOUT_MS)) {
                    image_page_show_scaled(p, fimg, moon_drag_sz(), moon_drag_sz());
                    bsp_display_unlock();
                    shown = true;
                }
            }
        }

        if (!shown) {
            /* Buffers unavailable (alloc failed): render to a fresh PSRAM
             * buffer and let image_page_commit_frame() software-scale it.
             * Degrades gracefully. NOTE: unlike the PPA happy path, this
             * exceptional fallback does ~2 allocs/frame (the fresh
             * moon_sphere_render_ex color/z here, plus update()'s owned-copy
             * alloc); the "zero per-frame heap alloc" guarantee applies only
             * to the PPA path, not this degraded fallback. render_ex has no
             * mix input, so this path renders the configured mode directly
             * (lighting switches instead of crossfading; acceptable here). */
            uint16_t *fimg = moon_sphere_render_ex(moon_drag_sz(), moon_drag_sz(), &live,
                                                   MOON_DRAG_SECTORS, MOON_DRAG_STACKS,
                                                   cfg->moon_bg_style, yaw, pitch, cfg_light);
            if (fimg) {
                moon_commit(p, fimg, moon_drag_sz(), moon_drag_sz());
            }
        }

        /* Delay only the remainder to hit the target frame period. If the
         * frame overran (the usual case; the PPA upscale is cheap but the
         * 240px tgx render dominates), just yield so we don't starve
         * idle/UI but also don't add latency. */
        int64_t spent = esp_timer_get_time() - frame_t0;
        int64_t remain_us = (int64_t)MOON_DRAG_FRAME_US - spent;
        if (remain_us > 1000) {
            vTaskDelay(pdMS_TO_TICKS((uint32_t)(remain_us / 1000)));
        } else {
            vTaskDelay(1);
        }
    }

    /* FREE-SPIN HOLD. In free-spin mode (moon_spin_mode == 1) a
     * rotate-release leaves the disc at its spun orientation instead of
     * snapping home. Render that held orientation ONCE as a crisp native-720
     * frame (the inner loop only ever showed the 240px PPA-upscaled version),
     * then sleep-poll — NOT busy-render — until either a new finger-down
     * re-enters the drag loop (cancels the pending return) or the configured
     * moon_spin_return_s elapses, at which point we trigger the eased return
     * home and `continue` so the inner settle loop runs the snap-back +
     * resting commit exactly as the rubber-band path does. */
    if (freespin_hold) {
        /* One crisp held-orientation frame at moon_fit_sz() (native panel size on
         * square, the shrunk 432 disc on round). moon_sphere_render_ex owns its
         * own PSRAM buffer; the commit takes ownership. */
        float hy, hp; moon_drag_get(&hy, &hp);
        uint16_t *hold_img = moon_sphere_render_ex(moon_fit_sz(), moon_fit_sz(), &live,
                                                   96, 48, cfg->moon_bg_style,
                                                   hy, hp, (moon_light_mode_t)cfg->moon_drag_light_mode);
        if (hold_img && atomic_load(&p->active) && !moon_drag_active()) {
            moon_commit(p, hold_img, moon_fit_sz(), moon_fit_sz());
        } else if (hold_img) {
            heap_caps_free(hold_img);
        }

        /* Sleep-poll the hold window. The configured seconds are read each
         * iteration so a live web-UI change takes effect within one poll step. */
        for (;;) {
            if (!atomic_load(&p->active)) break;
            if (moon_drag_active()) break;   /* re-touch: outer continue re-enters the drag loop */
            /* Mode switched to rubber band mid-hold, or the hold was cleared:
             * resolve by snapping home (acceptable per spec). */
            if (!moon_drag_freespin_pending()) {
                moon_drag_trigger_return();
                break;
            }
            if (moon_drag_freespin_elapsed(cfg->moon_spin_return_s)) {
                moon_drag_trigger_return();   /* target -> 0: ease home next iteration */
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        /* Re-enter immediately: a re-touch resumes the drag, otherwise the
         * snap-back eases home on the next call. */
        image_page_wake(p);
        return true;
    }

    /* GRACE / idle hold before committing the resting render. Poll in
     * small steps; if a new touch begins, restart the outer loop so the
     * drag while-loop re-tracks the finger immediately (no rest render,
     * no crossfade). Bail the whole interaction if the page/source changed.
     * Only a fully-elapsed grace window (no re-touch) falls through to the
     * resting commit below. */
    bool regrabbed = false;
    if (ran_drag) {
        int waited_ms = 0;
        while (waited_ms < MOON_DRAG_REST_GRACE_MS) {
            if (!atomic_load(&p->active)) break;
            if (moon_drag_active()) { regrabbed = true; break; }
            vTaskDelay(pdMS_TO_TICKS(20));
            waited_ms += 20;
        }
    }
    if (regrabbed) {
        image_page_wake(p);   /* re-enter the drag while-loop immediately */
        return true;
    }
    break;                     /* genuine rest: commit the resting frame */
    } /* end outer for(;;) */

    /* Drag settled: the last 240px settle frame (home orientation, explore
     * mix faded to 0 = true phase, PPA-upscaled) is still on screen. The full-res resting render below commits an
     * OWNED native-720 frame and crossfades it in over that settle frame
     * for a smooth sharpen-up. The render scratch / PPA buffers are freed
     * on page leave, not here, so the next drag reuses them. */

    /* One-shot tap animation: ~4s eased sweep through a full synodic
     * cycle plus a full bright-limb spin, rendered at reduced size for
     * smoothness. Consume the request atomically so a single tap fires
     * once. Both phase and orientation are periodic over the sweep, so
     * t=1 lands back on the live values with no visible jump. */
    if (atomic_exchange(&moon_anim_request, false)) {
        /* tgx tap-animation is a later phase; consume the tap (above)
         * and otherwise no-op, so the resting tgx frame renders below. */
    }

    /* Normal full-res render of the live current phase. Runs whether or
     * not an animation played; the caption reads the resting state.
     * Rendered at NATIVE 720 so it displays 1:1 (no software scale) and is
     * the sharpest possible resting frame; the ~297ms cost is a one-shot at
     * rest (not per-frame), so it is fine. update() copies it into an owned
     * buffer and crossfades it in at scale 1.0. */
    s_moon_state = live;
    const int MOON_SZ = moon_fit_sz();

    /* ABORT-IF-TOUCH-RESUMED backstop. The grace window above makes this
     * rare, but a touch can land right at the grace boundary, AFTER we
     * broke out of the outer loop. A single moon_sphere_render(720) blocks
     * ~297ms and cannot be interrupted mid-call, so the guard MUST be
     * BEFORE it: if a finger is down now, skip the resting render + crossfade
     * commit entirely and `continue` the task loop. moon_drag_active() makes
     * moon_drag_settled() false, so re-entering the moon block immediately
     * re-enters the drag loop and tracks the finger with no blocking stall
     * and no dropped frame. */
    if (moon_drag_active()) {
        image_page_wake(p);
        return true;
    }

    /* Render with tgx and log timing. When debug_mode is on, also
     * sweep candidate sizes so the size/fps tradeoff is visible on
     * serial for evaluation. */
    if (cfg->debug_mode && !moon_drag_active()) {
        const int sizes[3] = {240, 300, 400};
        for (int si = 0; si < 3; si++) {
            int64_t te0 = esp_timer_get_time();
            uint16_t *tmp = moon_sphere_render(sizes[si], sizes[si], &live, 96, 48, cfg->moon_bg_style);
            int64_t te = esp_timer_get_time() - te0;
            ESP_LOGI(TAG, "tgx moon %dx%d render %lld ms", sizes[si], sizes[si], te/1000);
            if (tmp) heap_caps_free(tmp);
        }
    }
    /* Spec decision 2: at most one image download+decode in flight. The 720px
     * resting render allocates ~1 MB colour + ~1 MB z, so it must not overlap a
     * GOES/Solar/Custom fetch+decode. The gate covers ONLY the render (the
     * memory-heavy part) and is given back before the commit, symmetric with
     * net_poll_once, so it never spans the display lock inside commit_frame.
     * No return/continue between take and give. (Drag frames are 240px and
     * stay outside the gate.) */
    xSemaphoreTake(s_fetch_gate, portMAX_DELAY);
    int64_t t0 = esp_timer_get_time();
    uint16_t *img = moon_sphere_render(MOON_SZ, MOON_SZ, &live, 96, 48, cfg->moon_bg_style);
    ESP_LOGI(TAG, "tgx moon %dx%d render %lld ms", MOON_SZ, MOON_SZ, (esp_timer_get_time()-t0)/1000);
    xSemaphoreGive(s_fetch_gate);
    if (img) {
        /* Commit the OWNED native-720 resting frame with force=true so it
         * swaps in immediately (bypassing the newer-stamp gate) rather than
         * waiting on the periodic UI cadence: config-driven re-renders (flip /
         * background / orientation toggles from the web UI, which wake this
         * poller) appear as soon as the render completes, and it still replaces
         * the post-drag 240px settle frame whose equal-millisecond stamp the
         * gate could otherwise tie on and skip. The swap is instant (matching
         * every other moon frame) so there is no midpoint brightness dip.
         * commit_frame renders only while the page is active and frees the
         * buffer itself if the gate closed while we rendered. */
        moon_commit(p, img, MOON_SZ, MOON_SZ);
    }

    return true;
}

/* ---- task entry ---- */

void image_page_poll_task(void *arg)
{
    image_page_t *p = (image_page_t *)arg;
    bool is_moon = (p->src == IMG_SRC_MOON);
    ESP_LOGI(TAG, "%s poll task started", p->name);

    /* Park hooks: the Moon releases its texture and drag scratch; an animated
     * page services a ring teardown that could not get the display lock (see
     * anim_on_park). The other three sources hold nothing that a park should
     * release. */
    void (*park_cb)(void *) = NULL;
    if (is_moon)                             park_cb = moon_on_park;
    else if (image_src_is_animated(p->src))  park_cb = anim_on_park;

    /* Network sources: a failed first fetch on page entry (transient DNS/TLS)
     * must not leave the page black for a full 5-120 min interval; the spine's
     * failure backoff retries at 15 s, doubling to 5 min. The Moon never fails
     * (local render), so it keeps backoff off. */
    poll_loop_spec_t spec = {
        .name = p->name,
        .wifi_group = is_moon ? NULL : s_wifi_event_group,   /* the Moon needs no network */
        .wifi_bits = WIFI_CONNECTED_BIT,
        .page_active = &p->poll_gate,
        .poll_once = is_moon ? moon_poll_once : net_poll_once,
        .interval_ms = interval_cb,
        .backoff_initial_ms = is_moon ? 0 : 15000,
        .backoff_max_ms = is_moon ? 0 : 300000,
        .on_park = park_cb,
    };
    poll_loop_run(&spec, p);
}
