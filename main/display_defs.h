#pragma once

/**
 * @file display_defs.h
 * @brief Display-related constants shared across modules.
 *
 * Provides constants that are about the display hardware or LVGL usage,
 * not about application configuration.
 */

/** Standardized LVGL display lock timeout (ms).
 *  All callers should use this instead of 0 (infinite) to prevent deadlocks. */
#define LVGL_LOCK_TIMEOUT_MS 1000

/* Panel geometry is a runtime value: screen_w(), screen_h(),
 * screen_is_landscape(), screen_size() (the shorter side), screen_center(),
 * screen_safe_inset(), screen_safe_radius() and SCREEN_ROUND. */
#include "screen_geom.h"

/**
 * @brief Set the screen rotation (0-3 = 0/90/180/270 degrees).
 *
 * The single entry point for changing rotation. As well as calling
 * lv_display_set_rotation() it re-binds LVGL's draw buffers for the PPA
 * hardware-rotation layout, so setting the rotation any other way leaves the
 * buffers bound for the wrong mode. Safe to call repeatedly and in either
 * direction (0 <-> non-0).
 *
 * Any input is accepted (screen_rotation_normalize()): outside 0-3 is 0, and
 * landscape keeps only 0 and 2, mapping 1 to 0 and 3 to 2.
 *
 * @note The caller must already hold the display lock. Never call this from an
 *       ISR or from the display flush callback.
 */
void display_rotation_apply(int rot);
