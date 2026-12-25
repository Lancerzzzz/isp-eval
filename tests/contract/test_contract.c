/*
 * W1 contract test: verifies the frozen core contract that every stream
 * relies on (enum tokens, frame/ROI validation, NV12/PPM colour conversion,
 * verdict rules, paired reader streaming/alignment/gating).
 * No module implementations are exercised here.
 */
#include "isp_eval/isp_eval.h"

#include <stdio.h>
#include <stdlib.h>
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

/* ---------------------------------------------------------------------- */
/* In-memory NV12 source for testing streaming / pair reader behaviour.    */
/* ---------------------------------------------------------------------- */

typedef struct mem_source {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    uint32_t next_index;
    uint8_t *buffer;
    isp_eval_source_ops ops;
} mem_source;

static isp_eval_status mem_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const mem_source *ms = (const mem_source *)source->impl;

    (void)err;
    out_info->format = ms->format;
    out_info->width = ms->width;
    out_info->height = ms->height;
    out_info->frame_count = ms->frame_count;
    out_info->range = ms->range;
    out_info->matrix = ms->matrix;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;

    (void)err;
    ms->next_index = 0;
    return ISP_EVAL_OK;
}

static void mem_fill_frame(mem_source *ms, uint32_t frame_index)
{
    uint32_t y;
    uint32_t x;
    uint8_t *yplane = ms->buffer;
    uint8_t *uvplane = ms->buffer + (size_t)ms->stride_y * (size_t)ms->height;

    for (y = 0; y < ms->height; ++y) {
        for (x = 0; x < ms->width; ++x) {
            yplane[(size_t)y * ms->stride_y + x] = (uint8_t)((frame_index + y * ms->width + x) & 0xFFu);
        }
    }
    for (y = 0; y < ms->height / 2u; ++y) {
        for (x = 0; x < ms->width; x += 2u) {
            uint8_t *uv = uvplane + (size_t)y * ms->stride_uv + x;
            uv[0] = 128;
            uv[1] = 128;
        }
    }
}

static isp_eval_status mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;

    (void)err;
    if (ms->next_index >= ms->frame_count) {
        return ISP_EVAL_EOF;
    }
    mem_fill_frame(ms, ms->next_index);
    out_frame->format = ms->format;
    out_frame->width = ms->width;
    out_frame->height = ms->height;
    out_frame->data[0] = ms->buffer;
    out_frame->data[1] = ms->buffer + (size_t)ms->stride_y * (size_t)ms->height;
    out_frame->stride[0] = ms->stride_y;
    out_frame->stride[1] = ms->stride_uv;
    out_frame->range = ms->range;
    out_frame->matrix = ms->matrix;
    ++ms->next_index;
    return ISP_EVAL_OK;
}

static void mem_close(isp_eval_source *source)
{
    mem_source *ms = (mem_source *)source->impl;

    if (ms != NULL) {
        free(ms->buffer);
        free(ms);
    }
    free(source);
}

static isp_eval_source *make_mem_source(uint32_t width, uint32_t height, uint32_t frames, isp_eval_yuv_range range,
                                        isp_eval_yuv_matrix matrix)
{
    mem_source *ms = (mem_source *)calloc(1, sizeof(*ms));
    isp_eval_source *source;
    size_t bytes;

    if (ms == NULL) {
        return NULL;
    }
    ms->ops.info = mem_info;
    ms->ops.reset = mem_reset;
    ms->ops.next = mem_next;
    ms->ops.close = mem_close;
    ms->format = ISP_EVAL_PIX_NV12;
    ms->width = width;
    ms->height = height;
    ms->frame_count = frames;
    ms->stride_y = width;
    ms->stride_uv = width;
    ms->range = range;
    ms->matrix = matrix;
    bytes = (size_t)ms->stride_y * height + (size_t)ms->stride_uv * (height / 2u);
    ms->buffer = (uint8_t *)calloc(1, bytes);
    if (ms->buffer == NULL) {
        free(ms);
        return NULL;
    }
    mem_fill_frame(ms, 0);

    source = (isp_eval_source *)calloc(1, sizeof(*source));
    if (source == NULL) {
        free(ms->buffer);
        free(ms);
        return NULL;
    }
    source->ops = &ms->ops;
    source->impl = ms;
    return source;
}

/* ---------------------------------------------------------------------- */
/* Helpers                                                                 */
/* ---------------------------------------------------------------------- */

static isp_eval_manifest make_manifest(void)
{
    isp_eval_manifest m;

    memset(&m, 0, sizeof(m));
    m.schema_version = 1;
    m.provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m.case_id, "contract_case");
    m.module = ISP_EVAL_MODULE_3DNR;
    strcpy(m.scene, "synthetic");
    strcpy(m.source_id, "contract-fixture");
    strcpy(m.source_frames, "frames 0-7");
    strcpy(m.exposure_group, "single");
    strcpy(m.arm_a_config, "3dnr=off");
    strcpy(m.arm_b_config, "3dnr=on");
    m.switch_confirmed = true;
    m.start_frame = 0;
    m.frame_count = 1;
    m.warmup_frames = 0;

    m.arm_a.format = ISP_EVAL_PIX_NV12;
    m.arm_a.width = 4;
    m.arm_a.height = 4;
    m.arm_a.frames = 8;
    m.arm_a.stride_y = 4;
    m.arm_a.stride_uv = 4;
    m.arm_a.range = ISP_EVAL_RANGE_LIMITED;
    m.arm_a.matrix = ISP_EVAL_MATRIX_BT709;
    strcpy(m.arm_a.path, "a.nv12");
    m.arm_b = m.arm_a;
    strcpy(m.arm_b.path, "b.nv12");

    m.roi_count = 1;
    strcpy(m.rois[0].name, "wall");
    m.rois[0].x = 0;
    m.rois[0].y = 0;
    m.rois[0].width = 2;
    m.rois[0].height = 2;
    m.rois[0].role = ISP_EVAL_ROI_PRIMARY;
    return m;
}

static isp_eval_module_result make_result(isp_eval_module module, isp_eval_outcome outcome,
                                          isp_eval_side_effect_status side_status, const char *side_note)
{
    isp_eval_module_result result;
    isp_eval_metric_result *m;

    isp_eval_module_result_init(&result, module);
    m = isp_eval_module_result_add_metric(&result, "temporal_noise_y_std", "wall temporal noise",
                                          ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code values");
    CHECK(m != NULL);
    if (m != NULL) {
        isp_eval_metric_set_valid(m, 8.0, 4.0);
    }
    result.target_outcome = outcome;
    isp_eval_module_result_set_side_effect(&result, side_status, side_note);
    return result;
}

/* ---------------------------------------------------------------------- */
/* Tests                                                                   */
/* ---------------------------------------------------------------------- */

static void test_enum_tokens(void)
{
    isp_eval_module module;
    isp_eval_provenance prov;
    isp_eval_pixel_format fmt;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    isp_eval_roi_role role;
    isp_eval_ref_kind ref;
    int i;

    CHECK_STR_EQ(isp_eval_module_name(ISP_EVAL_MODULE_3DNR), "3dnr");
    CHECK_STR_EQ(isp_eval_module_name(ISP_EVAL_MODULE_DEMOSAIC), "demosaic");
    CHECK(isp_eval_module_from_name("hdr", &module) && module == ISP_EVAL_MODULE_HDR);
    CHECK(!isp_eval_module_from_name("HDR", &module));
    CHECK(!isp_eval_module_from_name("sharp", &module));
    CHECK(isp_eval_provenance_from_name("real_device", &prov) && prov == ISP_EVAL_PROVENANCE_REAL_DEVICE);
    CHECK(isp_eval_provenance_from_name("synthetic_selfcheck", &prov) &&
          prov == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK);
    CHECK(isp_eval_pixel_format_from_name("nv12", &fmt) && fmt == ISP_EVAL_PIX_NV12);
    CHECK(isp_eval_pixel_format_from_name("ppm", &fmt) && fmt == ISP_EVAL_PIX_RGB24);
    CHECK(!isp_eval_pixel_format_from_name("yuv420p", &fmt));
    CHECK(isp_eval_range_from_name("limited", &range) && range == ISP_EVAL_RANGE_LIMITED);
    CHECK(isp_eval_range_from_name("full", &range) && range == ISP_EVAL_RANGE_FULL);
    CHECK(isp_eval_matrix_from_name("bt601", &matrix) && matrix == ISP_EVAL_MATRIX_BT601);
    CHECK(isp_eval_matrix_from_name("bt709", &matrix) && matrix == ISP_EVAL_MATRIX_BT709);
    CHECK(isp_eval_matrix_from_name("rgb", &matrix) && matrix == ISP_EVAL_MATRIX_RGB);
    CHECK(isp_eval_roi_role_from_name("primary", &role) && role == ISP_EVAL_ROI_PRIMARY);
    CHECK(isp_eval_roi_role_from_name("guard", &role) && role == ISP_EVAL_ROI_GUARD);
    CHECK(!isp_eval_roi_role_from_name("other", &role));

    for (i = 0; i < (int)ISP_EVAL_REF_KIND_COUNT; ++i) {
        const char *name = isp_eval_ref_kind_name((isp_eval_ref_kind)i);
        CHECK(name != NULL && strcmp(name, "unknown") != 0);
        CHECK(isp_eval_ref_kind_from_name(name, &ref) && (int)ref == i);
    }

    CHECK_STR_EQ(isp_eval_status_name(ISP_EVAL_OK), "ok");
    CHECK_STR_EQ(isp_eval_status_name(ISP_EVAL_ERR_MANIFEST), "manifest_error");
    CHECK_STR_EQ(isp_eval_status_name(ISP_EVAL_EOF), "end_of_sequence");
}

static void test_error_helpers(void)
{
    isp_eval_error err;

    isp_eval_error_clear(&err);
    CHECK(err.status == ISP_EVAL_OK && err.message[0] == '\0');
    CHECK(isp_eval_error_set(&err, ISP_EVAL_ERR_IO, "open failed") == ISP_EVAL_ERR_IO);
    CHECK(err.status == ISP_EVAL_ERR_IO);
    CHECK_STR_EQ(err.message, "open failed");
    CHECK(isp_eval_error_set(&err, ISP_EVAL_ERR_MANIFEST, NULL) == ISP_EVAL_ERR_MANIFEST);
    CHECK_STR_EQ(err.message, "manifest_error");
    isp_eval_error_clear(NULL);
    CHECK(isp_eval_error_set(NULL, ISP_EVAL_ERR_FORMAT, "x") == ISP_EVAL_ERR_FORMAT);
    {
        char long_text[400];
        memset(long_text, 'A', sizeof(long_text) - 1);
        long_text[sizeof(long_text) - 1] = '\0';
        CHECK(isp_eval_error_set(&err, ISP_EVAL_ERR_IO, long_text) == ISP_EVAL_ERR_IO);
        CHECK(strlen(err.message) == sizeof(err.message) - 1);
        CHECK(err.message[sizeof(err.message) - 1] == '\0');
    }
}

static void test_frame_validation(void)
{
    uint8_t y[16];
    uint8_t uv[8];
    uint8_t rgb[12];
    isp_eval_frame_view f;
    isp_eval_error err;

    memset(y, 16, sizeof(y));
    memset(uv, 128, sizeof(uv));
    memset(rgb, 0, sizeof(rgb));
    memset(&f, 0, sizeof(f));
    f.format = ISP_EVAL_PIX_NV12;
    f.width = 4;
    f.height = 4;
    f.data[0] = y;
    f.data[1] = uv;
    f.stride[0] = 4;
    f.stride[1] = 4;
    f.range = ISP_EVAL_RANGE_LIMITED;
    f.matrix = ISP_EVAL_MATRIX_BT601;

    isp_eval_error_clear(&err);
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_frame_validate(NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    f.width = 3;
    f.height = 4;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.width = 4;

    f.data[1] = NULL;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.data[1] = uv;

    f.stride[0] = 3;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.stride[0] = 4;

    f.stride[1] = 3;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.stride[1] = 4;

    f.matrix = ISP_EVAL_MATRIX_RGB;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.matrix = ISP_EVAL_MATRIX_BT601;

    f.range = ISP_EVAL_RANGE_UNKNOWN;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);

    /* RGB24 / PPM view */
    memset(&f, 0, sizeof(f));
    f.format = ISP_EVAL_PIX_RGB24;
    f.width = 2;
    f.height = 2;
    f.data[0] = rgb;
    f.stride[0] = 6;
    f.range = ISP_EVAL_RANGE_FULL;
    f.matrix = ISP_EVAL_MATRIX_RGB;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_OK);

    f.stride[0] = 5;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.stride[0] = 6;

    f.data[1] = uv;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
    f.data[1] = NULL;

    f.range = ISP_EVAL_RANGE_LIMITED;
    CHECK(isp_eval_frame_validate(&f, &err) == ISP_EVAL_ERR_FORMAT);
}

static void test_roi_validation(void)
{
    isp_eval_roi roi;
    isp_eval_error err;

    memset(&roi, 0, sizeof(roi));
    strcpy(roi.name, "wall");
    roi.x = 1;
    roi.y = 1;
    roi.width = 3;
    roi.height = 2;
    roi.role = ISP_EVAL_ROI_PRIMARY;
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_roi_validate(NULL, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);

    roi.width = 4;
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);
    roi.width = 0;
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);
    roi.width = 2;
    roi.name[0] = '\0';
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);
    strcpy(roi.name, "wall");
    roi.role = ISP_EVAL_ROI_ROLE_UNKNOWN;
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);
    roi.role = ISP_EVAL_ROI_PRIMARY;
    roi.y = 3;
    roi.height = 2;
    CHECK(isp_eval_roi_validate(&roi, 4, 4, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

static void test_color_conversion(void)
{
    uint8_t y[64];
    uint8_t uv[64];
    uint8_t out[64];
    uint8_t px[3];
    uint8_t rgb[2 * 3 * 2];
    isp_eval_frame_view f;
    isp_eval_error err;
    uint32_t i;

    /* NV12 limited BT.601: black and white */
    memset(&f, 0, sizeof(f));
    f.format = ISP_EVAL_PIX_NV12;
    f.width = 4;
    f.height = 4;
    f.data[0] = y;
    f.data[1] = uv;
    f.stride[0] = 4;
    f.stride[1] = 4;
    f.range = ISP_EVAL_RANGE_LIMITED;
    f.matrix = ISP_EVAL_MATRIX_BT601;

    memset(y, 16, sizeof(y));
    memset(uv, 128, sizeof(uv));
    CHECK(isp_eval_frame_get_rgb8(&f, 1, 2, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] == 0 && px[1] == 0 && px[2] == 0);

    memset(y, 235, sizeof(y));
    CHECK(isp_eval_frame_get_rgb8(&f, 0, 0, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] == 255 && px[1] == 255 && px[2] == 255);

    /* NV12 full BT.709 neutral grey */
    f.range = ISP_EVAL_RANGE_FULL;
    f.matrix = ISP_EVAL_MATRIX_BT709;
    memset(y, 128, sizeof(y));
    CHECK(isp_eval_frame_get_rgb8(&f, 3, 3, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] == 128 && px[1] == 128 && px[2] == 128);

    /* Matrix difference: full-range Y=128, U=128, V=200 */
    memset(y, 128, sizeof(y));
    memset(uv, 128, sizeof(uv));
    for (i = 0; i < 4; i += 2) {
        uv[i] = 128;
        uv[i + 1] = 200; /* Cb=128, Cr=200 at chroma row 0 */
    }
    f.matrix = ISP_EVAL_MATRIX_BT601;
    CHECK(isp_eval_frame_get_rgb8(&f, 0, 0, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] == 229 && px[1] == 77 && px[2] == 128);
    f.matrix = ISP_EVAL_MATRIX_BT709;
    CHECK(isp_eval_frame_get_rgb8(&f, 0, 0, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] == 241 && px[1] == 94 && px[2] == 128);

    /* Limited BT.601 red code values (Y=81 U=90 V=240) */
    f.range = ISP_EVAL_RANGE_LIMITED;
    f.matrix = ISP_EVAL_MATRIX_BT601;
    memset(y, 81, sizeof(y));
    uv[0] = 90;
    uv[1] = 240;
    uv[2] = 90;
    uv[3] = 240;
    CHECK(isp_eval_frame_get_rgb8(&f, 0, 0, px, &err) == ISP_EVAL_OK);
    CHECK(px[0] >= 253 && px[1] == 0 && px[2] == 0);

    /* Padded strides + region conversion preserves output padding */
    memset(&f, 0, sizeof(f));
    f.format = ISP_EVAL_PIX_NV12;
    f.width = 4;
    f.height = 4;
    f.data[0] = y;
    f.data[1] = uv;
    f.stride[0] = 8;
    f.stride[1] = 8;
    f.range = ISP_EVAL_RANGE_LIMITED;
    f.matrix = ISP_EVAL_MATRIX_BT601;
    memset(y, 16, sizeof(y));
    memset(uv, 128, sizeof(uv));
    memset(out, 0xAA, sizeof(out));
    CHECK(isp_eval_frame_to_rgb8(&f, 1, 1, 2, 2, out, 8, &err) == ISP_EVAL_OK);
    for (i = 0; i < 2; ++i) {
        uint32_t row;
        for (row = 0; row < 2; ++row) {
            const uint8_t *p = out + row * 8u + i * 3u;
            CHECK(p[0] == 0 && p[1] == 0 && p[2] == 0);
        }
    }
    for (i = 0; i < 2; ++i) {
        CHECK(out[i * 8u + 6u] == 0xAA);
        CHECK(out[i * 8u + 7u] == 0xAA);
    }
    CHECK(out[16] == 0xAA);
    CHECK(isp_eval_frame_to_rgb8(&f, 3, 3, 2, 1, out, 8, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_frame_to_rgb8(&f, 0, 0, 2, 2, out, 5, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_frame_get_rgb8(&f, 4, 0, px, &err) == ISP_EVAL_ERR_INVALID_ARG);

    /* PPM RGB24 crop with row gap */
    memset(rgb, 0, sizeof(rgb));
    rgb[0] = 1; rgb[1] = 2; rgb[2] = 3;
    rgb[3] = 4; rgb[4] = 5; rgb[5] = 6;
    rgb[6] = 7; rgb[7] = 8; rgb[8] = 9;
    rgb[9] = 10; rgb[10] = 11; rgb[11] = 12;
    memset(&f, 0, sizeof(f));
    f.format = ISP_EVAL_PIX_RGB24;
    f.width = 2;
    f.height = 2;
    f.data[0] = rgb;
    f.stride[0] = 6;
    f.range = ISP_EVAL_RANGE_FULL;
    f.matrix = ISP_EVAL_MATRIX_RGB;
    memset(out, 0xAA, sizeof(out));
    CHECK(isp_eval_frame_to_rgb8(&f, 1, 0, 1, 2, out, 4, &err) == ISP_EVAL_OK);
    CHECK(out[0] == 4 && out[1] == 5 && out[2] == 6);
    CHECK(out[3] == 0xAA);
    CHECK(out[4] == 10 && out[5] == 11 && out[6] == 12);
    CHECK(out[7] == 0xAA);
}

static void test_verdict_rules(void)
{
    isp_eval_module_result result;
    isp_eval_metric_result *m;
    isp_eval_error err;
    int i;

    /* improved + clean side effect => IMPROVED */
    result = make_result(ISP_EVAL_MODULE_3DNR, ISP_EVAL_OUTCOME_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN, "no new trailing");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(result.verdict_reason, "target_improved");
    CHECK_STR_EQ(isp_eval_verdict_name(result.verdict), "improved");
    CHECK(isp_eval_metric_delta(&result.metrics[0]) == -4.0);

    /* improved + side effect unmeasured => UNVERIFIED (never "improved") */
    result = make_result(ISP_EVAL_MODULE_3DNR, ISP_EVAL_OUTCOME_IMPROVED, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "no guard ROI");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "side_effect_not_measured");

    /* improved + cost => IMPROVED_WITH_COST */
    result = make_result(ISP_EVAL_MODULE_3DNR, ISP_EVAL_OUTCOME_IMPROVED, ISP_EVAL_SIDE_EFFECT_COST, "trailing increased");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(result.verdict_reason, "target_improved_with_side_effect_cost");

    /* worse */
    result = make_result(ISP_EVAL_MODULE_CCM, ISP_EVAL_OUTCOME_WORSE, ISP_EVAL_SIDE_EFFECT_CLEAN, "gray cast unchanged");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(result.verdict_reason, "target_outcome_worse");

    /* no significant change */
    result = make_result(ISP_EVAL_MODULE_ALSC, ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN, "no color cast");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);

    /* no change but side-effect cost => WORSE */
    result = make_result(ISP_EVAL_MODULE_ALSC, ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_COST, "corner noise increased");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);

    /* no change with unmeasured side effect still NO_SIGNIFICANT_CHANGE */
    result = make_result(ISP_EVAL_MODULE_ALSC, ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "not checked");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);

    /* invalid target metric forces UNVERIFIED regardless of claimed outcome */
    result = make_result(ISP_EVAL_MODULE_CCM, ISP_EVAL_OUTCOME_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN, "gray checked");
    isp_eval_metric_set_invalid(&result.metrics[0], "missing_reference:color_chart");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(result.verdict_reason, "target_metric_invalid") != NULL);
    CHECK(strstr(result.verdict_reason, "missing_reference:color_chart") != NULL);
    CHECK(isp_eval_metric_delta(&result.metrics[0]) == 0.0);

    /* explicit unverified reason is preserved */
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
    isp_eval_module_result_set_unverified(&result, "switch_not_confirmed");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "switch_not_confirmed");
    {
        char long_reason[400];
        memset(long_reason, 'B', sizeof(long_reason) - 1);
        long_reason[sizeof(long_reason) - 1] = '\0';
        isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
        isp_eval_module_result_set_unverified(&result, long_reason);
        CHECK(strlen(result.verdict_reason) == sizeof(result.verdict_reason) - 1);
        CHECK(result.verdict_reason[sizeof(result.verdict_reason) - 1] == '\0');
    }

    /* no target metrics at all => UNVERIFIED */
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
    m = isp_eval_module_result_add_metric(&result, "side", "side", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                                          ISP_EVAL_DIR_LOWER_IS_BETTER, "px");
    CHECK(m != NULL);
    isp_eval_metric_set_valid(m, 1.0, 1.0);
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_CLEAN, "checked");
    result.target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "no_target_metric");

    /* API misuse checks */
    result = make_result(ISP_EVAL_MODULE_3DNR, ISP_EVAL_OUTCOME_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN, "");
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_CLEAN, "checked");
    result.metrics[0].valid = false;
    result.metrics[0].invalid_reason[0] = '\0';
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_metric_set_invalid(&result.metrics[0], "missing");
    isp_eval_metric_set_valid(&result.metrics[0], 1.0, 2.0);
    result.metrics[0].b_value = strtod("nan", NULL);
    CHECK(isp_eval_module_result_finalize(&result, &err) == ISP_EVAL_ERR_INVALID_ARG);

    /* add_metric limits and validation */
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_HDR);
    CHECK(isp_eval_module_result_add_metric(&result, "", "l", ISP_EVAL_METRIC_ROLE_TARGET,
                                            ISP_EVAL_DIR_NONE, "u") == NULL);
    CHECK(isp_eval_module_result_add_metric(&result, "id", "l", ISP_EVAL_METRIC_ROLE_TARGET,
                                            ISP_EVAL_DIR_NONE, "") == NULL);
    for (i = 0; i < (int)ISP_EVAL_MAX_METRICS; ++i) {
        m = isp_eval_module_result_add_metric(&result, "id", "label", ISP_EVAL_METRIC_ROLE_TARGET,
                                              ISP_EVAL_DIR_NONE, "unit");
        CHECK(m != NULL);
    }
    CHECK(isp_eval_module_result_add_metric(&result, "id", "label", ISP_EVAL_METRIC_ROLE_TARGET,
                                            ISP_EVAL_DIR_NONE, "unit") == NULL);
    CHECK(result.metric_count == (size_t)ISP_EVAL_MAX_METRICS);
}

static void test_pair_reader(void)
{
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error err;
    isp_eval_source *a;
    isp_eval_source *b;
    uint32_t expected_index;
    uint32_t seen = 0;

    /* 8 frames, start=3, count=2, warmup=2 -> frames 1,2 warmup; 3,4 compared */
    manifest = make_manifest();
    manifest.module = ISP_EVAL_MODULE_3DNR;
    manifest.start_frame = 3;
    manifest.frame_count = 2;
    manifest.warmup_frames = 2;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    memset(&input, 0, sizeof(input));
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_OK);
    expected_index = 1;
    for (;;) {
        isp_eval_status st = isp_eval_pair_reader_next(&reader, &pair, &err);
        if (st == ISP_EVAL_EOF) {
            break;
        }
        CHECK(st == ISP_EVAL_OK);
        if (st != ISP_EVAL_OK) {
            break;
        }
        CHECK(pair.frame_index == expected_index);
        CHECK(pair.a.data[0][0] == (uint8_t)expected_index);
        CHECK(pair.b.data[0][0] == (uint8_t)expected_index);
        CHECK(pair.is_warmup == (expected_index < manifest.start_frame));
        ++seen;
        ++expected_index;
    }
    CHECK(seen == 4);
    CHECK(expected_index == 5);
    /* next after EOF still EOF */
    CHECK(isp_eval_pair_reader_next(&reader, &pair, &err) == ISP_EVAL_EOF);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* switch not confirmed */
    manifest = make_manifest();
    manifest.switch_confirmed = false;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK_STR_EQ(err.message, "switch_not_confirmed");
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* dimension mismatch */
    manifest = make_manifest();
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 6, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK(strstr(err.message, "dimensions") != NULL);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* range mismatch */
    manifest = make_manifest();
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK(strstr(err.message, "range") != NULL);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* sequence out of range */
    manifest = make_manifest();
    manifest.start_frame = 7;
    manifest.frame_count = 2;
    manifest.warmup_frames = 0;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK(strstr(err.message, "sequence_out_of_range") != NULL);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* warmup greater than start */
    manifest = make_manifest();
    manifest.start_frame = 1;
    manifest.warmup_frames = 2;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK(strstr(err.message, "warmup_frames") != NULL);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* ROI out of bounds */
    manifest = make_manifest();
    manifest.rois[0].x = 2;
    manifest.rois[0].width = 3;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK(strstr(err.message, "invalid_roi") != NULL);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* missing primary ROI */
    manifest = make_manifest();
    manifest.rois[0].role = ISP_EVAL_ROI_GUARD;
    a = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    b = make_mem_source(4, 4, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    input.manifest = &manifest;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "missing_primary_roi");
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* missing manifest / source handled as unverified inputs */
    memset(&input, 0, sizeof(input));
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK(isp_eval_pair_reader_open(NULL, &reader, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

static void test_manifest_helpers_and_refs(void)
{
    isp_eval_manifest manifest = make_manifest();
    isp_eval_eval_input input;
    isp_eval_roi *roi;
    char reason[ISP_EVAL_REASON_MAX];
    isp_eval_source dummy;

    manifest.roi_count = 2;
    strcpy(manifest.rois[1].name, "moving");
    manifest.rois[1].x = 0;
    manifest.rois[1].y = 0;
    manifest.rois[1].width = 1;
    manifest.rois[1].height = 1;
    manifest.rois[1].role = ISP_EVAL_ROI_GUARD;

    roi = (isp_eval_roi *)isp_eval_manifest_find_roi(&manifest, "moving");
    CHECK(roi != NULL && roi->role == ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_manifest_find_roi(&manifest, "absent") == NULL);
    CHECK(isp_eval_manifest_count_rois(&manifest, ISP_EVAL_ROI_PRIMARY) == 1);
    CHECK(isp_eval_manifest_count_rois(&manifest, ISP_EVAL_ROI_GUARD) == 1);

    memset(&input, 0, sizeof(input));
    input.manifest = &manifest;
    memset(&dummy, 0, sizeof(dummy));

    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason)));
    CHECK_STR_EQ(reason, "missing_reference:color_chart");

    manifest.refs[ISP_EVAL_REF_COLOR_CHART].present = true;
    manifest.refs[ISP_EVAL_REF_COLOR_CHART].valid = false;
    strcpy(manifest.refs[ISP_EVAL_REF_COLOR_CHART].invalid_reason, "blurred chart");
    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason)));
    CHECK_STR_EQ(reason, "invalid_reference:color_chart:blurred chart");

    manifest.refs[ISP_EVAL_REF_COLOR_CHART].valid = true;
    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason)));
    CHECK_STR_EQ(reason, "reference_not_opened:color_chart");

    input.refs[ISP_EVAL_REF_COLOR_CHART] = &dummy;
    CHECK(isp_eval_ref_available(&input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason)));
    CHECK(reason[0] == '\0');
}

static void test_source_wrappers(void)
{
    isp_eval_source *src;
    isp_eval_source_info info;
    isp_eval_frame_view frame;
    isp_eval_error err;
    isp_eval_manifest manifest;

    src = make_mem_source(4, 4, 2, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    CHECK(src != NULL);
    CHECK(isp_eval_source_get_info(src, &info, &err) == ISP_EVAL_OK);
    CHECK(info.width == 4 && info.height == 4 && info.frame_count == 2);
    CHECK(info.range == ISP_EVAL_RANGE_FULL && info.matrix == ISP_EVAL_MATRIX_BT601);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.width == 4 && frame.height == 4 && frame.data[0][0] == 0);
    CHECK(isp_eval_source_reset(src, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.data[0][0] == 0);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.data[0][0] == 1);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_EOF);
    isp_eval_source_close(src);

    CHECK(isp_eval_source_get_info(NULL, &info, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_source_next(NULL, &frame, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_source_close(NULL);

    /* default manifest zero state remains safe to inspect */
    memset(&manifest, 0, sizeof(manifest));
    CHECK(isp_eval_manifest_find_roi(&manifest, "wall") == NULL);
    CHECK(isp_eval_manifest_count_rois(&manifest, ISP_EVAL_ROI_PRIMARY) == 0);
}

int main(void)
{
    test_enum_tokens();
    test_error_helpers();
    test_frame_validation();
    test_roi_validation();
    test_color_conversion();
    test_verdict_rules();
    test_pair_reader();
    test_manifest_helpers_and_refs();
    test_source_wrappers();

    if (g_failures != 0) {
        fprintf(stderr, "contract test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("contract test: %d checks passed\n", g_checks);
    return 0;
}
