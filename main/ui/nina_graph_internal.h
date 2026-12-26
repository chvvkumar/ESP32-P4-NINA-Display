#pragma once

/**
 * @file nina_graph_internal.h
 * @brief Shared internal state between graph overlay and controls modules.
 */

#include "nina_graph_overlay.h"
#include "lvgl.h"
#include "themes.h"
#include "app_config.h"
#include "nina_dashboard_internal.h"

/* Layout constants */
#define GR_CONTROLS_H   108
#define GR_PAD          12
#define GR_CHART_PAD    8
#define GR_Y_LABEL_W    90
#define GR_BACK_BTN_W   84     /* 56 * 1.5 */

/* Series buttons (rebuild_legend). OFS is from the parent's top right corner:
 * the chart, or the chart card on landscape (right edge x 751, y 29). */
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define GR_LEGEND_H         64
#define GR_LEGEND_MIN_W     84
#define GR_LEGEND_PAD_HOR   20
#define GR_LEGEND_GAP       10
#define GR_LEGEND_FONT      (&lv_font_montserrat_22)
#define GR_LEGEND_TEXT      (current_theme ? current_theme->bg_main : 0x000000)
#define GR_LEGEND_OFF_OPA   LV_OPA_40
#define GR_LEGEND_OFS_X     (-16)
#define GR_LEGEND_OFS_Y     12
#else
#define GR_LEGEND_H         36
#define GR_LEGEND_MIN_W     48
#define GR_LEGEND_PAD_HOR   14
#define GR_LEGEND_GAP       12
#define GR_LEGEND_FONT      (&lv_font_montserrat_16)
#define GR_LEGEND_TEXT      0x000000
#define GR_LEGEND_OFF_OPA   LV_OPA_30
#define GR_LEGEND_OFS_X     (-4)
#define GR_LEGEND_OFS_Y     4
#endif

/* Summary line under the plot */
#if CONFIG_NINA_FAMILY_LANDSCAPE
#define GR_RMS_SUMMARY_FMT  "RA: %.2f\"   DEC: %.2f\"   Tot: %.2f\""
#define GR_HFR_SUMMARY_FMT  "Avg: %.2f  (%d imgs)"
#else
#define GR_RMS_SUMMARY_FMT  "RA:%.2f\" DEC:%.2f\" Tot:%.2f\""
#define GR_HFR_SUMMARY_FMT  "Avg:%.2f  (%d imgs)"
#endif

/* History point options */
extern const int point_options[];
#define POINT_OPT_COUNT 5

/* Y-scale options for RMS (arcseconds x 100) */
extern const int rms_scale_values[];
extern const char *rms_scale_labels[];
#define RMS_SCALE_COUNT 6

/* Y-scale options for HFR (value x 100) */
extern const int hfr_scale_values[];
extern const char *hfr_scale_labels[];
#define HFR_SCALE_COUNT 5

/* Shared widget state */
extern lv_obj_t *overlay;
extern lv_obj_t *chart;
extern lv_obj_t *loading_lbl;
extern lv_obj_t *legend_cont;
extern lv_obj_t *lbl_summary;
extern lv_obj_t *lbl_title;
extern lv_obj_t *btn_back;
extern lv_obj_t *btn_back_lbl;
extern lv_obj_t *chart_area;
extern lv_obj_t *lbl_x_title;
extern lv_obj_t *controls_cont;

/* Y-axis labels */
extern lv_obj_t *y_label_col;
extern lv_obj_t *lbl_y_top;
extern lv_obj_t *lbl_y_q1;
extern lv_obj_t *lbl_y_mid;
extern lv_obj_t *lbl_y_q3;
extern lv_obj_t *lbl_y_bot;

/* Chart series */
extern lv_chart_series_t *ser_ra;
extern lv_chart_series_t *ser_dec;
extern lv_chart_series_t *ser_total;
extern lv_chart_series_t *ser_hfr;

/* Point selector buttons */
extern lv_obj_t *btn_points[];
extern int selected_points_idx;

/* Scale selector buttons */
extern lv_obj_t *btn_scale[];
extern int selected_scale_idx;
extern int scale_btn_count;

/* State */
extern graph_type_t current_type;
extern int return_page_index;
extern int current_y_min, current_y_max;
extern volatile bool graph_requested;

/* Legend toggle state */
extern bool legend_ra_hidden;
extern bool legend_dec_hidden;
extern bool legend_total_hidden;
extern bool legend_hfr_hidden;

/* Threshold lines */
#define MAX_THRESH_LINES 4
extern lv_obj_t *thresh_lines[];
extern lv_point_precise_t thresh_line_pts[][2];

/* Cross-file function declarations */
void back_btn_cb(lv_event_t *e);
void point_btn_cb(lv_event_t *e);
void scale_btn_cb(lv_event_t *e);
void rebuild_controls(void);
/* Apply scale option @p idx: chart range, y labels and threshold lines, or a
 * data re-request when the option is Auto. Shared by the square scale pills and
 * the round y-axis tap-cycle. */
void graph_apply_scale(int idx);
/* Advance to the next scale option. Attached to the y-axis layer by the round
 * builder only; the square builder does not attach it, so square behaviour is
 * unchanged. */
void y_scale_cycle_cb(lv_event_t *e);
/* Round composition (inscribed board 10). Compiled only on the round family. */
void graph_round_fit(void);
void graph_round_rebuild_controls(void);
#if CONFIG_NINA_FAMILY_LANDSCAPE
/* Landscape composition (nina_graph_landscape.c). */
void graph_landscape_fit(void);
void graph_landscape_rebuild_controls(void);
/* Card, label and button colours. apply_chart_theme() calls it last. */
void graph_landscape_restyle(void);
#endif

/* Controls-builder hook. NULL on square; graph_round_fit() installs
 * graph_round_rebuild_controls (graph_landscape_fit() its own builder) so rebuild_controls() delegates instead of
 * carrying a second family conditional (addendum section 6, rule 1; same seam
 * as plan E's clock_round_restyle). */
typedef void (*graph_controls_builder_t)(void);
extern graph_controls_builder_t graph_controls_builder;
void rebuild_legend(void);
void show_loading_state(void);
void apply_chart_theme(void);
void update_series_colors(void);
void update_y_labels(int y_min_x100, int y_max_x100);
void update_threshold_lines(int y_min_x100, int y_max_x100);

/* Theme-aware helpers */
uint32_t get_ra_color(void);
uint32_t get_dec_color(void);
uint32_t get_total_color(void);
uint32_t get_hfr_color(void);
uint32_t get_control_text_color(int gb);

/* Pill button factory (reusable) */
lv_obj_t *make_pill_btn(lv_obj_t *parent, const char *text, bool selected,
                        lv_event_cb_t cb, int user_data);
