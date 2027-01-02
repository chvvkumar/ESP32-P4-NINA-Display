#pragma once
/* Can a text be drawn with a font that holds only a few characters?
 * No LVGL or ESP-IDF includes, so the host test can use it as is. */
#include <stdbool.h>
#include <string.h>

/* Character sets of lv_font_montserrat_num_84 and lv_font_montserrat_96. */
#define UI_NUM84_SUBSET " %+-.,:/0123456789"
#define UI_NUM96_SUBSET " %+-.,:/0123456789ACEKLRSY"

/* True when every byte of text occurs in subset. False for NULL or empty text.
 * A NULL subset means a full font: any non-empty text passes. */
static inline bool ui_text_in_subset(const char *text, const char *subset) {
    if (!text || !*text) return false;
    return !subset || strspn(text, subset) == strlen(text);
}
