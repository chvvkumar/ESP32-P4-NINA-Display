/**
 * @file screen_geom.h
 * @brief Panel geometry as runtime values, not compile-time constants.
 *
 * The width and height are resolved once by board_profile_init(), before any UI or encoder
 * code runs, and never changes afterwards. Everything here is a plain integer
 * read, so a page can call screen_size() in a layout pass without cost.
 *
 * No ESP-IDF, FreeRTOS or LVGL dependency: test/host/test_screen_geom.c
 * compiles screen_geom.c directly.
 */
#ifndef SCREEN_GEOM_H
#define SCREEN_GEOM_H

#include <stdbool.h>
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Compiled shape family: 1 on the round binary, 0 on the square one. */
#if defined(CONFIG_NINA_FAMILY_ROUND)
#define SCREEN_ROUND 1
#else
#define SCREEN_ROUND 0
#endif

/**
 * Integer stand-in for sqrt(2), in thousandths. A layout pass must not run
 * floating point, and the inscribed-square arithmetic needs the ratio.
 */
#define SCREEN_SQRT2_1000 1414

/* Definitions live in screen_geom.c. Read them through the accessors. */
extern int g_screen_w;
extern int g_screen_h;
extern int g_screen_size;   /* min(g_screen_w, g_screen_h) */
extern int g_screen_safe_inset;
extern int g_screen_safe_radius;

/** @brief Panel width in pixels. */
static inline int screen_w(void) { return g_screen_w; }

/** @brief Panel height in pixels. */
static inline int screen_h(void) { return g_screen_h; }

/** @brief True when the panel is wider than it is tall. */
static inline bool screen_is_landscape(void) { return g_screen_w > g_screen_h; }

/** @brief Shorter panel side in pixels: the edge of the largest square that fits. */
static inline int screen_size(void) { return g_screen_size; }

/** @brief Half of screen_size(): the centre on either axis of a square panel. */
static inline int screen_center(void) { return g_screen_size / 2; }

/**
 * @brief Pixels from each edge to the safe square: 0 on square panels, 118 at
 *        800 and 105 at 720 on round ones. A circular safe area is rotation
 *        invariant, so one inset serves all four rotations.
 */
static inline int screen_safe_inset(void) { return g_screen_safe_inset; }

/** @brief Pixels from the centre to the safe circle. 0 on square panels. */
static inline int screen_safe_radius(void) { return g_screen_safe_radius; }

/**
 * @brief Set the geometry. Called once, from board_profile_init().
 *
 * A side outside 240..1024 leaves everything unchanged. Inset and radius are
 * limited against the shorter side.
 */
void screen_geom_set_wh(int w, int h, int safe_inset, int safe_radius);

/** @brief screen_geom_set_wh() for a square panel. */
void screen_geom_set(int size, int safe_inset, int safe_radius);

/**
 * @brief The only rotation rule. 0-3 = 0/90/180/270 degrees; anything else is 0.
 *        Landscape has no portrait layouts, so it keeps only 0 and 180.
 */
static inline int screen_rotation_normalize(int rot)
{
    if (rot < 0 || rot > 3) {
        return 0;
    }
    return screen_is_landscape() ? (rot & 2) : rot;
}

/** @brief Increment between the rotations a user can choose. */
static inline int screen_rotation_step(void) { return screen_is_landscape() ? 2 : 1; }

#ifdef __cplusplus
}
#endif

#endif /* SCREEN_GEOM_H */
