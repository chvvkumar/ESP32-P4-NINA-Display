#pragma once

/*
 * astro_store.h - Keeps the last Astrospheric forecast in flash, so a restart
 * does not spend credits on downloading it again.
 *
 * Both calls may come from a task whose stack is in PSRAM; the file access runs
 * on a short-lived task of its own. They block until it is done. Not reentrant:
 * only the forecast task calls them.
 */

#include <stdbool.h>
#include <stdint.h>

#include "astro_forecast.h"

typedef struct {
    uint32_t         place;         /* identifies the location, not the location itself */
    uint32_t         fetched_utc;   /* latest download */
    uint32_t         models_utc;    /* latest full download */
    int32_t          credits_left;  /* as of credits_utc; -1 = unknown */
    uint32_t         credits_utc;   /* when that balance was reported */
    uint32_t         spent_month_id;    /* astro_month_id() of spent_month */
    int32_t          spent_month;   /* credits this display spent in that month */
    astro_forecast_t forecast;      /* count 0 when only the bookkeeping is kept */
} astro_saved_t;

/* False when nothing usable is stored. */
bool astro_store_load(astro_saved_t *out);

/* Failure is logged and otherwise harmless. */
void astro_store_save(const astro_saved_t *in);
