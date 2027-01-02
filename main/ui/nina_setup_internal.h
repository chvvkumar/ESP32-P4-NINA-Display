#pragma once

/**
 * @file nina_setup_internal.h
 * @brief Seam between the first-run screens (nina_setup_screen.c,
 *        nina_setup_hint.c) and their landscape builders.
 *
 * The shared files own the container, the colours, the callbacks and the
 * teardown. nina_setup_landscape.c only places widgets. It is compiled on the
 * landscape build only. Display lock held by the caller.
 */

#include "sdkconfig.h"         /* CONFIG_NINA_FAMILY_LANDSCAPE */

#include <stdint.h>

#include "lvgl.h"

/* What the setup screen tells the user to type. wifi_init() in main.c starts
 * the access point with the same password define. */
#define SETUP_AP_PASSWORD "12345678"
#define SETUP_AP_URL      "http://192.168.4.1"

/** Text and line colours, Red Night substitutions already applied. */
typedef struct { uint32_t title, secondary, value, waiting, border, accent; } setup_colors_t;

/** Fill the "WiFi Setup Required" screen. Returns the page root. */
lv_obj_t *setup_landscape_build(lv_obj_t *parent, const char *ap_name, const setup_colors_t *c);

/** Fill the "Ready to set up" overlay. @p out_url receives the address label,
 *  which the caller rewrites when the address changes. */
void setup_hint_landscape_fill(lv_obj_t *cont, const char *url, const char *hostname, const setup_colors_t *c,
                               lv_event_cb_t dismiss_cb, lv_event_cb_t never_cb, lv_obj_t **out_url);
