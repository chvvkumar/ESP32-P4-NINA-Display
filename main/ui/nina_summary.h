#pragma once

#include "lvgl.h"
#include "nina_client.h"

/**
 * @brief Create the summary page showing connected NINA instances at a glance.
 *
 * Pre-creates cards for ALL MAX_NINA_INSTANCES fixed-identity slots (hidden by
 * default). cards[i] always corresponds to NINA instance i, regardless of which
 * slots are currently enabled. Visibility is driven at runtime by
 * nina_slot_available[] and live connection state in summary_page_update().
 * An empty-state message is displayed when no instances are connected.
 *
 * @param parent Parent LVGL container (main_cont)
 * @return The page object (caller hides it initially if needed)
 */
lv_obj_t *summary_page_create(lv_obj_t *parent);

/**
 * @brief Re-evaluate card visibility for the current nina_slot_available[] set.
 *
 * Hides cards for unavailable slots and resets the layout epoch so the next
 * summary_page_update() forces a full layout pass. Must be called under the
 * LVGL display lock. Called by nina_dashboard_rebuild_slot (Task 1.4) after a
 * slot is created or destroyed.
 */
void summary_page_rebuild(void);

/**
 * @brief Update summary cards with live NINA data.
 *
 * Only connected instances are shown. Cards auto-resize via flex_grow
 * with 3-tier font scaling (1, 2, or 3 visible cards).
 * Shows empty state when all instances are disconnected.
 *
 * @param instances Array of nina_client_t data for all instances
 * @param count Number of instances
 * @param locked Per-instance trylock results (length >= count); cards whose
 *        locked[i] is false keep their previous data-bearing contents this
 *        cycle instead of reading a mid-commit instance. May be NULL to update
 *        every card unconditionally.
 */
void summary_page_update(const nina_client_t *instances, int count, const bool *locked);

/**
 * @brief Apply the current theme to the summary page.
 */
void summary_page_apply_theme(void);

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Row pictures, landscape only. The caller holds the LVGL display lock. */

/**
 * @brief True when this rig's row needs a picture: the rig is online, nothing
 *        is asked for yet, and there is no picture, it is out of date, or the
 *        box has another size than the one it was asked for.
 * @param w,h Picture box size, written only when true.
 */
bool summary_shot_wanted(int instance, int *w, int *h);

/**
 * @brief true: a request for the current box is on its way. false: it was
 *        lost, ask again.
 */
void summary_shot_note_request(int instance, bool asked);

/**
 * @brief Show a new picture. TAKES OWNERSHIP of @p rgb565 (tight RGB565,
 *        released with free()), also when it is not used.
 */
void summary_shot_set(int instance, uint8_t *rgb565, uint32_t w, uint32_t h, uint32_t size);

/** @brief The picture is out of date: keep showing it and ask for a new one. */
void summary_shot_mark_stale(int instance);
#endif
