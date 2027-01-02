#include "nina_ota_prompt.h"
#include "nina_ota_prompt_internal.h"
#include "nina_dashboard_internal.h"
#include "lv_font_warning_128.h"
#include "app_config.h"
#include "display_defs.h"
#include "ui_round.h"
#include "ota_github.h"
#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "nina_nav_arbiter.h"
#include "esp_timer.h"
#endif
#include "esp_heap_caps.h"
#include <string.h>
#include <stdio.h>

/* ── Widget pointers ────────────────────────────────────────────────── */
/* Shared with the landscape builder (nina_ota_prompt_internal.h). */
static lv_obj_t *ota_overlay = NULL;

/* Info mode widgets */
lv_obj_t *ota_info_cont      = NULL;
lv_obj_t *ota_lbl_title      = NULL;
lv_obj_t *ota_lbl_version    = NULL;
lv_obj_t *ota_divider        = NULL;
lv_obj_t *ota_notes_cont     = NULL;
lv_obj_t *ota_lbl_notes      = NULL;
lv_obj_t *ota_btn_skip       = NULL;
lv_obj_t *ota_btn_update     = NULL;
lv_obj_t *ota_lbl_skip_text  = NULL;
lv_obj_t *ota_lbl_update_text = NULL;

/* Progress mode widgets */
lv_obj_t *ota_progress_cont  = NULL;
lv_obj_t *ota_lbl_dl_title   = NULL;
lv_obj_t *ota_lbl_percent    = NULL;
lv_obj_t *ota_lbl_hint       = NULL;
#if OTA_HAS_RING
/* Round runs the progress on the panel PERIMETER instead of a chord-limited
 * horizontal bar: one arc flush with the glass, and no glow twin (an arc has no
 * second layer to offset it against, so a 40% copy of the ring just fringes).
 * Landscape draws the same ring, smaller, left of the release notes. */
lv_obj_t *ota_ring_progress  = NULL;
#else
static lv_obj_t *bar_progress   = NULL;
static lv_obj_t *bar_glow       = NULL;
#endif

/* Error mode widgets */
lv_obj_t *ota_error_cont     = NULL;
lv_obj_t *ota_lbl_err_title  = NULL;
lv_obj_t *ota_lbl_error      = NULL;
lv_obj_t *ota_btn_dismiss    = NULL;
lv_obj_t *ota_lbl_dismiss_text = NULL;

/* Manual-flash mode widgets */
lv_obj_t *ota_manual_cont       = NULL;
lv_obj_t *ota_lbl_manual_icon   = NULL;
lv_obj_t *ota_lbl_manual_title  = NULL;
lv_obj_t *ota_lbl_manual_body   = NULL;
lv_obj_t *ota_btn_manual_dismiss = NULL;
lv_obj_t *ota_lbl_manual_dismiss_text = NULL;

/* User action flags */
static volatile bool update_accepted = false;
static volatile bool update_skipped  = false;

/* ── Callbacks ──────────────────────────────────────────────────────── */

void ota_update_btn_cb(lv_event_t *e) {
    LV_UNUSED(e);
    update_accepted = true;
}

void ota_skip_btn_cb(lv_event_t *e) {
    LV_UNUSED(e);
    update_skipped = true;
}

void ota_dismiss_btn_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_ota_prompt_hide();
}

/* ── Helpers ────────────────────────────────────────────────────────── */

/* Dim a color to ~30% brightness for bar track / glow */
static uint32_t dim_color(uint32_t c) {
    uint8_t r = ((c >> 16) & 0xFF) * 30 / 100;
    uint8_t g = ((c >> 8)  & 0xFF) * 30 / 100;
    uint8_t b = ((c)       & 0xFF) * 30 / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

/* Paint the download progress on whichever widget this family built: the
 * ring on round and landscape, the bar plus its glow twin on square. Safe before
 * create() -- every pointer is NULL then. */
static void ota_progress_paint(int percent, bool animate)
{
#if OTA_HAS_RING
    LV_UNUSED(animate);   /* lv_arc has no per-call anim flag; it snaps. */
    if (ota_ring_progress) lv_arc_set_value(ota_ring_progress, percent);
#else
    lv_anim_enable_t a = animate ? LV_ANIM_ON : LV_ANIM_OFF;
    if (bar_progress) lv_bar_set_value(bar_progress, percent, a);
    if (bar_glow)     lv_bar_set_value(bar_glow, percent, a);
#endif
}

#if OTA_HAS_RING
void ota_ring_create(lv_obj_t *parent, int size)
{
    ota_ring_progress = lv_arc_create(parent);
    lv_obj_remove_style_all(ota_ring_progress);
    lv_obj_add_flag(ota_ring_progress, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_remove_flag(ota_ring_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ota_ring_progress, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_style(ota_ring_progress, NULL, LV_PART_KNOB);
    lv_obj_set_size(ota_ring_progress, size, size);
    /* Twelve o'clock start, one full turn clockwise. */
    lv_arc_set_rotation(ota_ring_progress, 270);
    lv_arc_set_bg_angles(ota_ring_progress, 0, 360);
    lv_arc_set_range(ota_ring_progress, 0, 100);
    lv_arc_set_value(ota_ring_progress, 0);
    lv_obj_set_style_bg_opa(ota_ring_progress, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ota_ring_progress, OTA_RING_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ota_ring_progress, lv_color_hex(0x1a1a2e), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ota_ring_progress, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(ota_ring_progress, false, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ota_ring_progress, OTA_RING_W, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ota_ring_progress, lv_color_hex(0x3b82f6), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ota_ring_progress, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(ota_ring_progress, false, LV_PART_INDICATOR);
}
#endif

/* ── Create ─────────────────────────────────────────────────────────── */

void nina_ota_prompt_create(lv_obj_t *parent) {
    ota_overlay = lv_obj_create(parent);
    lv_obj_remove_style_all(ota_overlay);
    lv_obj_set_size(ota_overlay, screen_w(), screen_h());
    lv_obj_set_style_bg_color(ota_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(ota_overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(ota_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ota_overlay, LV_OBJ_FLAG_GESTURE_BUBBLE);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    nina_ota_prompt_landscape_create(ota_overlay);
#else
    /* ── Info container (release notes + buttons) ── */
    ota_info_cont = lv_obj_create(ota_overlay);
    lv_obj_remove_style_all(ota_info_cont);
    lv_obj_set_size(ota_info_cont, screen_size(), screen_size());
    lv_obj_center(ota_info_cont);
    lv_obj_set_flex_flow(ota_info_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ota_info_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* 30 on square (ui_page_inset() is 16, so the literal wins), the safe
     * inset on round: 105 at 720, 118 at 800. Everything inside is centred
     * with FLEX_ALIGN_CENTER on the cross axis, so the pad is the only thing
     * that has to move. */
    lv_obj_set_style_pad_all(ota_info_cont, LV_MAX(30, ui_page_inset()), 0);
    lv_obj_set_style_pad_row(ota_info_cont, 12, 0);
    lv_obj_clear_flag(ota_info_cont, LV_OBJ_FLAG_SCROLLABLE);

    /* Title */
    ota_lbl_title = lv_label_create(ota_info_cont);
    lv_label_set_text(ota_lbl_title, "Firmware Update Available");
    lv_obj_set_style_text_font(ota_lbl_title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(ota_lbl_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(ota_lbl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(ota_lbl_title, LV_PCT(100));
    lv_obj_set_style_pad_top(ota_lbl_title, 40, 0);
    lv_obj_set_style_pad_bottom(ota_lbl_title, 8, 0);

    /* Version line */
    ota_lbl_version = lv_label_create(ota_info_cont);
    lv_label_set_text(ota_lbl_version, "");
    lv_obj_set_style_text_font(ota_lbl_version, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_version, lv_color_hex(0x3b82f6), 0);
    lv_obj_set_style_text_align(ota_lbl_version, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(ota_lbl_version, LV_PCT(100));

    /* Divider */
    ota_divider = lv_obj_create(ota_info_cont);
    lv_obj_remove_style_all(ota_divider);
    lv_obj_set_width(ota_divider, LV_PCT(90));
    lv_obj_set_height(ota_divider, 1);
    lv_obj_set_style_bg_color(ota_divider, lv_color_hex(0x444444), 0);
    lv_obj_set_style_bg_opa(ota_divider, LV_OPA_60, 0);
    lv_obj_set_style_margin_top(ota_divider, 4, 0);
    lv_obj_set_style_margin_bottom(ota_divider, 4, 0);

    /* Scrollable release notes area */
    ota_notes_cont = lv_obj_create(ota_info_cont);
    lv_obj_remove_style_all(ota_notes_cont);
    lv_obj_set_width(ota_notes_cont, LV_PCT(90));
    lv_obj_set_height(ota_notes_cont, 320);
    lv_obj_set_scrollbar_mode(ota_notes_cont, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_all(ota_notes_cont, 10, 0);
    lv_obj_add_flag(ota_notes_cont, LV_OBJ_FLAG_SCROLLABLE);

    ota_lbl_notes = lv_label_create(ota_notes_cont);
    lv_label_set_text(ota_lbl_notes, "");
    lv_obj_set_width(ota_lbl_notes, LV_PCT(100));
    lv_label_set_long_mode(ota_lbl_notes, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(ota_lbl_notes, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_notes, lv_color_hex(0xCCCCCC), 0);
    lv_obj_set_style_text_line_space(ota_lbl_notes, 6, 0);

    /* Button row */
    lv_obj_t *btn_row = lv_obj_create(ota_info_cont);
    lv_obj_remove_style_all(btn_row);
    lv_obj_set_width(btn_row, LV_PCT(100));
    lv_obj_set_height(btn_row, 80);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btn_row, 24, 0);
    lv_obj_set_style_pad_top(btn_row, 8, 0);

    /* Skip button — ghost outline */
    ota_btn_skip = lv_button_create(btn_row);
    lv_obj_set_size(ota_btn_skip, 280, 68);
    lv_obj_set_style_radius(ota_btn_skip, 14, 0);
    lv_obj_set_style_bg_opa(ota_btn_skip, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ota_btn_skip, 1, 0);
    lv_obj_set_style_border_color(ota_btn_skip, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_opa(ota_btn_skip, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(ota_btn_skip, 0, 0);
    lv_obj_set_style_bg_color(ota_btn_skip, lv_color_hex(0x333333), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ota_btn_skip, LV_OPA_40, LV_STATE_PRESSED);
    lv_obj_add_event_cb(ota_btn_skip, ota_skip_btn_cb, LV_EVENT_CLICKED, NULL);

    ota_lbl_skip_text = lv_label_create(ota_btn_skip);
    lv_label_set_text(ota_lbl_skip_text, "Skip");
    lv_obj_set_style_text_font(ota_lbl_skip_text, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_skip_text, lv_color_hex(0x999999), 0);
    lv_obj_center(ota_lbl_skip_text);

    /* Update button — solid accent */
    ota_btn_update = lv_button_create(btn_row);
    lv_obj_set_size(ota_btn_update, 280, 68);
    lv_obj_set_style_radius(ota_btn_update, 14, 0);
    lv_obj_set_style_bg_color(ota_btn_update, lv_color_hex(0x3b82f6), 0);
    lv_obj_set_style_bg_opa(ota_btn_update, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_btn_update, 0, 0);
    lv_obj_set_style_shadow_width(ota_btn_update, 0, 0);
    lv_obj_set_style_bg_color(ota_btn_update, lv_color_hex(0x1d4ed8), LV_STATE_PRESSED);
    lv_obj_add_event_cb(ota_btn_update, ota_update_btn_cb, LV_EVENT_CLICKED, NULL);

    ota_lbl_update_text = lv_label_create(ota_btn_update);
    lv_label_set_text(ota_lbl_update_text, "Update Now");
    lv_obj_set_style_text_font(ota_lbl_update_text, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_update_text, lv_color_hex(0x000000), 0);
    lv_obj_center(ota_lbl_update_text);

    /* ── Progress container (hidden initially) ── */
    ota_progress_cont = lv_obj_create(ota_overlay);
    lv_obj_remove_style_all(ota_progress_cont);
    lv_obj_set_size(ota_progress_cont, screen_size(), screen_size());
    lv_obj_center(ota_progress_cont);
    lv_obj_set_flex_flow(ota_progress_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ota_progress_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ota_progress_cont, 16, 0);
    lv_obj_add_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_progress_cont, LV_OBJ_FLAG_SCROLLABLE);

    ota_lbl_dl_title = lv_label_create(ota_progress_cont);
    lv_label_set_text(ota_lbl_dl_title, "Downloading Update");
    lv_obj_set_style_text_font(ota_lbl_dl_title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(ota_lbl_dl_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(ota_lbl_dl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(ota_lbl_dl_title, LV_PCT(90));

    ota_lbl_percent = lv_label_create(ota_progress_cont);
    lv_label_set_text(ota_lbl_percent, "0%");
    lv_obj_set_style_text_font(ota_lbl_percent, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(ota_lbl_percent, lv_color_hex(0x3b82f6), 0);
    lv_obj_set_style_text_align(ota_lbl_percent, LV_TEXT_ALIGN_CENTER, 0);

    ota_lbl_hint = lv_label_create(ota_progress_cont);
    lv_label_set_text(ota_lbl_hint, "Do not power off");
    lv_obj_set_style_text_font(ota_lbl_hint, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ota_lbl_hint, lv_color_hex(0x555555), 0);
    lv_obj_set_style_text_align(ota_lbl_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(ota_lbl_hint, 8, 0);

#if SCREEN_ROUND
    /* Perimeter ring. The centreline is screen_center() - OTA_RING_W/2, so the
     * OUTER edge lands on the glass and the download reads as the rim of the
     * device itself. IGNORE_LAYOUT keeps it out of ota_progress_cont's flex column,
     * which stays the title / percent / hint stack in the middle. */
    const int ota_ring_r = screen_center() - OTA_RING_W / 2;
    ota_ring_create(ota_progress_cont, 2 * ota_ring_r + OTA_RING_W);
    lv_obj_center(ota_ring_progress);
#else
    /* 580 on square (ui_page_root_size() is 688, so the literal wins). The bar
     * is centred at about mid height. */
    const int ota_bar_w = LV_MIN(580, ui_page_root_size());

    /* Bar container — holds glow + main bar overlapping */
    lv_obj_t *bar_wrap = lv_obj_create(ota_progress_cont);
    lv_obj_remove_style_all(bar_wrap);
    lv_obj_set_size(bar_wrap, ota_bar_w, 28);
    lv_obj_clear_flag(bar_wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_top(bar_wrap, 16, 0);

    /* Glow behind bar */
    bar_glow = lv_bar_create(bar_wrap);
    lv_obj_remove_style_all(bar_glow);
    lv_obj_set_size(bar_glow, ota_bar_w, 24);
    lv_bar_set_range(bar_glow, 0, 100);
    lv_bar_set_value(bar_glow, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(bar_glow, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_radius(bar_glow, 12, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar_glow, lv_color_hex(0x3b82f6), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar_glow, LV_OPA_40, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar_glow, 12, LV_PART_INDICATOR);
    lv_obj_center(bar_glow);

    /* Main bar */
    bar_progress = lv_bar_create(bar_wrap);
    lv_obj_remove_style_all(bar_progress);
    lv_obj_set_size(bar_progress, ota_bar_w - 20, 12);
    lv_bar_set_range(bar_progress, 0, 100);
    lv_bar_set_value(bar_progress, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar_progress, lv_color_hex(0x1a1a2e), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar_progress, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_radius(bar_progress, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar_progress, lv_color_hex(0x3b82f6), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar_progress, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar_progress, 6, LV_PART_INDICATOR);
    lv_obj_center(bar_progress);
#endif

    /* ── Error container (hidden initially) ── */
    ota_error_cont = lv_obj_create(ota_overlay);
    lv_obj_remove_style_all(ota_error_cont);
    lv_obj_set_size(ota_error_cont, screen_size(), screen_size());
    lv_obj_center(ota_error_cont);
    lv_obj_set_flex_flow(ota_error_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ota_error_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ota_error_cont, 20, 0);
    lv_obj_add_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_error_cont, LV_OBJ_FLAG_SCROLLABLE);

    ota_lbl_err_title = lv_label_create(ota_error_cont);
    lv_label_set_text(ota_lbl_err_title, "Update Failed");
    lv_obj_set_style_text_font(ota_lbl_err_title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(ota_lbl_err_title, lv_color_hex(0xFF4444), 0);
    lv_obj_set_style_text_align(ota_lbl_err_title, LV_TEXT_ALIGN_CENTER, 0);

    ota_lbl_error = lv_label_create(ota_error_cont);
    lv_label_set_text(ota_lbl_error, "");
    lv_obj_set_width(ota_lbl_error, LV_PCT(80));
    lv_label_set_long_mode(ota_lbl_error, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(ota_lbl_error, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(ota_lbl_error, lv_color_hex(0xCCCCCC), 0);
    lv_obj_set_style_text_align(ota_lbl_error, LV_TEXT_ALIGN_CENTER, 0);

    ota_btn_dismiss = lv_button_create(ota_error_cont);
    lv_obj_set_size(ota_btn_dismiss, 280, 68);
    lv_obj_set_style_radius(ota_btn_dismiss, 14, 0);
    lv_obj_set_style_bg_opa(ota_btn_dismiss, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ota_btn_dismiss, 1, 0);
    lv_obj_set_style_border_color(ota_btn_dismiss, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_opa(ota_btn_dismiss, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(ota_btn_dismiss, 0, 0);
    lv_obj_set_style_bg_color(ota_btn_dismiss, lv_color_hex(0x333333), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ota_btn_dismiss, LV_OPA_40, LV_STATE_PRESSED);
    lv_obj_add_event_cb(ota_btn_dismiss, ota_dismiss_btn_cb, LV_EVENT_CLICKED, NULL);

    ota_lbl_dismiss_text = lv_label_create(ota_btn_dismiss);
    lv_label_set_text(ota_lbl_dismiss_text, "Dismiss");
    lv_obj_set_style_text_font(ota_lbl_dismiss_text, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_dismiss_text, lv_color_hex(0x999999), 0);
    lv_obj_center(ota_lbl_dismiss_text);

    /* ── Manual-flash container (hidden initially) ── */
    ota_manual_cont = lv_obj_create(ota_overlay);
    lv_obj_remove_style_all(ota_manual_cont);
    lv_obj_set_size(ota_manual_cont, screen_size(), screen_size());
    lv_obj_center(ota_manual_cont);
    lv_obj_set_flex_flow(ota_manual_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ota_manual_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    /* Same row as ota_info_cont's pad above: 30 on square, safe inset on round.
     * ota_manual_cont's stack is centred on both axes, so nothing depended on the
     * old literal, but keeping the two containers' pads in lockstep means the
     * step-8 verification grep for "pad_all(ota_info_cont, 30" or "pad_all(*, 30"
     * does not silently miss this sibling. */
    lv_obj_set_style_pad_all(ota_manual_cont, LV_MAX(30, ui_page_inset()), 0);
    lv_obj_set_style_pad_row(ota_manual_cont, 16, 0);
    lv_obj_add_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_manual_cont, LV_OBJ_FLAG_SCROLLABLE);

    /* Warning glyph — amber, NOT themed */
    ota_lbl_manual_icon = lv_label_create(ota_manual_cont);
    lv_label_set_text(ota_lbl_manual_icon, WARNING_GLYPH);
    lv_obj_set_style_text_font(ota_lbl_manual_icon, &lv_font_warning_128, 0);
    lv_obj_set_style_text_color(ota_lbl_manual_icon, lv_color_hex(0xFFB300), 0);
    lv_obj_set_style_text_align(ota_lbl_manual_icon, LV_TEXT_ALIGN_CENTER, 0);

    /* Title */
    ota_lbl_manual_title = lv_label_create(ota_manual_cont);
    lv_label_set_text(ota_lbl_manual_title, "Manual Update Required");
    lv_obj_set_style_text_font(ota_lbl_manual_title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(ota_lbl_manual_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(ota_lbl_manual_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(ota_lbl_manual_title, LV_PCT(90));

    /* Explanation body (wrap) */
    ota_lbl_manual_body = lv_label_create(ota_manual_cont);
    lv_label_set_text(ota_lbl_manual_body, "");
    lv_obj_set_width(ota_lbl_manual_body, LV_PCT(85));
    lv_label_set_long_mode(ota_lbl_manual_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(ota_lbl_manual_body, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ota_lbl_manual_body, lv_color_hex(0xCCCCCC), 0);
    lv_obj_set_style_text_align(ota_lbl_manual_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(ota_lbl_manual_body, 6, 0);

    /* Single Dismiss button — reuse dismiss button style + callback */
    ota_btn_manual_dismiss = lv_button_create(ota_manual_cont);
    lv_obj_set_size(ota_btn_manual_dismiss, 280, 68);
    lv_obj_set_style_radius(ota_btn_manual_dismiss, 14, 0);
    lv_obj_set_style_bg_opa(ota_btn_manual_dismiss, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ota_btn_manual_dismiss, 1, 0);
    lv_obj_set_style_border_color(ota_btn_manual_dismiss, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_opa(ota_btn_manual_dismiss, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(ota_btn_manual_dismiss, 0, 0);
    lv_obj_set_style_bg_color(ota_btn_manual_dismiss, lv_color_hex(0x333333), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ota_btn_manual_dismiss, LV_OPA_40, LV_STATE_PRESSED);
    lv_obj_set_style_margin_top(ota_btn_manual_dismiss, 8, 0);
    lv_obj_add_event_cb(ota_btn_manual_dismiss, ota_dismiss_btn_cb, LV_EVENT_CLICKED, NULL);

    ota_lbl_manual_dismiss_text = lv_label_create(ota_btn_manual_dismiss);
    lv_label_set_text(ota_lbl_manual_dismiss_text, "Dismiss");
    lv_obj_set_style_text_font(ota_lbl_manual_dismiss_text, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(ota_lbl_manual_dismiss_text, lv_color_hex(0x999999), 0);
    lv_obj_center(ota_lbl_manual_dismiss_text);
#endif /* CONFIG_NINA_FAMILY_LANDSCAPE */
}

/* ── Markdown-to-plaintext helper ───────────────────────────────────── */

/**
 * Light cleanup of markdown summary for on-screen display:
 *  - Strips `**bold**` markers
 *  - Converts `- ` list items into separate lines
 *  - Collapses multiple blank lines
 */
static void format_notes_for_display(const char *src, char *dst, size_t dst_size) {
    if (!src || !dst || dst_size == 0) return;
    size_t di = 0;

    while (*src && di + 1 < dst_size) {
        /* Strip **bold** markers */
        if (src[0] == '*' && src[1] == '*') {
            src += 2;
            continue;
        }
        /* Convert markdown bullet "- " at start of line to a newline-separated item */
        if ((src[0] == '-' || src[0] == '*') && src[1] == ' ' &&
            (di == 0 || dst[di - 1] == '\n')) {
            /* Already at line start — skip the bullet marker */
            src += 2;
            /* Skip leading whitespace after bullet */
            while (*src == ' ') src++;
            continue;
        }
        dst[di++] = *src++;
    }
    dst[di] = '\0';

    /* Trim trailing whitespace */
    while (di > 0 && (dst[di - 1] == '\n' || dst[di - 1] == '\r' || dst[di - 1] == ' ')) {
        dst[--di] = '\0';
    }
}

/* ── Overlay visibility ─────────────────────────────────────────────── */

/* On landscape the overlay freezes page changes while it is up. Only the edge
 * counts: a mode change on an open overlay, or a second hide, does nothing. */
static void overlay_set_open(bool open)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    if (open != nina_ota_prompt_visible()) {
        if (open) {
            nav_arbiter_notify_modal_open();
        } else {
            nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
        }
    }
#endif
    if (open) {
        lv_obj_clear_flag(ota_overlay, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ota_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

/* The landscape notes box stands beside both the prompt and the download, so it
 * is not part of either container. Elsewhere it hides with ota_info_cont. */
static void notes_show(bool show)
{
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_flag(ota_notes_cont, LV_OBJ_FLAG_HIDDEN, !show);
#else
    LV_UNUSED(show);
#endif
}

/* ── Public API ─────────────────────────────────────────────────────── */

void nina_ota_prompt_show(const char *new_version, const char *current_version, const char *release_notes) {
    if (!ota_overlay) return;

    update_accepted = false;
    update_skipped = false;

    /* Apply theme before showing */
    nina_ota_prompt_apply_theme();

#if CONFIG_NINA_FAMILY_LANDSCAPE
    nina_ota_prompt_landscape_versions(new_version, current_version);
#else
    /* Set version text — use ASCII arrow (Montserrat lacks the Unicode glyph) */
    char ver_buf[80];
    snprintf(ver_buf, sizeof(ver_buf), "%s  >>  %s", current_version, new_version);
    lv_label_set_text(ota_lbl_version, ver_buf);
#endif

    /* Set notes — clean up markdown for on-screen display */
    if (release_notes) {
        char *formatted = heap_caps_calloc(1, 1024, MALLOC_CAP_SPIRAM);
        if (!formatted) {
            lv_label_set_text(ota_lbl_notes, "No release notes available.");
        } else {
            format_notes_for_display(release_notes, formatted, 1024);
            lv_label_set_text(ota_lbl_notes, formatted[0] ? formatted : "No release notes available.");
            free(formatted);
        }
    } else {
        lv_label_set_text(ota_lbl_notes, "No release notes available.");
    }

    /* Show info, hide progress, error and manual */
    lv_obj_clear_flag(ota_info_cont, LV_OBJ_FLAG_HIDDEN);
    notes_show(true);
    lv_obj_add_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);

    /* Reset progress */
    lv_label_set_text(ota_lbl_percent, "0%");
    ota_progress_paint(0, false);

    /* Show overlay */
    overlay_set_open(true);
}

void nina_ota_prompt_hide(void) {
    if (!ota_overlay) return;
    overlay_set_open(false);
    update_accepted = false;
    update_skipped = false;
}

bool nina_ota_prompt_visible(void) {
    if (!ota_overlay) return false;
    return !lv_obj_has_flag(ota_overlay, LV_OBJ_FLAG_HIDDEN);
}

void nina_ota_prompt_show_progress(void) {
    if (!ota_overlay) return;
    lv_obj_add_flag(ota_info_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    notes_show(true);

    lv_label_set_text(ota_lbl_percent, "0%");
    ota_progress_paint(0, false);
}

void nina_ota_prompt_set_progress(int percent) {
    if (!ota_overlay) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;

    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", percent);
    lv_label_set_text(ota_lbl_percent, buf);
    ota_progress_paint(percent, true);
}

void nina_ota_prompt_show_error(const char *error_msg) {
    if (!ota_overlay) return;
    lv_obj_add_flag(ota_info_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    notes_show(false);

    lv_label_set_text(ota_lbl_err_title, "Update Failed");
    lv_obj_set_style_text_color(ota_lbl_err_title, lv_color_hex(0xFF4444), 0);
    lv_label_set_text(ota_lbl_error, error_msg ? error_msg : "Unknown error");
}

void nina_ota_prompt_show_status(const char *title, const char *message) {
    if (!ota_overlay) return;
    lv_obj_add_flag(ota_info_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    notes_show(false);

    /* Use accent color for title instead of error red */
    uint32_t accent = 0x3b82f6;
    if (current_theme) {
        int gb = app_config_get()->color_brightness;
        accent = app_config_apply_brightness(current_theme->progress_color, gb);
    }
    lv_label_set_text(ota_lbl_err_title, title ? title : "");
    lv_obj_set_style_text_color(ota_lbl_err_title, lv_color_hex(accent), 0);
    lv_label_set_text(ota_lbl_error, message ? message : "");
}

/* Paragraph break of the manual text: landscape has room for a blank line. */
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define PARA "\n\n"
#else
#define PARA "\n"
#endif

void nina_ota_prompt_show_manual_flash(const char *tag, const char *full_erase_tag) {
    if (!ota_overlay) return;

    /* No accept/skip in this mode — only dismissal */
    update_accepted = false;
    update_skipped = false;

    /* Apply theme before showing */
    nina_ota_prompt_apply_theme();

    /* Hide every other mode container */
    lv_obj_add_flag(ota_info_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_progress_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ota_error_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ota_manual_cont, LV_OBJ_FLAG_HIDDEN);
    notes_show(false);

    const char *tag_s = tag ? tag : "";

    /* When the full-erase marker is on an INTERMEDIATE release (different from the
     * target), name that triggering version. When full_erase_tag is empty (the
     * history-incomplete fail-safe) or equals the target, the single-version copy
     * is correct. The file name is the family's own: its project name plus
     * "-factory.bin". The longest text, landscape
     * with three 31 character tags, is 422 characters. */
    const char *family = ota_family_expected_name();
    char body[512];
    if (full_erase_tag && full_erase_tag[0] && strcmp(full_erase_tag, tag_s) != 0) {
        snprintf(body, sizeof(body),
                 "Firmware %s can't be installed over WiFi." PARA
                 "Release %s on the way to %s needs a full erase, so the whole "
                 "update must be flashed by USB." PARA
                 "Back up settings first: web UI > Backup > Download Backup." PARA
                 "On a computer, connect by USB and flash %s-factory.bin "
                 "with the ESP Web Flasher. Full steps on the GitHub release page.",
                 tag_s, full_erase_tag, tag_s, family);
    } else {
        snprintf(body, sizeof(body),
                 "Firmware %s can't be installed over WiFi." PARA
                 "Back up settings first: web UI > Backup > Download Backup." PARA
                 "On a computer, connect by USB and flash %s-factory.bin "
                 "with the ESP Web Flasher. Full steps on the GitHub release page.",
                 tag_s, family);
    }
    lv_label_set_text(ota_lbl_manual_body, body);

    /* Show overlay */
    overlay_set_open(true);
}

void nina_ota_prompt_apply_theme(void) {
    if (!ota_overlay || !current_theme) return;
    int gb = app_config_get()->color_brightness;

    uint32_t accent = app_config_apply_brightness(current_theme->progress_color, gb);
    uint32_t text   = app_config_apply_brightness(current_theme->text_color, gb);
    uint32_t label  = app_config_apply_brightness(current_theme->label_color, gb);
    uint32_t border = current_theme->bento_border;
    uint32_t bg     = current_theme->bg_main;

    /* ── Overlay background ── */
    lv_obj_set_style_bg_color(ota_overlay, lv_color_hex(bg), 0);

    /* ── Info screen ── */
    if (ota_lbl_title)
        lv_obj_set_style_text_color(ota_lbl_title, lv_color_hex(text), 0);
    if (ota_lbl_version)
        lv_obj_set_style_text_color(ota_lbl_version, lv_color_hex(accent), 0);
    if (ota_divider)
        lv_obj_set_style_bg_color(ota_divider, lv_color_hex(border), 0);
    if (ota_lbl_notes)
        lv_obj_set_style_text_color(ota_lbl_notes, lv_color_hex(text), 0);

    /* Skip button */
    if (ota_btn_skip) {
        lv_obj_set_style_border_color(ota_btn_skip, lv_color_hex(border), 0);
        lv_obj_set_style_bg_color(ota_btn_skip, lv_color_hex(border), LV_STATE_PRESSED);
    }
    if (ota_lbl_skip_text)
        lv_obj_set_style_text_color(ota_lbl_skip_text, lv_color_hex(label), 0);

    /* Update button */
    if (ota_btn_update) {
        lv_obj_set_style_bg_color(ota_btn_update, lv_color_hex(accent), 0);
        lv_obj_set_style_bg_color(ota_btn_update, lv_color_hex(dim_color(accent)), LV_STATE_PRESSED);
    }

    /* ── Progress screen ── */
    if (ota_lbl_dl_title)
        lv_obj_set_style_text_color(ota_lbl_dl_title, lv_color_hex(text), 0);
    if (ota_lbl_percent)
        lv_obj_set_style_text_color(ota_lbl_percent, lv_color_hex(accent), 0);
    if (ota_lbl_hint)
        lv_obj_set_style_text_color(ota_lbl_hint, lv_color_hex(label), 0);
#if OTA_HAS_RING
    if (ota_ring_progress) {
        lv_obj_set_style_arc_color(ota_ring_progress, lv_color_hex(dim_color(accent)), LV_PART_MAIN);
        lv_obj_set_style_arc_color(ota_ring_progress, lv_color_hex(accent), LV_PART_INDICATOR);
    }
#else
    if (bar_glow)
        lv_obj_set_style_bg_color(bar_glow, lv_color_hex(accent), LV_PART_INDICATOR);
    if (bar_progress) {
        lv_obj_set_style_bg_color(bar_progress, lv_color_hex(dim_color(accent)), LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar_progress, lv_color_hex(accent), LV_PART_INDICATOR);
    }
#endif

    /* ── Error screen ── */
    if (ota_lbl_error)
        lv_obj_set_style_text_color(ota_lbl_error, lv_color_hex(text), 0);
    if (ota_btn_dismiss) {
        lv_obj_set_style_border_color(ota_btn_dismiss, lv_color_hex(border), 0);
        lv_obj_set_style_bg_color(ota_btn_dismiss, lv_color_hex(border), LV_STATE_PRESSED);
    }
    if (ota_lbl_dismiss_text)
        lv_obj_set_style_text_color(ota_lbl_dismiss_text, lv_color_hex(label), 0);

    /* ── Manual-flash screen ── (glyph stays amber 0xFFB300, not themed) */
    if (ota_lbl_manual_title)
        lv_obj_set_style_text_color(ota_lbl_manual_title, lv_color_hex(text), 0);
    if (ota_lbl_manual_body)
        lv_obj_set_style_text_color(ota_lbl_manual_body, lv_color_hex(text), 0);
    if (ota_btn_manual_dismiss) {
        lv_obj_set_style_border_color(ota_btn_manual_dismiss, lv_color_hex(border), 0);
        lv_obj_set_style_bg_color(ota_btn_manual_dismiss, lv_color_hex(border), LV_STATE_PRESSED);
    }
    if (ota_lbl_manual_dismiss_text)
        lv_obj_set_style_text_color(ota_lbl_manual_dismiss_text, lv_color_hex(label), 0);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    nina_ota_prompt_landscape_style();
#endif

    lv_obj_invalidate(ota_overlay);
}

bool nina_ota_prompt_update_accepted(void) {
    bool val = update_accepted;
    update_accepted = false;
    return val;
}

bool nina_ota_prompt_skipped(void) {
    bool val = update_skipped;
    update_skipped = false;
    return val;
}
