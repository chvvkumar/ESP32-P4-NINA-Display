/* Host test for main/settings_table.c (X-macro-driven defaults/clamp for the
 * "simple" app_config_t fields). Style follows test/host/test_session_stats.c:
 * main() with numbered sections, CHECK macro, running failure counter.
 *
 * themes_get_count() is the only runtime count_expr used by the table
 * (theme_index row). It is not stubbed anywhere else in test/host, so a
 * minimal local stub is provided here (not linking the real ui/themes.c,
 * which pulls in LVGL).
 */
#include "../../main/app_config.h"
#include "../../main/settings_table.h"
#include "cJSON.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;

#define CHECK(cond, fmt, ...) \
    do { \
        int _ok = (cond); \
        printf("  %s: " fmt "\n", _ok ? "OK  " : "FAIL", ##__VA_ARGS__); \
        if (!_ok) fails++; \
    } while (0)

/* Minimal stand-in for main/ui/themes.c — only themes_get_count() is needed
 * by the table (theme_index's ENUM row). Matches the real theme count
 * (9 built-in dark themes) so the row's default/clamp bound is realistic,
 * but the exact number is not load-bearing for this test. */
int themes_get_count(void) { return 9; }

int main(void)
{
    /* ── 1. settings_defaults_apply() is idempotent under settings_clamp_apply() ──
     * A freshly-defaulted config must already be "clean": running the clamp
     * pass over it must report no fix and must not change any migrated
     * field. This is the core defaults/clamp consistency guarantee. */
    printf("1. defaults -> clamp is a no-op\n");
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);

        app_config_t before = cfg;
        bool fixed = settings_clamp_apply(&cfg);

        CHECK(fixed == false, "settings_clamp_apply() reports no fix on fresh defaults");
        CHECK(memcmp(&before, &cfg, sizeof(cfg)) == 0,
              "settings_clamp_apply() did not mutate a freshly-defaulted config");
    }

    /* ── 2. Per-row out-of-range behavior, generated from the X-macro ──
     * For every INT/INT_RESET/FLT/FLT_RESET/ENUM row: push the field below
     * min and above max, then confirm settings_clamp_apply() lands on the
     * value the row's kind promises (nearest bound for a true clamp, `def`
     * for a reset). BOOL/STR rows are covered by sections 1/3 instead. */
    printf("2. per-row range enforcement\n");

#define ROW_BOOL(field, json_key, def)                        /* covered by section 1 */
#define ROW_STR(field, json_key, def)                          /* covered by section 3 */
#define ROW_STR_RESET(field, json_key, def)                    /* covered by section 3 */

/* Below-min is only meaningful/testable when min > 0: every INT/INT_RESET
 * row's field is an unsigned integer type (uint8/16/32_t) except theme_index
 * (handled by ROW_ENUM) — for a row with min == 0, (min - 1) would wrap
 * around to the type's max value instead of underflowing below 0, which
 * is not what "below-min" is supposed to exercise. Guarding on (min) > 0
 * skips that sub-check for the (many) upper-bound-only rows, matching the
 * fact that validate_config() never had a lower-bound check to replicate
 * for those fields in the first place. */
#define ROW_INT(field, json_key, def, min, max) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        __typeof__(cfg.field) _type_max = (__typeof__(cfg.field))~(__typeof__(cfg.field))0; \
        if ((min) > 0) { \
            cfg.field = (__typeof__(cfg.field))((min) - 1); \
            settings_clamp_apply(&cfg); \
            CHECK(cfg.field == (min), "%s: below-min clamps to min (%ld)", json_key, (long)(min)); \
        } \
        if ((unsigned long)(max) < (unsigned long)_type_max) { \
            cfg.field = (__typeof__(cfg.field))((max) + 1); \
            settings_clamp_apply(&cfg); \
            CHECK(cfg.field == (max), "%s: above-max clamps to max (%ld)", json_key, (long)(max)); \
        } \
    } while (0);

#define ROW_INT_RESET(field, json_key, def, min, max) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        __typeof__(cfg.field) _type_max = (__typeof__(cfg.field))~(__typeof__(cfg.field))0; \
        if ((min) > 0) { \
            cfg.field = (__typeof__(cfg.field))((min) - 1); \
            settings_clamp_apply(&cfg); \
            CHECK(cfg.field == (def), "%s: below-min resets to def (%ld)", json_key, (long)(def)); \
        } \
        if ((unsigned long)(max) < (unsigned long)_type_max) { \
            cfg.field = (__typeof__(cfg.field))((max) + 1); \
            settings_clamp_apply(&cfg); \
            CHECK(cfg.field == (def), "%s: above-max resets to def (%ld)", json_key, (long)(def)); \
        } \
    } while (0);

#define ROW_FLT(field, json_key, def, min, max) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        cfg.field = (min) - 1.0f; \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (float)(min), "%s: below-min clamps to min (%f)", json_key, (double)(min)); \
        cfg.field = (max) + 1.0f; \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (float)(max), "%s: above-max clamps to max (%f)", json_key, (double)(max)); \
    } while (0);

#define ROW_FLT_RESET(field, json_key, def, min, max) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        cfg.field = (min) - 1.0f; \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (float)(def), "%s: below-min resets to def (%f)", json_key, (double)(def)); \
        cfg.field = (max) + 1.0f; \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (float)(def), "%s: above-max resets to def (%f)", json_key, (double)(def)); \
    } while (0);

#define ROW_ENUM(field, json_key, def, count_expr) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        cfg.field = (__typeof__(cfg.field))(-1); \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (def), "%s: negative resets to def (%ld)", json_key, (long)(def)); \
        cfg.field = (__typeof__(cfg.field))(count_expr); \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field == (def), "%s: >= count resets to def (%ld)", json_key, (long)(def)); \
    } while (0);

    SETTINGS_TABLE(ROW_BOOL, ROW_INT, ROW_INT_RESET, ROW_FLT, ROW_FLT_RESET,
                   ROW_ENUM, ROW_STR, ROW_STR_RESET)

#undef ROW_BOOL
#undef ROW_INT
#undef ROW_INT_RESET
#undef ROW_FLT
#undef ROW_FLT_RESET
#undef ROW_ENUM
#undef ROW_STR
#undef ROW_STR_RESET

    /* ── 3. STR / STR_RESET rows: NUL-termination and empty-reset ── */
    printf("3. string rows: NUL-termination + empty-reset\n");

#define ROW2_BOOL(field, json_key, def)
#define ROW2_INT(field, json_key, def, min, max)
#define ROW2_INT_RESET(field, json_key, def, min, max)
#define ROW2_FLT(field, json_key, def, min, max)
#define ROW2_FLT_RESET(field, json_key, def, min, max)
#define ROW2_ENUM(field, json_key, def, count_expr)

#define ROW2_STR(field, json_key, def) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        memset(cfg.field, 'A', sizeof(cfg.field)); /* unterminated garbage */ \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field[sizeof(cfg.field) - 1] == '\0', "%s: force-NUL-terminated", json_key); \
    } while (0);

#define ROW2_STR_RESET(field, json_key, def) \
    do { \
        app_config_t cfg; \
        memset(&cfg, 0, sizeof(cfg)); \
        settings_defaults_apply(&cfg); \
        memset(cfg.field, 'A', sizeof(cfg.field)); /* unterminated garbage */ \
        settings_clamp_apply(&cfg); \
        CHECK(cfg.field[sizeof(cfg.field) - 1] == '\0', "%s: force-NUL-terminated", json_key); \
        cfg.field[0] = '\0'; /* now empty */ \
        settings_clamp_apply(&cfg); \
        CHECK(strcmp(cfg.field, (def)) == 0, "%s: empty string resets to def", json_key); \
    } while (0);

    SETTINGS_TABLE(ROW2_BOOL, ROW2_INT, ROW2_INT_RESET, ROW2_FLT, ROW2_FLT_RESET,
                   ROW2_ENUM, ROW2_STR, ROW2_STR_RESET)

#undef ROW2_BOOL
#undef ROW2_INT
#undef ROW2_INT_RESET
#undef ROW2_FLT
#undef ROW2_FLT_RESET
#undef ROW2_ENUM
#undef ROW2_STR
#undef ROW2_STR_RESET

    /* ── 4. settings_json_serialize() + settings_json_parse() round-trip ──
     * Perturb every row to a value that differs from its default (still
     * in-range, so the perturbation itself would survive settings_clamp_apply
     * unmodified), serialize that config to JSON, parse the JSON into a
     * SEPARATE defaults-initialized config, and confirm every SETTINGS_TABLE
     * field made it across unchanged. X-macro-generated so newly added rows
     * are covered automatically. */
    printf("4. serialize -> parse round-trip\n");
    {
        app_config_t src;
        memset(&src, 0, sizeof(src));
        settings_defaults_apply(&src);

#define PERTURB_BOOL(field, json_key, def) src.field = !(def);
#define PERTURB_INT(field, json_key, def, min, max) \
        src.field = (__typeof__(src.field))(((max) != (def)) ? (max) : (min));
#define PERTURB_INT_RESET(field, json_key, def, min, max) \
        src.field = (__typeof__(src.field))(((max) != (def)) ? (max) : (min));
#define PERTURB_FLT(field, json_key, def, min, max) \
        src.field = (((max) != (def)) ? (max) : (min));
#define PERTURB_FLT_RESET(field, json_key, def, min, max) \
        src.field = (((max) != (def)) ? (max) : (min));
#define PERTURB_ENUM(field, json_key, def, count_expr) \
        src.field = (__typeof__(src.field))((count_expr) - 1);
#define PERTURB_STR(field, json_key, def) \
        strncpy(src.field, "roundtrip", sizeof(src.field) - 1);
#define PERTURB_STR_RESET(field, json_key, def) \
        strncpy(src.field, "roundtrip", sizeof(src.field) - 1);

        SETTINGS_TABLE(PERTURB_BOOL, PERTURB_INT, PERTURB_INT_RESET, PERTURB_FLT, PERTURB_FLT_RESET,
                       PERTURB_ENUM, PERTURB_STR, PERTURB_STR_RESET)

#undef PERTURB_BOOL
#undef PERTURB_INT
#undef PERTURB_INT_RESET
#undef PERTURB_FLT
#undef PERTURB_FLT_RESET
#undef PERTURB_ENUM
#undef PERTURB_STR
#undef PERTURB_STR_RESET

        cJSON *root = cJSON_CreateObject();
        settings_json_serialize(&src, root);

        app_config_t dst;
        memset(&dst, 0, sizeof(dst));
        settings_defaults_apply(&dst);   /* dst starts at defaults: differs from src on every row */
        settings_json_parse(root, &dst);
        cJSON_Delete(root);

#define COMPARE_BOOL(field, json_key, def) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_INT(field, json_key, def, min, max) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_INT_RESET(field, json_key, def, min, max) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_FLT(field, json_key, def, min, max) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_FLT_RESET(field, json_key, def, min, max) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_ENUM(field, json_key, def, count_expr) \
        CHECK(dst.field == src.field, "%s: round-trips", json_key);
#define COMPARE_STR(field, json_key, def) \
        CHECK(strcmp(dst.field, src.field) == 0, "%s: round-trips", json_key);
#define COMPARE_STR_RESET(field, json_key, def) \
        CHECK(strcmp(dst.field, src.field) == 0, "%s: round-trips", json_key);

        SETTINGS_TABLE(COMPARE_BOOL, COMPARE_INT, COMPARE_INT_RESET, COMPARE_FLT, COMPARE_FLT_RESET,
                       COMPARE_ENUM, COMPARE_STR, COMPARE_STR_RESET)

#undef COMPARE_BOOL
#undef COMPARE_INT
#undef COMPARE_INT_RESET
#undef COMPARE_FLT
#undef COMPARE_FLT_RESET
#undef COMPARE_ENUM
#undef COMPARE_STR
#undef COMPARE_STR_RESET
    }

    /* ── 5. settings_json_parse(): out-of-range JSON values get clamped/reset ──
     * Spot-checks across kinds (per the task's own examples: brightness,
     * mqtt_port), not a full X-macro sweep — a few representative rows are
     * enough to prove settings_json_parse() actually invokes the same
     * CLAMP_* logic as settings_clamp_apply() (already exhaustively swept
     * in section 2 above) rather than skipping it. */
    printf("5. settings_json_parse(): out-of-range values clamped/reset\n");
    {
        /* brightness: INT_RESET, def 50, range 0..100. int field (32-bit) —
         * 9999 does not wrap on cast, so this exercises a genuine reset. */
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "brightness", 9999);
        settings_json_parse(root, &cfg);
        CHECK(cfg.brightness == 50, "brightness: 9999 resets to def (50) via JSON parse");
        cJSON_Delete(root);
    }
    {
        /* mqtt_port: INT_RESET, def 1883, range 1..65535 (the full uint16_t
         * domain except 0). A too-large JSON number just wraps back into
         * range on cast to uint16_t, so use 0 -- the one value that casts
         * to something below min(1) -- to trigger a genuine reset. */
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "mqtt_port", 0);
        settings_json_parse(root, &cfg);
        CHECK(cfg.mqtt_port == 1883, "mqtt_port: 0 resets to def (1883) via JSON parse");
        cJSON_Delete(root);
    }
    {
        /* weather_lat: FLT (true clamp, not reset), def 0.0, range -90..90. */
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "weather_lat", 200.0);
        settings_json_parse(root, &cfg);
        CHECK(cfg.weather_lat == 90.0f, "weather_lat: 200 clamps to max (90) via JSON parse");
        cJSON_Delete(root);
    }
    {
        /* theme_index: ENUM, def 0, count themes_get_count()=9 (stub above). */
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cfg.theme_index = 3;   /* pre-set to a non-default in-range value */
        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "theme_index", 99);
        settings_json_parse(root, &cfg);
        CHECK(cfg.theme_index == 0, "theme_index: 99 (>= count) resets to def (0) via JSON parse");
        cJSON_Delete(root);
    }

    /* ── 6. settings_json_parse(): missing keys leave fields untouched ── */
    printf("6. missing keys leave fields untouched\n");
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cfg.brightness = 77;                 /* sentinel: not the default, still in-range */
        strncpy(cfg.hostname, "sentinel-host", sizeof(cfg.hostname) - 1);
        cfg.mqtt_enabled = true;             /* sentinel: not the default (false) */

        cJSON *root = cJSON_CreateObject();   /* deliberately empty */
        settings_json_parse(root, &cfg);
        cJSON_Delete(root);

        CHECK(cfg.brightness == 77, "brightness: missing key leaves field untouched");
        CHECK(strcmp(cfg.hostname, "sentinel-host") == 0, "hostname: missing key leaves field untouched");
        CHECK(cfg.mqtt_enabled == true, "mqtt_enabled: missing key leaves field untouched");
    }

    /* ── 7. settings_json_parse(): wrong-type JSON values are ignored ── */
    printf("7. wrong-type values ignored (field left untouched)\n");
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cfg.brightness = 77;
        strncpy(cfg.hostname, "sentinel-host", sizeof(cfg.hostname) - 1);
        cfg.mqtt_enabled = false;   /* sentinel chosen to differ from the wrong-type value's content ("true"),
                                     * so a bug that coerced the string instead of ignoring it would be caught */

        cJSON *root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "brightness", "not_a_number");   /* wrong type for INT_RESET */
        cJSON_AddNumberToObject(root, "hostname", 12345);              /* wrong type for STR */
        cJSON_AddStringToObject(root, "mqtt_enabled", "true");         /* wrong type for BOOL (string, not JSON bool) */
        settings_json_parse(root, &cfg);
        cJSON_Delete(root);

        CHECK(cfg.brightness == 77, "brightness: wrong-type value ignored");
        CHECK(strcmp(cfg.hostname, "sentinel-host") == 0, "hostname: wrong-type value ignored");
        CHECK(cfg.mqtt_enabled == false, "mqtt_enabled: wrong-type value ignored");
    }

    /* ── 8. wifi_max_tx_dbm: INT_RESET row over a discrete-step field ──
     * Section 2's generated sweep already proves "21 -> def", but this field
     * is the one where clamp-vs-reset is a behavioral difference worth
     * pinning by name: a garbage byte must land on 0 (uncapped) and never on
     * the nearest bound (20 dBm — a silent throttle the user never chose).
     * Note 13 is in-range and therefore SURVIVES this layer: it is the
     * whitelist at the bottom of validate_config() in app_config.c that
     * resets it to 0, and app_config.c is not linked into this harness (it
     * needs NVS), so 13 is asserted here only as "untouched by the table". */
    printf("8. wifi_max_tx_dbm: legal steps survive, garbage resets to 0\n");
    {
        static const int legal[] = { 0, 8, 20 };
        for (size_t i = 0; i < sizeof(legal) / sizeof(legal[0]); i++) {
            app_config_t cfg;
            memset(&cfg, 0, sizeof(cfg));
            settings_defaults_apply(&cfg);
            cfg.wifi_max_tx_dbm = (uint8_t)legal[i];
            settings_clamp_apply(&cfg);
            CHECK(cfg.wifi_max_tx_dbm == legal[i],
                  "wifi_max_tx_dbm: %d survives the clamp pass", legal[i]);
        }
    }
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);

        cfg.wifi_max_tx_dbm = 255;
        settings_clamp_apply(&cfg);
        CHECK(cfg.wifi_max_tx_dbm == 0, "wifi_max_tx_dbm: 255 resets to 0 (uncapped), not to 20");

        cfg.wifi_max_tx_dbm = 13;
        settings_clamp_apply(&cfg);
        CHECK(cfg.wifi_max_tx_dbm == 13,
              "wifi_max_tx_dbm: in-range 13 survives the table (validate_config's whitelist kills it)");
    }

    /* ── 9. radar_crop: BOTH wire shapes accepted ────────────────────────────
     * The field is an INT row (uint8_t) so that a stored 2 from the retired
     * three-mode range clamps to 1 rather than resetting to 0. But the
     * previously shipped config_ui.html posted it as a JSON BOOL, and a browser
     * tab holding that cached page keeps doing so for the whole upgrade window.
     * Section 7 above pins "wrong type is ignored" as the rule for every other
     * row; this is the deliberate exception, so it gets pinned by name.
     *
     * Sentinels are chosen so "ignored" and "parsed" can never look alike: the
     * starting value is always the OPPOSITE of what the payload asks for. */
    printf("9. radar_crop: accepts a JSON number AND a JSON bool\n");
    {
        static const struct { int is_bool; int bool_val; int num_val; int want; const char *what; } cases[] = {
            { 1, 1, 0, 1, "bool true -> 1 (cached old page, crop ON)" },
            { 1, 0, 0, 0, "bool false -> 0 (cached old page, crop OFF)" },
            { 0, 0, 1, 1, "number 1 -> 1 (current page)" },
            { 0, 0, 0, 0, "number 0 -> 0 (current page)" },
            { 0, 0, 2, 1, "number 2 (retired fill mode) clamps to 1, never resets to 0" },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            app_config_t cfg;
            memset(&cfg, 0, sizeof(cfg));
            settings_defaults_apply(&cfg);
            cfg.radar_crop = (uint8_t)(cases[i].want ? 0 : 1);   /* opposite of the expected result */

            cJSON *root = cJSON_CreateObject();
            if (cases[i].is_bool) {
                cJSON_AddBoolToObject(root, "radar_crop", cases[i].bool_val);
            } else {
                cJSON_AddNumberToObject(root, "radar_crop", cases[i].num_val);
            }
            settings_json_parse(root, &cfg);
            cJSON_Delete(root);

            CHECK(cfg.radar_crop == (uint8_t)cases[i].want, "radar_crop: %s", cases[i].what);
        }

        /* Still NOT a free-for-all: a shape that is neither must leave the
         * stored value alone, exactly like every other row. */
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        cfg.radar_crop = 1;
        cJSON *root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "radar_crop", "1");
        settings_json_parse(root, &cfg);
        cJSON_Delete(root);
        CHECK(cfg.radar_crop == 1, "radar_crop: a string is still ignored (value untouched)");
    }

    /* ── 10. Guideline C2: an image page shows no text on a fresh config ──
     * Addendum 2026-08-28 section 2: the six image pages (GOES, Moon, Solar,
     * Custom, Radar, Clouds) start with their text hidden and a tap turns it
     * on, on BOTH panel families. These are the fresh-config defaults only;
     * a device that already stored a value keeps it, which is why the
     * migrations that copy a stored value were left alone. The migrations for
     * versions that never had the field take the new default through
     * clouds_set_defaults(). */
    printf("10. image page overlays default to hidden (guideline C2)\n");
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);

        CHECK(cfg.goes_show_overlay   == false, "goes_show_overlay defaults to hidden");
        CHECK(cfg.moon_show_overlay   == false, "moon_show_overlay defaults to hidden");
        CHECK(cfg.solar_show_overlay  == false, "solar_show_overlay defaults to hidden");
        CHECK(cfg.custom_show_overlay == false, "custom_show_overlay defaults to hidden");
        CHECK(cfg.radar_show_overlay  == false, "radar_show_overlay defaults to hidden");
        CHECK(cfg.clouds_show_overlay == false, "clouds_show_overlay defaults to hidden");
    }

    /* ── 11. Picture page layouts (config v85) ──
     * 0 = Layout A (default), 1 = Layout B, anything else falls back to
     * Layout A. The three bytes sit right after the last v84 field, so a v84
     * blob is an exact prefix of the v85 struct. */
    printf("11. picture page layouts\n");
    {
        app_config_t cfg;
        memset(&cfg, 0xFF, sizeof(cfg));
        settings_defaults_apply(&cfg);
        CHECK(APP_CONFIG_VERSION >= 85, "config version covers the layout fields");
        CHECK(cfg.goes_layout == 0 && cfg.moon_layout == 0 && cfg.solar_layout == 0,
              "all three layouts default to Layout A");

        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "goes_layout", 1);
        cJSON_AddNumberToObject(root, "moon_layout", 1);
        cJSON_AddNumberToObject(root, "solar_layout", 1);
        settings_json_parse(root, &cfg);
        cJSON_Delete(root);
        CHECK(cfg.goes_layout == 1 && cfg.moon_layout == 1 && cfg.solar_layout == 1,
              "Layout B is stored for all three");

        cfg.goes_layout = 2;
        cfg.moon_layout = 7;
        cfg.solar_layout = 255;
        CHECK(settings_clamp_apply(&cfg), "an unknown layout is reported as fixed");
        CHECK(cfg.goes_layout == 0 && cfg.moon_layout == 0 && cfg.solar_layout == 0,
              "an unknown layout falls back to Layout A");

        size_t last_v84 = offsetof(app_config_t, astro_lim_wind_fair);
        CHECK(offsetof(app_config_t, goes_layout)  == last_v84 + 1 &&
              offsetof(app_config_t, moon_layout)  == last_v84 + 2 &&
              offsetof(app_config_t, solar_layout) == last_v84 + 3,
              "layouts directly follow the last v84 field");
    }

    printf("11b. Horizon land shading\n");
    {
        app_config_t cfg;
        memset(&cfg, 0xFF, sizeof(cfg));
        settings_defaults_apply(&cfg);
        CHECK(cfg.sky_land_shade_pct == 100, "land shading defaults to solid");
        cfg.sky_land_shade_pct = 0;
        settings_clamp_apply(&cfg);
        CHECK(cfg.sky_land_shade_pct == 0, "0 (line only) is kept");
        cfg.sky_land_shade_pct = 200;
        CHECK(settings_clamp_apply(&cfg) && cfg.sky_land_shade_pct == 100,
              "land shading above 100 is clamped");
        CHECK(offsetof(app_config_t, sky_land_shade_pct) ==
                  offsetof(app_config_t, solar_layout) + 1,
              "land shading directly follows the last v85 field");
    }

    /* ── 12. ADS-B view 3 (Radar Scope with aircraft list) ──
     * Legal on every panel shape: a panel that cannot draw it shows the Radar
     * Scope and keeps the stored 3. */
    printf("12. flights_mode accepts 0 to 3\n");
    {
        app_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        settings_defaults_apply(&cfg);
        CHECK(cfg.flights_mode == 0, "flights_mode defaults to Sky Dome");
        cfg.flights_mode = 3;
        CHECK(!settings_clamp_apply(&cfg) && cfg.flights_mode == 3, "a stored 3 is kept");
        cfg.flights_mode = 4;
        CHECK(settings_clamp_apply(&cfg) && cfg.flights_mode == 0, "4 falls back to Sky Dome");
    }

    printf("\n%s: %d failure(s)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
