/* Host test for main/image_layout_ls.h: where the picture of a 1024x600 image
 * page goes (composition and picture box) and the never-enlarge native fit. */
#include "image_layout_ls.h"
#include <stdio.h>

static int fails = 0;

static void check_pick(img_ls_kind_t kind, uint8_t layout, uint32_t lw, uint32_t lh,
                       bool native, img_ls_comp_t comp)
{
    static const image_rect_t boxes[] = {
        [IMG_LS_PANEL]  = { 424, 0, 600, 600 },
        [IMG_LS_STRIPS] = { 212, 0, 600, 600 },
        [IMG_LS_CHIPS]  = { 0, 0, 1024, 600 },
        [IMG_LS_SUN]    = { 224, 12, 576, 576 },
    };
    image_rect_t b = { -1, -1, -1, -1 };
    img_ls_comp_t got = image_ls_pick(kind, layout, lw, lh, native, &b);
    const image_rect_t *e = &boxes[comp];
    bool ok = got == comp && b.x == e->x && b.y == e->y && b.w == e->w && b.h == e->h;
    printf("pick kind=%d layout=%u %ux%u native=%d: comp=%d box=(%d,%d,%d,%d) %s\n",
           (int)kind, (unsigned)layout, (unsigned)lw, (unsigned)lh, (int)native,
           (int)got, b.x, b.y, b.w, b.h, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_fit(uint32_t lw, uint32_t lh, uint32_t n16, uint32_t ow, uint32_t oh,
                      uint32_t dx, uint32_t dy)
{
    image_fit_t f = { 0 };
    bool ok = image_ls_fit(lw, lh, IMG_LS_W, IMG_LS_H, true, &f) &&
              f.n16 == n16 && f.out_w == ow && f.out_h == oh &&
              f.dst_x == dx && f.dst_y == dy &&
              f.block_x == 0 && f.block_y == 0 && f.block_w == lw && f.block_h == lh;
    printf("native fit %ux%u: n16=%u out=%ux%u at (%u,%u) %s\n",
           (unsigned)lw, (unsigned)lh, (unsigned)f.n16, (unsigned)f.out_w,
           (unsigned)f.out_h, (unsigned)f.dst_x, (unsigned)f.dst_y, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

int main(void)
{
    check_pick(IMG_LS_KIND_PANEL, 0, 600, 600, false, IMG_LS_PANEL);
    check_pick(IMG_LS_KIND_PANEL, 1, 600, 600, false, IMG_LS_STRIPS);
    check_pick(IMG_LS_KIND_PANEL, 0, 500, 500, false, IMG_LS_PANEL);
    check_pick(IMG_LS_KIND_PANEL, 0, 900, 540, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PANEL, 1, 900, 540, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PANEL, 0, 560, 280, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PANEL, 0, 540, 900, false, IMG_LS_PANEL);
    check_pick(IMG_LS_KIND_PANEL, 7, 600, 600, false, IMG_LS_STRIPS);
    check_pick(IMG_LS_KIND_SUN, 0, 1024, 1024, false, IMG_LS_SUN);
    check_pick(IMG_LS_KIND_SUN, 1, 1024, 1024, false, IMG_LS_STRIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 1024, 576, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 1024, 1024, false, IMG_LS_STRIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 1024, 768, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 600, 550, true, IMG_LS_STRIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 1024, 600, false, IMG_LS_CHIPS);
    check_pick(IMG_LS_KIND_PLAIN, 0, 0, 0, false, IMG_LS_STRIPS);

    check_fit(600, 550, 16, 600, 550, 212, 25);
    check_fit(600, 392, 16, 600, 392, 212, 104);
    check_fit(600, 571, 16, 600, 571, 212, 14);
    check_fit(1280, 600, 12, 960, 450, 32, 75);

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
