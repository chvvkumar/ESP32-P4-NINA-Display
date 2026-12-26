#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "nina_client.h"
#include "app_config.h"
#include "octoprint_client.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

#define WIFI_CONNECTED_BIT BIT0

/* Shared state — defined in main.c, used by tasks.c */
extern EventGroupHandle_t s_wifi_event_group;
extern int instance_count;

/* Signals the data task that a page switch occurred — defined in tasks.c */
extern _Atomic bool page_changed;

/** Task handle for data_update_task (UI coordinator) — used by WebSocket to wake for immediate UI refresh. */
extern TaskHandle_t data_task_handle;

/** Per-instance poll task handles — used by WebSocket to wake poll tasks for immediate re-poll. */
extern TaskHandle_t poll_task_handles[MAX_NINA_INSTANCES];

/** OTA in progress — data task suspends when true. Set by OTA handler. */
extern _Atomic bool ota_in_progress;

/** On-demand firmware update check — set by settings page button. */
extern _Atomic bool ota_check_requested;

/** Screen touch detected — wakes display from screen sleep. Set by LVGL touch handler. */
extern _Atomic bool screen_touch_wake;

/** True while the display is in screen-sleep mode (backlight off). */
extern _Atomic bool screen_asleep;

/* ── Per-instance poll task context ── */
typedef struct {
    int               index;            /* Instance index (0..MAX_NINA_INSTANCES-1) */
    nina_client_t    *client;           /* Pointer to shared instances[index] */
    nina_poll_state_t *poll_state;      /* Owned by this task (not shared) */
    TaskHandle_t      task_handle;      /* For task notifications */
    volatile bool     is_active;        /* true = foreground (full poll), false = background */
    volatile bool     shutdown;         /* true = task should exit */
    bool              filters_synced;   /* Per-instance filter sync flag */
    int64_t           last_heartbeat_ms; /* For background polling interval */
    /* Set by another task (the demo-mode OFF path) to ask THIS task to reset
     * its poll state at its next loop head. poll_state owns a keep-alive
     * HTTP connection that a poll in flight may still be using, so only the
     * poll task itself may run nina_poll_state_init() on it: a cross-task
     * reset freed the connection under a running poll (dash4 panic
     * 2026-09-08, esp_http_client_set_url on a freed client). */
    _Atomic bool      reset_pending;
} instance_poll_ctx_t;

/** Page-change callback registered with the dashboard swipe gesture. */
void on_page_changed(int new_page);

/** FreeRTOS task: handles BOOT button via GPIO ISR — page cycling, screen wake, long-press deep sleep. */
void input_task(void *arg);

/** FreeRTOS task: per-instance NINA data poller (one per configured instance). */
void instance_poll_task(void *arg);

/**
 * Spawn a task whose STACK lives in PSRAM (the TCB stays in internal RAM, as
 * FreeRTOS requires). The shared spawn path for every long-lived poll task here;
 * exported so on-demand workers outside tasks.c (octoprint_appkeys) use the same
 * allocation shape instead of hand-rolling xTaskCreateStaticPinnedToCore.
 *
 * @p depth is in BYTES on this port -- see the note at the definition.
 * Neither the stack nor the TCB is ever freed, so the task must NOT delete
 * itself: park it on a notification and reuse it.
 *
 * Returns the new handle, or NULL if allocation failed (nothing was spawned).
 */
TaskHandle_t psram_task_spawn(TaskFunction_t fn, const char *name,
                              uint32_t depth, void *arg,
                              UBaseType_t prio, BaseType_t core);

/** Spawn @p fn once and publish its handle into *@p handle (mux-guarded
 *  check-then-publish). Returns the running handle or NULL on alloc failure. */
TaskHandle_t psram_task_ensure(TaskHandle_t *handle, portMUX_TYPE *mux,
                               TaskFunction_t fn, const char *name,
                               uint32_t depth, void *arg,
                               UBaseType_t prio, BaseType_t core);

/** FreeRTOS task: AllSky API poller — polls at allsky_update_interval_s rate. */
void allsky_poll_task(void *arg);

/** FreeRTOS task: JSON Display API poller — polls at json_update_interval_s rate. */
void json_poll_task(void *arg);

/** Create the JSON Display poll task if it isn't already running. Safe to call multiple times. */
void json_ensure_task_running(void);

/** FreeRTOS task: Home Assistant API poller — polls at ha_update_interval_s rate. */
void ha_poll_task(void *arg);

/** Create the Home Assistant poll task if it isn't already running. Safe to call multiple times. */
void ha_ensure_task_running(void);

/** FreeRTOS task: OctoPrint API poller — polls at octoprint_update_interval_s rate. */
void octoprint_poll_task(void *arg);

/** Create the OctoPrint poll task if it isn't already running. Safe to call multiple times. */
void octoprint_ensure_task_running(void);

/** Wake octoprint_poll_task so it re-reads config and polls now instead of at
 *  the end of its interval. Called from the config side-effects choke point
 *  when a field only the poller acts on changes. No-op if the task isn't up. */
void octoprint_wake_now(void);

/** Create the anonymous telemetry task (telemetry.c) if it isn't already
 *  running. Gated on telemetry_enabled. Safe to call multiple times. */
void telemetry_ensure_task_running(void);

/** Feature poll task handles and page-active flags — defined in tasks.c. */
extern TaskHandle_t spotify_task_handle;
extern _Atomic bool spotify_page_active;
extern _Atomic bool allsky_page_active;
extern _Atomic bool json_page_active;
extern _Atomic bool ha_page_active;
extern _Atomic bool octoprint_page_active;

/** Shared OctoPrint printer state — read by the 3D Printer page under its own
 *  mutex (octoprint_client_lock), written by octoprint_poll_task. */
extern octoprint_data_t octoprint_data;
extern _Atomic bool clock_page_active;
extern _Atomic bool nina_pages_active;

/** Weather poll task — spawned by weather_client_start() when location is configured. */
/* (Task handle is internal to weather_client.c; no extern needed here.) */

/** FreeRTOS task: Spotify API poller — fetches currently-playing, album art on track change. */
void spotify_poll_task(void *arg);

/** Create the Spotify poll task if it isn't already running. Safe to call multiple times. */
void spotify_ensure_task_running(void);

/** FreeRTOS task: UI coordinator — reads cached data, updates LVGL, handles auto-rotate. */
void data_update_task(void *arg);

/* ── Async fetch worker (offloads HTTP fetches from Core 1 to Core 0) ── */

/** Fetch request types */
typedef enum {
    FETCH_THUMBNAIL,
    FETCH_GRAPH_RMS,
    FETCH_GRAPH_HFR,
    FETCH_GRAPH_HFR_RING,   /* Build from local ring buffer (no HTTP) */
    FETCH_INFO_CAMERA,
    FETCH_INFO_MOUNT,
    FETCH_INFO_SEQUENCE,
    FETCH_INFO_FILTER,
    FETCH_INFO_IMAGESTATS,
    FETCH_INFO_AUTOFOCUS,
    FETCH_SUMMARY_SHOT,     /* Summary row picture, landscape only; result as FETCH_THUMBNAIL */
} fetch_type_t;

/** Fetch request — posted to s_fetch_queue by data_update_task */
typedef struct {
    fetch_type_t type;
    int          instance_idx;     /* NINA instance index */
    char         url[128];         /* API base URL */
    int          max_points;       /* For graph requests */
    nina_client_t *client;         /* For ring buffer reads (FETCH_GRAPH_HFR_RING) */
    uint16_t     req_w, req_h;     /* Picture size sent to NINA; 0 = panel size */
    bool         full_view;        /* FETCH_THUMBNAIL: large enough for the full-screen picture */
} fetch_request_t;

/** Fetch result — posted to s_fetch_result_queue by fetch worker */
typedef struct {
    fetch_type_t type;
    int          instance_idx;
    bool         success;
    union {
        struct {
            uint8_t *rgb565_data;
            uint32_t w, h, data_size;
            bool full_view;   /* copied from the request */
        } thumbnail;
        void *data;   /* graph_rms_data_t*, graph_hfr_data_t*, or overlay data */
    };
} fetch_result_t;

/** FreeRTOS task: async fetch worker — runs HTTP fetches on Core 0. */
void fetch_worker_task(void *arg);
