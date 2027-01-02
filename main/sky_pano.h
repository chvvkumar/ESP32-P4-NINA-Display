#pragma once

/**
 * @file sky_pano.h
 * @brief Panorama projection for the sky scene: azimuth and altitude mapped
 *        linearly, for the landscape Horizon page, which shows 205 degrees of
 *        azimuth (a pinhole camera cannot).
 *
 * Only sky DIRECTIONS use it. The telescope, its shadow, the grass, the beam,
 * the slew trail and the sweep arc keep the pinhole camera of
 * sky_scene_math.h, at pitch 0 and focal SKY_PANO_FOCAL with its principal
 * point on (cx, floor_y), so both share one horizon row. sky_pano_aim() joins
 * the two: it gives the tube direction whose beam ends on the drawn target.
 * sky_pano_pose() turns a finished mount pose to that direction.
 *
 * Header-only, C99, float only, no ESP-IDF or LVGL include. Host-tested by
 * test/host/test_sky_pano.c.
 */

#include "sky_scene_math.h"

#define SKY_PANO_PX_PER_DEG  5.0f
#define SKY_PANO_FOCAL       370.0f   /* pinhole focal length for the telescope */
#define SKY_PANO_FLOOR_Y     400.0f   /* level horizon row */
#define SKY_PANO_TOP_Y       52.0f    /* highest row a path may reach */

typedef struct {
    float cx, floor_y;   /* screen position of azimuth yaw_deg, altitude 0 */
    float yaw_deg;       /* azimuth at the view centre */
    float sx, sy;        /* px per degree of azimuth and of altitude */
} sky_pano_t;

/** Vertical px per degree for a path that reaches @p alt_max_deg: the full
 *  scale when it fits under SKY_PANO_TOP_Y, else what puts its top there. */
static inline float sky_pano_y_scale(float alt_max_deg)
{
    const float room = SKY_PANO_FLOOR_Y - SKY_PANO_TOP_Y;
    return (alt_max_deg * SKY_PANO_PX_PER_DEG <= room) ? SKY_PANO_PX_PER_DEG : room / alt_max_deg;
}

/** Screen position of a sky direction. Always defined; it may be off the panel. */
static inline void sky_pano_screen(const sky_pano_t *p, sky_v3_t dir, float *x, float *y)
{
    float alt = 0.0f, az = 0.0f;
    sky_vec_to_altaz(dir, &alt, &az);
    *x = p->cx + p->sx * sky_wrap180(az - p->yaw_deg);
    *y = p->floor_y - p->sy * alt;
}

/** True when a segment between columns @p xa and @p xb crosses the wrap line
 *  half a turn from the view centre: it must not be drawn. */
static inline bool sky_pano_wraps(const sky_pano_t *p, float xa, float xb)
{
    return fabsf(xa - xb) > 180.0f * p->sx;
}

/** World direction of the @p near_cam ray through the panorama pixel of
 *  @p dir. Always points forward of that camera. */
static inline sky_v3_t sky_pano_aim(const sky_pano_t *p, const sky_cam_t *near_cam, sky_v3_t dir)
{
    float x = 0.0f, y = 0.0f;
    sky_pano_screen(p, dir, &x, &y);
    const sky_v3_t r = sky_v3_scale(near_cam->right, (x - near_cam->px) / near_cam->focal_px);
    const sky_v3_t u = sky_v3_scale(near_cam->up, (near_cam->py - y) / near_cam->focal_px);
    return sky_v3_norm(sky_v3_add(near_cam->fwd, sky_v3_add(r, u)));
}

/** @p pose turned as one body, the shortest way, so that its tube ends on the
 *  panorama pixel of the tube's own direction. Make the pose from the true aim
 *  first: a pose made from the turned direction picks the wrong side of the
 *  pier, because the turned direction can lie below the pole while the true one
 *  lies above it. The polar axis stays where it is. */
static inline sky_pose_t sky_pano_pose(const sky_pano_t *p, const sky_cam_t *near_cam, sky_pose_t pose)
{
    const sky_v3_t to = sky_pano_aim(p, near_cam, pose.tube);
    const sky_v3_t axis = sky_v3_cross(pose.tube, to);
    const float c = 1.0f + sky_v3_dot(pose.tube, to);
    if (c > 1e-3f) {   /* else straight behind the viewer, off the panel: keep the axis */
        const sky_v3_t d1 = sky_v3_cross(axis, pose.decl);
        const sky_v3_t d2 = sky_v3_scale(sky_v3_cross(axis, d1), 1.0f / c);
        pose.decl = sky_v3_norm(sky_v3_add(pose.decl, sky_v3_add(d1, d2)));
        pose.weight = sky_v3_scale(pose.decl, -1.0f);
    }
    pose.tube = to;
    return pose;
}
