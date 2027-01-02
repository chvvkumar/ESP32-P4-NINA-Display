#pragma once

/**
 * @file nina_ota_prompt_internal.h
 * @brief Layout seam of the firmware update screens.
 *
 * nina_ota_prompt.c owns the texts, the modes, the button callbacks and the
 * colours, and builds the square and round composition. The landscape build
 * replaces that composition with nina_ota_prompt_landscape.c, which fills the
 * same handles. ota_divider stays NULL there.
 *
 * Display lock held by the caller.
 */

#include "sdkconfig.h"
#include "lvgl.h"
#include "screen_geom.h"

/* Families that show the download as a ring instead of a bar. */
#if SCREEN_ROUND || CONFIG_NINA_FAMILY_LANDSCAPE
#define OTA_HAS_RING 1
#else
#define OTA_HAS_RING 0
#endif

/* Update available */
extern lv_obj_t *ota_info_cont, *ota_lbl_title, *ota_lbl_version, *ota_divider;
extern lv_obj_t *ota_notes_cont, *ota_lbl_notes;
extern lv_obj_t *ota_btn_skip, *ota_btn_update, *ota_lbl_skip_text, *ota_lbl_update_text;
/* Download */
extern lv_obj_t *ota_progress_cont, *ota_lbl_dl_title, *ota_lbl_percent, *ota_lbl_hint;
/* Failed, and plain status messages */
extern lv_obj_t *ota_error_cont, *ota_lbl_err_title, *ota_lbl_error;
extern lv_obj_t *ota_btn_dismiss, *ota_lbl_dismiss_text;
/* Manual update */
extern lv_obj_t *ota_manual_cont, *ota_lbl_manual_icon, *ota_lbl_manual_title;
extern lv_obj_t *ota_lbl_manual_body, *ota_btn_manual_dismiss, *ota_lbl_manual_dismiss_text;

void ota_update_btn_cb(lv_event_t *e);
void ota_skip_btn_cb(lv_event_t *e);
void ota_dismiss_btn_cb(lv_event_t *e);

#if OTA_HAS_RING
#define OTA_RING_W  16
extern lv_obj_t *ota_ring_progress;

/** Download ring of outer diameter @p size: starts at twelve o'clock, runs
 *  clockwise, 0 to 100. Sets ota_ring_progress; the caller places it. */
void ota_ring_create(lv_obj_t *parent, int size);
#endif

#if CONFIG_NINA_FAMILY_LANDSCAPE
void nina_ota_prompt_landscape_create(lv_obj_t *overlay);

/** Colours that differ from the square and round screens. Runs at the end of
 *  nina_ota_prompt_apply_theme(), with a theme set. */
void nina_ota_prompt_landscape_style(void);

/** Write both versions on three lines and scroll the notes to the top. */
void nina_ota_prompt_landscape_versions(const char *new_version, const char *current_version);
#endif
