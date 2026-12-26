#pragma once

/**
 * @file nina_sysinfo_internal.h
 * @brief Layout seam of the System page.
 *
 * nina_sysinfo.c owns the data, the refresh and the callbacks, and builds the
 * square and round composition. The landscape build replaces that composition
 * with nina_sysinfo_landscape.c, which fills the same handles. si_cpu_card and
 * si_perf_card are NULL while the debug figures are not on screen; the refresh
 * writes those figures only when they are set.
 *
 * Display lock held by the caller.
 */

#include <stdbool.h>
#include <stdint.h>

#include "sdkconfig.h"
#include "lvgl.h"

/* Network */
extern lv_obj_t *si_lbl_hostname_val, *si_lbl_sta_ip_val, *si_lbl_ap_ip_val, *si_lbl_mac_val;
/* WiFi */
extern lv_obj_t *si_lbl_ssid_val, *si_lbl_rssi_val, *si_lbl_channel_val, *si_bar_wifi;
/* Memory */
extern lv_obj_t *si_lbl_heap_val, *si_bar_heap, *si_lbl_psram_val, *si_bar_psram;
/* System */
extern lv_obj_t *si_lbl_chip_val, *si_lbl_idf_val, *si_lbl_uptime_val, *si_lbl_tasks_val;
/* Performance (debug mode) */
extern lv_obj_t *si_perf_card;
extern lv_obj_t *si_lbl_poll_cycle_val, *si_lbl_http_reqs_val, *si_lbl_ws_events_val;
extern lv_obj_t *si_lbl_json_parses_val, *si_lbl_lock_wait_val, *si_lbl_stack_hwm_val;
/* CPU (debug mode) */
extern lv_obj_t *si_cpu_card;
extern lv_obj_t *si_lbl_core0_val, *si_bar_core0, *si_lbl_core1_val, *si_bar_core1;
extern lv_obj_t *si_lbl_cputotal_val, *si_bar_cputotal;
extern lv_obj_t *si_lbl_headroom_val, *si_lbl_lvgl_fps_val, *si_lbl_top_task_val;

/** Green, yellow or red for a load of @p pct percent; three reds in Red Night. */
uint32_t sysinfo_level_color(int pct, int low, int high);

#if CONFIG_NINA_FAMILY_LANDSCAPE
/** Clear and rebuild everything except the tap layer, the Settings button and
 *  the idle indicator, which nina_sysinfo.c adds on top. */
void sysinfo_landscape_build(lv_obj_t *page, bool debug);

/** Redraw the history bars and place "dBm" after the signal value. Call after
 *  the values and bars were written. */
void sysinfo_landscape_refresh_history(void);
#endif
