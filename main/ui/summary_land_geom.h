#pragma once

/* Row placement for the landscape (1024x600) Summary page. Header-only, pure C;
 * host-tested by test/host/test_summary_land_geom.c. */

#include <stdbool.h>

#include "ui_land_geom.h"

typedef enum {
    SUM_LAND_HIDDEN, SUM_LAND_SINGLE, SUM_LAND_LARGE, SUM_LAND_COMPACT, SUM_LAND_OFFLINE
} sum_land_style_t;

typedef struct {
    sum_land_style_t style;
    int y, h;                /* row position, 0 when hidden */
    ui_land_rect_t shot;     /* picture box, all 0 for hidden and offline rows */
} sum_land_row_t;

/* Fill @p out[0..n-1], one entry per instance slot in instance order. Returns
 * the number of online rows; 0 means show the empty state (all rows hidden). */
static inline int summary_land_layout(const bool *avail, const bool *online, int n,
                                      sum_land_row_t *out)
{
    int rows = 0;
    int live = 0;
    for (int i = 0; i < n; i++) {
        out[i] = (sum_land_row_t){ .style = SUM_LAND_HIDDEN };
        if (avail[i]) {
            rows++;
            if (online[i]) {
                live++;
            }
        }
    }
    if (live == 0) {
        return 0;
    }

    /* rows span y 12..588 with 12 px gaps; offline rows are 150 high */
    const int h_live = (576 - 12 * (rows - 1) - 150 * (rows - live)) / live;
    int y = 12;
    for (int i = 0; i < n; i++) {
        if (!avail[i]) {
            continue;
        }
        sum_land_row_t *r = &out[i];
        r->y = y;
        r->h = online[i] ? h_live : 150;
        if (!online[i]) {
            r->style = SUM_LAND_OFFLINE;
        } else if (rows == 1) {
            r->style = SUM_LAND_SINGLE;
            r->shot = (ui_land_rect_t){ 16, 14, 642, 428 };
        } else if (r->h >= 282) {
            r->style = SUM_LAND_LARGE;
            r->shot = (ui_land_rect_t){ 27, y + 11, 388, r->h - 22 };
        } else {
            r->style = SUM_LAND_COMPACT;
            r->shot = (ui_land_rect_t){ 29, y + 11, 240, r->h - 22 };
        }
        y += r->h + 12;
    }
    return live;
}
