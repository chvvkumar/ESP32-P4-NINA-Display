/**
 * @file nina_sysinfo.c
 * @brief System information page — IP, hostname, WiFi quality, CPU, memory, PSRAM stats.
 */

#include "nina_sysinfo.h"
#include "nina_sysinfo_internal.h"
#include "nina_dashboard.h"
#include "nina_dashboard_internal.h"
#include "app_config.h"
#include "themes.h"
#include "ui_round.h"
#if CONFIG_NINA_FAMILY_LANDSCAPE
#include "ui_landscape.h"
#endif

#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>
#include "perf_monitor.h"
#include "time_parse.h"
#include "nina_idle_indicator.h"
#include "nina_net_debug.h"
#include "wifi_join.h"

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* ── Layout ──────────────────────────────────────────────────────────── */
#define SI_GAP       10
#endif

/* ── Widgets ─────────────────────────────────────────────────────────── */
/* The si_ handles are shared with the landscape builder (nina_sysinfo_internal.h). */
static lv_obj_t *si_page        = NULL;

/* Network card */
lv_obj_t *si_lbl_hostname_val = NULL;
lv_obj_t *si_lbl_sta_ip_val   = NULL;
lv_obj_t *si_lbl_ap_ip_val    = NULL;
lv_obj_t *si_lbl_mac_val      = NULL;

/* WiFi card */
lv_obj_t *si_lbl_ssid_val    = NULL;
lv_obj_t *si_lbl_rssi_val    = NULL;
lv_obj_t *si_lbl_channel_val = NULL;
lv_obj_t *si_bar_wifi        = NULL;

/* Memory card */
lv_obj_t *si_lbl_heap_val    = NULL;
lv_obj_t *si_bar_heap        = NULL;
lv_obj_t *si_lbl_psram_val   = NULL;
lv_obj_t *si_bar_psram       = NULL;

/* System card */
lv_obj_t *si_lbl_chip_val    = NULL;
lv_obj_t *si_lbl_idf_val     = NULL;
lv_obj_t *si_lbl_uptime_val  = NULL;
lv_obj_t *si_lbl_tasks_val   = NULL;

/* Performance card (debug mode) */
lv_obj_t *si_perf_card = NULL;
lv_obj_t *si_lbl_poll_cycle_val = NULL;
lv_obj_t *si_lbl_http_reqs_val  = NULL;
lv_obj_t *si_lbl_ws_events_val  = NULL;
lv_obj_t *si_lbl_json_parses_val = NULL;
lv_obj_t *si_lbl_lock_wait_val  = NULL;
lv_obj_t *si_lbl_stack_hwm_val  = NULL;

/* CPU card (debug mode) */
lv_obj_t *si_cpu_card = NULL;
lv_obj_t *si_lbl_core0_val   = NULL;
lv_obj_t *si_bar_core0       = NULL;
lv_obj_t *si_lbl_core1_val   = NULL;
lv_obj_t *si_bar_core1       = NULL;
lv_obj_t *si_lbl_cputotal_val = NULL;
lv_obj_t *si_bar_cputotal    = NULL;
lv_obj_t *si_lbl_headroom_val = NULL;
lv_obj_t *si_lbl_lvgl_fps_val = NULL;
lv_obj_t *si_lbl_top_task_val = NULL;

/* Bar color helper: returns dim/medium/bright red when Red Night,
 * otherwise returns standard green/yellow/red based on percentage. */
uint32_t sysinfo_level_color(int pct, int low_thresh, int high_thresh) {
    if (theme_is_red_night(current_theme)) {
        /* Dim, medium, bright red levels */
        if (pct < low_thresh)  return 0x7f1d1d;  /* dim red */
        if (pct < high_thresh) return 0xcc0000;   /* medium red */
        return 0xff0000;                           /* bright red */
    }
    if (pct < low_thresh)  return 0x22c55e;  /* green */
    if (pct < high_thresh) return 0xeab308;  /* yellow */
    return 0xef4444;                           /* red */
}

/* ── Helpers ─────────────────────────────────────────────────────────── */

/* Card/section/kv factories are shared: ui_card/ui_section_label/ui_kv (ui_helpers.h).
 * This page uses card pad 12 / row gap 4, key font 18, value font 20. */

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static lv_obj_t *make_bar(lv_obj_t *parent) {
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_width(bar, LV_PCT(100));
    lv_obj_set_height(bar, 8);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(bar, 4, 0);
    lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
    if (current_theme) {
        lv_obj_set_style_bg_color(bar, lv_color_hex(current_theme->bento_border), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(current_theme->progress_color), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    }
    return bar;
}
#endif

/* ── Gear Button → Settings ──────────────────────────────────────────── */

/* Navigate from sysinfo to settings page — sysinfo is at SYSINFO_PAGE_IDX,
 * settings is right before it at SETTINGS_PAGE_IDX. */
static void gear_btn_cb(lv_event_t *e) {
    LV_UNUSED(e);
    nina_dashboard_show_page(SETTINGS_PAGE_IDX(page_count), total_page_count);
}

/* ── Background tap → NET TRACE overlay (debug_mode only) ────────────── */

static void net_debug_tap_cb(lv_event_t *e) {
    LV_UNUSED(e);
    if (!app_config_get()->debug_mode) return;
    lv_indev_t *indev = lv_indev_active();
    if (indev && lv_indev_get_gesture_dir(indev) != LV_DIR_NONE) {
        return;   /* that was a page swipe, not a tap */
    }
    nina_net_debug_show();
}

/* Transparent floating tap-catcher over the whole page: cards are clickable
 * so a page-level CLICKED would never see taps on them. Sits below the gear
 * button in z-order; scroll gestures still chain to si_page. */
static void make_tap_layer(void) {
    lv_obj_t *tap_layer = lv_obj_create(si_page);
    lv_obj_remove_style_all(tap_layer);
    lv_obj_set_size(tap_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(tap_layer, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(tap_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(tap_layer, net_debug_tap_cb, LV_EVENT_CLICKED, NULL);
}

/* ── Page Creation ───────────────────────────────────────────────────── */

#if CONFIG_NINA_FAMILY_LANDSCAPE

static lv_obj_t *s_btn_gear    = NULL;
static bool      s_built_debug = false;   /* view on screen: debug or normal */
static bool      s_restyle     = false;   /* theme changed since the last build */

/* Build the view that matches debug mode, in the current colours. The Settings
 * button is made again after it, so it stays on top and takes the new colours. */
static void landscape_rebuild(void) {
    s_built_debug = g_perf.enabled;
    s_restyle = false;
    sysinfo_landscape_build(si_page, s_built_debug);
    if (!lv_obj_get_child(si_page, 1)) make_tap_layer();

    if (s_btn_gear) lv_obj_delete(s_btn_gear);
    s_btn_gear = ui_land_button(si_page, LV_SYMBOL_SETTINGS, &lv_font_montserrat_44,
                                912, s_built_debug ? 10 : 12, 96, 64, gear_btn_cb, NULL);
    ui_set_theme_text_color(lv_obj_get_child(s_btn_gear, 0), UI_THEME_COLOR(header_text_color));
    lv_obj_set_ext_click_area(s_btn_gear, 10);
}

lv_obj_t *sysinfo_page_create(lv_obj_t *parent) {
    si_page = ui_land_root(parent);
    s_btn_gear = NULL;
    landscape_rebuild();
    nina_idle_indicator_create(si_page, LV_ALIGN_BOTTOM_MID, false);
    return si_page;
}

#else

lv_obj_t *sysinfo_page_create(lv_obj_t *parent) {
    si_page = lv_obj_create(parent);
    lv_obj_remove_style_all(si_page);
    /* 688 on square, 510 at 720 round, 564 at 800 round. See nina_summary.c
     * for why the root is centred instead of left at the parent's origin. */
    lv_obj_set_size(si_page, ui_page_root_size(), ui_page_root_size());
    lv_obj_center(si_page);
    lv_obj_set_flex_flow(si_page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(si_page, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(si_page, SI_GAP, 0);
    lv_obj_set_scrollbar_mode(si_page, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(si_page, LV_DIR_VER);

    /* ── Title ── */
    lv_obj_t *hdr = lv_obj_create(si_page);
    lv_obj_remove_style_all(hdr);
    /* No gradient header — keep it transparent */
    lv_obj_set_width(hdr, LV_PCT(100));
    lv_obj_set_height(hdr, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(hdr, 10, 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hdr, 12, 0);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    /* Left side: icon + title grouped together */
    lv_obj_t *hdr_left = lv_obj_create(hdr);
    lv_obj_remove_style_all(hdr_left);
    lv_obj_set_size(hdr_left, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr_left, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr_left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hdr_left, 12, 0);

    ui_label(hdr_left, "System", &lv_font_montserrat_28, UI_THEME_COLOR(header_text_color));

    /* ── Two-column layout for cards ── */
    lv_obj_t *cols = lv_obj_create(si_page);
    lv_obj_remove_style_all(cols);
    lv_obj_set_width(cols, LV_PCT(100));
    lv_obj_set_flex_grow(cols, 1);
    lv_obj_set_flex_flow(cols, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(cols, SI_GAP, 0);

    /* Left column */
    lv_obj_t *col_left = lv_obj_create(cols);
    lv_obj_remove_style_all(col_left);
    lv_obj_set_flex_grow(col_left, 1);
    lv_obj_set_height(col_left, LV_PCT(100));
    lv_obj_set_flex_flow(col_left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col_left, SI_GAP, 0);

    /* Right column */
    lv_obj_t *col_right = lv_obj_create(cols);
    lv_obj_remove_style_all(col_right);
    lv_obj_set_flex_grow(col_right, 1);
    lv_obj_set_height(col_right, LV_PCT(100));
    lv_obj_set_flex_flow(col_right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col_right, SI_GAP, 0);

    /* ── Network Card (left) ── */
    {
        lv_obj_t *card = ui_card(col_left, 12, 4);
        ui_section_label(card, "NETWORK");
        si_lbl_hostname_val = ui_kv(card, "Hostname", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_sta_ip_val = ui_kv(card, "STA IP", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_ap_ip_val = ui_kv(card, "AP IP", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_mac_val = ui_kv(card, "MAC", &lv_font_montserrat_18, &lv_font_montserrat_20);
    }

    /* ── WiFi Card (left) ── */
    {
        lv_obj_t *card = ui_card(col_left, 12, 4);
        ui_section_label(card, "WIFI");
        si_lbl_ssid_val = ui_kv(card, "SSID", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_rssi_val = ui_kv(card, "RSSI", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_channel_val = ui_kv(card, "Channel", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_wifi = make_bar(card);
    }

    /* ── Memory Card (right) ── */
    {
        lv_obj_t *card = ui_card(col_right, 12, 4);
        ui_section_label(card, "MEMORY");
        si_lbl_heap_val = ui_kv(card, "Heap", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_heap = make_bar(card);
        si_lbl_psram_val = ui_kv(card, "PSRAM", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_psram = make_bar(card);
    }

    /* ── CPU Card (right, visible when debug mode enabled) ── */
    {
        si_cpu_card = ui_card(col_right, 12, 4);
        ui_section_label(si_cpu_card, "CPU");
        si_lbl_core0_val = ui_kv(si_cpu_card, "Core 0", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_core0 = make_bar(si_cpu_card);
        si_lbl_core1_val = ui_kv(si_cpu_card, "Core 1", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_core1 = make_bar(si_cpu_card);
        si_lbl_cputotal_val = ui_kv(si_cpu_card, "Total", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_bar_cputotal = make_bar(si_cpu_card);
        si_lbl_headroom_val = ui_kv(si_cpu_card, "Headroom", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_lvgl_fps_val = ui_kv(si_cpu_card, "Render", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_top_task_val = ui_kv(si_cpu_card, "Top Task", &lv_font_montserrat_18, &lv_font_montserrat_20);
        if (!g_perf.enabled) lv_obj_add_flag(si_cpu_card, LV_OBJ_FLAG_HIDDEN);
    }

    /* ── System Card (right) ── */
    {
        lv_obj_t *card = ui_card(col_right, 12, 4);
        ui_section_label(card, "SYSTEM");
        si_lbl_chip_val = ui_kv(card, "Chip", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_idf_val = ui_kv(card, "IDF", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_uptime_val = ui_kv(card, "Uptime", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_tasks_val = ui_kv(card, "Tasks", &lv_font_montserrat_18, &lv_font_montserrat_20);
    }

    /* ── Performance Card (left, visible when debug mode enabled) ── */
    {
        si_perf_card = ui_card(col_left, 12, 4);
        ui_section_label(si_perf_card, "PERFORMANCE");
        si_lbl_poll_cycle_val = ui_kv(si_perf_card, "Poll Cycle", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_http_reqs_val = ui_kv(si_perf_card, "HTTP Reqs", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_ws_events_val = ui_kv(si_perf_card, "WS Events", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_json_parses_val = ui_kv(si_perf_card, "JSON Parses", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_lock_wait_val = ui_kv(si_perf_card, "Lock Wait", &lv_font_montserrat_18, &lv_font_montserrat_20);
        si_lbl_stack_hwm_val = ui_kv(si_perf_card, "Stack HWM", &lv_font_montserrat_18, &lv_font_montserrat_20);
        if (!g_perf.enabled) lv_obj_add_flag(si_perf_card, LV_OBJ_FLAG_HIDDEN);
    }

    make_tap_layer();

    /* Floating gear button — bottom-right corner, created last for top z-order */
    lv_obj_t *btn_gear = lv_button_create(si_page);
    lv_obj_set_size(btn_gear, 96, 96);
    lv_obj_set_style_radius(btn_gear, 14, 0);
    lv_obj_set_style_bg_opa(btn_gear, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn_gear, lv_color_hex(current_theme ? current_theme->bento_border : 0x333333), 0);
    lv_obj_set_style_bg_color(btn_gear, lv_color_hex(current_theme ? current_theme->progress_color : 0x4FC3F7), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn_gear, 0, 0);
    lv_obj_set_style_shadow_width(btn_gear, 0, 0);
    lv_obj_add_flag(btn_gear, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(btn_gear, LV_OBJ_FLAG_SCROLLABLE);
    /* Offset is measured from the page root, which is already inset on round.
     * The button's painted corner lands at 340.7 px from centre at 720 and
     * 378.9 at 800, inside the rim in both cases, so the literal stays. */
    lv_obj_align(btn_gear, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
    lv_obj_t *gear_icon = ui_label(btn_gear, LV_SYMBOL_SETTINGS, &lv_font_montserrat_48, UI_THEME_COLOR(header_text_color));
    lv_obj_center(gear_icon);
    lv_obj_add_event_cb(btn_gear, gear_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_ext_click_area(btn_gear, 10);

    nina_idle_indicator_create(si_page, LV_ALIGN_BOTTOM_MID, false);

    return si_page;
}

#endif /* CONFIG_NINA_FAMILY_LANDSCAPE */

/* ── Data Refresh ────────────────────────────────────────────────────── */

void sysinfo_page_refresh(void) {
    if (!si_page) return;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    if (s_restyle || g_perf.enabled != s_built_debug) landscape_rebuild();
#endif

    char buf[128];

    /* ── Network ── */
    {
        /* Hostname from config (used for DHCP, AP SSID, and HA device name) */
        const char *hostname = app_config_get()->hostname;
        lv_label_set_text(si_lbl_hostname_val, hostname[0] ? hostname : "NINA-DISPLAY");

        /* STA IP */
        esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (sta) {
            esp_netif_ip_info_t ip_info;
            if (esp_netif_get_ip_info(sta, &ip_info) == ESP_OK && ip_info.ip.addr != 0) {
                snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip_info.ip));
                lv_label_set_text(si_lbl_sta_ip_val, buf);
            } else {
                lv_label_set_text(si_lbl_sta_ip_val, "Not connected");
            }
        } else {
            lv_label_set_text(si_lbl_sta_ip_val, "N/A");
        }

        /* AP IP */
        esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
        if (ap) {
            esp_netif_ip_info_t ip_info;
            if (esp_netif_get_ip_info(ap, &ip_info) == ESP_OK) {
                snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip_info.ip));
                lv_label_set_text(si_lbl_ap_ip_val, buf);
            } else {
                lv_label_set_text(si_lbl_ap_ip_val, "N/A");
            }
        }

        /* MAC address */
        uint8_t mac[6];
        if (!wifi_join_scan_running() && esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) {
            snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            lv_label_set_text(si_lbl_mac_val, buf);
        }
    }

    /* ── WiFi ── */
    {
        wifi_ap_record_t ap_info = {0};
        if (wifi_join_scan_running()) {
            /* A radio request would wait for the scan with the display lock
             * held: keep the last readings on screen. */
        } else if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            lv_label_set_text(si_lbl_ssid_val, (const char *)ap_info.ssid);

#if CONFIG_NINA_FAMILY_LANDSCAPE
            /* The normal view draws the unit in its own smaller label. */
            snprintf(buf, sizeof(buf), s_built_debug ? "%d dBm" : "%d", ap_info.rssi);
#else
            snprintf(buf, sizeof(buf), "%d dBm", ap_info.rssi);
#endif
            lv_label_set_text(si_lbl_rssi_val, buf);

            snprintf(buf, sizeof(buf), "%d", ap_info.primary);
            lv_label_set_text(si_lbl_channel_val, buf);

            /* RSSI to percentage: -100 dBm = 0%, -30 dBm = 100% */
            int pct = (ap_info.rssi + 100) * 100 / 70;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            lv_bar_set_value(si_bar_wifi, pct, LV_ANIM_ON);

            /* Color the bar based on signal quality (inverted: high pct = good) */
            uint32_t bar_color = sysinfo_level_color(100 - pct, 30, 60);
            lv_obj_set_style_bg_color(si_bar_wifi, lv_color_hex(bar_color), LV_PART_INDICATOR);
        } else {
            lv_label_set_text(si_lbl_ssid_val, "N/A");
            lv_label_set_text(si_lbl_rssi_val, "N/A");
            lv_label_set_text(si_lbl_channel_val, "N/A");
            lv_bar_set_value(si_bar_wifi, 0, LV_ANIM_OFF);
        }
    }

    /* ── Memory ── */
    {
        size_t heap_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t heap_total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
        size_t heap_used = heap_total - heap_free;
        int heap_pct = heap_total > 0 ? (int)((heap_used * 100) / heap_total) : 0;
        snprintf(buf, sizeof(buf), "%u / %u KB", (unsigned)(heap_used / 1024), (unsigned)(heap_total / 1024));
        lv_label_set_text(si_lbl_heap_val, buf);
        lv_bar_set_value(si_bar_heap, heap_pct, LV_ANIM_ON);

        size_t psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        size_t psram_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
        size_t psram_used = psram_total - psram_free;
        int psram_pct = psram_total > 0 ? (int)((psram_used * 100) / psram_total) : 0;
        if (psram_total > 0) {
            snprintf(buf, sizeof(buf), "%u / %u KB", (unsigned)(psram_used / 1024), (unsigned)(psram_total / 1024));
        } else {
            snprintf(buf, sizeof(buf), "Not available");
        }
        lv_label_set_text(si_lbl_psram_val, buf);
        lv_bar_set_value(si_bar_psram, psram_pct, LV_ANIM_ON);

        /* Color bars based on usage level */
        lv_obj_set_style_bg_color(si_bar_heap, lv_color_hex(sysinfo_level_color(heap_pct, 60, 85)), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(si_bar_psram, lv_color_hex(sysinfo_level_color(psram_pct, 60, 85)), LV_PART_INDICATOR);
    }

#if CONFIG_NINA_FAMILY_LANDSCAPE
    sysinfo_landscape_refresh_history();   /* takes the bars' colours set above */
#endif

    /* ── System ── */
    {
        esp_chip_info_t chip;
        esp_chip_info(&chip);
        const char *model_name;
        switch (chip.model) {
            case CHIP_ESP32:   model_name = "ESP32";   break;
            case CHIP_ESP32S2: model_name = "ESP32-S2"; break;
            case CHIP_ESP32S3: model_name = "ESP32-S3"; break;
            case CHIP_ESP32C3: model_name = "ESP32-C3"; break;
            case CHIP_ESP32H2: model_name = "ESP32-H2"; break;
            default:           model_name = "ESP32-P4"; break;
        }
        snprintf(buf, sizeof(buf), "%s r%d.%d (%d core%s)",
                 model_name, chip.revision / 100, chip.revision % 100,
                 chip.cores, chip.cores > 1 ? "s" : "");
        lv_label_set_text(si_lbl_chip_val, buf);

        lv_label_set_text(si_lbl_idf_val, esp_get_idf_version());

        /* Uptime */
        int64_t us = esp_timer_get_time();
        fmt_duration(buf, sizeof(buf), (int32_t)(us / 1000000), FMT_DUR_UPTIME);
        lv_label_set_text(si_lbl_uptime_val, buf);

        snprintf(buf, sizeof(buf), "%u", (unsigned)uxTaskGetNumberOfTasks());
        lv_label_set_text(si_lbl_tasks_val, buf);
    }

    /* ── Show/hide debug cards based on runtime toggle ── */
    if (si_cpu_card) {
        if (g_perf.enabled) lv_obj_clear_flag(si_cpu_card, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(si_cpu_card, LV_OBJ_FLAG_HIDDEN);
    }
    if (si_perf_card) {
        if (g_perf.enabled) lv_obj_clear_flag(si_perf_card, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(si_perf_card, LV_OBJ_FLAG_HIDDEN);
    }

    /* ── CPU ── */
    if (g_perf.enabled && si_cpu_card) {
        if (g_perf.cpu.valid) {
            int core0_pct = (int)(g_perf.cpu.core_load[0] + 0.5f);
            int core1_pct = (int)(g_perf.cpu.core_load[1] + 0.5f);
            int total_pct = (int)(g_perf.cpu.total_load + 0.5f);
            int headroom_pct = 100 - total_pct;

            snprintf(buf, sizeof(buf), "%d%%", core0_pct);
            lv_label_set_text(si_lbl_core0_val, buf);
            lv_bar_set_value(si_bar_core0, core0_pct, LV_ANIM_ON);

            snprintf(buf, sizeof(buf), "%d%%", core1_pct);
            lv_label_set_text(si_lbl_core1_val, buf);
            lv_bar_set_value(si_bar_core1, core1_pct, LV_ANIM_ON);

            snprintf(buf, sizeof(buf), "%d%%", total_pct);
            lv_label_set_text(si_lbl_cputotal_val, buf);
            lv_bar_set_value(si_bar_cputotal, total_pct, LV_ANIM_ON);

            snprintf(buf, sizeof(buf), "%d%%", headroom_pct);
            lv_label_set_text(si_lbl_headroom_val, buf);

            /* LVGL render timing */
            if (g_perf.ui_update_total.count > 0) {
                double avg_ms = (double)g_perf.ui_update_total.total_us
                                / (double)g_perf.ui_update_total.count / 1000.0;
                snprintf(buf, sizeof(buf), "%.1f ms avg", avg_ms);
            } else {
                snprintf(buf, sizeof(buf), "--");
            }
            lv_label_set_text(si_lbl_lvgl_fps_val, buf);

            /* Top task by CPU */
            if (g_perf.cpu.task_info_count > 0) {
                snprintf(buf, sizeof(buf), "%s %.1f%%",
                         g_perf.cpu.tasks[0].name, g_perf.cpu.tasks[0].cpu_percent);
            } else {
                snprintf(buf, sizeof(buf), "--");
            }
            lv_label_set_text(si_lbl_top_task_val, buf);

            /* Color bars based on CPU load level */
            lv_obj_set_style_bg_color(si_bar_core0, lv_color_hex(sysinfo_level_color(core0_pct, 60, 85)), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(si_bar_core1, lv_color_hex(sysinfo_level_color(core1_pct, 60, 85)), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(si_bar_cputotal, lv_color_hex(sysinfo_level_color(total_pct, 60, 85)), LV_PART_INDICATOR);
        } else {
            lv_label_set_text(si_lbl_core0_val, "...");
            lv_label_set_text(si_lbl_core1_val, "...");
            lv_label_set_text(si_lbl_cputotal_val, "...");
            lv_label_set_text(si_lbl_headroom_val, "...");
            lv_label_set_text(si_lbl_lvgl_fps_val, "...");
            lv_label_set_text(si_lbl_top_task_val, "Waiting...");
            lv_bar_set_value(si_bar_core0, 0, LV_ANIM_OFF);
            lv_bar_set_value(si_bar_core1, 0, LV_ANIM_OFF);
            lv_bar_set_value(si_bar_cputotal, 0, LV_ANIM_OFF);
        }
    }

    /* ── Performance ── */
    if (g_perf.enabled && si_perf_card) {
        if (g_perf.poll_cycle_total.count > 0) {
            int64_t avg = g_perf.poll_cycle_total.total_us / g_perf.poll_cycle_total.count;
            snprintf(buf, sizeof(buf), "%lld ms (avg)", (long long)(avg / 1000));
            lv_label_set_text(si_lbl_poll_cycle_val, buf);
        }

        snprintf(buf, sizeof(buf), "%lu / %lus",
                 (unsigned long)g_perf.http_request_count.per_interval,
                 (unsigned long)g_perf.report_interval_s);
        lv_label_set_text(si_lbl_http_reqs_val, buf);

        snprintf(buf, sizeof(buf), "%lu / %lus",
                 (unsigned long)g_perf.ws_event_count.per_interval,
                 (unsigned long)g_perf.report_interval_s);
        lv_label_set_text(si_lbl_ws_events_val, buf);

        snprintf(buf, sizeof(buf), "%lu / %lus",
                 (unsigned long)g_perf.json_parse_count.per_interval,
                 (unsigned long)g_perf.report_interval_s);
        lv_label_set_text(si_lbl_json_parses_val, buf);

        if (g_perf.ui_lock_wait.count > 0) {
            int64_t avg = g_perf.ui_lock_wait.total_us / g_perf.ui_lock_wait.count;
            snprintf(buf, sizeof(buf), "%.1f ms (avg)", (float)avg / 1000.0f);
            lv_label_set_text(si_lbl_lock_wait_val, buf);
        }

        snprintf(buf, sizeof(buf), "%lu B",
                 (unsigned long)g_perf.data_task_stack_hwm);
        lv_label_set_text(si_lbl_stack_hwm_val, buf);
    }
}

/* ── Theme ───────────────────────────────────────────────────────────── */

#if CONFIG_NINA_FAMILY_LANDSCAPE

/* The view reads its colours at creation, so a theme change builds it again:
 * now when it is on screen, otherwise when it is next shown. */
void sysinfo_page_apply_theme(void) {
    if (!si_page || !current_theme) return;
    s_restyle = true;
    if (!lv_obj_has_flag(si_page, LV_OBJ_FLAG_HIDDEN)) sysinfo_page_refresh();
}

#else

static void apply_theme_recursive(lv_obj_t *obj);

static void apply_theme_to_label(lv_obj_t *obj) {
    if (!current_theme) return;
    int gb = app_config_get()->color_brightness;

    /* Section titles use label_color, value labels use text_color */
    const lv_font_t *font = lv_obj_get_style_text_font(obj, 0);
    if (font == &lv_font_montserrat_16) {
        /* Section titles (e.g. "NETWORK", "WIFI") */
        lv_obj_set_style_text_color(obj, lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    } else if (font == &lv_font_montserrat_28 || font == &lv_font_montserrat_26) {
        lv_obj_set_style_text_color(obj, lv_color_hex(app_config_apply_brightness(current_theme->header_text_color, gb)), 0);
    } else if (font == &lv_font_montserrat_18) {
        /* Key labels (e.g. "Hostname", "STA IP") */
        lv_obj_set_style_text_color(obj, lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    } else {
        lv_obj_set_style_text_color(obj, lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    }
}

static void apply_theme_recursive(lv_obj_t *obj) {
    uint32_t child_cnt = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < child_cnt; i++) {
        lv_obj_t *child = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            apply_theme_to_label(child);
        } else if (lv_obj_check_type(child, &lv_bar_class)) {
            if (current_theme) {
                lv_obj_set_style_bg_color(child, lv_color_hex(current_theme->bento_border), 0);
            }
        }
        apply_theme_recursive(child);
    }
}

void sysinfo_page_apply_theme(void) {
    if (!si_page || !current_theme) return;
    apply_theme_recursive(si_page);
    lv_obj_invalidate(si_page);
}

#endif /* CONFIG_NINA_FAMILY_LANDSCAPE */
