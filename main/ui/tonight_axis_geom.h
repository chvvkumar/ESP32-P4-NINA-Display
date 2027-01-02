#pragma once

/**
 * @file tonight_axis_geom.h
 * @brief Positions of the Tonight graph and Moon screens, one set per family.
 *
 * Design coordinates: 720 px square panel, or the whole 1024x600 landscape panel.
 */

#include "sdkconfig.h"

#if CONFIG_NINA_FAMILY_LANDSCAPE

/* Graph screens: 48 hourly points from X0 to X1. */
#define G_X0    76
#define G_X1    1000
#define G_YT    170
#define G_YB    508
#define G_DK_Y  130
#define G_DK_H  24
#define G_LY    516                 /* lane strip */
#define G_LH    24
#define G_AX_Y  548
#define G_AX_FONT F18               /* hour labels, graph and Moon */
#define G_LBL_X 68                  /* right edge of the left labels */
#define G_ZX        675             /* right edge of the band words */
#define G_ZX_SEEING 675

/* Name, headline and support line; the Back button from the top right. */
#define HEAD_NAME_Y 18
#define HEAD_LINE_Y 40
#define HEAD_SUB_Y  86
#define BACK_W  104
#define BACK_H  64
#define BACK_DX (-16)
#define BACK_DY 16

/* Moon screen. */
#define M_X0    72
#define M_X1    752
#define M_YH    440                 /* horizon */
#define M_KD    3.0f                /* px per degree */
#define M_YTOP  176
#define M_DK_Y  130
#define M_DK_H  26
#define M_BR_Y  190
#define M_AX_Y  552
#define M_GX    64

/* Moon tiles: a column right of the plot. */
#define MT_W    224
#define MT_H    136
#define MT_PAD  18
#define MT_LBL_Y 30
#define MT_VAL_Y 68                 /* top of a bold 28 value line */
#define MT_POS  { { 784, 130 }, { 784, 283 }, { 784, 436 } }

#else

/* sq_graph geometry: 48 hourly points from X0 to X1. */
#define G_X0    78
#define G_X1    690
#define G_YT    170
#define G_YB    590
#define G_DK_Y  126
#define G_DK_H  24
#define G_LY    598                 /* lane strip */
#define G_LH    22
#define G_AX_Y  630
#define G_AX_FONT F16               /* hour labels, graph and Moon */
#define G_LBL_X 70                  /* right edge of the left labels */
#define G_ZX        (G_X1 - 8)      /* right edge of the band words */
#define G_ZX_SEEING 330

/* Name, headline and support line; the classic graph screen's Back button. */
#define HEAD_NAME_Y 22
#define HEAD_LINE_Y 44
#define HEAD_SUB_Y  82
#define BACK_W  84
#define BACK_H  60
#define BACK_DX 0
#define BACK_DY 0

/* sq_moon geometry: the main screen's night axis from M_X0 to M_X1. */
#define M_X0    80
#define M_X1    690
#define M_YH    427                 /* horizon */
#define M_KD    (340.0f / 110.0f)   /* px per degree */
#define M_YTOP  180
#define M_DK_Y  140
#define M_DK_H  26
#define M_BR_Y  190
#define M_AX_Y  528
#define M_GX    72

/* Moon tiles: a row under the plot. */
#define MT_W    216
#define MT_H    84
#define MT_PAD  14
#define MT_LBL_Y 12
#define MT_VAL_Y 38                 /* top of a bold 28 value line */
#define MT_POS  { { 20, 576 }, { 252, 576 }, { 484, 576 } }

#endif

#define G_PX    ((float)(G_X1 - G_X0) / 47.0f)
#define G_TEXTS 40
#define HEAD_X  24
#define SHADE_OPA 115               /* the mockup's 0.45 night overlay */
#define BAND_OPA  115
