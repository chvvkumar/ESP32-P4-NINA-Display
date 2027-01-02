#pragma once

/* Ring of percentages behind the history bars of the System page. Pure C, no
 * LVGL or ESP-IDF dependency. Host-tested by test/host/test_sysinfo_history.c. */

#include <stdint.h>

#define SYSINFO_HIST_N 28

typedef struct {
    uint8_t v[SYSINFO_HIST_N];
    uint8_t head;    /* next slot to write */
    uint8_t count;
} sysinfo_hist_t;

/* Add a sample, clamped to 0..100. Drops the oldest one when full. */
static inline void sysinfo_hist_push(sysinfo_hist_t *h, int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    h->v[h->head] = (uint8_t)pct;
    h->head = (uint8_t)((h->head + 1) % SYSINFO_HIST_N);
    if (h->count < SYSINFO_HIST_N) h->count++;
}

/* Sample @p i, 0 = oldest shown. -1 where there is none. */
static inline int sysinfo_hist_at(const sysinfo_hist_t *h, int i)
{
    if (i < 0 || i >= h->count) return -1;
    return h->v[(h->head + SYSINFO_HIST_N - h->count + i) % SYSINFO_HIST_N];
}
