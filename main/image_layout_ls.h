/**
 * @file image_layout_ls.h
 * @brief Where the picture of an image page goes on the landscape panel: the
 *        composition, the picture box and the never-enlarge fit.
 *
 * IMG_LS_W and IMG_LS_H describe the one landscape layout. They are layout
 * constants, not the panel size: buffers are sized with screen_w() and
 * screen_h().
 *
 * Header-only, integer-only, no ESP or LVGL includes: host-tested by
 * test/host/test_image_layout_ls.c.
 */
#ifndef IMAGE_LAYOUT_LS_H
#define IMAGE_LAYOUT_LS_H

#include "image_fit.h"

typedef enum { IMG_LS_PANEL, IMG_LS_STRIPS, IMG_LS_CHIPS, IMG_LS_SUN } img_ls_comp_t;
/* PANEL is GOES and Moon, PLAIN is Custom, Radar and Cloud Cover. */
typedef enum { IMG_LS_KIND_PLAIN, IMG_LS_KIND_PANEL, IMG_LS_KIND_SUN } img_ls_kind_t;
typedef struct { int16_t x, y, w, h; } image_rect_t;

#define IMG_LS_W 1024
#define IMG_LS_H 600
#define IMG_LS_STRIP_MAX_W 664   /* widest picture that leaves two 180 px side strips */

/* native = never enlarge: 1:1 when the source fits the box, else contain. */
static inline bool image_ls_fit(uint32_t lw, uint32_t lh, uint32_t box_w, uint32_t box_h,
                                bool native, image_fit_t *out)
{
    if (!image_fit_pick_contain(lw, lh, box_w, box_h, out)) return false;
    if (native && lw <= box_w && lh <= box_h) {
        out->n16   = 16u;
        out->out_w = lw;
        out->out_h = lh;
        out->dst_x = (box_w - lw) / 2u;
        out->dst_y = (box_h - lh) / 2u;
    }
    return true;
}

/* Composition and picture box for one rendered picture of lw x lh. layout is
 * the page's own layout setting (0 = text beside or around the picture); any
 * other value means side strips. */
static inline img_ls_comp_t image_ls_pick(img_ls_kind_t kind, uint8_t layout,
                                          uint32_t lw, uint32_t lh, bool native,
                                          image_rect_t *box)
{
    static const image_rect_t boxes[] = {
        [IMG_LS_PANEL]  = { 424, 0, 600, 600 },
        [IMG_LS_STRIPS] = { 212, 0, 600, 600 },
        [IMG_LS_CHIPS]  = { 0, 0, IMG_LS_W, IMG_LS_H },
        [IMG_LS_SUN]    = { 224, 12, 576, 576 },
    };

    if (lw == 0 || lh == 0) {
        lw = 600u;
        lh = 600u;
    }

    image_fit_t f = { 0 };
    image_ls_fit(lw, lh, IMG_LS_W, IMG_LS_H, native, &f);

    img_ls_comp_t comp = IMG_LS_STRIPS;
    if (f.out_w > IMG_LS_STRIP_MAX_W) {
        comp = IMG_LS_CHIPS;
    } else if (layout == 0 && kind == IMG_LS_KIND_SUN) {
        comp = IMG_LS_SUN;
    } else if (layout == 0 && kind == IMG_LS_KIND_PANEL) {
        comp = IMG_LS_PANEL;
    }
    *box = boxes[comp];
    return comp;
}

#endif /* IMAGE_LAYOUT_LS_H */
