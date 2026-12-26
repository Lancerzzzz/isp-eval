/*
 * W1 common contract test for the additive v0.3 module interface
 * (obc / lsc / crosstalk / false_color / pfc).
 * Verifies appended enums/tokens, preserved existing values, schema 1
 * manifest acceptance, and optional evaluator symbol compatibility.
 * No module implementations are required for this test to pass; future
 * optional module libraries are linked automatically when present.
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

typedef struct module_token_expect {
    isp_eval_module module;
    const char *token;
} module_token_expect;

static const module_token_expect g_v03_modules[] = {
    {ISP_EVAL_MODULE_OBC, "obc"},
    {ISP_EVAL_MODULE_LSC, "lsc"},
    {ISP_EVAL_MODULE_CROSSTALK, "crosstalk"},
    {ISP_EVAL_MODULE_FALSE_COLOR, "false_color"},
    {ISP_EVAL_MODULE_PFC, "pfc"},
};

typedef isp_eval_status (*eval_fn)(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *);

#if defined(ISP_EVAL_TEST_HAVE_OBC)
static eval_fn g_fn_obc;
#endif
#if defined(ISP_EVAL_TEST_HAVE_LSC)
static eval_fn g_fn_lsc;
#endif
#if defined(ISP_EVAL_TEST_HAVE_CROSSTALK)
static eval_fn g_fn_crosstalk;
#endif
#if defined(ISP_EVAL_TEST_HAVE_FALSE_COLOR)
static eval_fn g_fn_false_color;
#endif
#if defined(ISP_EVAL_TEST_HAVE_PFC)
static eval_fn g_fn_pfc;
#endif

static void test_module_tokens(void)
{
    size_t i;
    isp_eval_module module;

    /* Existing v0.1/v0.2 public values stay unchanged; current product version is 0.6.0. */
    CHECK(ISP_EVAL_CONTRACT_VERSION == 1);
    CHECK_STR_EQ(ISP_EVAL_VERSION_STRING, "0.6.0");
    CHECK(ISP_EVAL_MODULE_UNKNOWN == 0);
    CHECK(ISP_EVAL_MODULE_3DNR == 1);
    CHECK(ISP_EVAL_MODULE_DEMOSAIC == 6);
    CHECK(ISP_EVAL_MODULE_LUMA_NR == 7);
    CHECK(ISP_EVAL_MODULE_CHROMA_NR == 8);
    CHECK(ISP_EVAL_MODULE_SHARPNESS == 9);
    CHECK(ISP_EVAL_MODULE_DPC == 10);
    CHECK(ISP_EVAL_MODULE_DESPIKE == 11);
    CHECK(ISP_EVAL_MODULE_OBC == 12);
    CHECK(ISP_EVAL_MODULE_LSC == 13);
    CHECK(ISP_EVAL_MODULE_CROSSTALK == 14);
    CHECK(ISP_EVAL_MODULE_FALSE_COLOR == 15);
    CHECK(ISP_EVAL_MODULE_PFC == 16);
    CHECK_STR_EQ(isp_eval_module_name(ISP_EVAL_MODULE_UNKNOWN), "unknown");

    for (i = 0; i < sizeof(g_v03_modules) / sizeof(g_v03_modules[0]); ++i) {
        CHECK_STR_EQ(isp_eval_module_name(g_v03_modules[i].module), g_v03_modules[i].token);
        CHECK(isp_eval_module_from_name(g_v03_modules[i].token, &module) &&
              module == g_v03_modules[i].module);
    }

    CHECK(!isp_eval_module_from_name("OBC", &module));
    CHECK(!isp_eval_module_from_name("False_Color", &module));
    CHECK(!isp_eval_module_from_name("falsecolor", &module));
    CHECK(!isp_eval_module_from_name("pfc ", &module));
    CHECK(!isp_eval_module_from_name("sharp", &module));
    CHECK(!isp_eval_module_from_name("unknown", &module));
    CHECK(!isp_eval_module_from_name(NULL, &module));
    CHECK(!isp_eval_module_from_name("obc", NULL));
}

static void test_optional_evaluator_symbols(void)
{
#if defined(ISP_EVAL_TEST_HAVE_OBC)
    g_fn_obc = isp_eval_eval_obc;
    CHECK(g_fn_obc != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_LSC)
    g_fn_lsc = isp_eval_eval_lsc;
    CHECK(g_fn_lsc != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_CROSSTALK)
    g_fn_crosstalk = isp_eval_eval_crosstalk;
    CHECK(g_fn_crosstalk != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_FALSE_COLOR)
    g_fn_false_color = isp_eval_eval_false_color;
    CHECK(g_fn_false_color != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_PFC)
    g_fn_pfc = isp_eval_eval_pfc;
    CHECK(g_fn_pfc != NULL);
#endif
}

#if defined(ISP_EVAL_TEST_HAVE_IO)
static const char *const k_manifest_template =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = v03_%s\n"
    "\n"
    "[case]\n"
    "module = %s\n"
    "scene = v03_contract\n"
    "source_id = contract-fixture\n"
    "source_frames = frame 0\n"
    "exposure_group = single\n"
    "arm_a_config = module=off\n"
    "arm_b_config = module=on\n"
    "switch_confirmed = yes\n"
    "start_frame = 0\n"
    "frame_count = 1\n"
    "warmup_frames = 0\n"
    "\n"
    "[arm_a]\n"
    "path = missing_off.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 1\n"
    "stride_y = 4\n"
    "stride_uv = 4\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[arm_b]\n"
    "path = missing_on.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 1\n"
    "stride_y = 4\n"
    "stride_uv = 4\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[roi.target]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 2\n"
    "height = 2\n"
    "role = primary\n"
    "\n"
    "[roi.guard]\n"
    "x = 2\n"
    "y = 2\n"
    "width = 2\n"
    "height = 2\n"
    "role = guard\n";

static isp_eval_status load_manifest_with_token(const char *token, isp_eval_manifest *out, isp_eval_error *err)
{
    const char *path = "v03_contract_tmp.ini";
    char text[2048];
    FILE *fp;
    int written;

    written = snprintf(text, sizeof(text), k_manifest_template, token, token);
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

static void test_manifest_accepts_v03_modules(void)
{
    size_t i;

    for (i = 0; i < sizeof(g_v03_modules) / sizeof(g_v03_modules[0]); ++i) {
        isp_eval_manifest manifest;
        isp_eval_error err;
        isp_eval_status status;

        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_with_token(g_v03_modules[i].token, &manifest, &err);
        CHECK(status == ISP_EVAL_OK);
        if (status != ISP_EVAL_OK) {
            fprintf(stderr, "manifest load failed for '%s': %s\n", g_v03_modules[i].token, err.message);
            continue;
        }
        CHECK(manifest.schema_version == 1);
        CHECK(manifest.module == g_v03_modules[i].module);
        CHECK(manifest.roi_count == 2);
        CHECK(strcmp(manifest.rois[0].name, "target") == 0);
        CHECK(manifest.rois[0].role == ISP_EVAL_ROI_PRIMARY);
        CHECK(strcmp(manifest.rois[1].name, "guard") == 0);
        CHECK(manifest.rois[1].role == ISP_EVAL_ROI_GUARD);
    }
    {
        isp_eval_manifest manifest;
        isp_eval_error err;
        isp_eval_status status;

        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_with_token("OBC", &manifest, &err);
        CHECK(status == ISP_EVAL_ERR_MANIFEST);
        CHECK(manifest.module == ISP_EVAL_MODULE_UNKNOWN);
        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_with_token("falsecolor", &manifest, &err);
        CHECK(status == ISP_EVAL_ERR_MANIFEST);
        CHECK(manifest.module == ISP_EVAL_MODULE_UNKNOWN);
    }
}
#endif

int main(void)
{
    test_module_tokens();
    test_optional_evaluator_symbols();
#if defined(ISP_EVAL_TEST_HAVE_IO)
    test_manifest_accepts_v03_modules();
#endif

    if (g_failures != 0) {
        fprintf(stderr, "v0.3 contract test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("v0.3 contract test: %d checks passed\n", g_checks);
    return 0;
}
