/**
 * @file nina_ota_prompt_landscape.c
 * @brief Firmware update screens on the landscape (1024x600) panel. Builders,
 *        the version block and the colours that differ from the other shapes;
 *        modes, texts and callbacks belong to nina_ota_prompt.c.
 */

#include "nina_ota_prompt_internal.h"

#include "app_config.h"
#include "lv_font_warning_128.h"
#include "nina_dashboard_internal.h"
#include "ui_landscape.h"

#include <stdio.h>

LV_FONT_DECLARE(lv_font_montserrat_96);

static char s_ver_new[32];
static char s_ver_cur[32];

/* Theme colour at the configured colour brightness. */
static uint32_t themed(uint32_t color)
{
    return app_config_apply_brightness(color, app_config_get()->color_brightness);
}

/* Full-panel layer for one mode. Its buttons take the taps, not the layer. */
static lv_obj_t *mode_layer(lv_obj_t *overlay, bool hidden)
{
    lv_obj_t *layer = ui_land_root(overlay);
    lv_obj_remove_flag(layer, LV_OBJ_FLAG_CLICKABLE);
    if (hidden) {
        lv_obj_add_flag(layer, LV_OBJ_FLAG_HIDDEN);
    }
    return layer;
}

/* Outline button. Colours come from the theme pass. */
static lv_obj_t *outline_button(lv_obj_t *parent, const char *text, const lv_font_t *font,
                                int x, int y, int w, lv_event_cb_t cb, lv_obj_t **label)
{
    lv_obj_t *btn = ui_land_button(parent, text, font, x, y, w, 88, cb, NULL);
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn, 1, 0);
    *label = lv_obj_get_child(btn, 0);
    return btn;
}

/* Extra space that makes the lines of @p font sit @p pitch pixels apart. */
static void set_line_pitch(lv_obj_t *lbl, const lv_font_t *font, int pitch)
{
    lv_obj_set_style_text_line_space(lbl, pitch - font->line_height, 0);
}

void nina_ota_prompt_landscape_create(lv_obj_t *overlay)
{
    const uint32_t text = UI_THEME_COLOR(text_color);
    const lv_font_t *f24 = &lv_font_montserrat_24;

    /* Update available */
    ota_info_cont = mode_layer(overlay, false);
    ota_lbl_title = ui_land_text(ota_info_cont, "Firmware Update Available", &lv_font_montserrat_40,
                                 text, 24, 65, 364, LAND_L);
    ota_lbl_version = ui_land_text(ota_info_cont, "", f24, text, 24, 229, 364, LAND_L);
    lv_label_set_recolor(ota_lbl_version, true);
    set_line_pitch(ota_lbl_version, f24, 33);
    ota_btn_update = outline_button(ota_info_cont, "Update Now", &lv_font_montserrat_28,
                                    24, 388, 364, ota_update_btn_cb, &ota_lbl_update_text);
    lv_obj_set_style_bg_opa(ota_btn_update, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_btn_update, 3, 0);
    ota_btn_skip = outline_button(ota_info_cont, "Skip", &lv_font_montserrat_28,
                                  24, 492, 364, ota_skip_btn_cb, &ota_lbl_skip_text);

    /* Download */
    ota_progress_cont = mode_layer(overlay, true);
    ota_lbl_dl_title = ui_land_text(ota_progress_cont, "Downloading Update", &lv_font_montserrat_40,
                                    text, 24, 65, 364, LAND_L);
    ota_ring_create(ota_progress_cont, 330);
    lv_obj_set_pos(ota_ring_progress, 41, 163);
    ota_lbl_percent = ui_land_text(ota_progress_cont, "0%", &lv_font_montserrat_96, text,
                                   206, 362, 290, LAND_C);
    ota_lbl_hint = ui_land_text(ota_progress_cont, "Do not power off", &lv_font_montserrat_26,
                                text, 206, 561, 364, LAND_C);

    /* Release notes, on screen in both modes above, so not inside either. Text
     * area 445, 45, 530 x 510: the padding does not count the 1 px border. */
    ota_notes_cont = ui_land_box(overlay, 416, 20, 588, 560, 24);
    lv_obj_add_flag(ota_notes_cont, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(ota_notes_cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ota_notes_cont, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_opa(ota_notes_cont, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ota_notes_cont, 1, 0);
    lv_obj_set_style_pad_hor(ota_notes_cont, 28, 0);
    lv_obj_set_style_pad_ver(ota_notes_cont, 24, 0);
    lv_obj_set_style_width(ota_notes_cont, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(ota_notes_cont, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(ota_notes_cont, 10, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_ver(ota_notes_cont, 24, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(ota_notes_cont, LV_OPA_COVER, LV_PART_SCROLLBAR);
    ota_lbl_notes = ui_label(ota_notes_cont, "", &lv_font_montserrat_22, text);
    lv_obj_set_width(ota_lbl_notes, LV_PCT(100));
    set_line_pitch(ota_lbl_notes, &lv_font_montserrat_22, 30);

    /* Failed, and plain status messages */
    ota_error_cont = mode_layer(overlay, true);
    ota_lbl_err_title = ui_land_text(ota_error_cont, "Update Failed", &lv_font_montserrat_48,
                                     text, 512, 218, 900, LAND_C);
    ota_lbl_error = ui_land_text(ota_error_cont, "", &lv_font_montserrat_30, text,
                                 512, 283, 900, LAND_C);
    ota_btn_dismiss = outline_button(ota_error_cont, "Dismiss", &lv_font_montserrat_26,
                                     352, 344, 320, ota_dismiss_btn_cb, &ota_lbl_dismiss_text);

    /* Manual update. The triangle fills its label, 128 x 102. */
    ota_manual_cont = mode_layer(overlay, true);
    ota_lbl_manual_icon = ui_label(ota_manual_cont, WARNING_GLYPH, &lv_font_warning_128,
                                   UI_COLOR_NONE);
    lv_obj_set_style_text_color(ota_lbl_manual_icon, lv_color_hex(0xFFB300), 0);
    lv_obj_set_pos(ota_lbl_manual_icon, 168 - 64, 174 - 51);
    ota_lbl_manual_title = ui_land_text(ota_manual_cont, "Manual Update Required",
                                        &lv_font_montserrat_40, text, 336, 69, 660, LAND_L);
    ota_lbl_manual_body = ui_label(ota_manual_cont, "", f24, text);
    lv_obj_set_pos(ota_lbl_manual_body, 336, 140);
    lv_obj_set_width(ota_lbl_manual_body, 660);
    set_line_pitch(ota_lbl_manual_body, f24, 30);   /* 14 lines, the most there can be, fit */
    ota_btn_manual_dismiss = outline_button(ota_manual_cont, "Dismiss", &lv_font_montserrat_26,
                                            28, 484, 280, ota_dismiss_btn_cb,
                                            &ota_lbl_manual_dismiss_text);
}

/* Current version, ">>" in the caption colour, new version. A long version
 * wraps once; five lines still end above the buttons. */
static void write_versions(void)
{
    char buf[96];
    snprintf(buf, sizeof(buf), "%s\n#%06x >>#\n%s", s_ver_cur,
             (unsigned)(themed(current_theme ? current_theme->label_color : 0x999999) & 0xFFFFFF),
             s_ver_new);
    lv_label_set_text(ota_lbl_version, buf);
}

void nina_ota_prompt_landscape_versions(const char *new_version, const char *current_version)
{
    snprintf(s_ver_new, sizeof(s_ver_new), "%s", new_version ? new_version : "");
    snprintf(s_ver_cur, sizeof(s_ver_cur), "%s", current_version ? current_version : "");
    write_versions();
    lv_obj_scroll_to_y(ota_notes_cont, 0, LV_ANIM_OFF);
}

void nina_ota_prompt_landscape_style(void)
{
    const uint32_t accent = themed(current_theme->progress_color);
    const lv_color_t text = lv_color_hex(themed(current_theme->text_color));
    const lv_color_t border = lv_color_hex(current_theme->bento_border);

    lv_obj_set_style_bg_color(ota_btn_update, ui_land_tint(accent, 32), 0);
    lv_obj_set_style_border_color(ota_btn_update, lv_color_hex(accent), 0);
    lv_obj_set_style_text_color(ota_lbl_update_text, text, 0);
    lv_obj_set_style_text_color(ota_lbl_skip_text, text, 0);
    lv_obj_set_style_text_color(ota_lbl_dismiss_text, text, 0);
    lv_obj_set_style_text_color(ota_lbl_manual_dismiss_text, text, 0);

    lv_obj_set_style_bg_color(ota_notes_cont, lv_color_hex(current_theme->bento_bg), 0);
    lv_obj_set_style_border_color(ota_notes_cont, border, 0);
    lv_obj_set_style_bg_color(ota_notes_cont, border, LV_PART_SCROLLBAR);
    lv_obj_set_style_arc_color(ota_ring_progress, border, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ota_ring_progress, LV_OPA_COVER, LV_PART_MAIN);

    write_versions();
}
