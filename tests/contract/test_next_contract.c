/*
 * W1 common contract test for the additive next-batch module interface.
 * Verifies that the five frozen module tokens/enums are appended without
 * changing the existing six tokens, schema 1 or contract version 1, and that
 * optional module libraries remain link-compatible when they are present.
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

static const module_token_expect g_existing_modules[] = {
    {ISP_EVAL_MODULE_3DNR, "3dnr"},       {ISP_EVAL_MODULE_HDR, "hdr"},
    {ISP_EVAL_MODULE_WDR, "wdr"},         {ISP_EVAL_MODULE_ALSC, "alsc"},
    {ISP_EVAL_MODULE_CCM, "ccm"},         {ISP_EVAL_MODULE_DEMOSAIC, "demosaic"},
};

static const module_token_expect g_next_modules[] = {
    {ISP_EVAL_MODULE_LUMA_NR, "luma_nr"},     {ISP_EVAL_MODULE_CHROMA_NR, "chroma_nr"},
    {ISP_EVAL_MODULE_SHARPNESS, "sharpness"}, {ISP_EVAL_MODULE_DPC, "dpc"},
    {ISP_EVAL_MODULE_DESPIKE, "despike"},
};

typedef isp_eval_status (*eval_fn)(const isp_eval_eval_input *, isp_eval_module_result *, isp_eval_error *);

#if defined(ISP_EVAL_TEST_HAVE_LUMA_NR)
static eval_fn g_fn_luma_nr;
#endif
#if defined(ISP_EVAL_TEST_HAVE_CHROMA_NR)
static eval_fn g_fn_chroma_nr;
#endif
#if defined(ISP_EVAL_TEST_HAVE_SHARPNESS)
static eval_fn g_fn_sharpness;
#endif
#if defined(ISP_EVAL_TEST_HAVE_DPC)
static eval_fn g_fn_dpc;
#endif
#if defined(ISP_EVAL_TEST_HAVE_DESPIKE)
static eval_fn g_fn_despike;
#endif

static void test_module_tokens(void)
{
    size_t i;
    isp_eval_module module;

    CHECK(ISP_EVAL_CONTRACT_VERSION == 1);
    CHECK_STR_EQ(ISP_EVAL_VERSION_STRING, "0.4.0");
    CHECK(ISP_EVAL_MODULE_UNKNOWN == 0);
    CHECK(ISP_EVAL_MODULE_3DNR == 1);
    CHECK(ISP_EVAL_MODULE_DEMOSAIC == 6);
    CHECK(ISP_EVAL_MODULE_LUMA_NR == 7);
    CHECK(ISP_EVAL_MODULE_CHROMA_NR == 8);
    CHECK(ISP_EVAL_MODULE_SHARPNESS == 9);
    CHECK(ISP_EVAL_MODULE_DPC == 10);
    CHECK(ISP_EVAL_MODULE_DESPIKE == 11);
    CHECK_STR_EQ(isp_eval_module_name(ISP_EVAL_MODULE_UNKNOWN), "unknown");

    for (i = 0; i < sizeof(g_existing_modules) / sizeof(g_existing_modules[0]); ++i) {
        CHECK_STR_EQ(isp_eval_module_name(g_existing_modules[i].module), g_existing_modules[i].token);
        CHECK(isp_eval_module_from_name(g_existing_modules[i].token, &module) &&
              module == g_existing_modules[i].module);
    }
    for (i = 0; i < sizeof(g_next_modules) / sizeof(g_next_modules[0]); ++i) {
        CHECK_STR_EQ(isp_eval_module_name(g_next_modules[i].module), g_next_modules[i].token);
        CHECK(isp_eval_module_from_name(g_next_modules[i].token, &module) &&
              module == g_next_modules[i].module);
    }

    /* Existing negative expectations stay valid; new ids are exact tokens. */
    CHECK(!isp_eval_module_from_name("sharp", &module));
    CHECK(!isp_eval_module_from_name("LUMA_NR", &module));
    CHECK(!isp_eval_module_from_name("Sharpness", &module));
    CHECK(!isp_eval_module_from_name("despike ", &module));
    CHECK(!isp_eval_module_from_name("unknown", &module));
    CHECK(!isp_eval_module_from_name(NULL, &module));
    CHECK(!isp_eval_module_from_name("luma_nr", NULL));
}

static void test_optional_evaluator_symbols(void)
{
#if defined(ISP_EVAL_TEST_HAVE_LUMA_NR)
    g_fn_luma_nr = isp_eval_eval_luma_nr;
    CHECK(g_fn_luma_nr != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_CHROMA_NR)
    g_fn_chroma_nr = isp_eval_eval_chroma_nr;
    CHECK(g_fn_chroma_nr != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_SHARPNESS)
    g_fn_sharpness = isp_eval_eval_sharpness;
    CHECK(g_fn_sharpness != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_DPC)
    g_fn_dpc = isp_eval_eval_dpc;
    CHECK(g_fn_dpc != NULL);
#endif
#if defined(ISP_EVAL_TEST_HAVE_DESPIKE)
    g_fn_despike = isp_eval_eval_despike;
    CHECK(g_fn_despike != NULL);
#endif
}

#if defined(ISP_EVAL_TEST_HAVE_IO)
static const char *const k_manifest_template =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = next_%s\n"
    "\n"
    "[case]\n"
    "module = %s\n"
    "scene = next_contract\n"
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
    const char *path = "contract_next_tmp.ini";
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

static void test_manifest_accepts_next_modules(void)
{
    size_t i;

    for (i = 0; i < sizeof(g_next_modules) / sizeof(g_next_modules[0]); ++i) {
        isp_eval_manifest manifest;
        isp_eval_error err;
        isp_eval_status status;

        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_with_token(g_next_modules[i].token, &manifest, &err);
        CHECK(status == ISP_EVAL_OK);
        if (status != ISP_EVAL_OK) {
            fprintf(stderr, "manifest load failed for '%s': %s\n", g_next_modules[i].token, err.message);
            continue;
        }
        CHECK(manifest.schema_version == 1);
        CHECK(manifest.module == g_next_modules[i].module);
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
        status = load_manifest_with_token("LUMA_NR", &manifest, &err);
        CHECK(status == ISP_EVAL_ERR_MANIFEST);
        CHECK(manifest.module == ISP_EVAL_MODULE_UNKNOWN);
        memset(&manifest, 0, sizeof(manifest));
        status = load_manifest_with_token("sharp", &manifest, &err);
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
    test_manifest_accepts_next_modules();
#endif

    if (g_failures != 0) {
        fprintf(stderr, "next contract test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("next contract test: %d checks passed\n", g_checks);
    return 0;
}
