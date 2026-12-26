/* Host test for main/clouds_wms.h with a window that is wider than it is tall
 * (1024x600, the landscape panel), plus the square windows of 720 and 800 whose
 * URLs must not change. The window macros are pointed at two variables so one
 * executable covers every size. */
static int s_win_w = 1024;
static int s_win_h = 600;
#define CLOUDS_PX_W s_win_w
#define CLOUDS_PX_H s_win_h
#include "clouds_wms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;

static void check_int(const char *label, long got, long expect) {
    printf("%-64s got=%-12ld expect=%-12ld %s\n", label, got, expect,
           got == expect ? "OK" : "FAIL");
    if (got != expect) fails++;
}

static void check_bool(const char *label, bool got, bool expect) {
    check_int(label, got, expect);
}

static void check_near(const char *label, long got, long expect, long tol) {
    bool ok = labs(got - expect) <= tol;
    printf("%-64s got=%-12ld expect=%-12ld %s\n", label, got, expect, ok ? "OK" : "FAIL");
    if (!ok) fails++;
}

static void check_str(const char *label, const char *got, const char *expect) {
    int ok = strcmp(got, expect) == 0;
    printf("%-64s %s\n    got=%s\n", label, ok ? "OK" : "FAIL", got);
    if (!ok) fails++;
}

static const uint32_t stamp_ref = 1787025600u;

/* Value of the first "KEY=" in @p url, either letter case. */
static const char *url_value(const char *url, const char *upper, const char *lower) {
    const char *p = strstr(url, upper);
    if (p == NULL) p = strstr(url, lower);
    return (p != NULL) ? p + strlen(upper) : "";
}

/* Parse the box and size out of a URL and hold the GIBS rule: x pixels are never
 * coarser than y pixels, which would fetch a blocky picture. */
static void check_url(const char *what, const char *url, long b[4], long *w, long *h) {
    char lbl[128];
    b[0] = b[1] = b[2] = b[3] = 0;
    int n = sscanf(url_value(url, "&BBOX=", "&bbox="), "%ld,%ld,%ld,%ld", &b[0], &b[1], &b[2], &b[3]);
    *w = atol(url_value(url, "&WIDTH=", "&width="));
    *h = atol(url_value(url, "&HEIGHT=", "&height="));
    snprintf(lbl, sizeof(lbl), "%s: URL parsed", what);
    check_bool(lbl, n == 4 && *w > 0 && *h > 0, true);
    snprintf(lbl, sizeof(lbl), "%s: x pixels not coarser than y", what);
    check_bool(lbl, (int64_t)(b[2] - b[0]) * *h >= (int64_t)(b[3] - b[1]) * *w, true);
}

/* The panel column the location lands in once the parts are pasted together. */
static long split_loc_col(const clouds_split_t *sp, float lon) {
    float cx = radar_wms_merc_x(lon);
    for (int i = 0; i < sp->parts; i++) {
        float mpp = (sp->maxx[i] - sp->minx[i]) / (float)sp->px_w[i];
        if (cx >= sp->minx[i] - 1.0f && cx <= sp->maxx[i] + 1.0f) {
            return lroundf((float)sp->px_x[i] + (cx - sp->minx[i]) / mpp);
        }
    }
    return -1;
}

static void check_split(const char *what, float lat, float lon, uint8_t zoom, int parts,
                        int w0, int w1) {
    clouds_split_t sp;
    char lbl[128];
    char url[CLOUDS_URL_MAX];
    clouds_split(lat, lon, zoom, &sp);
    snprintf(lbl, sizeof(lbl), "%s: parts", what);
    check_int(lbl, sp.parts, parts);
    if (sp.parts != parts) return;
    if (parts == 2) {
        snprintf(lbl, sizeof(lbl), "%s: part 0 width", what);
        check_int(lbl, sp.px_w[0], w0);
        snprintf(lbl, sizeof(lbl), "%s: part 1 width", what);
        check_int(lbl, sp.px_w[1], w1);
        snprintf(lbl, sizeof(lbl), "%s: paste columns", what);
        check_bool(lbl, sp.px_x[0] == 0 && sp.px_x[1] == w0, true);
        snprintf(lbl, sizeof(lbl), "%s: location at column 512", what);
        check_near(lbl, split_loc_col(&sp, lon), 512, 1);
    }
    for (int i = 0; i < sp.parts; i++) {
        long b[4], w, h;
        snprintf(lbl, sizeof(lbl), "%s part %d", what, i);
        check_bool(lbl, clouds_frame_url_part(url, sizeof(url), lat, lon, zoom, 0, 0,
                                              stamp_ref, &sp, i), true);
        check_url(lbl, url, b, &w, &h);
        check_int("  part WIDTH", w, sp.px_w[i]);
        check_int("  part HEIGHT", h, 600);
    }
}

/* The strings the header produced for square windows before it took a width and
 * a height (captured 2026-12-25). */
#define GIBS_HEAD(layer) \
    "https://gibs.earthdata.nasa.gov/wms/epsg3857/best/wms.cgi?SERVICE=WMS&VERSION=1.3.0" \
    "&REQUEST=GetMap&LAYERS=" layer ",Reference_Features_15m&CRS=EPSG:3857"
#define GIBS_TAIL "&FORMAT=image/jpeg&TIME=2026-08-18T04:00:00Z"
#define EUMET_HEAD \
    "https://view.eumetsat.int/geoserver/ows?service=WMS&version=1.3.0&request=GetMap" \
    "&layers=mtg_fd:rgb_geocolour,backgrounds:ne_10m_coastline,backgrounds:ne_boundary_lines_land" \
    "&crs=EPSG:3857"
#define EUMET_TAIL "&format=image/jpeg&time=2026-08-18T04:00:00Z&bgcolor=0x000000"
#define EAST GIBS_HEAD("GOES-East_ABI_GeoColor")
#define HIMA GIBS_HEAD("Himawari_AHI_Band3_Red_Visible_1km")

static void check_square(int px, const char *missouri, const char *london,
                         const char *west, const char *east) {
    char url[CLOUDS_URL_MAX];
    clouds_split_t sp;
    s_win_w = px;
    s_win_h = px;
    check_bool("square: half width equals half height",
               clouds_half_m(7) == clouds_half_h_m(7), true);
    clouds_frame_url(url, sizeof(url), 39.8f, -98.6f, 7, 0, 0, stamp_ref);
    check_str("square: single request unchanged", url, missouri);
    clouds_frame_url(url, sizeof(url), 51.5f, -0.13f, 7, 0, 0, stamp_ref);
    check_str("square: EUMETView unchanged", url, london);
    clouds_split(-41.29f, 174.78f, 6, &sp);
    check_int("square: Wellington z6 splits", sp.parts, 2);
    clouds_frame_url_part(url, sizeof(url), -41.29f, 174.78f, 6, 0, 0, stamp_ref, &sp, 0);
    check_str("square: split part 0 unchanged", url, west);
    clouds_frame_url_part(url, sizeof(url), -41.29f, 174.78f, 6, 0, 0, stamp_ref, &sp, 1);
    check_str("square: split part 1 unchanged", url, east);
}

/* ---- 1024x600 frames for the 10x6 holes grid ---- */
#define FW 1024
#define FH 600
#define LIT_PX  0x5aacu
#define DARK_PX 0x0841u

static void fill_night(uint16_t *p) {
    for (int y = 0; y < FH; y++)
        for (int x = 0; x < FW; x++)
            p[y * FW + x] = ((((x >> 3) * 37 + (y >> 3) * 17) & 0xFF) < 115) ? LIT_PX : DARK_PX;
}

/* Cell (4, 1) of the 10x6 grid: x 410-511, y 100-199. @p k of every 5 blocks go dark. */
static void darken_cell41(uint16_t *p, int k) {
    for (int y = 100; y < 200; y++)
        for (int x = 410; x < 512; x++)
            if (((x >> 3) + (y >> 3)) % 5 < k) p[y * FW + x] = DARK_PX;
}

int main(void)
{
    long b[4], w, h;
    char url[CLOUDS_URL_MAX];

    /* one part, GIBS */
    check_split("Kansas z7", 39.8f, -98.6f, 7, 1, 1024, 0);
    check_bool("Kansas z7 URL",
               clouds_frame_url(url, sizeof(url), 39.8f, -98.6f, 7, 0, 0, stamp_ref), true);
    check_url("Kansas z7", url, b, &w, &h);
    check_near("Kansas z7 minx", b[0], -11602274, 3);
    check_near("Kansas z7 miny", b[1], 4470024, 3);
    check_near("Kansas z7 maxx", b[2], -10349930, 3);
    check_near("Kansas z7 maxy", b[3], 5203819, 3);
    check_bool("Kansas z7 size", strstr(url, "&WIDTH=1024&HEIGHT=600&") != NULL, true);

    /* EUMETView */
    check_bool("London z7 URL",
               clouds_frame_url(url, sizeof(url), 51.5f, -0.13f, 7, 0, 0, stamp_ref), true);
    check_url("London z7", url, b, &w, &h);
    check_bool("London z7 size", strstr(url, "&width=1024&height=600&") != NULL, true);
    check_near("London z7 x span", b[2] - b[0], 1252344, 3);
    check_near("London z7 y span", b[3] - b[1], 733795, 3);

    check_split("Wellington z5", -41.29f, 174.78f, 5, 2, 631, 393);
    check_split("Wellington z6", -41.29f, 174.78f, 6, 2, 750, 274);
    check_split("Wellington z7", -41.29f, 174.78f, 7, 2, 987, 37);
    check_split("Wellington z8", -41.29f, 174.78f, 8, 1, 1024, 0);
    check_split("179.5W z6", 0.0f, -179.5f, 6, 2, 489, 535);

    /* holes grid */
    uint16_t *ref = malloc(FW * FH * sizeof(uint16_t));
    uint16_t *f   = malloc(FW * FH * sizeof(uint16_t));
    if (ref == NULL || f == NULL) return 1;
    fill_night(ref);
    fill_night(f);
    check_bool("grid: identical frames",
               clouds_frame_holes_grid(f, ref, FW, FH, FW, 10, 6), false);
    for (int y = 100; y < 200; y++)
        for (int x = 410; x < 512; x++) f[y * FW + x] = 0;
    check_bool("grid: black cell (4,1)",
               clouds_frame_holes_grid(f, ref, FW, FH, FW, 10, 6), true);
    check_bool("grid: more than 60 cells is refused",
               clouds_frame_holes_grid(f, ref, FW, FH, FW, 11, 6), false);
    fill_night(f);
    darken_cell41(f, 3);
    check_bool("grid: cell 60 percent dark",
               clouds_frame_holes_grid(f, ref, FW, FH, FW, 10, 6), false);
    for (int y = 100; y < 200; y++)
        for (int x = 410; x < 512; x++) {
            f[y * FW + x] = 0;
            ref[y * FW + x] = 0;
        }
    check_bool("grid: cell black in both frames",
               clouds_frame_holes_grid(f, ref, FW, FH, FW, 10, 6), false);
    free(ref);
    free(f);

    /* square windows: byte for byte what they were */
    check_square(720,
        EAST "&BBOX=-11416378,4396644,-10535823,5277199&WIDTH=720&HEIGHT=720" GIBS_TAIL,
        EUMET_HEAD "&bbox=-454749,6269943,425806,7150498&width=720&height=720" EUMET_TAIL,
        HIMA "&BBOX=18574808,-5935766,20037508,-4174657&WIDTH=598&HEIGHT=720" GIBS_TAIL,
        HIMA "&BBOX=-20037508,-5935766,-19739097,-4174657&WIDTH=122&HEIGHT=720" GIBS_TAIL);
    check_square(800,
        EAST "&BBOX=-11465298,4347724,-10486904,5326118&WIDTH=800&HEIGHT=800" GIBS_TAIL,
        EUMET_HEAD "&bbox=-503669,6221023,474725,7199417&width=800&height=800" EUMET_TAIL,
        HIMA "&BBOX=18476969,-6033605,20037508,-4076817&WIDTH=638&HEIGHT=800" GIBS_TAIL,
        HIMA "&BBOX=-20037508,-6033605,-19641258,-4076817&WIDTH=162&HEIGHT=800" GIBS_TAIL);

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
