/* Good / Fair / Poor zones for the Astrospheric page. The limits are user
 * settings, so every classifier takes them. Header-only, no ESP-IDF. */
#ifndef TONIGHT_ZONES_H
#define TONIGHT_ZONES_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TONIGHT_ZONE_NONE = 0,
    TONIGHT_ZONE_GOOD,
    TONIGHT_ZONE_FAIR,
    TONIGHT_ZONE_POOR
} tonight_zone_t;

typedef struct {
    float cloud_good;      /* pct <= this is good; default 30 */
    float cloud_fair;      /* pct <= this is fair, above is poor; default 70 */
    float seeing_good;     /* v >= this is good; default 3 */
    float seeing_fair;     /* v >= this is fair, below is poor; default 1.5 */
    float transp_good;     /* v <= this is good; default 15 */
    float transp_fair;     /* v <= this is fair, above is poor; default 22 */
    float wind_good_mph;   /* mph < this is good; default 16 */
    float wind_fair_mph;   /* mph < this is fair, at or above is poor; default 25 */
} tonight_limits_t;

static inline tonight_limits_t tonight_limits_default(void)
{
    tonight_limits_t l = { 30.0f, 70.0f, 3.0f, 1.5f, 15.0f, 22.0f, 16.0f, 25.0f };
    return l;
}

static inline tonight_zone_t tonight_zone_cloud(const tonight_limits_t *lim, float pct)
{
    if (isnan(pct)) return TONIGHT_ZONE_NONE;
    if (pct <= lim->cloud_good) return TONIGHT_ZONE_GOOD;
    if (pct <= lim->cloud_fair) return TONIGHT_ZONE_FAIR;
    return TONIGHT_ZONE_POOR;
}

static inline tonight_zone_t tonight_zone_seeing(const tonight_limits_t *lim, float v)
{
    if (isnan(v)) return TONIGHT_ZONE_NONE;
    if (v >= lim->seeing_good) return TONIGHT_ZONE_GOOD;
    if (v >= lim->seeing_fair) return TONIGHT_ZONE_FAIR;
    return TONIGHT_ZONE_POOR;
}

static inline tonight_zone_t tonight_zone_transp(const tonight_limits_t *lim, float v)
{
    if (isnan(v)) return TONIGHT_ZONE_NONE;
    if (v <= lim->transp_good) return TONIGHT_ZONE_GOOD;
    if (v <= lim->transp_fair) return TONIGHT_ZONE_FAIR;
    return TONIGHT_ZONE_POOR;
}

static inline tonight_zone_t tonight_zone_wind_mph(const tonight_limits_t *lim, float mph)
{
    if (isnan(mph)) return TONIGHT_ZONE_NONE;
    if (mph < lim->wind_good_mph) return TONIGHT_ZONE_GOOD;
    if (mph < lim->wind_fair_mph) return TONIGHT_ZONE_FAIR;
    return TONIGHT_ZONE_POOR;
}

static inline uint32_t tonight_zone_cell_rgb(tonight_zone_t z)
{
    switch (z) {
    case TONIGHT_ZONE_GOOD: return 0x16803cu;
    case TONIGHT_ZONE_FAIR: return 0xb45309u;
    case TONIGHT_ZONE_POOR: return 0xb91c1cu;
    default:                return 0x404040u;
    }
}

static inline uint32_t tonight_zone_word_rgb(tonight_zone_t z)
{
    switch (z) {
    case TONIGHT_ZONE_GOOD: return 0x4ade80u;
    case TONIGHT_ZONE_FAIR: return 0xfbbf24u;
    case TONIGHT_ZONE_POOR: return 0xf87171u;
    default:                return 0xa3a3a3u;
    }
}

static inline uint32_t tonight_zone_tint_rgb(tonight_zone_t z)
{
    switch (z) {
    case TONIGHT_ZONE_GOOD: return 0x123a22u;
    case TONIGHT_ZONE_FAIR: return 0x3a2708u;
    case TONIGHT_ZONE_POOR: return 0x3a1020u;
    default:                return 0x0a0a0au;
    }
}

#endif /* TONIGHT_ZONES_H */
