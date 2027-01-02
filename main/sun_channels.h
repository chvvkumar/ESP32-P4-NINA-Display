#pragma once
/* Sun page: channel table, arc row layout, touch hit area and chooser idle
 * timer for the 1024x600 landscape panel. Pure and header-only, host-tested by
 * test/host/test_sun_channels.c. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum { SUN_AIA, SUN_EIT, SUN_LASCO, SUN_HMI, SUN_SUVI, SUN_INST_COUNT } sun_inst_t;
typedef struct { uint8_t inst; const char *chan; const char *detail; } sun_channel_t;

#define SUN_BAND_COUNT      24
#define SUN_ARC_ROWS_MAX    15
#define SUN_CHOOSER_IDLE_MS 6000

/* Arc circle and row geometry, panel pixels. */
#define SUN_ARC_CX     512
#define SUN_ARC_CY     300
#define SUN_ARC_R      300
#define SUN_ARC_NAME_H 46   /* closed instrument row */
#define SUN_ARC_ROW_H  34   /* open instrument: name row and each channel row */
#define SUN_ARC_HIT_R  268  /* touch starts this far from the centre */
#define SUN_ARC_HIT_Y  14   /* touch slack above and below the rows */

typedef struct {
    int16_t yc;        /* row centre */
    float   x;         /* arc x at yc */
    uint8_t inst;
    int8_t  band;      /* -1 = an instrument name row */
    bool    open;      /* the open instrument's own name row */
    bool    current;   /* the channel in use */
} sun_arc_row_t;
typedef struct { int16_t top, height; uint8_t count; sun_arc_row_t row[SUN_ARC_ROWS_MAX]; } sun_arc_t;

/* Indexed by solar_band, same order as SOLAR_LABELS in goes_client.c. Each
 * instrument's bands are contiguous. An out-of-range band returns band 0. */
static inline const sun_channel_t *sun_channel(uint8_t band)
{
    static const sun_channel_t table[SUN_BAND_COUNT] = {
        {SUN_AIA, "94", "Fe XVIII"},       {SUN_AIA, "131", "Fe XX"},
        {SUN_AIA, "171", "Fe IX/X"},       {SUN_AIA, "193", "Fe XII"},
        {SUN_AIA, "211", "Fe XIV"},        {SUN_AIA, "304", "He II"},
        {SUN_AIA, "335", "Fe XVI"},        {SUN_AIA, "1600", "C IV+cont"},
        {SUN_AIA, "1700", "continuum"},    {SUN_AIA, "4500", "continuum"},
        {SUN_LASCO, "C2", "coronagraph"},  {SUN_LASCO, "C3", "coronagraph"},
        {SUN_EIT, "171", ""},              {SUN_EIT, "195", ""},
        {SUN_EIT, "284", ""},              {SUN_EIT, "304", ""},
        {SUN_HMI, "Continuum", ""},        {SUN_HMI, "Magnetogram", ""},
        {SUN_SUVI, "94", "Fe XVIII"},      {SUN_SUVI, "131", "Fe XX"},
        {SUN_SUVI, "171", "Fe IX/X"},      {SUN_SUVI, "195", "Fe XII"},
        {SUN_SUVI, "284", "Fe XV"},        {SUN_SUVI, "304", "He II"},
    };
    return &table[band < SUN_BAND_COUNT ? band : 0];
}

static inline const char *sun_inst_name(uint8_t inst)
{
    static const char *const names[SUN_INST_COUNT] = {"AIA", "EIT", "LASCO", "HMI", "SUVI"};
    return names[inst < SUN_INST_COUNT ? inst : 0];
}

static inline const char *sun_inst_title(uint8_t inst)
{
    return inst == SUN_EIT ? "SOHO EIT" : sun_inst_name(inst);
}

static inline float sun_arc_x(int y)
{
    float dy = (float)(y - SUN_ARC_CY);
    float d = (float)(SUN_ARC_R * SUN_ARC_R) - dy * dy;
    return (float)SUN_ARC_CX + (d > 0.0f ? sqrtf(d) : 0.0f);
}

/* Rows top to bottom: every instrument name, with the current band's
 * instrument opened into one row per channel. */
static inline void sun_arc_layout(uint8_t band, sun_arc_t *out)
{
    static const uint8_t order[SUN_INST_COUNT] = {SUN_AIA, SUN_SUVI, SUN_EIT, SUN_LASCO, SUN_HMI};
    if (band >= SUN_BAND_COUNT) {
        band = 0;
    }
    uint8_t open_inst = sun_channel(band)->inst;
    int channels = 0;
    for (int b = 0; b < SUN_BAND_COUNT; b++) {
        channels += sun_channel((uint8_t)b)->inst == open_inst;
    }

    int height = (SUN_INST_COUNT - 1) * SUN_ARC_NAME_H + (channels + 1) * SUN_ARC_ROW_H;
    int y = SUN_ARC_CY - height / 2;
    out->top = (int16_t)y;
    out->height = (int16_t)height;
    out->count = 0;

    for (int i = 0; i < SUN_INST_COUNT; i++) {
        uint8_t inst = order[i];
        bool open = inst == open_inst;
        int h = open ? SUN_ARC_ROW_H : SUN_ARC_NAME_H;
        /* b == -1 is the name row, then the open instrument's channels. */
        for (int b = -1; b < (open ? SUN_BAND_COUNT : 0); b++) {
            if (b >= 0 && sun_channel((uint8_t)b)->inst != inst) {
                continue;
            }
            if (out->count >= SUN_ARC_ROWS_MAX) {
                return;
            }
            sun_arc_row_t *r = &out->row[out->count++];
            r->yc = (int16_t)(y + h / 2);
            r->x = sun_arc_x(r->yc);
            r->inst = inst;
            r->band = (int8_t)b;
            r->open = open && b < 0;
            r->current = b == band;
            y += h;
        }
    }
}

/* The touch path along the arc plus the names to its right. */
static inline bool sun_arc_hit(const sun_arc_t *a, int x, int y)
{
    int dx = x - SUN_ARC_CX;
    int dy = y - SUN_ARC_CY;
    return dx > 0 &&
           y >= a->top - SUN_ARC_HIT_Y && y <= a->top + a->height + SUN_ARC_HIT_Y &&
           dx * dx + dy * dy >= SUN_ARC_HIT_R * SUN_ARC_HIT_R;
}

static inline bool sun_chooser_expired(bool open, int64_t now_ms, int64_t last_touch_ms)
{
    return open && now_ms - last_touch_ms >= SUN_CHOOSER_IDLE_MS;
}
