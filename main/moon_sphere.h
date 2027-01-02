#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "moon_ephemeris.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Decode/prepare the texture into PSRAM once. Returns false on failure. */
bool moon_sphere_init(void);
/* Free the decoded PSRAM texture (~1 MB) and reset init state; the next render
 * re-decodes lazily. Call on Image Display page leave. Safe if never inited.
 * NOT safe against a concurrent render: call it only from the task that runs the
 * moon renders — the Moon page poller in image_page_poll.c — with no render
 * in flight. */
void moon_sphere_deinit(void);
/* Render a textured, sub-solar-lit sphere for `st` into a freshly malloc'd
 * RGB565 PSRAM buffer of size w*h*2 (caller frees). Returns NULL on failure. */
uint16_t *moon_sphere_render(int w, int h, const moon_state_t *st,
                             int nb_sectors, int nb_stacks, uint8_t bg_style);

typedef enum { MOON_LIGHT_TRUE_PHASE = 0, MOON_LIGHT_EXPLORE = 1, MOON_LIGHT_SURFACE_LOCKED = 2 } moon_light_mode_t;

/* Render with an additional user rotation (drag-to-rotate) on top of the sky
 * orientation in `st`. yaw_deg rotates the disc about the screen-vertical axis,
 * pitch_deg about the screen-horizontal axis. light_mode selects true sub-solar
 * phase (sun fixed in the sky, features rotate under it) or a fully-lit "explore"
 * view. With yaw=0,pitch=0,light_mode=TRUE_PHASE this is identical to
 * moon_sphere_render(). Returns an RGB565 PSRAM buffer (caller frees) or NULL. */
uint16_t *moon_sphere_render_ex(int w, int h, const moon_state_t *st,
                                int nb_sectors, int nb_stacks, uint8_t bg_style,
                                float yaw_deg, float pitch_deg,
                                moon_light_mode_t light_mode);

/* Same as moon_sphere_render_ex() but renders into CALLER-PROVIDED color + z
 * buffers (no per-frame heap alloc/free). Both must be w*h uint16 and 128-byte
 * aligned (PPA / cache line). Returns color_buf on success or NULL on bad args.
 * Used by the drag-to-rotate loop with persistent scratch buffers.
 * explore_mix (0..1) crossfades the lighting of TRUE_PHASE / SURFACE_LOCKED
 * toward the fully-lit explore look (0 = the mode's own lighting, 1 = explore);
 * ignored for MOON_LIGHT_EXPLORE, which is always mix 1. */
/* Orthographic half-extent used by every render: the disc diameter is
 * min(w, h) / ortho, so 1.08 (the default) fills the canvas with an 8 percent
 * margin and a larger value leaves the starfield around a smaller disc. Set
 * from the task that renders (the Moon poller) before a render; it is read at
 * render time only. */
#define MOON_SPHERE_ORTHO_DEFAULT 1.08f
void moon_sphere_set_ortho(float ortho_r);

/* The sky (stars and glow) belongs to the panel, not to the picture of the Moon:
 * the picture covers the size x size square at (x, y) of a panel_w x panel_h sky,
 * and every render draws the matching part of it. Without this call the picture
 * is the whole sky. Same task rule as moon_sphere_set_ortho(). */
void moon_sphere_set_sky(int panel_w, int panel_h, int x, int y, int size);
/* Draw the whole panel's sky, without the Moon, into panel_w x panel_h RGB565
 * pixels. Only after moon_sphere_set_sky(). */
void moon_sphere_draw_sky(uint16_t *buf, uint8_t bg_style);

uint16_t *moon_sphere_render_into(int w, int h, const moon_state_t *st,
                                  int nb_sectors, int nb_stacks, uint8_t bg_style,
                                  float yaw_deg, float pitch_deg,
                                  moon_light_mode_t light_mode, float explore_mix,
                                  uint16_t *color_buf, uint16_t *zbuf);
#ifdef __cplusplus
}
#endif
