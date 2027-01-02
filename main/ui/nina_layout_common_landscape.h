#pragma once

/**
 * @file nina_layout_common_landscape.h
 * @brief Pieces every landscape NINA layout shares: tones, labels, reading
 *        writers, trend graph and power readings. Landscape build only.
 *
 * Every call needs the LVGL display lock; the ones that take a nina_client_t
 * also need that client's lock, taken first. Every write is compared with what
 * the object already shows, so an unchanged poll repaints nothing.
 *
 * Colours are read from the theme when a function runs. On a theme change a
 * layout sets its tones again and calls nina_land_spark_limits().
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#include "nina_client.h"
#include "ui_land_geom.h"

typedef enum {
    LAND_TONE_TEXT, LAND_TONE_LABEL, LAND_TONE_HEADER, LAND_TONE_TARGET, LAND_TONE_NAME,
    LAND_TONE_FILTER, LAND_TONE_PROGRESS, LAND_TONE_RMS, LAND_TONE_HFR,
    LAND_TONE_OK, LAND_TONE_WARN, LAND_TONE_BAD, LAND_TONE_BORDER, LAND_TONE_CARD, LAND_TONE_BG,
} nina_land_tone_t;

typedef enum { LAND_METRIC_RMS, LAND_METRIC_HFR } nina_land_metric_t;

/** Space between a trend graph and its limit values. */
#define NINA_LAND_SPARK_GAP  6

/** Trend graph. @c line_good is NULL when the graph draws one limit only, the
 *  two labels are NULL without nina_land_spark_labels(). */
typedef struct {
    lv_obj_t *chart;
    lv_chart_series_t *ser;
    lv_obj_t *line_good, *line_ok;
    lv_obj_t *lbl_good, *lbl_ok;
    int h;
} nina_land_spark_t;

typedef struct {
    char title[32];
    char value[16];
} nina_land_power_t;

/** Tone as 0xRRGGBB for the active theme, dimmed by colour brightness @p gb. */
uint32_t nina_land_tone(nina_land_tone_t tone, int gb);

/** Configured filter colour, dimmed. LABEL when @p filter is empty or "--". */
uint32_t nina_land_filter_tone(const char *filter, int inst, int gb);

/** TEXT with the part @p k (0 to 1) of @p rgb mixed in, dimmed. For words over
 *  the sky scene. */
uint32_t nina_land_mix(uint32_t rgb, float k, int gb);

/** Transparent box. Not clickable until a tap is bound to it. */
lv_obj_t *nina_land_area(lv_obj_t *parent, int x, int y, int w, int h);

/**
 * One-line label in TEXT, centred vertically on the box @p x, @p y, @p w, @p h.
 * Text that is too long ends in dots.
 *
 * The label's y is the middle of the box and its own height is taken off by a
 * -50 percent translate, so it stays centred when ui_fit_label() changes the
 * font. Do not move it with lv_obj_align_to().
 */
lv_obj_t *nina_land_label(lv_obj_t *parent, const lv_font_t *font, const char *text,
                          int x, int y, int w, int h, lv_text_align_t align);

/** Caption: Montserrat 16, 1 px letter spacing, LABEL, in a 19 px row at @p y. */
lv_obj_t *nina_land_cap(lv_obj_t *parent, const char *text, int x, int y, int w,
                        lv_text_align_t align);

void nina_land_set_color(lv_obj_t *obj, uint32_t rgb);
void nina_land_show(lv_obj_t *obj, bool show);
/** Box of @p obj inside its parent. False when it is NULL or hidden. */
bool nina_land_shown_box(lv_obj_t *obj, lv_area_t *out);

/**
 * Largest face of @p ladder (largest first) at which the wrapped text fits
 * @p w x @p h. The label becomes @p w x @p h with its text at the top; text
 * that does not fit even the smallest face ends in dots.
 */
void nina_land_fit_wrapped(lv_obj_t *label, const lv_font_t *const *ladder, int n, int w, int h);

/**
 * Seconds row: digits and "s" on one baseline in a transparent box, which is
 * returned for the tap. @p face may hold digits only. @p align places the pair
 * across the box, @p pad_bottom is the space under the digits' line.
 */
lv_obj_t *nina_land_secs_create(lv_obj_t *parent, ui_land_rect_t box, const lv_font_t *face,
                                int letter_space, int unit_gap, int pad_bottom,
                                lv_flex_align_t align, lv_obj_t **digits, lv_obj_t **unit);
/**
 * Show @p text in @p digits (with @p unit, which may be NULL) when it is a
 * number, else show @p words in their place. @p words keeps its own text.
 */
void nina_land_secs_text(lv_obj_t *digits, lv_obj_t *unit, lv_obj_t *words, const char *text);
/** Same with seconds, capped at 9999. Below 0 shows @p words. */
void nina_land_secs_write(lv_obj_t *digits, lv_obj_t *unit, lv_obj_t *words, int secs);

/**
 * Trend graph: NINA_LAND_TREND_POINTS points, 0 to NINA_LAND_TREND_TOP percent
 * of the rig's ok limit. The series starts empty and in TEXT; the layout sets
 * its colour.
 */
void nina_land_spark_create(nina_land_spark_t *sp, lv_obj_t *parent, int x, int y, int w, int h,
                            bool two_limits);
/**
 * Print the value of each limit line at its right end, in a column @p w px wide
 * that starts NINA_LAND_SPARK_GAP px after the graph. Optional: call it once
 * after the create call. nina_land_spark_limits() writes, tones and places the
 * values together with the lines.
 */
void nina_land_spark_labels(nina_land_spark_t *sp, int w);
/** Fill the graph from the session history of rig @p inst. */
void nina_land_spark_seed(nina_land_spark_t *sp, int inst, nina_land_metric_t m);
/** Place and tone the limit lines, their values and the bottom line. */
void nina_land_spark_limits(nina_land_spark_t *sp, int inst, nina_land_metric_t m, int gb);

void nina_land_ident_write(lv_obj_t *lbl, const nina_client_t *d, int gb);
/** Safety glyph and tone. The label must use lv_font_material_safety. */
void nina_land_shield_write(lv_obj_t *lbl, const nina_client_t *d, int gb);
void nina_land_rms_write(lv_obj_t *lbl, const nina_client_t *d, int inst, int gb, bool arcsec_mark);
void nina_land_hfr_write(lv_obj_t *lbl, const nina_client_t *d, int inst, int gb);
void nina_land_stars_write(lv_obj_t *lbl, const nina_client_t *d);

/** "9h 26m", a state word such as "FLIPPING", or "--". */
void nina_land_flip_text(const nina_client_t *d, char *buf, size_t n);
/** "128 / 10h 40m": images done and their total exposure time, or "--". */
void nina_land_done_text(const nina_client_t *d, char *buf, size_t n);
/** Caption (upper case, "+" when more than one limit is active) and value. */
void nina_land_limit_text(const nina_client_t *d, char *cap, size_t cap_n, char *val, size_t val_n);

/** Power readings in display order. Returns how many of @p out are filled,
 *  0 when the switch is not connected. */
int nina_land_power_fill(const nina_client_t *d, nina_land_power_t out[6]);
