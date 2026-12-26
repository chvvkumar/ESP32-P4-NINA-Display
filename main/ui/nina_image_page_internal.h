#pragma once

/**
 * @file nina_image_page_internal.h
 * @brief Layout seam for the image page spine.
 *
 * The page (nina_image_page.c) owns the frames, the timers, the config reads,
 * the formatting and every colour. A builder creates and places the caption
 * widgets and the Moon labels and writes the handles into image_page_t, and
 * does nothing else. Exactly one builder is compiled per shape family; the
 * square one is a whole-function #if in nina_image_page.c, the round one lives
 * in nina_image_page_round.c and is listed in nina_round_srcs, the landscape
 * one lives in nina_image_page_landscape.c and is listed in
 * nina_landscape_srcs.
 *
 * Every entry point here runs on the LVGL task with the display lock already
 * held by the caller. Nothing here takes the lock.
 */

#include "nina_image_page.h"
#include "lvgl.h"
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Apply the caption text style: transparent background, historic chip padding
 * and the theme's caption colour (white, or the theme red under Red Night).
 * An lv_arclabel gets the colour only, never the padding or the background
 * (guideline C1: no rectangular background behind rim text).
 */
void image_page_caption_style(lv_obj_t *lbl);

static inline void set_label_if_changed(lv_obj_t *label, const char *text)
{
    if (!label) return;
    const char *cur = lv_label_get_text(label);
    if (!cur || strcmp(cur, text) != 0) lv_label_set_text(label, text);
}

/* The panel is still waiting for WiFi or for the clock: not a failure. */
static inline bool image_page_error_is_wait(const char *msg)
{
    return strncmp(msg, "Waiting for ", 12) == 0;
}

/* Caption slots for set_caption_if_changed() / p->caption_shadow. */
#define IMG_CAP_REGION 0
#define IMG_CAP_STAMP  1

/**
 * Build overlay_bar, lbl_region, lbl_timestamp and, on the Moon instance, the
 * four moon labels plus any shape that replaces a number. @p page_container is
 * p->root; the two crossfade images already exist as its children 0 and 1, so
 * everything created here stacks above them.
 *
 * A builder sets sizes, angles, ranges and alignment only. Colours come from
 * the page: image_page_caption_style() for text, moon_arc_apply_theme() for the
 * lunar age arc and its tick (spec B.2).
 */
void image_page_build_overlay_square(image_page_t *p, lv_obj_t *page_container);
void image_page_build_overlay_round(image_page_t *p, lv_obj_t *page_container);

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Landscape: the widgets live in nina_image_page_landscape.c, not in
 * image_page_t, and the composition can change with every picture. */
void image_page_build_overlay_landscape(image_page_t *p, lv_obj_t *page_container);
/* Pick the composition for a lw x lh picture, rebuild the overlay when it
 * changed, and set p->box. Returns true when the picture must not be enlarged. */
bool image_page_landscape_prepare(image_page_t *p, const app_config_t *cfg, uint32_t lw, uint32_t lh);
/* Loop ticks of the two animated pages: tick pos (0-based, oldest first) of
 * count is the frame on screen. A count below 2 hides them. */
void image_page_landscape_loop(image_page_t *p, int pos, int count);
/* "Could not load ..." over the empty page with the reason below it. NULL or ""
 * hides it. No-op on the pages that do not name their failures. */
void image_page_landscape_failed(image_page_t *p, const char *reason);
/* Show or hide the text group. The Sun arc is not part of it. */
void image_page_landscape_set_text(image_page_t *p, bool visible);
/* Write one caption slot. The caller has already dropped unchanged text. */
void image_page_landscape_caption(image_page_t *p, int slot, const char *text);
/* Refresh the Moon texts, phase discs and path. No-op on the other pages and
 * while the text is hidden. */
void image_page_landscape_moon(image_page_t *p);
/* Point the Sun headline, arc and chooser at the channel of the picture on
 * screen (p->sun_shown), or at the channel in use while there is none. No-op on
 * the other pages and in Layout B. */
void image_page_landscape_sun(image_page_t *p);
void image_page_landscape_theme(image_page_t *p);
void image_page_landscape_leave(image_page_t *p);
#endif

#ifdef __cplusplus
}
#endif
