/**
 * @file nina_layout_common_landscape.c
 * @brief Pieces every landscape NINA layout shares (see the header).
 */

#include "nina_layout_common_landscape.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "nina_land_math.h"
#include "nina_session_stats.h"
#include "sky_night_math.h"
#include "themes.h"
#include "time_parse.h"
#include "ui_helpers.h"
#include "ui_text_fit.h"
#include "ui_text_subset.h"

LV_FONT_DECLARE(lv_font_hanken_bold_32);

/* Material Symbols codepoints (UTF-8), the glyphs every NINA page uses. */
#define LAND_ICON_SAFE     "\xee\xa3\xa8"  /* U+E8E8 verified_user */
#define LAND_ICON_UNSAFE   "\xef\x80\x92"  /* U+F012 gpp_bad       */
#define LAND_ICON_UNKNOWN  "\xef\x80\x94"  /* U+F014 gpp_maybe     */

#define LAND_CAP_H         19
#define LAND_POWER_N       6

/* Limit values closer than this, in px between their lines, would touch. */
#define LAND_LIMIT_MIN_DY  14

/* ---- tones --------------------------------------------------------------- */

uint32_t nina_land_tone(nina_land_tone_t tone, int gb)
{
    const theme_t *t = current_theme;
    if (!t) return app_config_apply_brightness(0x808080, gb);

    const bool red = theme_is_red_night(t);
    uint32_t c = t->text_color;
    switch (tone) {
    case LAND_TONE_TEXT:     c = t->text_color; break;
    case LAND_TONE_LABEL:    c = t->label_color; break;
    case LAND_TONE_HEADER:   c = t->header_text_color; break;
    case LAND_TONE_TARGET:   c = t->target_name_color; break;
    case LAND_TONE_NAME:     c = red ? t->target_name_color : 0xffffff; break;
    case LAND_TONE_FILTER:   c = t->filter_text_color; break;
    case LAND_TONE_PROGRESS: c = t->progress_color; break;
    case LAND_TONE_RMS:      c = t->rms_color; break;
    case LAND_TONE_HFR:      c = t->hfr_color; break;
    case LAND_TONE_OK:       c = red ? t->hfr_color : 0x15803d; break;
    case LAND_TONE_WARN:     c = red ? t->text_color : 0xca8a04; break;
    case LAND_TONE_BAD:      c = red ? t->text_color : 0xb91c1c; break;
    case LAND_TONE_BORDER:   c = t->bento_border; break;
    case LAND_TONE_CARD:     c = t->bento_bg; break;
    case LAND_TONE_BG:       c = t->bg_main; break;
    }
    return app_config_apply_brightness(c, gb);
}

uint32_t nina_land_filter_tone(const char *filter, int inst, int gb)
{
    if (!filter || filter[0] == '\0' || strcmp(filter, "--") == 0) {
        return nina_land_tone(LAND_TONE_LABEL, gb);
    }
    if (theme_is_red_night(current_theme)) return nina_land_tone(LAND_TONE_TEXT, gb);
    return app_config_get_filter_color(filter, inst);   /* already dimmed */
}

uint32_t nina_land_mix(uint32_t rgb, float k, int gb)
{
    const uint32_t text = current_theme ? current_theme->text_color : 0x808080;
    return app_config_apply_brightness(sky_rgb_mix(text, rgb, k), gb);
}

/* ---- labels -------------------------------------------------------------- */

lv_obj_t *nina_land_area(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *a = lv_obj_create(parent);
    lv_obj_remove_style_all(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(a, x, y);
    lv_obj_set_size(a, w, h);
    return a;
}

lv_obj_t *nina_land_label(lv_obj_t *parent, const lv_font_t *font, const char *text,
                          int x, int y, int w, int h, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_color(l,
        lv_color_hex(nina_land_tone(LAND_TONE_TEXT, app_config_get()->color_brightness)), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_size(l, w, lv_font_get_line_height(font));
    lv_obj_set_pos(l, x, y + h / 2);
    lv_obj_set_style_translate_y(l, LV_PCT(-50), 0);
    return l;
}

lv_obj_t *nina_land_cap(lv_obj_t *parent, const char *text, int x, int y, int w,
                        lv_text_align_t align)
{
    lv_obj_t *l = nina_land_label(parent, &lv_font_montserrat_16, text, x, y, w,
                                  LAND_CAP_H, align);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    nina_land_set_color(l, nina_land_tone(LAND_TONE_LABEL, app_config_get()->color_brightness));
    return l;
}

void nina_land_set_color(lv_obj_t *obj, uint32_t rgb)
{
    if (!obj) return;
    const lv_color_t c = lv_color_hex(rgb);
    if (!lv_color_eq(lv_obj_get_style_text_color(obj, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(obj, c, 0);
    }
}

void nina_land_show(lv_obj_t *obj, bool show)
{
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == !show) return;
    if (show) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

bool nina_land_shown_box(lv_obj_t *obj, lv_area_t *out)
{
    if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    out->x1 = lv_obj_get_x(obj);
    out->y1 = lv_obj_get_y(obj);
    out->x2 = out->x1 + lv_obj_get_width(obj) - 1;
    out->y2 = out->y1 + lv_obj_get_height(obj) - 1;
    return true;
}

void nina_land_fit_wrapped(lv_obj_t *label, const lv_font_t *const *ladder, int n, int w, int h)
{
    if (!label || !ladder || n <= 0) return;

    const char *text = lv_label_get_text(label);
    const int32_t letter_space = lv_obj_get_style_text_letter_space(label, LV_PART_MAIN);
    const int32_t line_space = lv_obj_get_style_text_line_space(label, LV_PART_MAIN);
    const lv_font_t *pick = ladder[n - 1];
    for (int i = 0; i < n; i++) {
        lv_point_t size;
        lv_text_get_size(&size, text, ladder[i], letter_space, line_space, w, LV_TEXT_FLAG_NONE);
        if (size.y <= h) {
            pick = ladder[i];
            break;
        }
    }
    if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != pick) {
        lv_obj_set_style_text_font(label, pick, 0);
    }
    if (lv_obj_get_style_width(label, LV_PART_MAIN) != w
        || lv_obj_get_style_height(label, LV_PART_MAIN) != h) {
        lv_obj_set_size(label, w, h);
    }
}

/* ---- seconds ------------------------------------------------------------- */

/* Content-sized label inside the seconds row. */
static lv_obj_t *secs_label(lv_obj_t *row, const lv_font_t *font, const char *text)
{
    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, text);
    return l;
}

lv_obj_t *nina_land_secs_create(lv_obj_t *parent, ui_land_rect_t box, const lv_font_t *face,
                                int letter_space, int unit_gap, int pad_bottom,
                                lv_flex_align_t align, lv_obj_t **digits, lv_obj_t **unit)
{
    const lv_font_t *unit_face = &lv_font_hanken_bold_32;
    lv_obj_t *row = nina_land_area(parent, box.x, box.y, box.w, box.h);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, align, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, unit_gap, 0);
    lv_obj_set_style_pad_bottom(row, pad_bottom, 0);
    *digits = secs_label(row, face, "");
    lv_obj_set_style_text_letter_space(*digits, letter_space, 0);
    *unit = secs_label(row, unit_face, "s");
    lv_obj_set_style_translate_y(*unit, unit_face->base_line - face->base_line, 0);
    return row;
}

void nina_land_secs_text(lv_obj_t *digits, lv_obj_t *unit, lv_obj_t *words, const char *text)
{
    const bool run = ui_text_in_subset(text, "0123456789");
    if (run) ui_label_set_text(digits, text);
    nina_land_show(digits, run);
    nina_land_show(unit, run);
    nina_land_show(words, !run);
}

void nina_land_secs_write(lv_obj_t *digits, lv_obj_t *unit, lv_obj_t *words, int secs)
{
    char buf[16] = "";
    if (secs >= 0) snprintf(buf, sizeof(buf), "%d", secs > 9999 ? 9999 : secs);
    nina_land_secs_text(digits, unit, words, buf);
}

/* ---- trend graph --------------------------------------------------------- */

static void spark_limits_get(int inst, nina_land_metric_t m, threshold_config_t *t, float *fallback)
{
    if (m == LAND_METRIC_RMS) {
        app_config_get_rms_threshold_config(inst, t);
        *fallback = 1.0f;
    } else {
        app_config_get_hfr_threshold_config(inst, t);
        *fallback = 3.5f;
    }
}

static lv_obj_t *spark_line(lv_obj_t *chart)
{
    /* The object is 2 px high with its line through the middle. */
    static const lv_point_precise_t pts[2] = { { 0, 1 }, { LV_PCT(100), 1 } };
    lv_obj_t *line = lv_line_create(chart);
    lv_obj_remove_style_all(line);
    lv_line_set_points(line, pts, 2);
    lv_obj_set_size(line, LV_PCT(100), 2);
    lv_obj_set_style_line_width(line, 2, 0);
    lv_obj_set_style_line_dash_width(line, 6, 0);
    lv_obj_set_style_line_dash_gap(line, 6, 0);
    lv_obj_set_style_line_opa(line, LV_OPA_70, 0);
    lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN);   /* nina_land_spark_limits() places it */
    return line;
}

void nina_land_spark_create(nina_land_spark_t *sp, lv_obj_t *parent, int x, int y, int w, int h,
                            bool two_limits)
{
    if (!sp || !parent) return;
    memset(sp, 0, sizeof(*sp));
    const int gb = app_config_get()->color_brightness;

    lv_obj_t *c = lv_chart_create(parent);
    lv_obj_remove_style_all(c);
    /* Taps belong to the card or tap area under the graph. */
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_border_side(c, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb)), 0);
    lv_obj_set_style_line_width(c, 3, LV_PART_ITEMS);
    lv_obj_set_style_line_rounded(c, true, LV_PART_ITEMS);
    lv_obj_set_style_size(c, 0, 0, LV_PART_INDICATOR);   /* no points */

    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(c, 0, 0);
    lv_chart_set_update_mode(c, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_axis_range(c, LV_CHART_AXIS_PRIMARY_Y, 0, NINA_LAND_TREND_TOP);
    lv_chart_set_point_count(c, NINA_LAND_TREND_POINTS);

    sp->chart = c;
    sp->h = h;
    sp->ser = lv_chart_add_series(c, lv_color_hex(nina_land_tone(LAND_TONE_TEXT, gb)),
                                  LV_CHART_AXIS_PRIMARY_Y);
    if (sp->ser) lv_chart_set_all_values(c, sp->ser, LV_CHART_POINT_NONE);
    if (two_limits) sp->line_good = spark_line(c);
    sp->line_ok = spark_line(c);
}

void nina_land_spark_labels(nina_land_spark_t *sp, int w)
{
    if (!sp || !sp->chart) return;
    lv_obj_t *parent = lv_obj_get_parent(sp->chart);
    const int x = (int)lv_obj_get_style_x(sp->chart, LV_PART_MAIN)
                + (int)lv_obj_get_style_width(sp->chart, LV_PART_MAIN) + NINA_LAND_SPARK_GAP;
    if (sp->line_good) {
        sp->lbl_good = nina_land_label(parent, &lv_font_montserrat_16, "", x, 0, w, 0,
                                       LV_TEXT_ALIGN_LEFT);
    }
    sp->lbl_ok = nina_land_label(parent, &lv_font_montserrat_16, "", x, 0, w, 0,
                                 LV_TEXT_ALIGN_LEFT);
}

void nina_land_spark_seed(nina_land_spark_t *sp, int inst, nina_land_metric_t m)
{
    if (!sp || !sp->chart || !sp->ser) return;

    threshold_config_t t;
    float fallback;
    spark_limits_get(inst, m, &t, &fallback);

    float v[NINA_LAND_TREND_POINTS];
    const int n = nina_session_stats_copy_series(inst, m == LAND_METRIC_HFR, v,
                                                 NINA_LAND_TREND_POINTS);
    lv_chart_set_all_values(sp->chart, sp->ser, LV_CHART_POINT_NONE);
    for (int i = 0; i < n; i++) {
        lv_chart_set_next_value(sp->chart, sp->ser,
                                nina_land_trend_pct(v[i], t.ok_max, fallback));
    }
}

/* Move, tone and show one limit line. pct below 0 means no such limit. */
static void spark_line_set(lv_obj_t *line, int pct, int h, uint32_t rgb)
{
    if (!line) return;
    if (pct >= 0) {
        const int row = nina_land_trend_y(pct, h);
        const lv_color_t c = lv_color_hex(rgb);
        if (lv_obj_get_style_y(line, LV_PART_MAIN) != row) lv_obj_set_y(line, row);
        if (!lv_color_eq(lv_obj_get_style_line_color(line, LV_PART_MAIN), c)) {
            lv_obj_set_style_line_color(line, c, 0);
        }
    }
    nina_land_show(line, pct >= 0);
}

/* Write one limit value beside its line, in the line's tone. The label is
 * centred on its own y (nina_land_label()). */
static void spark_label_set(const nina_land_spark_t *sp, lv_obj_t *lbl, bool show, float limit,
                            int pct, uint32_t rgb)
{
    if (!lbl) return;
    if (show) {
        /* Two decimals like the readings, less a last zero: "0.5", "0.75". */
        char buf[48];
        snprintf(buf, sizeof(buf), "%.2f", (double)limit);
        const size_t n = strlen(buf);
        if (n > 0 && buf[n - 1] == '0') buf[n - 1] = '\0';
        ui_label_set_text(lbl, buf);
        nina_land_set_color(lbl, rgb);
        const int y = (int)lv_obj_get_style_y(sp->chart, LV_PART_MAIN)
                    + nina_land_trend_y(pct, sp->h) + 1;
        if (lv_obj_get_style_y(lbl, LV_PART_MAIN) != y) lv_obj_set_y(lbl, y);
    }
    nina_land_show(lbl, show);
}

void nina_land_spark_limits(nina_land_spark_t *sp, int inst, nina_land_metric_t m, int gb)
{
    if (!sp || !sp->chart) return;

    threshold_config_t t;
    float fallback;
    spark_limits_get(inst, m, &t, &fallback);

    /* The range is a multiple of the ok limit, so that line is always at 100. */
    const uint32_t ok_rgb = nina_land_tone(sp->line_good ? LAND_TONE_WARN : LAND_TONE_LABEL, gb);
    const uint32_t good_rgb = nina_land_tone(LAND_TONE_OK, gb);
    const int good_pct = nina_land_trend_pct(t.good_max, t.ok_max, fallback);
    spark_line_set(sp->line_ok, 100, sp->h, ok_rgb);
    spark_line_set(sp->line_good, good_pct, sp->h, good_rgb);

    /* The good value gives way where the line is missing or held at the top of
     * the graph, and where it would touch the ok value. */
    const int dy = nina_land_trend_y(good_pct, sp->h) - nina_land_trend_y(100, sp->h);
    const bool good_shown = good_pct >= 0 && good_pct < NINA_LAND_TREND_TOP
                            && LV_ABS(dy) >= LAND_LIMIT_MIN_DY;
    spark_label_set(sp, sp->lbl_ok, true, t.ok_max > 0.01f ? t.ok_max : fallback, 100, ok_rgb);
    spark_label_set(sp, sp->lbl_good, good_shown, t.good_max, good_pct, good_rgb);

    const lv_color_t base = lv_color_hex(nina_land_tone(LAND_TONE_BORDER, gb));
    if (!lv_color_eq(lv_obj_get_style_border_color(sp->chart, LV_PART_MAIN), base)) {
        lv_obj_set_style_border_color(sp->chart, base, 0);
    }
}

/* ---- reading writers ----------------------------------------------------- */

void nina_land_ident_write(lv_obj_t *lbl, const nina_client_t *d, int gb)
{
    if (!lbl || !d) return;
    char buf[132];
    if (d->telescope_name[0] != '\0' && d->camera_name[0] != '\0') {
        snprintf(buf, sizeof(buf), "%s | %s", d->telescope_name, d->camera_name);
    } else if (d->telescope_name[0] != '\0') {
        snprintf(buf, sizeof(buf), "%s", d->telescope_name);
    } else if (d->camera_name[0] != '\0') {
        snprintf(buf, sizeof(buf), "%s", d->camera_name);
    } else {
        snprintf(buf, sizeof(buf), "N.I.N.A.");
    }
    ui_label_set_text(lbl, buf);
    nina_land_set_color(lbl, nina_land_tone(d->connected ? LAND_TONE_OK : LAND_TONE_BAD, gb));
}

void nina_land_shield_write(lv_obj_t *lbl, const nina_client_t *d, int gb)
{
    if (!lbl || !d) return;
    const char *icon = LAND_ICON_UNKNOWN;
    nina_land_tone_t tone = LAND_TONE_LABEL;
    if (d->safety_connected) {
        icon = d->safety_is_safe ? LAND_ICON_SAFE : LAND_ICON_UNSAFE;
        tone = d->safety_is_safe ? LAND_TONE_OK : LAND_TONE_BAD;
    }
    ui_label_set_text(lbl, icon);
    nina_land_set_color(lbl, nina_land_tone(tone, gb));
}

void nina_land_rms_write(lv_obj_t *lbl, const nina_client_t *d, int inst, int gb, bool arcsec_mark)
{
    if (!lbl || !d) return;
    char buf[32] = "--";
    uint32_t c = nina_land_tone(LAND_TONE_LABEL, gb);
    if (d->guider.rms_total > 0.0f) {
        snprintf(buf, sizeof(buf), "%.2f%s", (double)d->guider.rms_total, arcsec_mark ? "\"" : "");
        /* app_config_get_rms_color() has the brightness applied already. */
        c = theme_is_red_night(current_theme) ? nina_land_tone(LAND_TONE_RMS, gb)
                                              : app_config_get_rms_color(d->guider.rms_total, inst);
    }
    ui_label_set_text(lbl, buf);
    nina_land_set_color(lbl, c);
}

void nina_land_hfr_write(lv_obj_t *lbl, const nina_client_t *d, int inst, int gb)
{
    if (!lbl || !d) return;
    char buf[32] = "--";
    uint32_t c = nina_land_tone(LAND_TONE_LABEL, gb);
    if (d->hfr > 0.0f) {
        snprintf(buf, sizeof(buf), "%.2f", (double)d->hfr);
        c = theme_is_red_night(current_theme) ? nina_land_tone(LAND_TONE_HFR, gb)
                                              : app_config_get_hfr_color(d->hfr, inst);
    }
    ui_label_set_text(lbl, buf);
    nina_land_set_color(lbl, c);
}

void nina_land_stars_write(lv_obj_t *lbl, const nina_client_t *d)
{
    if (!lbl || !d) return;
    char buf[16] = "--";
    if (d->stars >= 0) snprintf(buf, sizeof(buf), "%d", d->stars);
    ui_label_set_text(lbl, buf);
}

/* ---- texts --------------------------------------------------------------- */

void nina_land_flip_text(const nina_client_t *d, char *buf, size_t n)
{
    const char *mf = d->meridian_flip;
    int hh = 0, mm = 0;
    if (mf[0] == '\0' || strcmp(mf, "--") == 0) {
        snprintf(buf, n, "--");
    } else if (strcmp(mf, "FLIPPING") != 0 && sscanf(mf, "%d:%d", &hh, &mm) >= 2) {
        snprintf(buf, n, "%dh %02dm", hh, mm);
    } else {
        snprintf(buf, n, "%s", mf);
    }
}

void nina_land_done_text(const nina_client_t *d, char *buf, size_t n)
{
    if (d->exposure_total_count <= 0) {
        snprintf(buf, n, "--");
        return;
    }
    char dur[24];
    fmt_duration(dur, sizeof(dur), (int)((float)d->exposure_total_count * d->exposure_total),
                 FMT_DUR_HM_COMPACT);
    snprintf(buf, n, "%d / %s", d->exposure_total_count, dur);
}

void nina_land_limit_text(const nina_client_t *d, char *cap, size_t cap_n, char *val, size_t val_n)
{
    if (d->target_time_reason[0] != '\0') {
        snprintf(cap, cap_n, "%s%s", d->target_time_reason,
                 d->target_condition_count > 1 ? "+" : "");
        for (char *c = cap; *c; c++) {
            if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        }
    } else {
        snprintf(cap, cap_n, "TIME LIMIT");
    }
    snprintf(val, val_n, "%s",
             d->target_time_remaining[0] != '\0' ? d->target_time_remaining : "--");
}

static void power_title(nina_land_power_t *cell, const char *name, const char *fallback)
{
    snprintf(cell->title, sizeof(cell->title), "%s", name[0] != '\0' ? name : fallback);
}

int nina_land_power_fill(const nina_client_t *d, nina_land_power_t out[LAND_POWER_N])
{
    if (!d->power.switch_connected) return 0;

    power_title(&out[0], d->power.amps_name, "Amps");
    snprintf(out[0].value, sizeof(out[0].value), "%.2fA", (double)d->power.total_amps);
    power_title(&out[1], d->power.watts_name, "Watts");
    snprintf(out[1].value, sizeof(out[1].value), "%.1fW", (double)d->power.total_watts);

    int n = 2;
    for (int i = 0; i < d->power.pwm_count && n < LAND_POWER_N; i++, n++) {
        power_title(&out[n], d->power.pwm_names[i], "PWM");
        snprintf(out[n].value, sizeof(out[n].value), "%.0f%%", (double)d->power.pwm[i]);
    }
    return n;
}
