#pragma once

/**
 * @file nina_spotify_internal.h
 * @brief Seam between the Spotify page (nina_spotify.c) and its 1024x600
 *        landscape composition (nina_spotify_landscape.c). Landscape only.
 *
 * Every function runs with the display lock held by the caller, except
 * spotify_landscape_stage_cover().
 */

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* Side of the square box an album cover is fitted into, in pixels. */
#define SPOTIFY_LAND_COVER 600

typedef enum { SPOTIFY_VIEW_ARTWORK, SPOTIFY_VIEW_PLAYING, SPOTIFY_VIEW_TRACK_INFO } spotify_view_t;

/** Where the builder stores the widgets nina_spotify.c updates. */
typedef struct {
    lv_obj_t **art;
    lv_obj_t **title, **subtitle, **artist, **album;
    lv_obj_t **min_title, **min_subtitle, **min_artist, **min_album, **min_progress;
    lv_obj_t **progress, **elapsed, **total;
    lv_obj_t **prev, **play, **next;
    lv_obj_t **info_box, **controls_box, **min_box;
} spotify_slots_t;

/**
 * Create all widgets in the Artwork view, without colours: the caller applies
 * the theme. @p page is the full-panel root.
 * @return false when there was no memory for the gradient. The page then works
 *         on a flat colour.
 */
bool spotify_landscape_build(lv_obj_t *page, const spotify_slots_t *s);

void spotify_landscape_set_view(spotify_view_t view);

/** Background gradient from @p top_rgb to near black. No-op when unchanged. */
void spotify_landscape_set_tint(uint32_t top_rgb);

/** Fit every track text that changed since the last call, or all of them when
 *  the scroll setting changed. */
void spotify_landscape_fit_text(void);

/** Write a label if its text changed. Track texts must always be written
 *  through this: LVGL replaces the end of a shortened text with dots in place,
 *  so the text it holds cannot be compared. */
void spotify_landscape_set_text(lv_obj_t *label, const char *text);

/**
 * Pick the background colour of a new cover and draw its gradient off screen.
 * Slow (reads the whole picture), so call it WITHOUT the display lock, before
 * nina_spotify_set_album_art() and from the same task. @p px is tightly packed
 * RGB565, not yet changed for Red Night, and is not kept.
 */
void spotify_landscape_stage_cover(const uint16_t *px, uint32_t w, uint32_t h);

/** Colour found by the last stage call. False when the cover has none. */
bool spotify_landscape_staged_tint(uint32_t *out_rgb);

/** Put the staged gradient on screen if it was drawn for @p top_rgb. */
void spotify_landscape_show_staged(uint32_t top_rgb);
