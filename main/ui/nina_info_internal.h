#pragma once

/**
 * @file nina_info_internal.h
 * @brief Shared internal state and helpers between info overlay modules.
 */

#include "sdkconfig.h"
#include "nina_info_overlay.h"
#include "lvgl.h"
#include "themes.h"
#include "app_config.h"
#include "display_defs.h"
#include "ui_styles.h"
#include "ui_helpers.h"

/* current_theme is defined in nina_dashboard.c */
extern const theme_t *current_theme;

/* Layout constants */
#define INFO_OUTER_PAD    16
#define INFO_CARD_PAD     14
#define INFO_CARD_ROW_GAP  8
#define INFO_BACK_BTN_W   84
#define INFO_BACK_BTN_H   108
#define INFO_BACK_BTN_ZONE (INFO_BACK_BTN_W + 8)  /* right-side exclusion for bottom rows */

/* ── Shared widget state (defined in nina_info_overlay.c) ─────────── */
extern lv_obj_t *info_overlay;
extern lv_obj_t *info_title_bar;
extern lv_obj_t *info_lbl_title;
extern lv_obj_t *info_lbl_instance;
extern lv_obj_t *info_content;
extern lv_obj_t *info_loading_lbl;
extern lv_obj_t *info_btn_back;
extern lv_obj_t *info_btn_back_lbl;

extern volatile bool info_requested;
extern info_overlay_type_t info_current_type;
extern int info_return_page;

/* Widget factories live in ui_helpers.h: ui_card(), ui_section_label(), ui_kv().
 * Info overlays use INFO_CARD_PAD / INFO_CARD_ROW_GAP and font 20/22 (28 wide). */

#if CONFIG_NINA_FAMILY_LANDSCAPE
/* ── Landscape placement (nina_info_landscape.c) ──
 * Content area: 992 x 494 at panel 16,90. Rects below are relative to it. */
#define INFO_LAND_TITLE_H   60
#define INFO_LAND_GAP       14
#define INFO_LAND_MAIN_H   372   /* cards above the bottom row */
#define INFO_LAND_FOOT_Y   386   /* bottom row, beside the Back button */
#define INFO_LAND_FOOT_W   894
#define INFO_LAND_FOOT_H   108
#define INFO_LAND_GRID_ROWS  5   /* two-column lists fill the left column first */

void      info_land_frame(lv_obj_t *content);   /* clears flex and padding */
/* Rows spread over the height. title may be NULL. */
lv_obj_t *info_land_card(lv_obj_t *content, int x, int y, int w, int h, const char *title);
/* The bottom card. Returns the row for its cells: the card itself without a title. */
lv_obj_t *info_land_foot(lv_obj_t *content, const char *title);
lv_obj_t *info_land_row(lv_obj_t *card);        /* full-width row for cells */
/* Equal-width title over value; returns the value. */
lv_obj_t *info_land_cell(lv_obj_t *row, const char *title, const lv_font_t *font);
lv_obj_t *info_land_divider(lv_obj_t *row);     /* vertical line between two cells */
lv_obj_t *info_land_kv(lv_obj_t *card, const char *key, const lv_font_t *val_font);
lv_obj_t *info_land_caption(lv_obj_t *lbl);     /* marks a label as a caption; returns it */
void      info_land_one_line(lv_obj_t *lbl);    /* one line, dots when too long */
lv_obj_t *info_land_grid(lv_obj_t *card, int pitch, int item_h);
void      info_land_grid_place(lv_obj_t *item, int index, int grid_w, int pitch, int item_h);
void      info_land_apply_theme(lv_obj_t *obj); /* recolours captions and values below obj */
#endif

/* ── Theme helpers ────────────────────────────────────────────────── */
uint32_t info_get_text_color(int gb);

/* ── Content builder forward declarations (defined in per-type .c files) ─ */
void build_camera_content(lv_obj_t *content);
void populate_camera_data(const camera_detail_data_t *data);
void theme_camera_content(void);

void build_mount_content(lv_obj_t *content);
void populate_mount_data(const mount_detail_data_t *data);
void theme_mount_content(void);

void build_imagestats_content(lv_obj_t *content);
void populate_imagestats_data(const imagestats_detail_data_t *data);

void build_sequence_content(lv_obj_t *content);
void populate_sequence_data(const sequence_detail_data_t *data);

void build_filter_content(lv_obj_t *content);
void populate_filter_data(const filter_detail_data_t *data);

void build_autofocus_content(lv_obj_t *content);
void populate_autofocus_data(const autofocus_data_t *data);
void theme_autofocus_content(void);

void build_session_stats_content(lv_obj_t *content);
void populate_session_stats_data(int instance);
void theme_session_stats_content(void);
