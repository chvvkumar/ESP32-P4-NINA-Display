/**
 * @file nina_info_camera.c
 * @brief Camera + Weather detail overlay content builder.
 *
 * Two-column layout with 4 cards: SENSOR, EXPOSURE, COOLING, SETTINGS.
 * Optional full-width WEATHER card shown when weather device is connected.
 */

#include "nina_info_internal.h"
#include <stdio.h>
#include <string.h>

/* ── Static label pointers ───────────────────────────────────────── */

/* Sensor card */
static lv_obj_t *lbl_sensor_name  = NULL;
static lv_obj_t *lbl_resolution   = NULL;
static lv_obj_t *lbl_pixel_size   = NULL;
static lv_obj_t *lbl_bit_depth    = NULL;
static lv_obj_t *lbl_sensor_type  = NULL;

/* Cooling card */
static lv_obj_t *lbl_temp         = NULL;
static lv_obj_t *lbl_target_temp  = NULL;
static lv_obj_t *lbl_cooler       = NULL;
static lv_obj_t *lbl_at_target    = NULL;
static lv_obj_t *lbl_dew_heater   = NULL;

/* Exposure card */
static lv_obj_t *lbl_cam_state    = NULL;
static lv_obj_t *lbl_download     = NULL;
static lv_obj_t *lbl_binning      = NULL;

/* Settings card */
static lv_obj_t *lbl_gain         = NULL;
static lv_obj_t *lbl_offset       = NULL;
static lv_obj_t *lbl_readout      = NULL;
static lv_obj_t *lbl_usb_limit    = NULL;

/* Weather card */
static lv_obj_t *card_weather_obj = NULL;
static lv_obj_t *lbl_w_temp       = NULL;
static lv_obj_t *lbl_w_humidity   = NULL;
static lv_obj_t *lbl_w_dewpt      = NULL;
static lv_obj_t *lbl_w_wind       = NULL;
static lv_obj_t *lbl_w_cloud      = NULL;
static lv_obj_t *lbl_w_sqm        = NULL;

#if !CONFIG_NINA_FAMILY_LANDSCAPE
/* ── Weather stat block helper ───────────────────────────────────── */

static lv_obj_t *make_weather_block(lv_obj_t *parent, const char *title,
                                     lv_obj_t **out_val) {

    lv_obj_t *block = lv_obj_create(parent);
    lv_obj_remove_style_all(block);
    lv_obj_set_flex_grow(block, 1);
    lv_obj_set_height(block, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(block, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *lbl_title = lv_label_create(block);
    lv_label_set_text(lbl_title, title);
    lv_obj_set_style_text_font(lbl_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_letter_space(lbl_title, 1, 0);
    ui_set_theme_text_color(lbl_title, UI_THEME_COLOR(label_color));

    lv_obj_t *lbl_val = ui_label(block, "--", &lv_font_montserrat_20, UI_THEME_COLOR(text_color));

    *out_val = lbl_val;
    return block;
}
#endif

/* ── Build content ───────────────────────────────────────────────── */

void build_camera_content(lv_obj_t *content) {
    /* Reset all pointers */
    lbl_sensor_name = lbl_resolution = lbl_pixel_size = lbl_bit_depth = NULL;
    lbl_sensor_type = lbl_temp = lbl_target_temp = lbl_cooler = NULL;
    lbl_at_target = lbl_dew_heater = lbl_cam_state = lbl_download = NULL;
    lbl_binning = lbl_gain = lbl_offset = lbl_readout = lbl_usb_limit = NULL;
    card_weather_obj = lbl_w_temp = lbl_w_humidity = lbl_w_dewpt = NULL;
    lbl_w_wind = lbl_w_cloud = lbl_w_sqm = NULL;

#if CONFIG_NINA_FAMILY_LANDSCAPE
    const lv_font_t *f22 = &lv_font_montserrat_22;
    info_land_frame(content);

    lv_obj_t *card = info_land_card(content, 0, 0, 356, INFO_LAND_MAIN_H, "SENSOR");
    lbl_sensor_name = info_land_kv(card, "Name", &lv_font_montserrat_20);
    lbl_resolution  = info_land_kv(card, "Resolution", f22);
    lbl_pixel_size  = info_land_kv(card, "Pixel Size", f22);
    lbl_bit_depth   = info_land_kv(card, "Bit Depth", f22);
    lbl_sensor_type = info_land_kv(card, "Sensor", f22);

    card = info_land_card(content, 370, 0, 262, INFO_LAND_MAIN_H, "COOLING");
    lbl_temp        = info_land_kv(card, "Temp", f22);
    lbl_target_temp = info_land_kv(card, "Target", f22);
    lbl_cooler      = info_land_kv(card, "Cooler", f22);
    lbl_at_target   = info_land_kv(card, "At Target", f22);
    lbl_dew_heater  = info_land_kv(card, "Dew Heater", f22);

    card = info_land_card(content, 646, 0, 346, 159, "EXPOSURE");
    lbl_cam_state = info_land_kv(card, "State", f22);
    lbl_download  = info_land_kv(card, "Download", f22);
    lbl_binning   = info_land_kv(card, "Binning", f22);

    card = info_land_card(content, 646, 173, 346, 199, "SETTINGS");
    lbl_gain      = info_land_kv(card, "Gain", f22);
    lbl_offset    = info_land_kv(card, "Offset", f22);
    lbl_readout   = info_land_kv(card, "Readout", f22);
    lbl_usb_limit = info_land_kv(card, "USB Limit", f22);

    /* Weather: hidden until the rig reports it. */
    card_weather_obj = info_land_foot(content, NULL);
    lv_obj_set_style_pad_hor(card_weather_obj, 10, 0);
    lv_obj_add_flag(card_weather_obj, LV_OBJ_FLAG_HIDDEN);
    lbl_w_temp     = info_land_cell(card_weather_obj, "TEMP", &lv_font_montserrat_30);
    lbl_w_humidity = info_land_cell(card_weather_obj, "HUMIDITY", &lv_font_montserrat_30);
    lbl_w_dewpt    = info_land_cell(card_weather_obj, "DEW PT", &lv_font_montserrat_30);
    lbl_w_wind     = info_land_cell(card_weather_obj, "WIND", &lv_font_montserrat_30);
    lbl_w_cloud    = info_land_cell(card_weather_obj, "CLOUD", &lv_font_montserrat_30);
    lbl_w_sqm      = info_land_cell(card_weather_obj, "SQM", &lv_font_montserrat_30);
#else
    /* Content uses column flow */
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(content, 10, 0);

    /* ── Two-column row ── */
    lv_obj_t *cols = lv_obj_create(content);
    lv_obj_remove_style_all(cols);
    lv_obj_set_width(cols, LV_PCT(100));
    lv_obj_set_flex_grow(cols, 1);
    lv_obj_set_flex_flow(cols, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(cols, 10, 0);
    lv_obj_clear_flag(cols, LV_OBJ_FLAG_SCROLLABLE);

    /* Left column */
    lv_obj_t *col_left = lv_obj_create(cols);
    lv_obj_remove_style_all(col_left);
    lv_obj_set_flex_grow(col_left, 1);
    lv_obj_set_height(col_left, LV_PCT(100));
    lv_obj_set_flex_flow(col_left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col_left, 10, 0);
    lv_obj_clear_flag(col_left, LV_OBJ_FLAG_SCROLLABLE);

    /* Right column */
    lv_obj_t *col_right = lv_obj_create(cols);
    lv_obj_remove_style_all(col_right);
    lv_obj_set_flex_grow(col_right, 1);
    lv_obj_set_height(col_right, LV_PCT(100));
    lv_obj_set_flex_flow(col_right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col_right, 10, 0);
    lv_obj_clear_flag(col_right, LV_OBJ_FLAG_SCROLLABLE);

    /* ── SENSOR card (left) ── */
    {
        lv_obj_t *card = ui_card(col_left, INFO_CARD_PAD, INFO_CARD_ROW_GAP);
        lv_obj_set_flex_grow(card, 1);
        ui_section_label(card, "SENSOR");
        lbl_sensor_name = ui_kv(card, "Name", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lv_label_set_long_mode(lbl_sensor_name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(lbl_sensor_name, 140);
        lbl_resolution = ui_kv(card, "Resolution", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_pixel_size = ui_kv(card, "Pixel Size", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_bit_depth = ui_kv(card, "Bit Depth", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_sensor_type = ui_kv(card, "Sensor", &lv_font_montserrat_20, &lv_font_montserrat_22);
    }

    /* ── EXPOSURE card (left) ── */
    {
        lv_obj_t *card = ui_card(col_left, INFO_CARD_PAD, INFO_CARD_ROW_GAP);
        lv_obj_set_flex_grow(card, 1);
        ui_section_label(card, "EXPOSURE");
        lbl_cam_state = ui_kv(card, "State", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_download = ui_kv(card, "Download", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_binning = ui_kv(card, "Binning", &lv_font_montserrat_20, &lv_font_montserrat_22);
    }

    /* ── COOLING card (right) ── */
    {
        lv_obj_t *card = ui_card(col_right, INFO_CARD_PAD, INFO_CARD_ROW_GAP);
        lv_obj_set_flex_grow(card, 1);
        ui_section_label(card, "COOLING");
        lbl_temp = ui_kv(card, "Temp", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_target_temp = ui_kv(card, "Target", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_cooler = ui_kv(card, "Cooler", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_at_target = ui_kv(card, "At Target", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_dew_heater = ui_kv(card, "Dew Heater", &lv_font_montserrat_20, &lv_font_montserrat_22);
    }

    /* ── SETTINGS card (right) ── */
    {
        lv_obj_t *card = ui_card(col_right, INFO_CARD_PAD, INFO_CARD_ROW_GAP);
        lv_obj_set_flex_grow(card, 1);
        ui_section_label(card, "SETTINGS");
        lbl_gain = ui_kv(card, "Gain", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_offset = ui_kv(card, "Offset", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_readout = ui_kv(card, "Readout", &lv_font_montserrat_20, &lv_font_montserrat_22);
        lbl_usb_limit = ui_kv(card, "USB Limit", &lv_font_montserrat_20, &lv_font_montserrat_22);
    }

    /* ── WEATHER card (full width, hidden by default) ── */
    {
        card_weather_obj = ui_card(content, INFO_CARD_PAD, INFO_CARD_ROW_GAP);
        lv_obj_set_width(card_weather_obj, LV_PCT(100));
        lv_obj_add_flag(card_weather_obj, LV_OBJ_FLAG_HIDDEN);
        ui_section_label(card_weather_obj, "WEATHER");

        /* Row 1: TEMP, HUMIDITY, DEW PT */
        lv_obj_t *w_row1 = lv_obj_create(card_weather_obj);
        lv_obj_remove_style_all(w_row1);
        lv_obj_set_width(w_row1, LV_PCT(100));
        lv_obj_set_height(w_row1, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(w_row1, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(w_row1, 8, 0);

        make_weather_block(w_row1, "TEMP",     &lbl_w_temp);
        make_weather_block(w_row1, "HUMIDITY", &lbl_w_humidity);
        make_weather_block(w_row1, "DEW PT",   &lbl_w_dewpt);

        /* Row 2: WIND, CLOUD, SQM */
        lv_obj_t *w_row2 = lv_obj_create(card_weather_obj);
        lv_obj_remove_style_all(w_row2);
        lv_obj_set_width(w_row2, LV_PCT(100));
        lv_obj_set_height(w_row2, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(w_row2, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(w_row2, 8, 0);

        make_weather_block(w_row2, "WIND",  &lbl_w_wind);
        make_weather_block(w_row2, "CLOUD", &lbl_w_cloud);
        make_weather_block(w_row2, "SQM",   &lbl_w_sqm);
    }
#endif
}

/* ── Populate data ───────────────────────────────────────────────── */

void populate_camera_data(const camera_detail_data_t *data) {
    char buf[64];
    int gb = app_config_get()->color_brightness;

    /* Sensor */
    if (lbl_sensor_name) lv_label_set_text(lbl_sensor_name, data->name);

    if (lbl_resolution) {
        snprintf(buf, sizeof(buf), "%d x %d", data->x_size, data->y_size);
        lv_label_set_text(lbl_resolution, buf);
    }

    if (lbl_pixel_size) {
        snprintf(buf, sizeof(buf), "%.2f um", (double)data->pixel_size);
        lv_label_set_text(lbl_pixel_size, buf);
    }

    if (lbl_bit_depth) {
        snprintf(buf, sizeof(buf), "%d", data->bit_depth);
        lv_label_set_text(lbl_bit_depth, buf);
    }

    if (lbl_sensor_type) lv_label_set_text(lbl_sensor_type, data->sensor_type);

    /* Cooling */
    if (lbl_temp) {
        snprintf(buf, sizeof(buf), "%.1f C", (double)data->temperature);
        lv_label_set_text(lbl_temp, buf);
    }

    if (lbl_target_temp) {
        snprintf(buf, sizeof(buf), "%.1f C", (double)data->target_temp);
        lv_label_set_text(lbl_target_temp, buf);
    }

    if (lbl_cooler) {
        snprintf(buf, sizeof(buf), "%s (%.0f%%)",
                 data->cooler_on ? "On" : "Off", (double)data->cooler_power);
        lv_label_set_text(lbl_cooler, buf);

        /* Colorize cooler power: green <50%, yellow 50-80%, red >80% */
        if (current_theme) {
            uint32_t color;
            if (data->cooler_power < 50.0f) color = 0x4ade80;       /* green */
            else if (data->cooler_power < 80.0f) color = 0xeab308;  /* yellow */
            else color = 0xef4444;                                    /* red */
            if (theme_is_red_night(current_theme)) color = current_theme->text_color;
            lv_obj_set_style_text_color(lbl_cooler,
                lv_color_hex(app_config_apply_brightness(color, gb)), 0);
        }
    }

    if (lbl_at_target) {
        lv_label_set_text(lbl_at_target, data->at_target ? "Yes" : "No");
        if (current_theme) {
            uint32_t color = data->at_target ? 0x4ade80 : current_theme->label_color;
            if (theme_is_red_night(current_theme)) color = current_theme->text_color;
            lv_obj_set_style_text_color(lbl_at_target,
                lv_color_hex(app_config_apply_brightness(color, gb)), 0);
        }
    }

    if (lbl_dew_heater) {
        lv_label_set_text(lbl_dew_heater, data->dew_heater_on ? "On" : "Off");
    }

    /* Exposure */
    if (lbl_cam_state) lv_label_set_text(lbl_cam_state, data->camera_state);

    if (lbl_download) {
        snprintf(buf, sizeof(buf), "%.1fs", (double)data->last_download_time);
        lv_label_set_text(lbl_download, buf);
    }

    if (lbl_binning) {
        snprintf(buf, sizeof(buf), "%dx%d", data->bin_x, data->bin_y);
        lv_label_set_text(lbl_binning, buf);
    }

    /* Settings */
    if (lbl_gain) {
        snprintf(buf, sizeof(buf), "%d (%d-%d)", data->gain, data->gain_min, data->gain_max);
        lv_label_set_text(lbl_gain, buf);
    }

    if (lbl_offset) {
        snprintf(buf, sizeof(buf), "%d", data->offset);
        lv_label_set_text(lbl_offset, buf);
    }

    if (lbl_readout) lv_label_set_text(lbl_readout, data->readout_mode);

    if (lbl_usb_limit) {
        snprintf(buf, sizeof(buf), "%d", data->usb_limit);
        lv_label_set_text(lbl_usb_limit, buf);
    }

    /* Weather */
    if (data->weather_connected && card_weather_obj) {
        lv_obj_clear_flag(card_weather_obj, LV_OBJ_FLAG_HIDDEN);

        if (lbl_w_temp) {
            snprintf(buf, sizeof(buf), "%.1f C", (double)data->weather_temp);
            lv_label_set_text(lbl_w_temp, buf);
        }
        if (lbl_w_humidity) {
            snprintf(buf, sizeof(buf), "%.0f%%", (double)data->humidity);
            lv_label_set_text(lbl_w_humidity, buf);
        }
        if (lbl_w_dewpt) {
            snprintf(buf, sizeof(buf), "%.1f C", (double)data->dew_point);
            lv_label_set_text(lbl_w_dewpt, buf);
        }
        if (lbl_w_wind) {
            snprintf(buf, sizeof(buf), "%.0f km/h", (double)data->wind_speed);
            lv_label_set_text(lbl_w_wind, buf);
        }
        if (lbl_w_cloud) {
            snprintf(buf, sizeof(buf), "%d%%", data->cloud_cover);
            lv_label_set_text(lbl_w_cloud, buf);
        }
        if (lbl_w_sqm) {
            lv_label_set_text(lbl_w_sqm, data->sky_quality);
        }
    } else if (card_weather_obj) {
        lv_obj_add_flag(card_weather_obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ── Theme update ────────────────────────────────────────────────── */

#if !CONFIG_NINA_FAMILY_LANDSCAPE
static void apply_theme_to_children(lv_obj_t *obj);

static void apply_theme_to_label_cam(lv_obj_t *obj) {
    if (!current_theme) return;
    int gb = app_config_get()->color_brightness;

    const lv_font_t *font = lv_obj_get_style_text_font(obj, 0);
    if (font == &lv_font_montserrat_16) {
        /* Section header */
        lv_obj_set_style_text_color(obj,
            lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    } else if (font == &lv_font_montserrat_20 || font == &lv_font_montserrat_14) {
        /* Key label or weather block title */
        lv_obj_set_style_text_color(obj,
            lv_color_hex(app_config_apply_brightness(current_theme->label_color, gb)), 0);
    } else {
        /* Value label */
        lv_obj_set_style_text_color(obj,
            lv_color_hex(app_config_apply_brightness(current_theme->text_color, gb)), 0);
    }
}

static void apply_theme_to_children(lv_obj_t *obj) {
    uint32_t cnt = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < cnt; i++) {
        lv_obj_t *child = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            apply_theme_to_label_cam(child);
        }
        apply_theme_to_children(child);
    }
}
#endif

void theme_camera_content(void) {
    if (!info_content || !current_theme) return;
#if CONFIG_NINA_FAMILY_LANDSCAPE
    info_land_apply_theme(info_content);
#else
    apply_theme_to_children(info_content);
#endif
}
