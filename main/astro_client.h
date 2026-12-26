#pragma once

/*
 * astro_client.h - Fetches the Astrospheric forecast for the Tonight page.
 *
 * One task on core 0. It only fetches while the page is visible, at most every
 * astro_refresh_h hours, because each call spends the user's monthly credits.
 * Only one download a day is full (465 credits). The others ask for just the
 * variables the page needs (110 by the published prices) and reuse the other
 * cloud models from the full one.
 */

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "astro_budget.h"
#include "astro_forecast.h"
#include "sdkconfig.h"
#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "tonight_view.h"
#endif

typedef enum {
    ASTRO_STATE_LOADING = 0,
    ASTRO_STATE_NO_KEY,
    ASTRO_STATE_NO_LOCATION,
    ASTRO_STATE_NO_COVERAGE,   /* location outside the forecast area */
    ASTRO_STATE_REFUSED,       /* HTTP 403: bad key, or out of credits */
    ASTRO_STATE_ERROR,         /* network or server trouble; retried */
    ASTRO_STATE_OK,
} astro_state_t;

typedef struct {
    astro_state_t state;       /* outcome of the latest attempt */
    bool          have_data;   /* a forecast is held, possibly from earlier */
    uint32_t      fetched_utc; /* when that forecast arrived */
    bool          busy;        /* a download is running */
    int           credits_left;   /* this month, as last reported; -1 = unknown */
    uint32_t      credits_utc;    /* when that was */
    int           credits_spent;  /* by this display since it started */
    astro_guard_t guard;       /* what the balance does to automatic downloads */
    int           credits_spent_month;  /* by this display this UTC month */
    uint32_t      next_due_utc;   /* next automatic download; 0 = none scheduled */
    bool          next_full;      /* that download will be a full one */
    bool          demo;           /* showing the canned forecast, no fetching */
    uint32_t      generation;  /* changes whenever anything here changes */
    float         lat, lon;    /* location the forecast is for */
} astro_status_t;

/* Monthly allowance of an Astrospheric Professional account. It refills at
 * midnight UTC on the first of the month. */
#define ASTRO_MONTHLY_CREDITS 100000

/* Poll gate: true while the page is on screen. */
extern _Atomic bool astro_page_active;

/* Start the task if the page is enabled. Safe to call again. */
void astro_client_ensure_running(void);

/* Read the status, and the forecast too when @p fc is not NULL. Bounded wait;
 * returns false if the data was busy. */
bool astro_client_get(astro_status_t *st, astro_forecast_t *fc);

/* Key, location or demo mode changed: drop the old forecast and fetch again. */
void astro_client_note_config_change(void);

/* User request: do a full download now, whatever the age of the forecast.
 * Ignored while one is running. */
void astro_client_refresh(void);
/* (Does nothing in demo mode.) */

/* The refresh interval or a credit threshold changed: recompute when the next fetch is due. Fetches
 * now only if the new interval has already passed. */
void astro_client_reschedule(void);

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Copy the cached Moon and Sun samples for this start (tonight_axis_start())
 * into @p out, with start_utc; its lanes are left alone. False, with @p out
 * untouched, when they are not ready: the poll task then computes them and
 * raises the status generation, which redraws the page. Also false when the
 * data was busy or @p start_utc is 0. Bounded wait, so the page may call it
 * under the display lock. */
bool astro_client_axis_sky(uint32_t start_utc, float lat, float lon, tonight_axis_t *out);
#endif
