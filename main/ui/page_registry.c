/**
 * @file page_registry.c
 * @brief Canonical page registry implementation — see page_registry.h.
 *
 * The static table below holds one entry per ASSIGNED page_ref id
 * (0..PAGE_REF_ID_MAX-1 minus the retired id 12), in id order. page_idx in the
 * table is the static mapping; the runtime-correct value is produced by
 * page_ref_resolve(), which folds in availability (and is the only path
 * callers should use to obtain a nav target).
 *
 * Availability replicates slideshow_build_candidates() in nina_nav_arbiter.c
 * exactly so the slideshow and the registry never disagree about which stops
 * are showable.
 *
 * SETTINGS/SYSINFO page indices: SETTINGS_PAGE_IDX()/SYSINFO_PAGE_IDX() expand
 * to (pc + NINA_PAGE_OFFSET[ + 1]). Evaluated with MAX_NINA_INSTANCES (a
 * compile-time constant equal to the reserved NINA band width / page_count),
 * the result is a constant expression and is therefore valid as a static
 * initializer. We store it statically rather than computing it lazily.
 */

#include "page_registry.h"

#include <string.h>

#include "esp_timer.h"

#include "app_config.h"
#include "nina_dashboard.h"
#include "nina_dashboard_internal.h"
#include "nina_nav_arbiter.h"

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

/* Static registry table — id order, one entry per assigned id (id 12 retired).
 * page_idx here is the static mapping; resolve() returns it after an
 * availability check. */
static const page_ref_entry_t s_pages[] = {
    /* id 0  */ { PAGE_REF_SUMMARY,          "summary",                "Summary",          PAGE_REF_KIND_PAGE,         PAGE_REF_SUMMARY,      true,  "NINA",    PAGE_IDX_SUMMARY                       },
    /* id 1  */ { PAGE_REF_NINA1,            "nina.1",                 "NINA 1",           PAGE_REF_KIND_PAGE,         PAGE_REF_NINA1,        true,  "NINA",    NINA_PAGE_OFFSET + 0                   },
    /* id 2  */ { PAGE_REF_NINA2,            "nina.2",                 "NINA 2",           PAGE_REF_KIND_PAGE,         PAGE_REF_NINA2,        true,  "NINA",    NINA_PAGE_OFFSET + 1                   },
    /* id 3  */ { PAGE_REF_NINA3,            "nina.3",                 "NINA 3",           PAGE_REF_KIND_PAGE,         PAGE_REF_NINA3,        true,  "NINA",    NINA_PAGE_OFFSET + 2                   },
    /* id 4  */ { PAGE_REF_SYSINFO,          "sysinfo",                "System Info",      PAGE_REF_KIND_PAGE,         PAGE_REF_SYSINFO,      true,  "System",  SYSINFO_PAGE_IDX(MAX_NINA_INSTANCES)   },
    /* id 5  */ { PAGE_REF_ALLSKY,           "allsky",                 "AllSky",           PAGE_REF_KIND_PAGE,         PAGE_REF_ALLSKY,       true,  "Dashboards", PAGE_IDX_ALLSKY                        },
    /* id 6  */ { PAGE_REF_SPOTIFY,          "spotify",                "Spotify",          PAGE_REF_KIND_PAGE,         PAGE_REF_SPOTIFY,      true,  "Dashboards", PAGE_IDX_SPOTIFY                       },
    /* id 7  */ { PAGE_REF_CLOCK,            "clock",                  "Clock",            PAGE_REF_KIND_PAGE,         PAGE_REF_CLOCK,        true,  "Dashboards", PAGE_IDX_CLOCK                         },
    /* id 8  */ { PAGE_REF_IMG_GOES,   "image.goes",   "GOES Satellite", PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_IMG_GOES,   true, "Image", PAGE_IDX_IMG_GOES   },
    /* id 9  */ { PAGE_REF_IMG_MOON,   "image.moon",   "Moon",           PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_IMG_MOON,   true, "Image", PAGE_IDX_IMG_MOON   },
    /* id 10 */ { PAGE_REF_IMG_SOLAR,  "image.solar",  "Solar",          PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_IMG_SOLAR,  true, "Image", PAGE_IDX_IMG_SOLAR  },
    /* id 11 */ { PAGE_REF_IMG_CUSTOM, "image.custom", "Custom Image",   PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_IMG_CUSTOM, true, "Image", PAGE_IDX_IMG_CUSTOM },
    /* id 12: RETIRED (image.default). Reserved, never reused; no table row. */
    /* id 13 */ { PAGE_REF_SETTINGS,         "settings",               "Settings",         PAGE_REF_KIND_PAGE,         PAGE_REF_SETTINGS,     false, "System",  SETTINGS_PAGE_IDX(MAX_NINA_INSTANCES)  },
    /* id 14 */ { PAGE_REF_OVL_GRAPH,        "overlay.graph",          "RMS/HFR Graph",    PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 15 */ { PAGE_REF_OVL_INFO_CAMERA,  "overlay.info.camera",    "Camera Details",   PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 16 */ { PAGE_REF_OVL_INFO_MOUNT,   "overlay.info.mount",     "Mount Details",    PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 17 */ { PAGE_REF_OVL_INFO_SEQUENCE,"overlay.info.sequence",  "Sequence Details", PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 18 */ { PAGE_REF_OVL_INFO_FILTER,  "overlay.info.filter",    "Filter Details",   PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 19 */ { PAGE_REF_OVL_INFO_AUTOFOCUS,"overlay.info.autofocus","Autofocus Details",PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 20 */ { PAGE_REF_OVL_INFO_IMAGESTATS,"overlay.info.imagestats","Image Statistics",PAGE_REF_KIND_OVERLAY,     PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 21 */ { PAGE_REF_OVL_INFO_SESSION, "overlay.info.session",   "Session Stats",    PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 22 */ { PAGE_REF_OVL_THUMBNAIL,    "overlay.thumbnail",      "Thumbnail",        PAGE_REF_KIND_OVERLAY,      PAGE_REF_ID_NINA_ANY,  false, "NINA",    -1                                     },
    /* id 23 */ { PAGE_REF_OVL_EVENTLOG,     "overlay.eventlog",       "Event Log",        PAGE_REF_KIND_OVERLAY,      PAGE_REF_SUMMARY,      false, "System",  -1                                     },
    /* id 24 */ { PAGE_REF_JSON,             "json",                   "JSON Display",     PAGE_REF_KIND_PAGE,         PAGE_REF_JSON,         true,  "Dashboards", PAGE_IDX_JSON                          },
    /* id 25 */ { PAGE_REF_HA,               "ha",                     "Home Assistant",   PAGE_REF_KIND_PAGE,         PAGE_REF_HA,           true,  "Dashboards", PAGE_IDX_HA                            },
    /* id 26 */ { PAGE_REF_OCTOPRINT,        "octoprint",              "OctoPrint",        PAGE_REF_KIND_PAGE,         PAGE_REF_OCTOPRINT,    true,  "Dashboards", PAGE_IDX_OCTOPRINT                     },
    /* id 27 */ { PAGE_REF_RADAR,     "image.radar",  "Weather Radar",  PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_RADAR,      true, "Image", PAGE_IDX_IMG_RADAR  },
    /* id 28 */ { PAGE_REF_CLOUDS,    "image.clouds", "Cloud Cover",       PAGE_REF_KIND_IMAGE_SOURCE, PAGE_REF_CLOUDS,     true, "Image", PAGE_IDX_IMG_CLOUDS },
    /* id 29 */ { PAGE_REF_ADSB,             "adsb",                   "ADS-B",            PAGE_REF_KIND_PAGE,         PAGE_REF_ADSB,         true,  "Dashboards", PAGE_IDX_ADSB                          },
    /* id 30 */ { PAGE_REF_ASTRO,            "astro",                  "Astrospheric",     PAGE_REF_KIND_PAGE,         PAGE_REF_ASTRO,        true,  "Dashboards", PAGE_IDX_ASTRO                         },
};

int page_ref_count(void)
{
    return (int)ARRAY_SIZE(s_pages);
}

const page_ref_entry_t *page_ref_get(int i)
{
    if (i < 0 || i >= (int)ARRAY_SIZE(s_pages)) {
        return NULL;
    }
    return &s_pages[i];
}

const page_ref_entry_t *page_ref_by_id(page_ref_t id)
{
    for (int i = 0; i < (int)ARRAY_SIZE(s_pages); i++) {
        if (s_pages[i].id == id) {
            return &s_pages[i];
        }
    }
    return NULL;
}

const page_ref_entry_t *page_ref_by_slug(const char *slug)
{
    if (slug == NULL) {
        return NULL;
    }
    for (int i = 0; i < (int)ARRAY_SIZE(s_pages); i++) {
        if (s_pages[i].slug != NULL && strcmp(s_pages[i].slug, slug) == 0) {
            return &s_pages[i];
        }
    }
    return NULL;
}

bool page_ref_is_available(page_ref_t id)
{
    const page_ref_entry_t *e = page_ref_by_id(id);
    if (e == NULL) {
        return false;
    }

    const app_config_t *c = app_config_get();

    /* Per-id availability — mirrors slideshow_build_candidates() exactly. */
    bool avail;
    switch (id) {
        case PAGE_REF_NINA1: avail = nina_dashboard_slot_available(0); break;
        case PAGE_REF_NINA2: avail = nina_dashboard_slot_available(1); break;
        case PAGE_REF_NINA3: avail = nina_dashboard_slot_available(2); break;
        case PAGE_REF_ALLSKY: avail = c->allsky_enabled; break;
        case PAGE_REF_SPOTIFY: avail = c->spotify_enabled; break;
        case PAGE_REF_JSON: avail = c->json_enabled; break;
        case PAGE_REF_HA: avail = c->ha_enabled; break;
        case PAGE_REF_OCTOPRINT: avail = (c->octoprint_enabled != 0); break;
        case PAGE_REF_IMG_GOES:   avail = c->goes_enabled;  break;
        case PAGE_REF_IMG_MOON:   avail = c->moon_enabled;  break;
        case PAGE_REF_IMG_SOLAR:  avail = c->solar_enabled; break;
        case PAGE_REF_IMG_CUSTOM: avail = c->custom_enabled && c->custom_image_url[0] != '\0'; break;
        /* No URL precondition: an empty radar_token resolves at fetch time
         * (nearest site, else the CONUS mosaic), so the page always has a target. */
        case PAGE_REF_RADAR:      avail = c->radar_enabled; break;
        /* Same: the box is centred on the weather location, and (0,0) is still a
         * valid (if empty) box, so the page always has a target. */
        case PAGE_REF_CLOUDS:     avail = c->clouds_enabled; break;
        /* Same as the image pages: the receiver URL is checked by the client,
         * not here, so an enabled page is a valid stop even before it polls. */
        case PAGE_REF_ADSB:       avail = c->flights_enabled; break;
        /* A missing API key is explained on the page itself. */
        case PAGE_REF_ASTRO:      avail = c->astro_enabled; break;
        case PAGE_REF_SETTINGS:           /* settings: never a slideshow/nav-list target */
        case PAGE_REF_OVL_GRAPH:          /* overlays: not directly navigable             */
        case PAGE_REF_OVL_INFO_CAMERA:
        case PAGE_REF_OVL_INFO_MOUNT:
        case PAGE_REF_OVL_INFO_SEQUENCE:
        case PAGE_REF_OVL_INFO_FILTER:
        case PAGE_REF_OVL_INFO_AUTOFOCUS:
        case PAGE_REF_OVL_INFO_IMAGESTATS:
        case PAGE_REF_OVL_INFO_SESSION:
        case PAGE_REF_OVL_THUMBNAIL:
        case PAGE_REF_OVL_EVENTLOG:
            return false;
        default:                          /* summary, sysinfo, clock */
            avail = true;
            break;
    }

    if (!avail) {
        return false;
    }

    /* Page-backed entries additionally require an allocated, navigable page —
     * same AND-in that slideshow_build_candidates() applies. */
    if (e->page_idx >= 0 && !nina_dashboard_page_is_available(e->page_idx)) {
        return false;
    }
    return true;
}

bool page_ref_resolve(page_ref_t id, int *page_idx_out)
{
    const page_ref_entry_t *e = page_ref_by_id(id);
    if (e == NULL || !page_ref_is_available(id)) {
        return false;
    }
    if (e->page_idx < 0) {          /* overlays have no nav target */
        return false;
    }
    if (page_idx_out != NULL) {
        *page_idx_out = e->page_idx;
    }
    return true;
}

/* ── Optional page lifecycle ops (Task 4.7) ──
 * Parallel array indexed by id, separate from the frozen s_pages[] identity
 * table above. Zero-initialized (all NULL) until a page module opts in via
 * page_registry_set_ops(). */
static const page_ops_t *s_ops[PAGE_REF_ID_MAX];

void page_registry_set_ops(uint8_t page_id, const page_ops_t *ops)
{
    if (page_id >= PAGE_REF_ID_MAX) {
        return;
    }
    s_ops[page_id] = ops;
}

const page_ops_t *page_registry_get_ops(uint8_t page_id)
{
    if (page_id >= PAGE_REF_ID_MAX) {
        return NULL;
    }
    return s_ops[page_id];
}

bool page_ref_navigate(page_ref_t id)
{
    int page_idx;
    const page_ref_entry_t *e = page_ref_by_id(id);
    if (e == NULL || !e->targetable) {
        return false;
    }
    if (!page_ref_resolve(id, &page_idx)) {
        return false;
    }
    /* USER-claim navigation. Caller must not hold the LVGL lock. */
    nav_arbiter_submit_user(page_idx, esp_timer_get_time() / 1000);
    return true;
}
