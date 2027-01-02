/**
 * @file nina_clock_landscape.c
 * @brief Landscape (1024x600) compositions for the clock page faces.
 *
 * Landscape build only. One build function per face plus one restyle hook per
 * face; nina_clock.c keeps the timer, the data, the strings and the text
 * writes, and calls the installed hook (clock_round_restyle) at the end of
 * clock_page_update() and clock_page_apply_theme().
 *
 * Coordinates are absolute panel pixels; text is placed by baseline. The page
 * recolours every sibling of the humidity, dew point and wind values as a
 * caption, so each of those values needs a small container of its own.
 */

#include "sdkconfig.h"

#if CONFIG_NINA_FAMILY_LANDSCAPE

#include "nina_clock_internal.h"
#include "ui_helpers.h"
#include "ui_landscape.h"
#include "ui_text_subset.h"
#include "display_defs.h"

#include <stdio.h>

/* ── Fonts ───────────────────────────────────────────────────────────── */

LV_FONT_DECLARE(lv_font_playfair_284)     /* Classic time: digits, colon */
LV_FONT_DECLARE(lv_font_playfair_100)     /* Classic temperature: digits, minus */
LV_FONT_DECLARE(lv_font_saira_thin_304)   /* Console 92 time: digits, colon */
LV_FONT_DECLARE(lv_font_saira_light_56)
LV_FONT_DECLARE(lv_font_saira_light_33)
LV_FONT_DECLARE(lv_font_saira_black_372)  /* Broadside time: digits, colon */
LV_FONT_DECLARE(lv_font_saira_thin_100)   /* Broadside AM and PM: A, M, P */
LV_FONT_DECLARE(lv_font_saira_thin_84)    /* Broadside condition: space, 0-9, A-Z */
LV_FONT_DECLARE(lv_font_saira_black_110)  /* Broadside temperature: digits, degree */
LV_FONT_DECLARE(lv_font_saira_light_68)   /* Temperature, see SAIRA_68_SUBSET */
LV_FONT_DECLARE(lv_font_saira_black_40)   /* Broadside forecast: digits, minus */
LV_FONT_DECLARE(lv_font_saira_light_40)
LV_FONT_DECLARE(lv_font_bodoni_black_188) /* Evensong: letters of the hour words */
LV_FONT_DECLARE(lv_font_bodoni_ital_98)   /* Evensong: space, minus, a-z */
LV_FONT_DECLARE(lv_font_bodoni_ital_44)   /* Evensong: space, a-z */
LV_FONT_DECLARE(lv_font_stencil_258)      /* Blueprint time: digits, colon */
LV_FONT_DECLARE(lv_font_hanken_black_154) /* Transit, Network time: digits, colon */
LV_FONT_DECLARE(lv_font_hanken_black_48)  /* Transit, Network weekday: space, A-Z */
LV_FONT_DECLARE(lv_font_hanken_num_40)    /* Transit, Network: digits, minus, degree */
LV_FONT_DECLARE(lv_font_overpass_16)
LV_FONT_DECLARE(lv_font_overpass_20)
LV_FONT_DECLARE(lv_font_overpass_22)
LV_FONT_DECLARE(lv_font_overpass_27)
LV_FONT_DECLARE(lv_font_overpass_30)

#define PLAYFAIR_100_SUBSET "-0123456789"
#define SAIRA_B40_SUBSET    "-0123456789"
#define SAIRA_110_SUBSET    "0123456789\xc2\xb0"
#define SAIRA_68_SUBSET     " -0123456789CF\xc2\xb0"
#define HANKEN_NUM_SUBSET   "-0123456789\xc2\xb0"

/* ── Shared helpers ──────────────────────────────────────────────────── */

/** make_label() placed by baseline, see ui_land_text_place(). */
static lv_obj_t *land_label(lv_obj_t *parent, const lv_font_t *font,
                            uint32_t color, int letter_space, const char *text,
                            int x, int baseline, int w, ui_land_align_t align)
{
    lv_obj_t *lbl = make_label(parent, font, color, letter_space, text);
    ui_land_text_place(lbl, x, baseline, w, align);
    return lbl;
}

/** Transparent box at a fixed place. */
static lv_obj_t *land_area(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *box = make_container(parent);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    return box;
}

/** Divider the page recolours on a theme change. */
static void land_rule(lv_obj_t *parent, int x, int y, int w, int h,
                      uint32_t color)
{
    lv_obj_t *rule = make_rule(parent);
    lv_obj_set_pos(rule, x, y);
    lv_obj_set_size(rule, w, h);
    lv_obj_set_style_bg_color(rule, lv_color_hex(color), 0);
}

/** Two-line label: a longer text ends in dots on the second line. */
static void land_two_lines(lv_obj_t *lbl, int line_space)
{
    const lv_font_t *f = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(lbl, line_space, 0);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_height(lbl, 2 * lv_font_get_line_height(f) + line_space);
}

/** Size of a label's text when wrapped at @p max_w. */
static lv_point_t land_text_size(lv_obj_t *lbl, int32_t max_w)
{
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(lbl),
                     lv_obj_get_style_text_font(lbl, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(lbl, LV_PART_MAIN),
                     lv_obj_get_style_text_line_space(lbl, LV_PART_MAIN),
                     max_w, LV_TEXT_FLAG_NONE);
    return sz;
}

/** Lowest and highest hourly temperature. */
static void land_minmax(const weather_data_t *wd, float *t_min, float *t_max)
{
    *t_min = *t_max = wd->hourly_temps[0];
    for (int i = 1; i < FORECAST_BARS; i++) {
        if (wd->hourly_temps[i] < *t_min) *t_min = wd->hourly_temps[i];
        if (wd->hourly_temps[i] > *t_max) *t_max = wd->hourly_temps[i];
    }
}

/** Hourly temperatures as 0..1 of their range, same rule as the page. */
static void land_fractions(const weather_data_t *wd, float frac[FORECAST_BARS])
{
    float t_min, t_max;
    land_minmax(wd, &t_min, &t_max);
    float range = LV_MAX(t_max - t_min, 1.0f);
    for (int i = 0; i < FORECAST_BARS; i++) {
        frac[i] = (wd->hourly_temps[i] - t_min) / range;
    }
}

/** First of the hottest hours, same rule as the page. */
static int land_peak(const weather_data_t *wd)
{
    int pk = 0;
    for (int i = 1; i < FORECAST_BARS; i++) {
        if (wd->hourly_temps[i] > wd->hourly_temps[pk]) pk = i;
    }
    return pk;
}

/** Blank a text its subset face cannot draw. */
static void land_guard(lv_obj_t *lbl, const char *subset)
{
    if (!ui_text_in_subset(lv_label_get_text(lbl), subset)) {
        lv_label_set_text(lbl, "");
    }
}

/** One line of a flex row: baseline @p baseline px below the row's top. */
static void land_row_baseline(lv_obj_t *lbl, int baseline)
{
    const lv_font_t *f = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    lv_obj_set_style_translate_y(lbl,
        ui_land_label_y(baseline, f->line_height, f->base_line), 0);
}

/** A label that shrinks (fit_label_scale) keeps its left edge and baseline. */
static void land_pivot_baseline(lv_obj_t *lbl)
{
    const lv_font_t *f = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(lbl, 0, 0);
    lv_obj_set_style_transform_pivot_y(lbl, f->line_height - f->base_line, 0);
}

/** Full-panel forecast layer, hidden until the page has weather. */
static void land_forecast_layer(void)
{
    forecast_row = land_area(clock_root, 0, 0, screen_w(), screen_h());
    lv_obj_add_flag(forecast_row, LV_OBJ_FLAG_HIDDEN);
}

/* ── Classic ─────────────────────────────────────────────────────────── */

#define CLS_WX_X        798
#define CLS_WX_W        202
#define CLS_BAR_W       98
#define CLS_BAR_BOTTOM  600

/** Left edge of bar @p i: pitch 102.8. */
static int cls_bar_x(int i)
{
    return (1028 * i + 5) / 10;
}

static void classic_restyle(const weather_data_t *wd, const struct tm *tm_now,
                            bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)red_night;
    (void)is_metric;
    if (!wd->valid) return;

    /* The big face has digits and a minus sign only */
    if (ui_text_in_subset(lv_label_get_text(lbl_temp), PLAYFAIR_100_SUBSET)) {
        ui_land_text_place(lbl_deg,
                           CLS_WX_X + land_text_size(lbl_temp, LV_COORD_MAX).x,
                           52, 0, LAND_L);
    } else {
        lv_label_set_text(lbl_temp, "");
        lv_obj_add_flag(lbl_deg, LV_OBJ_FLAG_HIDDEN);
    }

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    for (int i = 0; i < FORECAST_BARS; i++) {
        int h = 34 + (int)(96.0f * frac[i] + 0.5f);
        int top = CLS_BAR_BOTTOM - h;
        lv_obj_set_height(forecast_bars[i], h);
        lv_obj_set_y(forecast_bars[i], top);
        /* Hour, temperature, bar, from the top down */
        int cx = cls_bar_x(i) + CLS_BAR_W / 2;
        ui_land_text_place(forecast_lbls[i], cx, top - 43, CLS_BAR_W, LAND_C);
        ui_land_text_place(forecast_temp_lbls[i], cx, top - 11, CLS_BAR_W, LAND_C);
    }
}

static void build_classic(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(CLK_BG), 0);

    /* Date: three labels in one row, one space apart (17 px glyph + 2 + 2) */
    lv_obj_t *date = land_area(clock_root, 40,
        ui_land_label_y(51, lv_font_overpass_27.line_height,
                        lv_font_overpass_27.base_line),
        640, lv_font_overpass_27.line_height);
    lv_obj_set_flex_flow(date, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(date, 21, 0);
    lbl_day  = make_label(date, &lv_font_overpass_27, CLK_TERTIARY, 2, "---");
    lbl_date = make_label(date, &lv_font_overpass_27, CLK_TERTIARY, 2, "---");
    lbl_year = make_label(date, &lv_font_overpass_27, CLK_TERTIARY, 2, "---");

    lbl_ampm = land_label(clock_root, &lv_font_overpass_27, CLK_LAND_DIM, 2, "",
                          748, 51, 68, LAND_R);
    lbl_time = land_label(clock_root, &lv_font_playfair_284, CLK_PRIMARY, -6, "",
                          388, 340, 744, LAND_C);

    land_rule(clock_root, 776, 32, 1, 360, CLK_RULE);

    /* Weather column */
    lbl_temp = land_label(clock_root, &lv_font_playfair_100, CLK_PRIMARY, 0, "",
                          CLS_WX_X, 109, 0, LAND_L);
    lbl_deg = land_label(clock_root, &lv_font_overpass_30, CLK_PRIMARY, 0,
                         "\xc2\xb0", CLS_WX_X, 52, 0, LAND_L);
    lv_obj_add_flag(lbl_deg, LV_OBJ_FLAG_HIDDEN);
    lbl_cond = land_label(clock_root, &lv_font_overpass_20, CLK_CONDITION, 0,
                          "--", CLS_WX_X, 158, CLS_WX_W, LAND_L);
    land_two_lines(lbl_cond, -3);
    lbl_hilo = land_label(clock_root, &lv_font_overpass_22, CLK_LAND_DIM, 0,
                          "--", CLS_WX_X, 241, 0, LAND_L);

    static const char *const keys[3] = { "HUMID", "DEW PT", "WIND" };
    lv_obj_t **const vals[3] = { &lbl_humid_val, &lbl_dew_val, &lbl_wind_val };
    for (int i = 0; i < 3; i++) {
        int y = 276 + 40 * i;   /* rule; the baseline is 26 px below it */
        land_rule(clock_root, CLS_WX_X, y, CLS_WX_W, 1, CLK_RULE);
        lv_obj_t *row = land_area(clock_root, CLS_WX_X, y, CLS_WX_W, 40);
        land_label(row, &lv_font_overpass_20, CLK_LAND_DIM, 1, keys[i],
                   0, 26, 0, LAND_L);
        *vals[i] = land_label(row, &lv_font_overpass_27, CLK_SECONDARY, 0, "--",
                              CLS_WX_W, 26, CLS_WX_W, LAND_R);
    }

    /* Forecast: bar heights and label places come from the hook */
    land_forecast_layer();
    for (int i = 0; i < FORECAST_BARS; i++) {
        forecast_bars[i] = make_bg_rect(forecast_row, cls_bar_x(i),
                                        CLS_BAR_BOTTOM - 34, CLS_BAR_W, 34,
                                        CLK_BAR_COOL);
        forecast_lbls[i] = make_label(forecast_row, &lv_font_overpass_22,
                                      CLK_LAND_DIM, 0, "--");
        forecast_temp_lbls[i] = make_label(forecast_row, &lv_font_overpass_27,
                                           CLK_PRIMARY, 0, "--");
    }

    clock_round_restyle = classic_restyle;
}

/* ── Console 92 ──────────────────────────────────────────────────────── */

#define CON_CELL_X      680
#define CON_CELL_W      296
#define CON_CELL_H      82
#define CON_SKY_W       230
#define CON_BAR_BOTTOM  531
#define CON_FC_W        92

/** Centre of forecast column @p i: 48 + 92.8 (i + 0.5). */
static int con_col_cx(int i)
{
    return (944 + 928 * i + 5) / 10;
}

static void console_restyle(const weather_data_t *wd, const struct tm *tm_now,
                            bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)red_night;
    (void)is_metric;

    /* One or two lines, centred on y 174 (38 inside the row). The label keeps
     * its two-line height, so only its top moves. */
    int32_t box_h = 2 * lv_font_saira_light_33.line_height + 4;
    int32_t text_h = land_text_size(lbl_cond_big, CON_SKY_W).y;
    lv_obj_set_y(lbl_cond_big, 38 - LV_MIN(text_h, box_h) / 2);

    if (!wd->valid) return;

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    for (int i = 0; i < FORECAST_BARS; i++) {
        int h = CON_BAR_MIN +
                (int)(frac[i] * (CON_BAR_MAX - CON_BAR_MIN) + 0.5f);
        int top = CON_BAR_BOTTOM - h;
        lv_obj_set_height(forecast_bars[i], h);
        lv_obj_set_y(forecast_bars[i], top);
        ui_land_text_place(forecast_temp_lbls[i], con_col_cx(i), top - 9,
                           CON_FC_W, LAND_C);
    }
}

/** Reading row @p idx: caption, value and a tick ruler along the bottom. */
static lv_obj_t *console_row(int idx, const char *cap, int cap_baseline,
                             lv_obj_t **out_val, int val_baseline)
{
    lv_obj_t *row = land_area(clock_root, CON_CELL_X, 54 + CON_CELL_H * idx,
                              CON_CELL_W, CON_CELL_H);
    console_caps[idx] = land_label(row, &lv_font_overpass_20, CON_DIM, 2, cap,
                                   0, cap_baseline, 0, LAND_L);
    if (out_val) {
        *out_val = land_label(row, &lv_font_saira_light_56, CON_CREAM, 0, "--",
                              CON_CELL_W, val_baseline, CON_CELL_W, LAND_R);
    }

    lv_obj_t *ruler = land_area(row, 0, CON_CELL_H - 7, CON_CELL_W, 7);
    lv_obj_set_style_border_width(ruler, 1, 0);
    lv_obj_set_style_border_side(ruler, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(ruler, lv_color_hex(CON_LINE), 0);
    lv_obj_set_style_border_opa(ruler, LV_OPA_COVER, 0);
    for (int x = 0; x < CON_CELL_W; x += 12) {
        make_bg_rect(ruler, x, 0, 1, 7, CON_LINE);
    }
    console_rulers[idx] = ruler;
    return row;
}

static void build_console(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(CON_BG), 0);

    /* Corner brackets */
    static const struct { int16_t x, y; lv_border_side_t sides; } corners[4] = {
        {  12,  12, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT },
        { 992,  12, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_RIGHT },
        {  12, 568, LV_BORDER_SIDE_BOTTOM | LV_BORDER_SIDE_LEFT },
        { 992, 568, LV_BORDER_SIDE_BOTTOM | LV_BORDER_SIDE_RIGHT },
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *c = land_area(clock_root, corners[i].x, corners[i].y, 20, 20);
        lv_obj_set_style_border_width(c, 2, 0);
        lv_obj_set_style_border_side(c, corners[i].sides, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(CON_DIM), 0);
        lv_obj_set_style_border_opa(c, LV_OPA_COVER, 0);
        console_corners[i] = c;
    }

    /* Time. "20:08" is 629 px wide, so the box is wider than the 628 px
     * column: a narrower one would wrap the last digits. */
    lbl_time = land_label(clock_root, &lv_font_saira_thin_304, CON_AMBER, 0, "",
                          344, 273, 660, LAND_C);

    /* Date and AM/PM chip, centred as a group. In 24-hour mode the chip is
     * hidden and the date is centred alone. */
    lv_obj_t *group = land_area(clock_root, 30,
        ui_land_label_y(360, lv_font_overpass_30.line_height,
                        lv_font_overpass_30.base_line),
        628, lv_font_overpass_30.line_height);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(group, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(group, 24, 0);
    lbl_date = make_label(group, &lv_font_overpass_30, CON_CREAM, 2, "---");
    lbl_ampm = make_label(group, &lv_font_overpass_22, CON_AMBER, 3, "");
    lv_obj_set_size(lbl_ampm, 57, 37);
    lv_obj_set_style_translate_y(lbl_ampm, 6, 0);   /* chip top at y 334 */
    lv_obj_set_style_text_align(lbl_ampm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(lbl_ampm, 1, 0);
    lv_obj_set_style_border_width(lbl_ampm, 1, 0);
    lv_obj_set_style_border_color(lbl_ampm, lv_color_hex(CON_LINE), 0);
    lv_obj_set_style_border_opa(lbl_ampm, LV_OPA_COVER, 0);

    /* Section title over its rule */
    land_rule(clock_root, CON_CELL_X, 42, CON_CELL_W, 1, CON_LINE);
    console_atmo = make_label(clock_root, &lv_font_overpass_20, CON_DIM, 3,
                              "ATMOSPHERICS");
    lv_obj_set_style_bg_color(console_atmo, lv_color_hex(CON_BG), 0);
    lv_obj_set_style_bg_opa(console_atmo, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(console_atmo, 14, 0);
    lv_obj_align(console_atmo, LV_ALIGN_TOP_MID, 828 - screen_w() / 2,
                 ui_land_label_y(46, lv_font_overpass_20.line_height,
                                 lv_font_overpass_20.base_line));

    /* Reading rows. Baselines are inside the row. */
    lv_obj_t *row = console_row(0, "TEMP", 26, &lbl_temp, 57);
    lbl_hilo = land_label(row, &lv_font_overpass_22, CON_DIM, 0, "--",
                          0, 60, 0, LAND_L);

    row = console_row(1, "SKY", 42, NULL, 0);
    lbl_cond_big = land_label(row, &lv_font_saira_light_33, CON_CREAM, 0, "--",
                              CON_CELL_W, 42, CON_SKY_W, LAND_R);
    land_two_lines(lbl_cond_big, 4);

    row = console_row(2, "HUMIDITY", 26, &lbl_humid_val, 57);
    lv_obj_t *dew = land_area(row, 0,
        ui_land_label_y(60, lv_font_overpass_22.line_height,
                        lv_font_overpass_22.base_line),
        160, lv_font_overpass_22.line_height);
    lv_obj_set_flex_flow(dew, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dew, 14, 0);
    make_label(dew, &lv_font_overpass_22, CON_DIM, 0, "DEW");
    lbl_dew_val = make_label(dew, &lv_font_overpass_22, CON_CREAM, 0, "--");

    console_row(3, "WIND", 42, &lbl_wind_val, 57);

    /* Forecast: bar heights and temperature places come from the hook */
    land_forecast_layer();
    console_fc_cap = land_label(forecast_row, &lv_font_overpass_20, CON_DIM, 2,
                                "TEMP FORECAST", 48, 427, 0, LAND_L);
    console_range = land_label(forecast_row, &lv_font_overpass_20, CON_DIM, 2,
                               "RANGE --", 976, 427, 480, LAND_R);
    for (int i = 0; i < FORECAST_BARS; i++) {
        int cx = con_col_cx(i);
        forecast_bars[i] = make_bg_rect(forecast_row, cx - 26,
                                        CON_BAR_BOTTOM - CON_BAR_MIN, 52,
                                        CON_BAR_MIN, CON_DIM);
        forecast_temp_lbls[i] = make_label(forecast_row, &lv_font_overpass_22,
                                           CON_DIM, 0, "--");
        forecast_lbls[i] = land_label(forecast_row, &lv_font_overpass_22,
                                      CON_DIM, 0, "--", cx, 558, CON_FC_W,
                                      LAND_C);
    }
    land_rule(forecast_row, 48, CON_BAR_BOTTOM, 928, 1, CON_LINE);

    clock_round_restyle = console_restyle;
}

/* ── Broadside ───────────────────────────────────────────────────────── */

#define BSL_TEMP_X      34
#define BSL_TEMP_BASE   558
#define BSL_COND_W      960
#define BSL_RIGHT       991   /* right edge of the year's last digit */
#define BSL_CELL_W      140
/* Centre of the turned AM/PM, 70 px across (823 to 893). Beside it are only
 * the HUM and DEW cells, whose widest value starts at 917; the wind value can
 * start at 861 but sits below the letters. The widest 12-hour time ends at 757. */
#define BSL_AMPM_CX     858

static void broadside_restyle(const weather_data_t *wd, const struct tm *tm_now,
                              bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)is_metric;

    fit_label_scale(lbl_cond, BSL_COND_W);
    if (!wd->valid) return;

    /* The black face has no minus sign */
    bool black = ui_text_in_subset(lv_label_get_text(lbl_temp), SAIRA_110_SUBSET);
    lv_obj_set_style_text_font(lbl_temp, black ? &lv_font_saira_black_110
                                               : &lv_font_saira_light_68, 0);
    land_guard(lbl_temp, SAIRA_68_SUBSET);
    ui_land_text_place(lbl_temp, BSL_TEMP_X, BSL_TEMP_BASE, 0, LAND_L);

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    uint32_t low = red_night ? current_theme->label_color : BS_LAND_LOW;
    for (int i = 0; i < FORECAST_BARS; i++) {
        lv_obj_t *num = forecast_temp_lbls[i];
        bool top = frac[i] >= 0.667f &&
                   ui_text_in_subset(lv_label_get_text(num), SAIRA_B40_SUBSET);
        lv_obj_set_style_text_font(num, top ? &lv_font_saira_black_40
                                            : &lv_font_saira_light_40, 0);
        ui_land_text_place(num, 426 + (602 * i + 5) / 10, 516, 60, LAND_C);
        if (frac[i] < 0.333f) {
            lv_obj_set_style_text_color(num, lv_color_hex(low), 0);
        }
    }
}

static void build_broadside(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(BS_BG), 0);

    /* Date line spread over 34 to 998 */
    lv_obj_t *line = land_area(clock_root, 34,
        ui_land_label_y(45, lv_font_overpass_27.line_height,
                        lv_font_overpass_27.base_line),
        964, lv_font_overpass_27.line_height);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lbl_day  = make_label(line, &lv_font_overpass_27, BS_BONE, 8, "---");
    lbl_date = make_label(line, &lv_font_overpass_27, BS_HAIR, 8, "---");
    lbl_mday = make_label(line, &lv_font_overpass_27, BS_BONE, 8, "--");
    lbl_year = make_label(line, &lv_font_overpass_27, BS_HAIR, 8, "----");

    lbl_time = land_label(clock_root, &lv_font_saira_black_372, BS_BONE, -7, "",
                          26, 337, 0, LAND_L);

    /* Turned a quarter clockwise about its own centre. The face
     * has capitals only, so the box centre is the centre of the letters. */
    lbl_ampm = make_label(clock_root, &lv_font_saira_thin_100, BS_SIG, 8, "");
    lv_obj_set_size(lbl_ampm, 140, lv_font_saira_thin_100.line_height);
    lv_obj_set_pos(lbl_ampm, BSL_AMPM_CX - 70,
                   211 - lv_font_saira_thin_100.line_height / 2);
    lv_obj_set_style_text_align(lbl_ampm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_transform_pivot_x(lbl_ampm, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(lbl_ampm, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(lbl_ampm, 900, 0);

    static const char *const caps[3] = { "HUM", "DEW", "WIND" };
    lv_obj_t **const vals[3] = { &lbl_humid_val, &lbl_dew_val, &lbl_wind_val };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *cell = land_area(clock_root, BSL_RIGHT - BSL_CELL_W,
                                   71 + 102 * i, BSL_CELL_W, 76);
        land_label(cell, &lv_font_overpass_22, BS_HAIR, 1, caps[i],
                   BSL_CELL_W, 26, BSL_CELL_W, LAND_R);
        *vals[i] = land_label(cell, &lv_font_overpass_30, BS_BONE, 0, "--",
                              BSL_CELL_W, 62, BSL_CELL_W, LAND_R);
    }

    lbl_cond = land_label(clock_root, &lv_font_saira_thin_84, BS_BONE, 2, "",
                          34, 433, 0, LAND_L);
    land_pivot_baseline(lbl_cond);

    lbl_temp = land_label(clock_root, &lv_font_saira_black_110, BS_BONE, 0, "",
                          BSL_TEMP_X, BSL_TEMP_BASE, 0, LAND_L);
    /* HIGH over LOW in one label, 48 px apart */
    lbl_hilo = land_label(clock_root, &lv_font_saira_light_40, BS_HAIR, 0, "--",
                          243, 507, 0, LAND_L);
    lv_obj_set_style_text_line_space(lbl_hilo,
                                     48 - lv_font_saira_light_40.line_height, 0);
    lv_label_set_recolor(lbl_hilo, true);

    /* Forecast: fonts and places of the numbers come from the hook */
    land_forecast_layer();
    for (int i = 0; i < FORECAST_BARS; i++) {
        forecast_temp_lbls[i] = make_label(forecast_row, &lv_font_saira_light_40,
                                           BS_HAIR, 0, "--");
        forecast_lbls[i] = land_label(forecast_row, &lv_font_overpass_20,
                                      BS_HAIR, 0, "--",
                                      426 + (602 * i + 5) / 10, 552, 60, LAND_C);
    }

    clock_round_restyle = broadside_restyle;
}

/* ── Evensong ────────────────────────────────────────────────────────── */

#define EVL_WORDS_X     50
#define EVL_WORDS_BASE  319
#define EVL_WORDS_W     924
#define EVL_WORDS_GAP   30

static void evensong_restyle(const weather_data_t *wd, const struct tm *tm_now,
                             bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)is_metric;

    fit_label_scale(ev_w1, 932);

    /* The minute words give way until the pair fits the line */
    fit_label_scale(ev_w2, EVL_WORDS_W - EVL_WORDS_GAP -
                           land_text_size(ev_w3, LV_COORD_MAX).x);
    int32_t w2 = land_text_size(ev_w2, LV_COORD_MAX).x *
                 lv_obj_get_style_transform_scale_x(ev_w2, LV_PART_MAIN) /
                 LV_SCALE_NONE;
    ui_land_text_place(ev_w3, EVL_WORDS_X + w2 + EVL_WORDS_GAP, EVL_WORDS_BASE,
                       0, LAND_L);

    if (!wd->valid) return;

    float t_min, t_max;
    land_minmax(wd, &t_min, &t_max);
    uint32_t low = red_night ? current_theme->label_color : EV_LAND_LOW;
    for (int i = 0; i < FORECAST_BARS; i++) {
        /* Same test as the page: a flat forecast counts as hottest */
        float t = wd->hourly_temps[i];
        if (t <= t_min + 0.01f && t < t_max - 0.01f) {
            lv_obj_set_style_text_color(forecast_temp_lbls[i],
                                        lv_color_hex(low), 0);
        }
    }
}

/** Table row @p idx: key, dot leader, value ending at x 606. */
static void evensong_row(int idx, const char *key, lv_obj_t **out_val)
{
    static const char *const dots =
        ". . . . . . . . . . . . . . . . . . . . . . . . . . . . . . ";
    const lv_font_t *f = &lv_font_overpass_20;

    lv_obj_t *row = land_area(clock_root, 50,
        ui_land_label_y(396 + 42 * idx, f->line_height, f->base_line),
        556, f->line_height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);

    ev_keys[idx] = make_label(row, f, EV_MUTE, 1, key);

    ev_leaders[idx] = make_label(row, &lv_font_overpass_16, EV_DIM, 2, dots);
    lv_label_set_long_mode(ev_leaders[idx], LV_LABEL_LONG_CLIP);
    lv_obj_set_flex_grow(ev_leaders[idx], 1);
    lv_obj_set_style_pad_hor(ev_leaders[idx], 12, 0);
    lv_obj_set_style_pad_bottom(ev_leaders[idx],
                                f->base_line - lv_font_overpass_16.base_line, 0);

    *out_val = make_label(row, f, EV_PARCH, 0, "--");
}

static void build_evensong(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(EV_BG), 0);

    ev_itis = land_label(clock_root, &lv_font_overpass_22, EV_BRASS, 8, "IT IS",
                         50, 41, 0, LAND_L);
    lbl_date = land_label(clock_root, &lv_font_overpass_20, EV_MUTE, 3, "---",
                          484, 41, 540, LAND_C);

    /* Digital time and AM/PM, one space apart, ending at x 974 */
    lv_obj_t *digital = land_area(clock_root, 774,
        ui_land_label_y(41, lv_font_overpass_30.line_height,
                        lv_font_overpass_30.base_line),
        200, lv_font_overpass_30.line_height);
    lv_obj_set_flex_flow(digital, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(digital, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(digital, 22, 0);
    lbl_time = make_label(digital, &lv_font_overpass_30, EV_PARCH, 2, "");
    lbl_ampm = make_label(digital, &lv_font_overpass_30, EV_PARCH, 2, "");

    /* Words: scales and the place of the part of day come from the hook */
    ev_w1 = land_label(clock_root, &lv_font_bodoni_black_188, EV_PARCH, 0, "",
                       46, 212, 0, LAND_L);
    land_pivot_baseline(ev_w1);
    ev_w2 = land_label(clock_root, &lv_font_bodoni_ital_98, EV_PARCH, 0, "",
                       EVL_WORDS_X, EVL_WORDS_BASE, 0, LAND_L);
    land_pivot_baseline(ev_w2);
    ev_w3 = make_label(clock_root, &lv_font_bodoni_ital_44, EV_BRASS, 0, "");

    evensong_row(0, "CONDITION", &lbl_cond);
    lv_obj_set_style_max_width(lbl_cond, 380, 0);
    lv_label_set_long_mode(lbl_cond, LV_LABEL_LONG_DOT);
    lv_obj_set_height(lbl_cond, lv_font_overpass_20.line_height);
    evensong_row(1, "TEMPERATURE", &lbl_temp);
    evensong_row(2, "HUMIDITY", &lbl_humid_val);
    evensong_row(3, "DEW POINT", &lbl_dew_val);
    evensong_row(4, "WIND", &lbl_wind_val);

    /* Forecast: two rows of five cells, 65 px wide */
    land_forecast_layer();
    for (int i = 0; i < FORECAST_BARS; i++) {
        int cx = 654 + 65 * (i % 5) + 32;
        int dy = 100 * (i / 5);
        forecast_temp_lbls[i] = land_label(forecast_row, &lv_font_overpass_30,
                                           EV_PARCH, 0, "--", cx, 407 + dy, 65,
                                           LAND_C);
        forecast_lbls[i] = land_label(forecast_row, &lv_font_overpass_20,
                                      EV_MUTE, 0, "--", cx, 442 + dy, 65,
                                      LAND_C);
    }

    clock_round_restyle = evensong_restyle;
}

/* ── Blueprint ───────────────────────────────────────────────────────── */

#define BLL_BAR_BOTTOM  516
#define BLL_BAR_W       32
#define BLL_NOTE_X      694
#define BLL_COND_W      225
#define BLL_COND_PITCH  31

/** Left edge of bar @p i. */
static int bll_bar_x(int i)
{
    return 74 + 60 * i;
}

/* Readings: the dot and leader are centred on cy, the text has its own
 * baseline. The condition's is that of the first of two lines. */
static const struct { int16_t cy, baseline; } bll_notes[6] = {
    { 139, 162 }, { 236, 226 }, { 316, 324 }, { 387, 395 }, { 458, 466 },
    { 530, 537 },
};
#define BLL_NOTE_UP     40   /* top of a reading's box above its cy */

static void blueprint_restyle(const weather_data_t *wd, const struct tm *tm_now,
                              bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)is_metric;

    /* One-line condition: centred on the dot instead of on the first line */
    int cond_base = bll_notes[1].baseline - bll_notes[1].cy + BLL_NOTE_UP;
    if (land_text_size(lbl_cond, BLL_COND_W).y <= lv_font_overpass_22.line_height) {
        cond_base += BLL_COND_PITCH / 2;
    }
    lv_obj_set_y(lbl_cond, ui_land_label_y(cond_base,
                                           lv_font_overpass_22.line_height,
                                           lv_font_overpass_22.base_line));

    /* The page paints forecast hours dim; this sheet has them in line ink */
    uint32_t line = red_night ? current_theme->label_color : BLU_LINE;
    for (int i = 0; i < FORECAST_BARS; i++) {
        lv_obj_set_style_text_color(forecast_lbls[i], lv_color_hex(line), 0);
    }

    if (!wd->valid) return;
    land_guard(lbl_temp, SAIRA_68_SUBSET);

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    int pk = land_peak(wd);
    for (int i = 0; i < FORECAST_BARS; i++) {
        int h = 12 + (int)(74.0f * frac[i] + 0.5f);
        int top = BLL_BAR_BOTTOM - h;
        lv_obj_set_height(forecast_bars[i], h);
        lv_obj_set_y(forecast_bars[i], top);
        if (i == pk) {
            int x = bll_bar_x(i);
            lv_obj_set_pos(blu_peak_tick, x, top - 8);
            if (i < 3) {
                ui_land_text_place(blu_max_lbl, x + BLL_BAR_W + 10, top - 7,
                                   140, LAND_L);
            } else {
                ui_land_text_place(blu_max_lbl, x - 10, top - 7, 140, LAND_R);
            }
        }
    }
}

/** Reading @p idx: dot, leader and value in a box of its own. */
static lv_obj_t *blueprint_note(int idx, const lv_font_t *font)
{
    int cy = bll_notes[idx].cy;
    lv_obj_t *box = land_area(clock_root, BLL_NOTE_X, cy - BLL_NOTE_UP, 280, 90);
    lv_obj_t *dot = make_bg_rect(box, 0, BLL_NOTE_UP - 3, 7, 7, BLU_LINE);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    reg_ter_bg(dot);
    reg_dim_bg(make_bg_rect(box, 15, BLL_NOTE_UP, 22, 1, BLU_DIM));
    return land_label(box, font, BLU_HI, 0, "--", 45,
                      bll_notes[idx].baseline - cy + BLL_NOTE_UP, 0, LAND_L);
}

/** Frame of the sheet. */
static lv_obj_t *blueprint_frame(int x, int y, int w, int h, int border,
                                 uint32_t color)
{
    lv_obj_t *frame = land_area(clock_root, x, y, w, h);
    lv_obj_set_style_border_width(frame, border, 0);
    lv_obj_set_style_border_color(frame, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(frame, LV_OPA_COVER, 0);
    return frame;
}

static void build_blueprint(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(BLU_BG), 0);

    blu_frame_o = blueprint_frame(16, 16, 992, 568, 2, BLU_LINE);
    blu_frame_i = blueprint_frame(44, 44, 936, 512, 1, BLU_DIM);

    /* Line work: corner crosses and dimension line, then the dim lines */
    static const ui_land_rect_t ter[] = {
        {  23,  33,  20,   1 }, {  33,  23,   1,  20 },
        { 981,  33,  20,   1 }, { 991,  23,   1,  20 },
        {  23, 567,  20,   1 }, {  33, 557,   1,  20 },
        { 981, 567,  20,   1 }, { 991, 557,   1,  20 },
        {  68, 343, 150,   1 }, { 508, 343, 151,   1 },
    };
    for (size_t i = 0; i < sizeof(ter) / sizeof(ter[0]); i++) {
        reg_ter_bg(make_bg_rect(clock_root, ter[i].x, ter[i].y, ter[i].w,
                                ter[i].h, BLU_LINE));
    }
    static const ui_land_rect_t dim[] = {
        { 66, 318, 1, 34 }, { 660, 318, 1, 34 }, { 676, 100, 1, 452 },
    };
    for (size_t i = 0; i < sizeof(dim) / sizeof(dim[0]); i++) {
        reg_dim_bg(make_bg_rect(clock_root, dim[i].x, dim[i].y, dim[i].w,
                                dim[i].h, BLU_DIM));
    }

    /* Arrowheads, tips at x 68 and 659 */
    for (int a = 0; a < 2; a++) {
        blu_arrow[a] = lv_line_create(clock_root);
        lv_obj_clear_flag(blu_arrow[a], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(blu_arrow[a], 2, 0);
        lv_obj_set_style_line_color(blu_arrow[a], lv_color_hex(BLU_LINE), 0);
        lv_line_set_points(blu_arrow[a], a ? blu_arr_r_pts : blu_arr_l_pts, 3);
        lv_obj_set_pos(blu_arrow[a], a ? 651 : 68, 339);
    }

    lbl_date = land_label(clock_root, &lv_font_overpass_27, BLU_LINE, 3, "---",
                          66, 75, 0, LAND_L);
    reg_dim_lbl(land_label(clock_root, &lv_font_overpass_27, BLU_DIM, 3, "REV C",
                           958, 75, 160, LAND_R));

    /* "04:44" is 604 px wide, so the box is wider than the 600 px column. */
    lbl_time = land_label(clock_root, &lv_font_stencil_258, BLU_HI, 8, "",
                          362, 304, 620, LAND_C);

    lbl_ampm = make_label(clock_root, &lv_font_overpass_27, BLU_LINE, 2, "");
    lv_obj_set_pos(lbl_ampm, 899, 112);
    lv_obj_set_size(lbl_ampm, 59, 44);
    lv_obj_set_style_text_align(lbl_ampm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(lbl_ampm, 2, 0);
    lv_obj_set_style_border_width(lbl_ampm, 1, 0);
    lv_obj_set_style_border_color(lbl_ampm, lv_color_hex(BLU_LINE), 0);
    lv_obj_set_style_border_opa(lbl_ampm, LV_OPA_COVER, 0);

    blu_dimlbl = land_label(clock_root, &lv_font_overpass_22, BLU_LINE, 0, "---",
                            362, 349, 284, LAND_C);
    reg_ter_lbl(blu_dimlbl);

    lbl_temp = blueprint_note(0, &lv_font_saira_light_68);
    lbl_cond = blueprint_note(1, &lv_font_overpass_22);
    lv_obj_set_width(lbl_cond, BLL_COND_W);
    land_two_lines(lbl_cond, BLL_COND_PITCH - lv_font_overpass_22.line_height);
    lbl_hilo      = blueprint_note(2, &lv_font_overpass_30);
    lbl_humid_val = blueprint_note(3, &lv_font_overpass_30);
    lbl_dew_val   = blueprint_note(4, &lv_font_overpass_30);
    lbl_wind_val  = blueprint_note(5, &lv_font_overpass_30);

    /* Chart: bar heights, peak tick and MAX label come from the hook */
    land_forecast_layer();
    reg_ter_lbl(land_label(forecast_row, &lv_font_overpass_22, BLU_LINE, 2,
                           "TEMP / 10 HR", 66, 392, 0, LAND_L));
    reg_ter_bg(make_bg_rect(forecast_row, 66, BLL_BAR_BOTTOM, 594, 1, BLU_LINE));
    for (int i = 0; i < FORECAST_BARS; i++) {
        int x = bll_bar_x(i);
        forecast_bars[i] = make_bg_rect(forecast_row, x, BLL_BAR_BOTTOM - 12,
                                        BLL_BAR_W, 12, BLU_DIM);
        reg_dim_bg(make_bg_rect(forecast_row, x + 16, BLL_BAR_BOTTOM + 1, 1, 7,
                                BLU_DIM));
        forecast_lbls[i] = land_label(forecast_row, &lv_font_overpass_22,
                                      BLU_LINE, 0, "--", x + 16, 548, 60,
                                      LAND_C);
    }
    blu_peak_tick = make_bg_rect(forecast_row, 0, 0, BLL_BAR_W, 1, BLU_LINE);
    blu_max_lbl = make_label(forecast_row, &lv_font_overpass_22, BLU_HI, 0, "");

    clock_round_restyle = blueprint_restyle;
}

/* ── Transit Line and Night Network, shared ──────────────────────────── */

/**
 * Station temperatures: blank what the digit face cannot draw. The two darkest
 * reds of the Red Night line colours are unreadable as text, so those numbers
 * take lighter ones.
 */
static void met_restyle_temps(const float frac[FORECAST_BARS], bool red_night)
{
    for (int i = 0; i < FORECAST_BARS; i++) {
        lv_obj_t *lbl = forecast_temp_lbls[i];
        land_guard(lbl, HANKEN_NUM_SUBSET);
        if (red_night && frac[i] < 0.5f) {
            lv_obj_set_style_text_color(lbl,
                lv_color_hex(frac[i] < 0.25f ? current_theme->label_color
                                             : 0x990000), 0);
        }
    }
}

/** Time and AM/PM on one flex row, 14 px apart. Baselines are inside @p row. */
static void met_time_row(lv_obj_t *row, lv_flex_align_t align, int time_base,
                         int ampm_base)
{
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, align, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(row, 14, 0);
    lbl_time = make_label(row, &lv_font_hanken_black_154, MET_INK, -4, "");
    land_row_baseline(lbl_time, time_base);
    lbl_ampm = make_label(row, &lv_font_overpass_30, MET_GOLD, 0, "");
    land_row_baseline(lbl_ampm, ampm_base);
}

/* ── Transit Line ────────────────────────────────────────────────────── */

#define TRL_TOP_Y       410   /* centre of the top run, stations 0 to 4 */
#define TRL_BOTTOM_Y    524   /* centre of the bottom run, 5 to 9, reversed */
#define TRL_LINE_W      16

static const int16_t trl_edge[6] = { 62, 210, 390, 570, 750, 900 };

/** Column of station @p i, counted from the left on both runs. */
static int trl_col(int i)
{
    return i < 5 ? i : 9 - i;
}

static int trl_x(int i)
{
    return 120 + 180 * trl_col(i);
}

static int trl_y(int i)
{
    return i < 5 ? TRL_TOP_Y : TRL_BOTTOM_Y;
}

/** Baseline of the PEAK and SUNRISE tags of the run station @p i is on. */
static int trl_tag_base(int i)
{
    return i < 5 ? 443 : 495;
}

static void transit_restyle(const weather_data_t *wd, const struct tm *tm_now,
                            bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)is_metric;

    /* The page may have switched the condition to a smaller face */
    ui_land_text_place(lbl_cond, 1000, 173, 440, LAND_R);
    if (!wd->valid) return;

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    met_restyle_temps(frac, red_night);

    lv_obj_set_style_arc_color(met_arcs[0],
        lv_color_hex(met_band_color((int)(frac[5] * 4.0f), red_night)),
        LV_PART_MAIN);

    int pk = land_peak(wd);
    ui_land_text_place(met_peak_lbl, trl_x(pk), trl_tag_base(pk), 140, LAND_C);

    /* Sunrise sits between the two stations that cross 6 AM. Not between 4 and
     * 5: the bend is between them. */
    int sr = -1;
    for (int i = 1; i < FORECAST_BARS && sr < 0; i++) {
        if (i != 5 && wd->hourly_hours[i - 1] < 6 && wd->hourly_hours[i] >= 6 &&
            wd->hourly_hours[i] <= 9) {
            sr = i;
        }
    }
    if (sr > 0) {
        int cx = (trl_x(sr - 1) + trl_x(sr)) / 2;
        lv_obj_set_pos(met_sun_dia, cx - 8, trl_y(sr) - 8);
        ui_land_text_place(met_sun_lbl, cx, trl_tag_base(sr), 140, LAND_C);
        lv_obj_remove_flag(met_sun_dia, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(met_sun_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(met_sun_dia, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(met_sun_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_transit(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(MET_BG), 0);

    /* Roundel with the time on its plate */
    met_ring5 = land_area(clock_root, 141, 20, 264, 264);
    lv_obj_set_style_radius(met_ring5, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(met_ring5, 27, 0);
    lv_obj_set_style_border_color(met_ring5, lv_color_hex(MET_RED), 0);
    lv_obj_set_style_border_opa(met_ring5, LV_OPA_COVER, 0);
    met_bar = make_bg_rect(clock_root, 24, 84, 498, 136, MET_NAVY);
    met_time_row(met_bar, LV_FLEX_ALIGN_CENTER, 204 - 84, 187 - 84);

    /* Right column. The two readings need boxes of their own. */
    met_name = land_label(clock_root, &lv_font_hanken_black_48, MET_INK, 3, "",
                          1000, 70, 440, LAND_R);
    lbl_date = land_label(clock_root, &lv_font_overpass_27, MET_DIM, 2, "---",
                          1000, 123, 440, LAND_R);
    lbl_cond = land_label(clock_root, &lv_font_overpass_27, MET_GOLD, 0, "--",
                          1000, 173, 440, LAND_R);
    lv_label_set_long_mode(lbl_cond, LV_LABEL_LONG_DOT);
    lbl_humid_val = land_label(land_area(clock_root, 560, 222 - 30, 440, 42),
                               &lv_font_overpass_27, MET_DIM, 0, "--",
                               440, 30, 440, LAND_R);
    lbl_dew_val = land_label(land_area(clock_root, 560, 272 - 30, 440, 42),
                             &lv_font_overpass_27, MET_DIM, 0, "--",
                             440, 30, 440, LAND_R);

    land_forecast_layer();

    /* The line: segments, bend, end cap */
    for (int i = 0; i < FORECAST_BARS; i++) {
        int col = trl_col(i);
        met_segs[i] = make_bg_rect(forecast_row, trl_edge[col],
                                   trl_y(i) - TRL_LINE_W / 2,
                                   trl_edge[col + 1] - trl_edge[col],
                                   TRL_LINE_W, MET_TEAL);
    }
    const int bend = 2 * 57 + TRL_LINE_W;   /* outer diameter */
    met_arcs[0] = lv_arc_create(forecast_row);
    lv_obj_remove_style_all(met_arcs[0]);
    lv_obj_set_size(met_arcs[0], bend, bend);
    lv_obj_set_pos(met_arcs[0], 899 - bend / 2, 467 - bend / 2);
    lv_arc_set_bg_angles(met_arcs[0], 270, 90);
    lv_obj_set_style_arc_width(met_arcs[0], TRL_LINE_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(met_arcs[0], lv_color_hex(MET_TEAL), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(met_arcs[0], LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(met_arcs[0], LV_OBJ_FLAG_CLICKABLE);
    met_terminus = make_bg_rect(forecast_row, 54, 500, 16, 48, MET_INK);

    /* Stations, hour and temperature centred as a group */
    for (int i = 0; i < FORECAST_BARS; i++) {
        met_dots[i] = make_station_dot(forecast_row, trl_x(i), trl_y(i),
                                       i ? 17 : 21, i ? 6 : 7,
                                       i ? MET_TEAL : MET_RED);
        lv_obj_t *group = land_area(forecast_row, trl_x(i) - 90,
                                    (i < 5 ? 379 : 575) - 35, 164, 46);
        lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(group, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_column(group, 9, 0);
        forecast_lbls[i] = make_label(group, &lv_font_overpass_22, MET_DIM, 0, "--");
        land_row_baseline(forecast_lbls[i], 35);
        forecast_temp_lbls[i] = make_label(group, &lv_font_hanken_num_40, MET_INK,
                                           0, "--");
        land_row_baseline(forecast_temp_lbls[i], 35);
    }

    met_pill = make_label(forecast_row, &lv_font_overpass_22, 0xFFFFFF, 2,
                          "YOU ARE HERE");
    lv_obj_set_pos(met_pill, 40, 300);
    lv_obj_set_height(met_pill, 38);
    lv_obj_set_style_pad_hor(met_pill, 16, 0);
    lv_obj_set_style_pad_top(met_pill, (38 - lv_font_overpass_22.line_height) / 2, 0);
    lv_obj_set_style_radius(met_pill, 20, 0);
    lv_obj_set_style_bg_color(met_pill, lv_color_hex(MET_RED), 0);
    lv_obj_set_style_bg_opa(met_pill, LV_OPA_COVER, 0);

    /* Placed by the hook */
    met_peak_lbl = make_label(forecast_row, &lv_font_overpass_22, MET_RED, 1,
                              "PEAK");
    met_sun_dia = make_bg_rect(forecast_row, 0, 0, 16, 16, MET_GOLD);
    lv_obj_set_style_transform_pivot_x(met_sun_dia, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(met_sun_dia, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(met_sun_dia, 450, 0);
    lv_obj_add_flag(met_sun_dia, LV_OBJ_FLAG_HIDDEN);
    met_sun_lbl = make_label(forecast_row, &lv_font_overpass_22, MET_DIM, 1,
                             "SUNRISE");
    lv_obj_add_flag(met_sun_lbl, LV_OBJ_FLAG_HIDDEN);
    reg_dim_lbl(met_sun_lbl);

    clock_round_restyle = transit_restyle;
}

/* ── Night Network ───────────────────────────────────────────────────── */

/* From the top: temperatures (382 to 410), the NOW lane (417 to 448), the line
 * with the peak ring (451 to 493), hours, PEAK. */
#define NNL_TEMP_Y      472   /* centre of the temperature line */
#define NNL_COND_X      596   /* centre of the conditions line */
#define NNL_NOW_Y       429   /* centre of the NOW sign */
#define NNL_NOW_W       54
#define NNL_NOW_H       24

static const int16_t nnl_x[FORECAST_BARS] = {
    72, 165, 258, 351, 444, 537, 656, 749, 842, 935
};
/* The segments of stations 5 and 6 meet under the conditions line */
static const int16_t nnl_edge[FORECAST_BARS + 1] = {
    30, 118, 211, 304, 397, 490, NNL_COND_X, 702, 795, 888, 994
};

static void network_restyle(const weather_data_t *wd, const struct tm *tm_now,
                            bool red_night, bool is_metric)
{
    (void)tm_now;
    (void)is_metric;
    if (!wd->valid) return;

    float frac[FORECAST_BARS];
    land_fractions(wd, frac);
    met_restyle_temps(frac, red_night);

    int pk = land_peak(wd);
    int cx = nnl_x[pk];
    lv_obj_set_pos(met_peak_ring, cx - 21, NNL_TEMP_Y - 21);
    lv_obj_set_pos(met_peak_core, cx - 7, NNL_TEMP_Y - 7);
    ui_land_text_place(met_peak_lbl, cx, 555, 92, LAND_C);

    /* NOW marker. Sign and pointer step aside for the conditions line; the
     * pointer stays under the sign. */
    float pos = met_now_update(wd, FORECAST_BARS);
    if (pos >= 0.0f) {
        int k = (int)pos;
        int nx = nnl_x[k] + (int)((pos - (float)k) *
                                  (float)(nnl_x[k + 1] - nnl_x[k]) + 0.5f);
        int dia_x = clk_push_out(nx, NNL_COND_X - 16, NNL_COND_X + 16);
        int tag_x = clk_push_out(nx, NNL_COND_X - 36, NNL_COND_X + 36);
        lv_obj_set_pos(met_now_dia, dia_x - MET_NOW_DIA / 2,
                       NNL_NOW_Y + NNL_NOW_H / 2 - MET_NOW_DIA / 2);
        lv_obj_set_pos(met_now_tag, tag_x - NNL_NOW_W / 2,
                       NNL_NOW_Y - NNL_NOW_H / 2);
    }

    /* The page joins the limits with a dash, unreadable next to a minus sign */
    float t_min, t_max;
    land_minmax(wd, &t_min, &t_max);
    float range = LV_MAX(t_max - t_min, 1.0f);
    for (int k = 1; k <= 2; k++) {
        float lo = t_min + 0.25f * (float)k * range;
        float hi = lo + 0.25f * range;
        if (lo < 0.0f || hi < 0.0f) {
            char buf[64];
            snprintf(buf, sizeof(buf), "%.0f TO %.0f\xc2\xb0", lo, hi);
            lv_label_set_text(met_band_lbl[k], buf);
        }
    }
}

/** Panel with a border the page recolours. */
static lv_obj_t *network_box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *box = make_bg_rect(parent, x, y, w, h, MET_BOX);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(MET_EDGE), 0);
    lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 14, 0);
    return box;
}

static void build_network(void)
{
    lv_obj_set_style_bg_color(clock_root, lv_color_hex(MET_BG), 0);

    /* Name panel */
    met_panel = network_box(clock_root, 24, 24, 500, 336);
    met_time_row(land_area(clock_root, 52, 40, 470, 140), LV_FLEX_ALIGN_START,
                 163 - 40, 157 - 40);
    met_name = land_label(clock_root, &lv_font_hanken_black_48, MET_INK, 2, "",
                          52, 225, 0, LAND_L);
    lbl_date = land_label(clock_root, &lv_font_overpass_27, MET_DIM, 2, "---",
                          52, 261, 0, LAND_L);
    lbl_cond = land_label(clock_root, &lv_font_overpass_22, MET_GOLD, 0, "--",
                          52, 296, 444, LAND_L);
    land_two_lines(lbl_cond, 32 - lv_font_overpass_22.line_height);

    land_forecast_layer();

    /* Temperature line first, so the conditions line passes over it */
    for (int i = 0; i < FORECAST_BARS; i++) {
        met_segs[i] = make_bg_rect(forecast_row, nnl_edge[i], NNL_TEMP_Y - 7,
                                   nnl_edge[i + 1] - nnl_edge[i], 14, MET_TEAL);
    }
    met_tick_a = make_bg_rect(forecast_row, 24, NNL_TEMP_Y - 22, 14, 44, MET_TEAL);
    met_tick_b = make_bg_rect(forecast_row, 986, NNL_TEMP_Y - 22, 14, 44, MET_TEAL);

    met_cline[0] = make_bg_rect(forecast_row, NNL_COND_X - 7, 32, 14, 538, MET_BLUE);
    met_cline[1] = make_bg_rect(forecast_row, 574, 26, 44, 14, MET_BLUE);
    met_cline[2] = make_bg_rect(forecast_row, 574, 562, 44, 14, MET_BLUE);

    static const char *const caps[MET_CSTATIONS] = {
        "HIGH", "LOW", "HUM", "DEW", "WIND"
    };
    lv_obj_t **const vals[MET_CSTATIONS] = {
        &met_hi_val, &met_lo_val, &lbl_humid_val, &lbl_dew_val, &lbl_wind_val
    };
    for (int k = 0; k < MET_CSTATIONS; k++) {
        met_cdots[k] = make_station_dot(forecast_row, NNL_COND_X, 68 + 66 * k,
                                        13, 5, MET_BLUE);
        lv_obj_t *cell = land_area(forecast_row, 620, 45 + 66 * k, 178, 42);
        reg_dim_lbl(land_label(cell, &lv_font_overpass_22, MET_DIM, 0, caps[k],
                               0, 30, 0, LAND_L));
        *vals[k] = land_label(cell, &lv_font_overpass_27, MET_INK, 0, "--",
                              64, 30, 0, LAND_L);
    }

    for (int i = 0; i < FORECAST_BARS; i++) {
        met_dots[i] = make_station_dot(forecast_row, nnl_x[i], NNL_TEMP_Y, 13, 5,
                                       MET_TEAL);
        forecast_temp_lbls[i] = land_label(forecast_row, &lv_font_hanken_num_40,
                                           MET_INK, 0, "--", nnl_x[i], 410, 92,
                                           LAND_C);
        forecast_lbls[i] = land_label(forecast_row, &lv_font_overpass_27, MET_DIM,
                                      0, "--", nnl_x[i], 520, 92, LAND_C);
    }

    /* Peak marks, placed by the hook */
    met_peak_ring = land_area(forecast_row, 0, 0, 43, 43);
    lv_obj_set_style_radius(met_peak_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(met_peak_ring, 5, 0);
    lv_obj_set_style_border_color(met_peak_ring, lv_color_hex(MET_INK), 0);
    lv_obj_set_style_border_opa(met_peak_ring, LV_OPA_COVER, 0);
    met_peak_core = make_bg_rect(forecast_row, 0, 0, 14, 14, MET_INK);
    lv_obj_set_style_radius(met_peak_core, LV_RADIUS_CIRCLE, 0);
    met_peak_lbl = make_label(forecast_row, &lv_font_overpass_22, MET_RED, 1,
                              "PEAK");
    make_now_marker(&lv_font_overpass_20, NNL_NOW_W, NNL_NOW_H);

    /* Legend. Chip order is the page's: four temperature colours, the
     * conditions line, then the four ranges. */
    met_legend = network_box(forecast_row, 800, 24, 200, 336);
    reg_ink_lbl(land_label(forecast_row, &lv_font_overpass_22, MET_INK, 0,
                           "TEMPERATURE", 818, 58, 0, LAND_L));
    reg_ink_lbl(land_label(forecast_row, &lv_font_overpass_22, MET_INK, 0,
                           "CONDITIONS", 818, 122, 0, LAND_L));
    static const ui_land_rect_t chips[9] = {
        { 818,  72,  38, 10 }, { 860,  72, 38, 10 },
        { 902,  72,  38, 10 }, { 944,  72, 38, 10 },
        { 818, 136, 164, 10 },
        { 818, 173,  16, 16 }, { 818, 223, 16, 16 },
        { 818, 273,  16, 16 }, { 818, 323, 16, 16 },
    };
    for (int i = 0; i < 9; i++) {
        met_chips[i] = make_bg_rect(forecast_row, chips[i].x, chips[i].y,
                                    chips[i].w, chips[i].h, MET_TEAL);
        lv_obj_set_style_radius(met_chips[i], 3, 0);
    }
    for (int k = 0; k < 4; k++) {
        met_band_lbl[k] = land_label(forecast_row, &lv_font_overpass_20, MET_DIM,
                                     0, "--", 844, 186 + 50 * k, 0, LAND_L);
    }

    clock_round_restyle = network_restyle;
}

/* ── Entry point ─────────────────────────────────────────────────────── */

void clock_landscape_build(uint8_t layout)
{
    lv_obj_set_style_pad_all(clock_root, 0, 0);
    lv_obj_set_layout(clock_root, LV_LAYOUT_NONE);

    static void (*const faces[7])(void) = {
        build_classic, build_console, build_broadside, build_evensong,
        build_blueprint, build_transit, build_network,
    };
    faces[layout < 7 ? layout : 0]();
}

#endif /* CONFIG_NINA_FAMILY_LANDSCAPE */
