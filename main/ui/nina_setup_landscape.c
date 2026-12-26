/**
 * @file nina_setup_landscape.c
 * @brief First-run screens on the landscape (1024x600) panel: "WiFi Setup
 *        Required" and "Ready to set up" (contract in nina_setup_internal.h).
 *
 * The first screen is built before any theme is applied, so every colour comes
 * from setup_colors_t and none from the theme.
 */

#include "nina_setup_internal.h"
#include "ui_landscape.h"

#include "ui_helpers.h"        /* UI_COLOR_NONE */
#include "ui_text_fit.h"

LV_FONT_DECLARE(lv_font_montserrat_64);

#define BOX_X       420
#define BOX_W       580
#define BOX_H       173
#define BOX_TEXT_X  449
#define BOX_TEXT_W  522

/* Largest first: the network name is the device name, up to 31 characters. */
static const lv_font_t *const VALUE_LADDER[] = {
    &lv_font_montserrat_48, &lv_font_montserrat_40,
    &lv_font_montserrat_32, &lv_font_montserrat_28,
    /* 24 keeps a 31 character name in capitals whole: this is the network a
     * new owner has to find. */
    &lv_font_montserrat_24,
};
#define VALUE_LADDER_N ((int)(sizeof(VALUE_LADDER) / sizeof(VALUE_LADDER[0])))

/* ui_land_text() in a plain colour. Not dimmed by the colour brightness
 * setting, like these screens on the other panels. */
static lv_obj_t *setup_text(lv_obj_t *parent, const char *text, const lv_font_t *font,
                            uint32_t color, int x, int baseline, int w, ui_land_align_t align)
{
    lv_obj_t *lbl = ui_land_text(parent, text, font, UI_COLOR_NONE, x, baseline, w, align);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    return lbl;
}

lv_obj_t *setup_landscape_build(lv_obj_t *parent, const char *ap_name, const setup_colors_t *c)
{
    lv_obj_t *root = ui_land_root(parent);

    /* Left column. The extra line space gives the mockup's 51 and 35 px pitch. */
    lv_obj_t *title = setup_text(root, "WiFi Setup Required", &lv_font_montserrat_44,
                                 c->title, 32, 81, 356, LAND_L);
    lv_obj_set_style_text_line_space(title, 2, 0);

    lv_obj_t *text = setup_text(root,
                                "Connect to this device's WiFi network and open the setup page in your browser.",
                                &lv_font_montserrat_26, c->secondary, 32, 187, 356, LAND_L);
    lv_obj_set_style_text_line_space(text, 6, 0);

    lv_obj_t *spinner = lv_spinner_create(root);
    lv_obj_set_pos(spinner, 32, 504);
    lv_obj_set_size(spinner, 56, 56);
    lv_spinner_set_anim_params(spinner, 1000, 270);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(c->accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(c->border), LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(spinner, 6, LV_PART_MAIN);

    setup_text(root, "Waiting for configuration...", &lv_font_montserrat_20,
               c->waiting, 106, 539, 0, LAND_L);

    /* Right column: what to join, the password, what to open. */
    const struct { int y, cap_baseline, val_baseline; const char *caption, *value; } rows[] = {
        {  24,  87, 147, "Network:",         ap_name },
        { 213, 276, 336, "Password:",        SETUP_AP_PASSWORD },
        { 403, 465, 525, "Open in browser:", SETUP_AP_URL },
    };
    for (int i = 0; i < (int)(sizeof(rows) / sizeof(rows[0])); i++) {
        lv_obj_t *box = ui_land_box(root, BOX_X, rows[i].y, BOX_W, BOX_H, 24);
        lv_obj_set_style_bg_color(box, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(c->border), 0);
        lv_obj_set_style_border_width(box, 1, 0);

        setup_text(root, rows[i].caption, &lv_font_montserrat_24, c->secondary,
                   BOX_TEXT_X, rows[i].cap_baseline, 0, LAND_L);

        lv_obj_t *val = setup_text(root, rows[i].value, VALUE_LADDER[0], c->value,
                                   BOX_TEXT_X, rows[i].val_baseline, BOX_TEXT_W, LAND_L);
        ui_fit_label(val, VALUE_LADDER, VALUE_LADDER_N, BOX_TEXT_W);
        /* Back on the baseline: the fit may have picked a smaller font. */
        ui_land_text_place(val, BOX_TEXT_X, rows[i].val_baseline, BOX_TEXT_W, LAND_L);
    }

    return root;
}

/* ui_land_button() with the hint's own colours in place of the theme's. */
static void hint_button(lv_obj_t *cont, const char *text, int x, lv_color_t bg, lv_opa_t bg_opa,
                        uint32_t border, int border_w, const setup_colors_t *c, lv_event_cb_t cb)
{
    lv_obj_t *btn = ui_land_button(cont, text, &lv_font_montserrat_26, x, 421, 320, 88, cb, NULL);
    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_bg_opa(btn, bg_opa, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(btn, border_w, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(border), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_40, LV_STATE_PRESSED);
    lv_obj_set_style_text_color(lv_obj_get_child(btn, 0), lv_color_hex(c->title), 0);
}

void setup_hint_landscape_fill(lv_obj_t *cont, const char *url, const char *hostname, const setup_colors_t *c,
                               lv_event_cb_t dismiss_cb, lv_event_cb_t never_cb, lv_obj_t **out_url)
{
    setup_text(cont, "Ready to set up", &lv_font_montserrat_44, c->title, 512, 131, 960, LAND_C);

    /* Fixed width, so a new address stays centred without placing it again. */
    *out_url = setup_text(cont, url, &lv_font_montserrat_64, c->value, 512, 230, 960, LAND_C);

    setup_text(cont, "Hostname", &lv_font_montserrat_22, c->waiting, 512, 287, 960, LAND_C);
    setup_text(cont, hostname, &lv_font_montserrat_40, c->title, 512, 331, 960, LAND_C);
    setup_text(cont, "Open the address in a browser on this network to configure the display",
               &lv_font_montserrat_26, c->waiting, 512, 390, 960, LAND_C);

    hint_button(cont, "Dismiss", 178, lv_color_hex(0x000000), LV_OPA_TRANSP,
                c->border, 1, c, dismiss_cb);
    hint_button(cont, "Don't show again", 526, ui_land_tint(c->accent, 32), LV_OPA_COVER,
                c->accent, 3, c, never_cb);
}
