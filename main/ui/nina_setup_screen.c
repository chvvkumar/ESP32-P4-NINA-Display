#include "nina_setup_screen.h"
#include "nina_setup_internal.h"
#include "app_config.h"
#include "screen_geom.h"
#include "ui_round.h"
#include "themes.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

/* Provided by nina_dashboard.c; returns the active theme or NULL before init. */
const theme_t *nina_dashboard_get_theme(void);

static const char *TAG = "setup_screen";

static lv_obj_t *s_setup_cont = NULL;
static volatile bool s_setup_mode = false;

bool is_setup_mode(void)
{
    return s_setup_mode;
}

void set_setup_mode(bool enabled)
{
    s_setup_mode = enabled;
}

void nina_setup_screen_create(lv_obj_t *parent)
{
    ESP_LOGI(TAG, "Creating setup screen");

    /* Under the Red Night theme, substitute red shades for the hardcoded
     * white/gray/blue colors so the wizard does not leak bright colors.
     * When the theme is not yet initialized (NULL) or is not Red Night,
     * keep the original colors exactly. */
    const theme_t *t = nina_dashboard_get_theme();
    bool red = (t && theme_is_red_night(t));

    const setup_colors_t col = {
        .title     = red ? t->text_color     : 0xFFFFFF,
        .secondary = red ? t->label_color    : 0xCCCCCC,
        .value     = red ? t->text_color     : 0x3b82f6,
        .waiting   = red ? t->label_color    : 0x555555,
        .border    = red ? t->bento_border   : 0x444444,
        .accent    = red ? t->progress_color : 0x3b82f6,
    };

    /* The network the user has to join is named after the device. */
    const app_config_t *cfg = app_config_get();
    const char *ap_name = (cfg && cfg->hostname[0] != '\0') ? cfg->hostname : "NINA-DISPLAY";

    /* Full-screen background */
    s_setup_cont = lv_obj_create(parent);
    lv_obj_remove_style_all(s_setup_cont);
    lv_obj_set_size(s_setup_cont, screen_w(), screen_h());
    lv_obj_set_style_bg_color(s_setup_cont, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_setup_cont, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_setup_cont, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_clear_flag(s_setup_cont, LV_OBJ_FLAG_SCROLLABLE);

#if CONFIG_NINA_FAMILY_LANDSCAPE
    setup_landscape_build(s_setup_cont, ap_name, &col);
#else
    /* 40 and 72 on square (both larger than ui_page_inset()'s 16), the safe
     * inset on round: 105 at 720, 118 at 800. Everything below is centred
     * text at lv_pct widths, so the pads are the whole change. */
    lv_obj_set_style_pad_all(s_setup_cont, LV_MAX(40, ui_page_inset()), 0);
    lv_obj_set_style_pad_top(s_setup_cont, LV_MAX(72, ui_page_inset()), 0);
    lv_obj_set_style_pad_row(s_setup_cont, 12, 0);
    lv_obj_set_flex_flow(s_setup_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_setup_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* Title */
    lv_obj_t *title = lv_label_create(s_setup_cont);
    lv_label_set_text(title, "WiFi Setup Required");
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(col.title), 0);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    /* Subtitle */
    lv_obj_t *subtitle = lv_label_create(s_setup_cont);
    lv_label_set_text(subtitle, "Connect to this device's WiFi network\nand open the setup page in your browser.");
    lv_obj_set_width(subtitle, lv_pct(90));
    lv_obj_set_style_text_font(subtitle, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(col.secondary), 0);
    lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, 0);

    /* First divider */
    lv_obj_t *div1 = lv_obj_create(s_setup_cont);
    lv_obj_remove_style_all(div1);
    lv_obj_set_size(div1, lv_pct(80), 1);
    lv_obj_set_style_bg_color(div1, lv_color_hex(col.border), 0);
    lv_obj_set_style_bg_opa(div1, LV_OPA_60, 0);

    /* Info rows */
    const char *labels[] = {"Network:", "Password:", "Open in browser:"};
    const char *values[] = {ap_name, SETUP_AP_PASSWORD, SETUP_AP_URL};

    for (int i = 0; i < 3; i++) {
        lv_obj_t *row = lv_obj_create(s_setup_cont);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, lv_pct(85));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, labels[i]);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(col.secondary), 0);

        lv_obj_t *val = lv_label_create(row);
        lv_label_set_text(val, values[i]);
        lv_obj_set_style_text_font(val, &lv_font_montserrat_32, 0);
        lv_obj_set_style_text_color(val, lv_color_hex(col.value), 0);
    }

    /* Second divider */
    lv_obj_t *div2 = lv_obj_create(s_setup_cont);
    lv_obj_remove_style_all(div2);
    lv_obj_set_size(div2, lv_pct(80), 1);
    lv_obj_set_style_bg_color(div2, lv_color_hex(col.border), 0);
    lv_obj_set_style_bg_opa(div2, LV_OPA_60, 0);

    /* Waiting text */
    lv_obj_t *waiting = lv_label_create(s_setup_cont);
    lv_label_set_text(waiting, "Waiting for configuration...");
    lv_obj_set_style_text_font(waiting, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(waiting, lv_color_hex(col.waiting), 0);
    lv_obj_set_style_text_align(waiting, LV_TEXT_ALIGN_CENTER, 0);

    /* Spinner. Its track is darker than the dividers. */
    uint32_t col_spin_track = red ? t->bento_border : 0x222222;
    lv_obj_t *spinner = lv_spinner_create(s_setup_cont);
    lv_obj_set_size(spinner, 56, 56);
    lv_spinner_set_anim_params(spinner, 1000, 270);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(col.accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(col_spin_track), LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(spinner, 4, LV_PART_MAIN);
#endif /* CONFIG_NINA_FAMILY_LANDSCAPE */

    ESP_LOGI(TAG, "Setup screen created");
}

void nina_setup_screen_destroy(void)
{
    if (s_setup_cont) {
        lv_obj_del(s_setup_cont);
        s_setup_cont = NULL;
        ESP_LOGI(TAG, "Setup screen destroyed");
    }
}
