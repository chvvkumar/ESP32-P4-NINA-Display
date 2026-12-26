/* Host test for main/sky_pano.h -- the panorama projection of NINA layout 8
 * (Horizon) on the landscape panel: azimuth and altitude mapped linearly, the
 * wrap line half a turn from the view centre, and the tube direction whose
 * pinhole beam ends on the drawn target. Header-only, float only.
 *
 * The path cases walk sky_path_build() the way the scene does: a target that
 * never sets, passes close to the zenith, or belongs to a southern site.
 */
#include "sky_pano.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

static void check_near(const char *label, float got, float expect, float tol)
{
    const int ok = fabsf(got - expect) <= tol;   /* false for a NaN */
    checks++;
    printf("%-66s got=%-10ld expect=%-10ld %s\n", label, lroundf(got * 1000.0f),
           lroundf(expect * 1000.0f), ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_true(const char *label, int got)
{
    checks++;
    printf("%-66s %s\n", label, got ? "OK" : "FAIL");
    if (!got) fails++;
}

static sky_pano_t pano(float yaw, float alt_max)
{
    sky_pano_t p = { 512.0f, SKY_PANO_FLOOR_Y, yaw, SKY_PANO_PX_PER_DEG, sky_pano_y_scale(alt_max) };
    return p;
}

static sky_cam_t near_cam(float yaw)
{
    sky_frame_t fr;
    sky_cam_t cam;
    const sky_cam_pose_t pose = { yaw, 0.0f, SKY_PANO_FOCAL };
    memset(&fr, 0, sizeof fr);
    fr.px = 512.0f;
    fr.py = SKY_PANO_FLOOR_Y;
    sky_cam_setup(&cam, &pose, &fr);
    return cam;
}

static float px_x(const sky_pano_t *p, float alt, float az)
{
    float x = 0.0f, y = 0.0f;
    sky_pano_screen(p, sky_altaz_to_vec(alt, az), &x, &y);
    return x;
}

static float px_y(const sky_pano_t *p, float alt, float az)
{
    float x = 0.0f, y = 0.0f;
    sky_pano_screen(p, sky_altaz_to_vec(alt, az), &x, &y);
    return y;
}

static void test_map(void)
{
    const sky_pano_t p = pano(180.0f, 45.0f);
    check_near("az 180 alt 0: x", px_x(&p, 0.0f, 180.0f), 512.0f, 0.05f);
    check_near("az 180 alt 0: y", px_y(&p, 0.0f, 180.0f), 400.0f, 0.05f);
    check_near("az 90: x", px_x(&p, 0.0f, 90.0f), 62.0f, 0.05f);
    check_near("az 270: x", px_x(&p, 0.0f, 270.0f), 962.0f, 0.05f);
    check_near("az 120: x", px_x(&p, 0.0f, 120.0f), 212.0f, 0.05f);
    check_near("alt 42.14: y", px_y(&p, 42.14f, 180.0f), 189.3f, 0.05f);
    check_near("alt -10 is below the horizon row", px_y(&p, -10.0f, 180.0f), 450.0f, 0.05f);
    check_near("y_scale 45", sky_pano_y_scale(45.0f), 5.0f, 1e-6f);
    check_near("y_scale 69.6", sky_pano_y_scale(69.6f), 5.0f, 1e-3f);
    check_near("y_scale 87", sky_pano_y_scale(87.0f), 4.0f, 1e-4f);
    check_near("y_scale 90 puts the zenith on the top row", 400.0f - 90.0f * sky_pano_y_scale(90.0f),
               SKY_PANO_TOP_Y, 0.01f);
    check_near("y_scale below the horizon", sky_pano_y_scale(-20.0f), 5.0f, 1e-6f);
}

static void test_wrap(void)
{
    const sky_pano_t s = pano(180.0f, 45.0f), n = pano(0.0f, 45.0f);
    check_true("south view: az 359 and 1 wrap",
               sky_pano_wraps(&s, px_x(&s, 0.0f, 359.0f), px_x(&s, 0.0f, 1.0f)));
    check_true("south view: az 179 and 181 do not",
               !sky_pano_wraps(&s, px_x(&s, 0.0f, 179.0f), px_x(&s, 0.0f, 181.0f)));
    check_true("north view: az 359 and 1 do not",
               !sky_pano_wraps(&n, px_x(&n, 0.0f, 359.0f), px_x(&n, 0.0f, 1.0f)));
    check_true("north view: az 179 and 181 wrap",
               sky_pano_wraps(&n, px_x(&n, 0.0f, 179.0f), px_x(&n, 0.0f, 181.0f)));
    check_near("north view: az 359 is just left of the centre", px_x(&n, 0.0f, 359.0f), 507.0f, 0.05f);
    check_near("north view: az 0 and 360 are one column", px_x(&n, 0.0f, 360.0f), 512.0f, 0.05f);
    check_near("north view: east is on the right", px_x(&n, 0.0f, 90.0f), 962.0f, 0.05f);
    /* The wrap line lies off the panel on both sides, so no visible part is cut. */
    check_true("the wrap line is off the panel",
               512.0f - 180.0f * SKY_PANO_PX_PER_DEG < 0.0f &&
               512.0f + 180.0f * SKY_PANO_PX_PER_DEG > 1024.0f);
}

static void test_aim(void)
{
    static const float AZ[4] = { 100.0f, 152.6f, 180.0f, 250.0f };
    const sky_pano_t p = pano(180.0f, 45.0f);
    const sky_cam_t cam = near_cam(180.0f);
    float x = 0.0f, y = 0.0f;
    for (int i = 0; i < 4; i++) {
        const sky_v3_t dir = sky_altaz_to_vec(35.0f, AZ[i]);
        const sky_v3_t aim = sky_pano_aim(&p, &cam, dir);
        float ex = 0.0f, ey = 0.0f;
        sky_pano_screen(&p, dir, &ex, &ey);
        check_true("aim projects", sky_cam_screen(&cam, sky_cam_dir(&cam, aim), &x, &y));
        check_near("aim lands on the drawn target: x", x, ex, 0.1f);
        check_near("aim lands on the drawn target: y", y, ey, 0.1f);
        check_near("aim is a unit vector", sky_v3_len(aim), 1.0f, 1e-5f);
    }
    /* Behind the viewer and at the zenith the ray still leaves forward. */
    check_true("aim half a turn away points forward",
               sky_cam_dir(&cam, sky_pano_aim(&p, &cam, sky_altaz_to_vec(10.0f, 1.0f))).z > 0.1f);
    check_true("aim at the zenith points forward",
               sky_cam_dir(&cam, sky_pano_aim(&p, &cam, sky_v3(0.0f, 0.0f, 1.0f))).z > 0.1f);

    check_true("ground point projects",
               sky_cam_screen(&cam, sky_cam_point(&cam, sky_v3(0.0f, 0.0f, 0.0f)), &x, &y));
    check_near("ground point: x", x, 512.0f, 0.05f);
    check_near("ground point: y", y, 488.8f, 0.05f);
}

/* One target as the scene draws it: view yaw from its highest sample, vertical
 * scale from its transit altitude. Checks that the top stays on the frame,
 * that the peak is at the view centre, and that no kept piece of the path runs
 * against the sky: its two ends are never more apart than the true azimuth
 * step between them, and that a dropped piece was off the panel. Returns the
 * number of pieces dropped at the wrap line. A path whose lower transit lies
 * on that line starts and ends there, so rounding decides between 0 and 2. */
static int walk_path(const char *name, float lat, float dec, float want_yaw)
{
    char label[96];
    sky_path_t path;
    int8_t flat[SKY_HORIZON_N];
    memset(flat, 0, sizeof flat);
    sky_path_build(&path, dec, lat, 0.0f, flat, true);
    float transit = 0.0f, az = 0.0f;
    sky_vec_to_altaz(path.dir[36], &transit, &az);
    const float yaw = sky_cam_up_yaw(&path, dec, lat);
    const sky_pano_t p = pano(yaw, transit);

    snprintf(label, sizeof label, "%s: view yaw", name);
    check_near(label, sky_wrap180(yaw - want_yaw), 0.0f, 0.5f);

    int dropped = 0, bad = 0;
    float top = 1e9f, top_x = 0.0f, px = 0.0f, paz = 0.0f;
    for (int i = 0; i < SKY_PATH_N; i++) {
        float x = 0.0f, y = 0.0f, alt = 0.0f;
        sky_pano_screen(&p, path.dir[i], &x, &y);
        sky_vec_to_altaz(path.dir[i], &alt, &az);
        if (!isfinite(x) || !isfinite(y)) bad++;
        if (y < top) {
            top = y;
            top_x = x;
        }
        if (i > 0) {
            if (sky_pano_wraps(&p, px, x)) {
                dropped++;
                /* Nothing visible is lost: both ends are off the panel. */
                if ((px >= 0.0f && px <= 1024.0f) || (x >= 0.0f && x <= 1024.0f)) bad++;
            } else if (fabsf(x - px) > fabsf(sky_wrap180(az - paz)) * p.sx + 0.5f) {
                bad++;
            }
        }
        px = x;
        paz = az;
    }
    snprintf(label, sizeof label, "%s: no stray line", name);
    check_true(label, bad == 0);
    snprintf(label, sizeof label, "%s: top of the path stays on the frame", name);
    check_true(label, top >= SKY_PANO_TOP_Y - 0.05f);
    snprintf(label, sizeof label, "%s: highest point at the view centre", name);
    check_near(label, top_x, 512.0f, 2.5f);
    return dropped;
}

static void test_paths(void)
{
    check_true("ordinary southern target: the wrap line is handled",
               walk_path("dec -5 lat 41.9", 41.9f, -5.0f, 180.0f) <= 2);
    /* Never sets, stays on the pole's side: no wrap at all. */
    check_true("never sets, dec 70: nothing dropped",
               walk_path("dec 70 lat 41.9", 41.9f, 70.0f, 0.0f) == 0);
    /* Never sets and runs right round the sky: exactly one piece dropped. */
    check_true("never sets, right round the sky: the wrap line is handled",
               walk_path("dec 40 lat 60", 60.0f, 40.0f, 180.0f) <= 2);
    check_true("3 degrees south of the zenith",
               walk_path("dec 38.9 lat 41.9", 41.9f, 38.9f, 180.0f) <= 2);
    check_true("3 degrees north of the zenith",
               walk_path("dec 44.9 lat 41.9", 41.9f, 44.9f, 0.0f) == 0);
    check_true("southern site, never sets",
               walk_path("dec -70 lat -33.9", -33.9f, -70.0f, 180.0f) == 0);
    check_true("southern site, target in the north",
               walk_path("dec 10 lat -33.9", -33.9f, 10.0f, 0.0f) <= 2);
    check_true("southern site, 3 degrees from the zenith",
               walk_path("dec -30.9 lat -33.9", -33.9f, -30.9f, 0.0f) <= 2);
}

int main(void)
{
    test_map();
    test_wrap();
    test_aim();
    test_paths();
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
