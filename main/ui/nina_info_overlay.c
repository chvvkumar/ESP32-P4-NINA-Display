/**
 * @file nina_info_overlay.c
 * @brief Shared info overlay framework — base container, helpers, dispatch.
 *
 * Creates a single fullscreen overlay with title bar, content area, back button,
 * and loading label. Content is cleared and rebuilt when show() switches type.
 * Per-type content builders live in separate files (nina_info_camera.c, etc.).
 */

#include "nina_info_internal.h"
#include "nina_dashboard.h"
#include "nina_dashboard_internal.h"
#include "nina_nav_arbiter.h"
#include "ui_round.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>

/* ── Shared widget state ─────────────────────────────────────────── */
lv_obj_t *info_overlay       = NULL;
lv_obj_t *info_title_bar     = NULL;
lv_obj_t *info_lbl_title     = NULL;
lv_obj_t *info_lbl_instance  = NULL;
lv_obj_t *info_content       = NULL;
lv_obj_t *info_loading_lbl   = NULL;
lv_obj_t *info_btn_back      = NULL;
lv_obj_t *info_btn_back_lbl  = NULL;

volatile bool info_requested          = false;
info_overlay_type_t info_current_type = INFO_OVERLAY_CAMERA;
int info_return_page                  = 0;

/* Track which content type is currently built (-1 = none) */
static int built_content_type = -1;

/* An open panel asks for its data again while it still shows its loading text:
 * tasks.c drops a request that gets no answer. Runs from show() until data
 * arrives or the panel closes. */
#define INFO_REASK_MS 30000
static lv_timer_t *s_reask_timer = NULL;

/* True from show() until tasks.c takes that request. */
static volatile bool s_first_ask_pending = false;

/* ── Theme helpers ───────────────────────────────────────────────── */

uint32_t info_get_text_color(int gb) {
    if (theme_is_red_night(current_theme)) {
        return app_config_apply_brightness(current_theme->text_color, gb);
    }
    return app_config_apply_brightness(0xffffff, gb);
}

/* ── Data request ────────────────────────────────────────────────── */

static void reask_timer_cb(lv_timer_t *t) {
    LV_UNUSED(t);
    info_requested = true;
}

static void reask_stop(void) {
    if (s_reask_timer) {
        lv_timer_delete(s_reask_timer);
        s_reask_timer = NULL;
    }
}

static void reask_start(void) {
    if (s_reask_timer) {
        lv_timer_reset(s_reask_timer);
    } else {
        s_reask_timer = lv_timer_create(reask_timer_cb, INFO_REASK_MS, NULL);
    }
}

/* The panel shows its data now. */
static void info_loaded(void) {
    if (info_loading_lbl) lv_obj_add_flag(info_loading_lbl, LV_OBJ_FLAG_HIDDEN);
    /* A repeated request that tasks.c has not taken yet is no longer needed.
     * The request of a panel that has just opened always goes out. */
    if (s_reask_timer && !s_first_ask_pending) info_requested = false;
    reask_stop();
}

/* A result belongs to the panel only if it is open, shows this kind, and
 * (landscape) its own request has gone out: before that, a result answers the
 * request of a panel opened earlier, possibly for another rig. */
static bool info_accepts(info_overlay_type_t type) {
    if (!info_overlay || lv_obj_has_flag(info_overlay, LV_OBJ_FLAG_HIDDEN)) return false;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    if (s_first_ask_pending) return false;
#endif
    return info_current_type == type;
}

/* ── Back button callback ────────────────────────────────────────── */

static void info_back_btn_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_info_overlay_hide();
    nina_dashboard_show_page(info_return_page, 0);
}

/* ── Title text for each overlay type ────────────────────────────── */

static const char *overlay_titles[] = {
    "CAMERA & ENVIRONMENT",
    "MOUNT POSITION",
    "IMAGE STATISTICS",
    "SEQUENCE DETAILS",
    "FILTER WHEEL",
    "AUTOFOCUS CURVE",
    "SESSION STATISTICS",
};

/* ── Create overlay (once) ───────────────────────────────────────── */

void nina_info_overlay_create(lv_obj_t *parent) {
    int gb = app_config_get()->color_brightness;

    /* Base container */
    info_overlay = lv_obj_create(parent);
    lv_obj_remove_style_all(info_overlay);
    lv_obj_set_size(info_overlay, screen_w(), screen_h());
    if (current_theme) {
        lv_obj_set_style_bg_color(info_overlay, lv_color_hex(current_theme->bg_main), 0);
    } else {
        lv_obj_set_style_bg_color(info_overlay, lv_color_hex(0x000000), 0);
    }
    lv_obj_set_style_bg_opa(info_overlay, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(info_overlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(info_overlay, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    /* INFO_OUTER_PAD (16) on square, the safe inset on round. The overlay is a
     * full-panel object, so this pad is what carries the title bar, the
     * content column and the floating back button inside the circle: LVGL
     * aligns children against the parent's content box, which this shrinks. */
    lv_obj_set_style_pad_all(info_overlay, ui_page_inset(), 0);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_pad_row(info_overlay, INFO_LAND_GAP, 0);
#else
    lv_obj_set_style_pad_row(info_overlay, 10, 0);
#endif
    lv_obj_add_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(info_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(info_overlay, LV_OBJ_FLAG_GESTURE_BUBBLE);

    /* ── Title bar ── */
    info_title_bar = lv_obj_create(info_overlay);
    lv_obj_remove_style_all(info_title_bar);
    lv_obj_add_style(info_title_bar, &style_header_gradient, 0);
    lv_obj_set_width(info_title_bar, LV_PCT(100));
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_height(info_title_bar, INFO_LAND_TITLE_H);
    lv_obj_set_style_pad_all(info_title_bar, 0, 0);
    lv_obj_set_style_pad_hor(info_title_bar, 20, 0);
#else
    lv_obj_set_height(info_title_bar, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(info_title_bar, 14, 0);
#endif
    lv_obj_set_flex_flow(info_title_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(info_title_bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(info_title_bar, LV_OBJ_FLAG_SCROLLABLE);

    info_lbl_title = lv_label_create(info_title_bar);
    lv_obj_set_style_text_font(info_lbl_title, &lv_font_montserrat_28, 0);
    ui_set_theme_text_color(info_lbl_title, UI_THEME_COLOR(header_text_color));
    lv_label_set_text(info_lbl_title, "INFO");

    info_lbl_instance = lv_label_create(info_title_bar);
    lv_obj_set_style_text_font(info_lbl_instance, &lv_font_montserrat_18, 0);
    ui_set_theme_text_color(info_lbl_instance, UI_THEME_COLOR(label_color));
    lv_label_set_text(info_lbl_instance, "");
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_text_font(info_lbl_instance, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_align(info_lbl_instance, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_pad_column(info_title_bar, 16, 0);
    lv_obj_set_flex_grow(info_lbl_instance, 1);
    info_land_one_line(info_lbl_instance);
#endif

    /* ── Content area ── */
    info_content = lv_obj_create(info_overlay);
    lv_obj_remove_style_all(info_content);
    lv_obj_set_width(info_content, LV_PCT(100));
    lv_obj_set_flex_grow(info_content, 1);
    lv_obj_set_flex_flow(info_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(info_content, 10, 0);
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_set_style_pad_bottom(info_content, INFO_BACK_BTN_H + INFO_OUTER_PAD, 0);
#endif
    lv_obj_clear_flag(info_content, LV_OBJ_FLAG_SCROLLABLE);

    /* ── Loading label (floating, centered in content) ── */
    info_loading_lbl = lv_label_create(info_content);
    lv_obj_set_style_text_font(info_loading_lbl, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(info_loading_lbl, lv_color_hex(info_get_text_color(gb)), 0);
    lv_label_set_text(info_loading_lbl, "Loading...");
    lv_obj_add_flag(info_loading_lbl, LV_OBJ_FLAG_FLOATING);
    lv_obj_center(info_loading_lbl);

    /* ── Back button (floating, bottom-right) ── */
    info_btn_back = lv_button_create(info_overlay);
    lv_obj_set_size(info_btn_back, INFO_BACK_BTN_W, INFO_BACK_BTN_H);
    lv_obj_set_style_radius(info_btn_back, 14, 0);
    lv_obj_set_style_bg_opa(info_btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(info_btn_back,
        lv_color_hex(current_theme ? current_theme->bento_border : 0x333333), 0);
    lv_obj_set_style_bg_color(info_btn_back,
        lv_color_hex(current_theme ? current_theme->progress_color : 0x4FC3F7), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(info_btn_back, 0, 0);
    lv_obj_set_style_shadow_width(info_btn_back, 0, 0);
    lv_obj_add_flag(info_btn_back, LV_OBJ_FLAG_FLOATING);
#if CONFIG_NINA_FAMILY_LANDSCAPE
    lv_obj_align(info_btn_back, LV_ALIGN_BOTTOM_RIGHT, 0, 0);   /* beside the bottom row */
#else
    lv_obj_align(info_btn_back, LV_ALIGN_BOTTOM_RIGHT, -INFO_OUTER_PAD, -INFO_OUTER_PAD);
#endif

    info_btn_back_lbl = lv_label_create(info_btn_back);
    lv_label_set_text(info_btn_back_lbl, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(info_btn_back_lbl, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(info_btn_back_lbl, lv_color_hex(info_get_text_color(gb)), 0);
    lv_obj_center(info_btn_back_lbl);

    lv_obj_add_event_cb(info_btn_back, info_back_btn_cb, LV_EVENT_CLICKED, NULL);

    built_content_type = -1;
}

#if CONFIG_NINA_FAMILY_LANDSCAPE
static void style_loading_box(void) {
    lv_obj_set_style_bg_color(info_loading_lbl,
        lv_color_hex(current_theme ? current_theme->bg_main : 0x000000), 0);
    lv_obj_set_style_border_color(info_loading_lbl,
        lv_color_hex(current_theme ? current_theme->bento_border : 0x333333), 0);
}
#endif

/* ── Build the content of one overlay type ───────────────────────── */

static void rebuild_content(info_overlay_type_t type) {
    lv_obj_clean(info_content);

    /* Re-create loading label since clean() destroyed it */
    int gb = app_config_get()->color_brightness;
    info_loading_lbl = lv_label_create(info_content);
    lv_obj_set_style_text_font(info_loading_lbl, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(info_loading_lbl,
        lv_color_hex(info_get_text_color(gb)), 0);
    lv_label_set_text(info_loading_lbl, "Loading...");
    lv_obj_add_flag(info_loading_lbl, LV_OBJ_FLAG_FLOATING);
    lv_obj_center(info_loading_lbl);

    /* Build type-specific content */
    switch (type) {
    case INFO_OVERLAY_CAMERA:    build_camera_content(info_content);    break;
    case INFO_OVERLAY_MOUNT:     build_mount_content(info_content);     break;
    case INFO_OVERLAY_IMAGESTATS: build_imagestats_content(info_content); break;
    case INFO_OVERLAY_SEQUENCE:  build_sequence_content(info_content);  break;
    case INFO_OVERLAY_FILTER:    build_filter_content(info_content);    break;
    case INFO_OVERLAY_AUTOFOCUS:      build_autofocus_content(info_content);      break;
    case INFO_OVERLAY_SESSION_STATS:  build_session_stats_content(info_content); break;
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    /* The cards cover the middle of the content area: the loading text sits on
     * top of them, on its own background. */
    style_loading_box();
    lv_obj_set_style_bg_opa(info_loading_lbl, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(info_loading_lbl, 1, 0);
    lv_obj_set_style_radius(info_loading_lbl, 14, 0);
    lv_obj_set_style_pad_hor(info_loading_lbl, 24, 0);
    lv_obj_set_style_pad_ver(info_loading_lbl, 14, 0);
    lv_obj_move_foreground(info_loading_lbl);
#else
    /* Re-apply bottom padding: some builders call lv_obj_remove_style_all()
     * which strips the padding set in create(). */
    lv_obj_set_style_pad_bottom(info_content, INFO_BACK_BTN_H + INFO_OUTER_PAD, 0);
#endif

    built_content_type = (int)type;
}

/* ── Show ─────────────────────────────────────────────────────────── */

void nina_info_overlay_show(info_overlay_type_t type, int page_index) {
    if (!info_overlay) return;

    /* Freeze the arbiter only on the hidden->visible edge so the modal-open and
     * modal-close notifications stay paired even if show() is re-invoked for a
     * different overlay type while already visible. */
    bool was_hidden = lv_obj_has_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);
    if (was_hidden) {
        nav_arbiter_notify_modal_open();
    }

    info_current_type = type;
    info_return_page  = page_index;

    /* Update title text */
    if (info_lbl_title && (int)type < (int)(sizeof(overlay_titles) / sizeof(overlay_titles[0]))) {
        lv_label_set_text(info_lbl_title, overlay_titles[type]);
    }

    /* Update instance hostname in title bar */
    if (info_lbl_instance) {
        int inst_idx = page_index - NINA_PAGE_OFFSET;  /* NINA page index -> instance 0..N-1 */
        if (inst_idx >= 0 && inst_idx < MAX_NINA_INSTANCES) {
            const char *url = app_config_get_instance_url(inst_idx);
            char host[64] = {0};
            extract_host_from_url(url, host, sizeof(host));
            lv_label_set_text(info_lbl_instance, host);
        } else {
            lv_label_set_text(info_lbl_instance, "");
        }
    }

    /* Clear content and rebuild for this type. Landscape rebuilds on every open,
     * so a panel never opens with another rig's values or an earlier theme. */
#if !CONFIG_NINA_FAMILY_LANDSCAPE
    if (built_content_type != (int)type)
#endif
    {
        rebuild_content(type);
    }

    /* Show loading label */
    if (info_loading_lbl) {
        lv_obj_clear_flag(info_loading_lbl, LV_OBJ_FLAG_HIDDEN);
    }

    /* Show overlay */
    lv_obj_clear_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);

    /* Ensure back button is on top */
    if (info_btn_back) lv_obj_move_foreground(info_btn_back);

    /* Request data fetch */
    s_first_ask_pending = true;
    info_requested = true;
    reask_start();
}

/* ── Hide ─────────────────────────────────────────────────────────── */

void nina_info_overlay_hide(void) {
    if (info_overlay) {
        /* Unfreeze only on the visible->hidden edge to pair with show(). */
        bool was_visible = !lv_obj_has_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);
        if (was_visible) {
            nav_arbiter_notify_modal_close(esp_timer_get_time() / 1000);
        }
    }
    info_requested = false;
    s_first_ask_pending = false;
    reask_stop();
}

/* ── Query functions ─────────────────────────────────────────────── */

bool nina_info_overlay_visible(void) {
    return info_overlay && !lv_obj_has_flag(info_overlay, LV_OBJ_FLAG_HIDDEN);
}

int nina_info_overlay_get_rig(void) {
    return nina_info_overlay_visible() ? info_return_page - NINA_PAGE_OFFSET : -1;
}

bool nina_info_overlay_requested(void) {
    return info_requested;
}

void nina_info_overlay_clear_request(void) {
    info_requested = false;
    s_first_ask_pending = false;
}

info_overlay_type_t nina_info_overlay_get_type(void) {
    return info_current_type;
}

/* ── Data population dispatch ────────────────────────────────────── */

void nina_info_overlay_set_camera_data(const camera_detail_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_CAMERA)) return;

    populate_camera_data(data);
    info_loaded();
}

void nina_info_overlay_set_mount_data(const mount_detail_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_MOUNT)) return;

    populate_mount_data(data);
    info_loaded();
}

void nina_info_overlay_set_imagestats_data(const imagestats_detail_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_IMAGESTATS)) return;
    populate_imagestats_data(data);
    info_loaded();
}

void nina_info_overlay_set_sequence_data(const sequence_detail_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_SEQUENCE)) return;
    populate_sequence_data(data);
    info_loaded();
}

void nina_info_overlay_set_filter_data(const filter_detail_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_FILTER)) return;
    populate_filter_data(data);
    info_loaded();
}

void nina_info_overlay_set_autofocus_data(const autofocus_data_t *data) {
    if (!data || !info_accepts(INFO_OVERLAY_AUTOFOCUS)) return;
    populate_autofocus_data(data);
    info_loaded();
}

void nina_info_overlay_set_session_stats(int instance) {
    if (!info_accepts(INFO_OVERLAY_SESSION_STATS)) return;
    populate_session_stats_data(instance);
    info_loaded();
}

/* ── Theme ───────────────────────────────────────────────────────── */

void nina_info_overlay_apply_theme(void) {
    if (!info_overlay || !current_theme) return;

    int gb = app_config_get()->color_brightness;

    /* Overlay background */
    lv_obj_set_style_bg_color(info_overlay, lv_color_hex(current_theme->bg_main), 0);

    /* Title */
    if (info_lbl_title) {
        lv_obj_set_style_text_color(info_lbl_title,
            lv_color_hex(app_config_apply_brightness(current_theme->header_text_color, gb)), 0);
    }

    /* Instance label */
    if (info_lbl_instance) {
        lv_obj_set_style_text_color(info_lbl_instance,
            lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    }

    /* Loading label */
    if (info_loading_lbl) {
        lv_obj_set_style_text_color(info_loading_lbl,
            lv_color_hex(info_get_text_color(gb)), 0);
    }

    /* Back button */
    if (info_btn_back) {
        lv_obj_set_style_bg_color(info_btn_back, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_color(info_btn_back,
            lv_color_hex(current_theme->progress_color), LV_STATE_PRESSED);
    }
    if (info_btn_back_lbl) {
        lv_obj_set_style_text_color(info_btn_back_lbl,
            lv_color_hex(info_get_text_color(gb)), 0);
    }

    /* Dispatch theme update to active content builder */
    if (!lv_obj_has_flag(info_overlay, LV_OBJ_FLAG_HIDDEN)) {
#if CONFIG_NINA_FAMILY_LANDSCAPE
        /* These four have no restyle of their own: build them again. */
        if (info_current_type == INFO_OVERLAY_IMAGESTATS
            || info_current_type == INFO_OVERLAY_SEQUENCE
            || info_current_type == INFO_OVERLAY_FILTER
            || info_current_type == INFO_OVERLAY_SESSION_STATS) {
            rebuild_content(info_current_type);
            reask_start();
        } else if (info_loading_lbl) {
            style_loading_box();
        }
        /* The next result brings back the state colours (cooler, tracking, filters). */
        info_requested = true;
#endif
        switch (info_current_type) {
        case INFO_OVERLAY_CAMERA:    theme_camera_content();    break;
        case INFO_OVERLAY_MOUNT:     theme_mount_content();     break;
        case INFO_OVERLAY_AUTOFOCUS:      theme_autofocus_content();      break;
        case INFO_OVERLAY_SESSION_STATS:  theme_session_stats_content();  break;
        default: break;
        }
    }
}
