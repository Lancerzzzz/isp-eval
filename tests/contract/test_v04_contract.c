/*
 * W1 common contract test for the additive v0.4 target-referenced offline
 * module interface:
 *   color_to_gray, hsv, saturation, contrast_brightness, gamma,
 *   adaptive_gamma, color_transform, dehaze, temperature_compensation.
 * Verifies appended enums/tokens, preserved v0.1-v0.3 values/version/schema 1,
 * reuse of the existing reference kinds (no new manifest fields), manifest
 * acceptance with required target references, and optional evaluator symbol
 * compatibility. No module implementations are required.
 */
#include "isp_eval/isp_eval.h"

#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strcmp((actual), (expected)) != 0) {                                                     \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (actual),           \
                    (expected));                                                                     \
        }                                                                                            \
    } while (0)

enum ref_spec_kind {
    REF_SPEC_FULL_COLOR = 0,
    REF_SPEC_COLOR_CHART = 1,
    REF_SPEC_DARK_BRIGHT = 2
};

typedef struct module_expect {
    isp_eval_module module;
    const char *token;
    const char *primary_roi;
    const char *guard_roi;
    int ref_spec;
    int frame_count;
} module_expect;

static const module_expect g_v04_modules[] = {
    {ISP_EVAL_MODULE_COLOR_TO_GRAY, "color_to_gray", "color_bars", "gray_steps", REF_SPEC_FULL_COLOR, 1},
    {ISP_EVAL_MODULE_HSV, "hsv", "color_chart", "neutral_guard", REF_SPEC_COLOR_CHART, 1},
    {ISP_EVAL_MODULE_SATURATION, "saturation", "color_patches", "neutral_guard", REF_SPEC_COLOR_CHART, 1},
    {ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS, "contrast_brightness", "tone_steps", "detail_guard",
     REF_SPEC_FULL_COLOR, 1},
    {ISP_EVAL_MODULE_GAMMA, "gamma", "gray_ramp", "color_guard", REF_SPEC_FULL_COLOR, 1},
    {ISP_EVAL_MODULE_ADAPTIVE_GAMMA, "adaptive_gamma", "scene_target", "flicker_guard", REF_SPEC_DARK_BRIGHT, 2},
    {ISP_EVAL_MODULE_COLOR_TRANSFORM, "color_transform", "color_bars", "range_guard", REF_SPEC_FULL_COLOR, 1},
    {ISP_EVAL_MODULE_DEHAZE, "dehaze", "haze_region", "detail_guard", REF_SPEC_FULL_COLOR, 1},
    {ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION, "temperature_compensation", "scene_target", "color_guard",
     REF_SPEC_FULL_COLOR, 2},
};

typedef isp_eval_status (*eval_fn)(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *);

#if defined(ISP_EVAL_TEST_HAVE_COLOR_TO_GRAY)
static eval_fn g_fn_color_to_gray;
#endif
#if defined(ISP_EVAL_TEST_HAVE_HSV)
static eval_fn g_fn_hsv;
#endif
#if defined(ISP_EVAL_TEST_HAVE_SATURATION)
static eval_fn g_fn_saturation;
#endif
#if defined(ISP_EVAL_TEST_HAVE_CONTRAST_BRIGHTNESS)
static eval_fn g_fn_contrast_brightness;
#endif
#if defined(ISP_EVAL_TEST_HAVE_GAMMA)
static eval_fn g_fn_gamma;
#endif
#if defined(ISP_EVAL_TEST_HAVE_ADAPTIVE_GAMMA)
static eval_fn g_fn_adaptive_gamma;
#endif
#if defined(ISP_EVAL_TEST_HAVE_COLOR_TRANSFORM)
static eval_fn g_fn_color_transform;
#endif
#if defined(ISP_EVAL_TEST_HAVE_DEHAZE)
static eval_fn g_fn_dehaze;
#endif
#if defined(ISP_EVAL_TEST_HAVE_TEMPERATURE_COMPENSATION)
static eval_fn g_fn_temperature_compensation;
#endif

static void test_module_tokens(void)
{
    size_t i;
    isp_eval_module module;

    /* Frozen contract/schema and old enum values stay intact; current v0.4 product version is 0.4.0. */
    CHECK(ISP_EVAL_CONTRACT_VERSION == 1);
    CHECK_STR_EQ(ISP_EVAL_VERSION_STRING, "0.4.0");
    CHECK(ISP_EVAL_MODULE_UNKNOWN == 0);
    CHECK(ISP_EVAL_MODULE_3DNR == 1);
    CHECK(ISP_EVAL_MODULE_DEMOSAIC == 6);
    CHECK(ISP_EVAL_MODULE_LUMA_NR == 7);
    CHECK(ISP_EVAL_MODULE_DESPIKE == 11);
    CHECK(ISP_EVAL_MODULE_OBC == 12);
    CHECK(ISP_EVAL_MODULE_PFC == 16);
    CHECK(ISP_EVAL_MODULE_COLOR_TO_GRAY == 17);
    CHECK(ISP_EVAL_MODULE_HSV == 18);
    CHECK(ISP_EVAL_MODULE_SATURATION == 19);
    CHECK(ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS == 20);
    CHECK(ISP_EVAL_MODULE_GAMMA == 21);
    CHECK(ISP_EVAL_MODULE_ADAPTIVE_GAMMA == 22);
    CHECK(ISP_EVAL_MODULE_COLOR_TRANSFORM == 23);
    CHECK(ISP_EVAL_MODULE_DEHAZE == 24);
    CHECK(ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION == 25);
    CHECK_STR_EQ(isp_eval_module_name(ISP_EVAL_MODULE_UNKNOWN), "unknown");

    /* No new reference kinds or manifest fields were introduced. */
    CHECK(ISP_EVAL_REF_KIND_COUNT == 6);
    CHECK_STR_EQ(isp_eval_ref_kind_name(ISP_EVAL_REF_COLOR_CHART), "color_chart");
    CHECK_STR_EQ(isp_eval_ref_kind_name(ISP_EVAL_REF_FULL_COLOR), "full_color");
    CHECK_STR_EQ(isp_eval_ref_kind_name(ISP_EVAL_REF_DARK), "dark");
    CHECK_STR_EQ(isp_eval_ref_kind_name(ISP_EVAL_REF_BRIGHT), "bright");

    for (i = 0; i < sizeof(g_v04_modules) / sizeof(g_v04_modules[0]); ++i) {
        CHECK_STR_EQ(isp_eval_module_name(g_v04_modules[i].module), g_v04_modules[i].token);
        CHECK(isp_eval_module_from_name(g_v04_modules[i].token, &module) &&
              module == g_v04_modules[i].module);
    }

    CHECK(!isp_eval_module_from_name("COLOR_TO_GRAY", &module));
    CHECK(!isp_eval_module_from_name("True_Color", &module));
    CHECK(!isp_eval_module_from_name("dehaze ", &module));
    CHECK(!isp_eval_module_from_name("rgb2gray", &module));
    CHECK(!isp_eval_module_from_name("unknown", &module));
    CHECK(!isp_eval_module_from_name(NULL, &module));
    CHECK(!isp_eval_module_from_name("gamma", NULL));
}

static void test_optional_evaluator_symbols(void)
{
#if defined(ISP_EVAL_TEST_HAVE_COLOR_TO_GRAY)
    g_fn_color_to_gray = isp_eval_eval_color_to_gray;
    CHECK(g_fn_color_to_gray != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_HSV)
    g_fn_hsv = isp_eval_eval_hsv;
    CHECK(g_fn_hsv != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_SATURATION)
    g_fn_saturation = isp_eval_eval_saturation;
    CHECK(g_fn_saturation != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_CONTRAST_BRIGHTNESS)
    g_fn_contrast_brightness = isp_eval_eval_contrast_brightness;
    CHECK(g_fn_contrast_brightness != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_GAMMA)
    g_fn_gamma = isp_eval_eval_gamma;
    CHECK(g_fn_gamma != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_ADAPTIVE_GAMMA)
    g_fn_adaptive_gamma = isp_eval_eval_adaptive_gamma;
    CHECK(g_fn_adaptive_gamma != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_COLOR_TRANSFORM)
    g_fn_color_transform = isp_eval_eval_color_transform;
    CHECK(g_fn_color_transform != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_DEHAZE)
    g_fn_dehaze = isp_eval_eval_dehaze;
    CHECK(g_fn_dehaze != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_TEMPERATURE_COMPENSATION)
    g_fn_temperature_compensation = isp_eval_eval_temperature_compensation;
    CHECK(g_fn_temperature_compensation != NULL);
#endif
}

#if defined(ISP_EVAL_TEST_HAVE_IO)
static const char *ref_section(int ref_spec, const char *target_tag)
{
    static char buffer[1024];

    if (ref_spec == REF_SPEC_COLOR_CHART) {
        (void)snprintf(buffer, sizeof(buffer),
                       "\n[ref.color_chart]\n"
                       "valid = yes\n"
                       "path = ref_%s_chart.ppm\n"
                       "format = ppm\n"
                       "width = 4\n"
                       "height = 2\n"
                       "frames = 1\n"
                       "chart_cols = 2\n"
                       "chart_rows = 1\n"
                       "chart_inset = 0\n",
                       target_tag);
        return buffer;
    }
    if (ref_spec == REF_SPEC_DARK_BRIGHT) {
        (void)snprintf(buffer, sizeof(buffer),
                       "\n[ref.dark]\n"
                       "valid = yes\n"
                       "path = ref_%s_dark.ppm\n"
                       "format = ppm\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = 1\n"
                       "\n[ref.bright]\n"
                       "valid = yes\n"
                       "path = ref_%s_bright.ppm\n"
                       "format = ppm\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = 1\n",
                       target_tag, target_tag);
        return buffer;
    }
    (void)snprintf(buffer, sizeof(buffer),
                   "\n[ref.full_color]\n"
                   "valid = yes\n"
                   "path = ref_%s_target.ppm\n"
                   "format = ppm\n"
                   "width = 4\n"
                   "height = 4\n"
                   "frames = 1\n",
                   target_tag);
    return buffer;
}

static isp_eval_status load_manifest_for(const module_expect *e, isp_eval_manifest *out, isp_eval_error *err)
{
    const char *path = "v04_contract_tmp.ini";
    char text[4096];
    FILE *fp;
    int written;

    written = snprintf(text, sizeof(text),
                       "[manifest]\n"
                       "schema = 1\n"
                       "provenance = synthetic_selfcheck\n"
                       "case_id = v04_%s\n"
                       "\n[case]\n"
                       "module = %s\n"
                       "scene = v04_contract\n"
                       "source_id = contract-fixture\n"
                       "source_frames = frame 0\n"
                       "exposure_group = single\n"
                       "arm_a_config = module=off\n"
                       "arm_b_config = module=on\n"
                       "switch_confirmed = yes\n"
                       "start_frame = 0\n"
                       "frame_count = %u\n"
                       "warmup_frames = 0\n"
                       "\n[arm_a]\n"
                       "path = missing_off.nv12\n"
                       "format = nv12\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = %u\n"
                       "stride_y = 4\n"
                       "stride_uv = 4\n"
                       "range = limited\n"
                       "matrix = bt709\n"
                       "\n[arm_b]\n"
                       "path = missing_on.nv12\n"
                       "format = nv12\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = %u\n"
                       "stride_y = 4\n"
                       "stride_uv = 4\n"
                       "range = limited\n"
                       "matrix = bt709\n"
                       "\n[roi.%s]\n"
                       "x = 0\n"
                       "y = 0\n"
                       "width = 2\n"
                       "height = 2\n"
                       "role = primary\n"
                       "\n[roi.%s]\n"
                       "x = 2\n"
                       "y = 2\n"
                       "width = 2\n"
                       "height = 2\n"
                       "role = guard\n"
                       "%s",
                       e->token, e->token, (unsigned)e->frame_count, (unsigned)e->frame_count,
                       (unsigned)e->frame_count, e->primary_roi, e->guard_roi,
                       ref_section(e->ref_spec, e->token));
    CHECK(written > 0 && (size_t)written < sizeof(text));
    if (written <= 0 || (size_t)written >= sizeof(text)) {
        return ISP_EVAL_ERR_INTERNAL;
    }
    fp = fopen(path, "wb");
    CHECK(fp != NULL);
    if (fp == NULL) {
        return ISP_EVAL_ERR_IO;
    }
    CHECK(fwrite(text, 1, (size_t)written, fp) == (size_t)written);
    CHECK(fclose(fp) == 0);
    isp_eval_error_clear(err);
    {
        isp_eval_status status = isp_eval_manifest_load_file(path, out, err);
        (void)remove(path);
        return status;
    }
}

static void test_manifest_accepts_v04_modules(void)
{
    size_t i;

    for (i = 0; i < sizeof(g_v04_modules) / sizeof(g_v04_modules[0]); ++i) {
        const module_expect *e = &g_v04_modules[i];
        isp_eval_manifest manifest;
        isp_eval_error err;
        isp_eval_status status;

        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_for(e, &manifest, &err);
        CHECK(status == ISP_EVAL_OK);
        if (status != ISP_EVAL_OK) {
            fprintf(stderr, "manifest load failed for '%s': %s\n", e->token, err.message);
            continue;
        }
        CHECK(manifest.schema_version == 1);
        CHECK(manifest.module == e->module);
        CHECK(manifest.roi_count == 2);
        CHECK(strcmp(manifest.rois[0].name, e->primary_roi) == 0);
        CHECK(manifest.rois[0].role == ISP_EVAL_ROI_PRIMARY);
        CHECK(strcmp(manifest.rois[1].name, e->guard_roi) == 0);
        CHECK(manifest.rois[1].role == ISP_EVAL_ROI_GUARD);
        if (e->ref_spec == REF_SPEC_FULL_COLOR) {
            CHECK(manifest.refs[ISP_EVAL_REF_FULL_COLOR].present &&
                  manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid);
            CHECK(manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.format == ISP_EVAL_PIX_RGB24);
        } else if (e->ref_spec == REF_SPEC_COLOR_CHART) {
            CHECK(manifest.refs[ISP_EVAL_REF_COLOR_CHART].present &&
                  manifest.refs[ISP_EVAL_REF_COLOR_CHART].valid);
            CHECK(manifest.refs[ISP_EVAL_REF_COLOR_CHART].chart_cols == 2);
            CHECK(manifest.refs[ISP_EVAL_REF_COLOR_CHART].chart_rows == 1);
        } else {
            CHECK(manifest.refs[ISP_EVAL_REF_DARK].present && manifest.refs[ISP_EVAL_REF_DARK].valid);
            CHECK(manifest.refs[ISP_EVAL_REF_BRIGHT].present && manifest.refs[ISP_EVAL_REF_BRIGHT].valid);
        }
    }
    {
        isp_eval_manifest manifest;
        isp_eval_error err;
        isp_eval_status status;

        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_for(&g_v04_modules[0], &manifest, &err);
        CHECK(status == ISP_EVAL_OK);
        /* Old v0.3 module still parses unchanged with schema 1 manifest. */
        {
            const char *path = "v04_old_contract_tmp.ini";
            static const char *const old_text =
                "[manifest]\n"
                "schema = 1\n"
                "provenance = synthetic_selfcheck\n"
                "case_id = v04_old\n"
                "\n[case]\n"
                "module = 3dnr\n"
                "scene = old_contract\n"
                "source_id = contract-fixture\n"
                "source_frames = frames 0-1\n"
                "exposure_group = single\n"
                "arm_a_config = 3dnr=off\n"
                "arm_b_config = 3dnr=on\n"
                "switch_confirmed = yes\n"
                "start_frame = 0\n"
                "frame_count = 2\n"
                "warmup_frames = 0\n"
                "\n[arm_a]\n"
                "path = old_off.nv12\n"
                "format = nv12\n"
                "width = 4\n"
                "height = 4\n"
                "frames = 2\n"
                "stride_y = 4\n"
                "stride_uv = 4\n"
                "range = limited\n"
                "matrix = bt709\n"
                "\n[arm_b]\n"
                "path = old_on.nv12\n"
                "format = nv12\n"
                "width = 4\n"
                "height = 4\n"
                "frames = 2\n"
                "stride_y = 4\n"
                "stride_uv = 4\n"
                "range = limited\n"
                "matrix = bt709\n"
                "\n[roi.wall]\n"
                "x = 0\n"
                "y = 0\n"
                "width = 2\n"
                "height = 2\n"
                "role = primary\n"
                "\n[roi.moving]\n"
                "x = 2\n"
                "y = 2\n"
                "width = 2\n"
                "height = 2\n"
                "role = guard\n";
            FILE *fp = fopen(path, "wb");
            CHECK(fp != NULL);
            if (fp != NULL) {
                size_t len = strlen(old_text);
                CHECK(fwrite(old_text, 1, len, fp) == len);
                CHECK(fclose(fp) == 0);
                memset(&manifest, 0, sizeof(manifest));
                isp_eval_error_clear(&err);
                status = isp_eval_manifest_load_file(path, &manifest, &err);
                (void)remove(path);
                CHECK(status == ISP_EVAL_OK);
                CHECK(manifest.module == ISP_EVAL_MODULE_3DNR);
                CHECK(manifest.schema_version == 1);
            }
        }
    }
}
#endif

int main(void)
{
    test_module_tokens();
    test_optional_evaluator_symbols();
#if defined(ISP_EVAL_TEST_HAVE_IO)
    test_manifest_accepts_v04_modules();
#endif

    if (g_failures != 0) {
        fprintf(stderr, "v0.4 contract test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("v0.4 contract test: %d checks passed\n", g_checks);
    return 0;
}
