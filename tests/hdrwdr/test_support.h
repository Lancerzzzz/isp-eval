/*
 * Shared in-memory test support for W4 (HDR/WDR) tests. No file IO and no
 * dependency on isp_eval_io: frames live in caller-owned structs implementing
 * the public source vtable.
 */
#ifndef ISP_EVAL_TEST_HDRWDR_SUPPORT_H
#define ISP_EVAL_TEST_HDRWDR_SUPPORT_H

#include "isp_eval/isp_eval.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_W 64u
#define TEST_H 48u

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

#define CHECK_STR_CONTAINS(actual, needle)                                                           \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strstr((actual), (needle)) == NULL) {                                                    \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" does not contain \"%s\"\n", __FILE__, __LINE__,       \
                    (actual), (needle));                                                             \
        }                                                                                            \
    } while (0)

#define CHECK_STR_NOT_CONTAINS(actual, needle)                                                       \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strstr((actual), (needle)) != NULL) {                                                    \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" unexpectedly contains \"%s\"\n", __FILE__, __LINE__,  \
                    (actual), (needle));                                                             \
        }                                                                                            \
    } while (0)

typedef struct test_mem_source {
    uint8_t storage[TEST_W * TEST_H * 3];
    uint32_t next_index;
    uint32_t frame_count;
    uint32_t width;
    uint32_t height;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_pixel_format format;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    isp_eval_source_ops ops;
    isp_eval_source source;
} test_mem_source;

static inline isp_eval_status test_mem_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                            isp_eval_error *err)
{
    const test_mem_source *ms = (const test_mem_source *)source->impl;

    (void)err;
    out_info->format = ms->format;
    out_info->width = ms->width;
    out_info->height = ms->height;
    out_info->frame_count = ms->frame_count;
    out_info->range = ms->range;
    out_info->matrix = ms->matrix;
    return ISP_EVAL_OK;
}

static inline isp_eval_status test_mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    test_mem_source *ms = (test_mem_source *)source->impl;

    (void)err;
    ms->next_index = 0;
    return ISP_EVAL_OK;
}

static inline isp_eval_status test_mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame,
                                            isp_eval_error *err)
{
    test_mem_source *ms = (test_mem_source *)source->impl;

    (void)err;
    if (ms->next_index >= ms->frame_count) {
        return ISP_EVAL_EOF;
    }
    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->format = ms->format;
    out_frame->width = ms->width;
    out_frame->height = ms->height;
    out_frame->data[0] = ms->storage;
    out_frame->stride[0] = ms->stride_y;
    out_frame->range = ms->range;
    out_frame->matrix = ms->matrix;
    if (ms->format == ISP_EVAL_PIX_NV12) {
        out_frame->data[1] = ms->storage + (size_t)ms->stride_y * (size_t)ms->height;
        out_frame->stride[1] = ms->stride_uv;
    }
    ++ms->next_index;
    return ISP_EVAL_OK;
}

static inline void test_mem_close(isp_eval_source *source)
{
    (void)source;
}

static inline void source_bind_vtable(test_mem_source *ms)
{
    ms->ops.info = test_mem_info;
    ms->ops.reset = test_mem_reset;
    ms->ops.next = test_mem_next;
    ms->ops.close = test_mem_close;
    ms->source.ops = &ms->ops;
    ms->source.impl = ms;
}

static inline void nv12_source_init(test_mem_source *ms, uint32_t frame_count)
{
    size_t uv_offset;

    memset(ms, 0, sizeof(*ms));
    source_bind_vtable(ms);
    ms->format = ISP_EVAL_PIX_NV12;
    ms->width = TEST_W;
    ms->height = TEST_H;
    ms->frame_count = frame_count;
    ms->stride_y = TEST_W;
    ms->stride_uv = TEST_W;
    ms->range = ISP_EVAL_RANGE_LIMITED;
    ms->matrix = ISP_EVAL_MATRIX_BT709;
    uv_offset = (size_t)ms->stride_y * (size_t)ms->height;
    memset(ms->storage + uv_offset, 128, (size_t)ms->stride_uv * (size_t)(ms->height / 2u));
}

static inline void rgb24_source_init(test_mem_source *ms)
{
    uint32_t i;

    memset(ms, 0, sizeof(*ms));
    source_bind_vtable(ms);
    ms->format = ISP_EVAL_PIX_RGB24;
    ms->width = TEST_W;
    ms->height = TEST_H;
    ms->frame_count = 1;
    ms->stride_y = TEST_W * 3u;
    ms->stride_uv = 0;
    ms->range = ISP_EVAL_RANGE_FULL;
    ms->matrix = ISP_EVAL_MATRIX_RGB;
    for (i = 0; i < TEST_W * TEST_H * 3u; ++i) {
        ms->storage[i] = (uint8_t)(i & 0xFFu);
    }
}

static inline void manifest_init_basic(isp_eval_manifest *m, isp_eval_module module)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "test_hdrwdr_case");
    m->module = module;
    (void)snprintf(m->scene, sizeof(m->scene), "in_memory_scene");
    (void)snprintf(m->source_id, sizeof(m->source_id), "unit-test/in-memory");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0");
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "hdrwdr=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "hdrwdr=on");
    m->switch_confirmed = true;
    m->start_frame = 0;
    m->frame_count = 1;
    m->warmup_frames = 0;
}

static inline void manifest_add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t w,
                                    uint32_t h, isp_eval_roi_role role)
{
    isp_eval_roi *roi;

    if (m->roi_count >= ISP_EVAL_MAX_ROIS) {
        return;
    }
    roi = &m->rois[m->roi_count];
    memset(roi, 0, sizeof(*roi));
    (void)snprintf(roi->name, sizeof(roi->name), "%s", name);
    roi->x = x;
    roi->y = y;
    roi->width = w;
    roi->height = h;
    roi->role = role;
    ++m->roi_count;
}

static inline void manifest_add_default_rois(isp_eval_manifest *m)
{
    manifest_add_roi(m, "dark", 0, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(m, "bright", 32, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
}

static inline void manifest_add_halo_guard(isp_eval_manifest *m)
{
    manifest_add_roi(m, "halo", 0, 32, 64, 16, ISP_EVAL_ROI_GUARD);
}

static inline void set_luma(test_mem_source *ms, uint32_t x, uint32_t y, int value)
{
    if (value < 0) {
        value = 0;
    }
    if (value > 255) {
        value = 255;
    }
    ms->storage[(size_t)y * (size_t)ms->stride_y + (size_t)x] = (uint8_t)value;
}

static inline void copy_frame(const test_mem_source *src, test_mem_source *dst)
{
    memcpy(dst->storage, src->storage, sizeof(dst->storage));
}

/*
 * Baseline A (limited range 16..235):
 *  - dark ROI [0,32)x[0,32), 4x4-block constant: 40 + 2*bx + 2*by (low contrast)
 *  - bright ROI [32,64)x[0,32), 4x4-block constant: 190 + 2*bx' + by (compressed)
 *  - guard strip y>=32: flat 128
 */
static inline void fill_baseline_frame(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    for (y = 0; y < TEST_H; ++y) {
        for (x = 0; x < TEST_W; ++x) {
            int value;
            if (y < 32u && x < 32u) {
                value = 40 + (int)(x / 4u) * 2 + (int)(y / 4u) * 2;
            } else if (y < 32u) {
                value = 190 + (int)((x - 32u) / 4u) * 2 + (int)(y / 4u);
            } else {
                value = 128;
            }
            set_luma(ms, x, y, value);
        }
    }
}

/*
 * Candidate B: expanded dark gradation/local contrast and expanded bright
 * gradation/local contrast, both inside limited range with no clipping and
 * block-constant values (zero within-block residual noise). Guard strip stays
 * flat 128.
 */
static inline void fill_improved_frame(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    for (y = 0; y < TEST_H; ++y) {
        for (x = 0; x < TEST_W; ++x) {
            int value;
            if (y < 32u && x < 32u) {
                value = 30 + (int)(x / 4u) * 5 + (int)(y / 4u) * 4;
            } else if (y < 32u) {
                value = 180 + (int)((x - 32u) / 4u) * 4 + (int)(y / 4u) * 3;
            } else {
                value = 128;
            }
            set_luma(ms, x, y, value);
        }
    }
}

/* Uniform offset (plain brightening), clamped to the given ceiling. */
static inline void fill_uniform_offset(const test_mem_source *src, test_mem_source *dst, int offset, int ceiling)
{
    uint32_t x;
    uint32_t y;

    copy_frame(src, dst);
    for (y = 0; y < TEST_H; ++y) {
        for (x = 0; x < TEST_W; ++x) {
            int value = (int)src->storage[(size_t)y * src->stride_y + x] + offset;
            if (value > ceiling) {
                value = ceiling;
            }
            set_luma(dst, x, y, value);
        }
    }
}

/* Add zero-mean-per-4x4-block checkerboard noise (+/-amplitude) to dark ROI. */
static inline void fill_dark_noise(const test_mem_source *src, test_mem_source *dst, int amplitude)
{
    uint32_t x;
    uint32_t y;

    copy_frame(src, dst);
    for (y = 0; y < 32u; ++y) {
        for (x = 0; x < 32u; ++x) {
            int base = (int)src->storage[(size_t)y * src->stride_y + x];
            int delta = (((x + y) & 1u) != 0u) ? amplitude : -amplitude;
            set_luma(dst, x, y, base + delta);
        }
    }
}

/* Add zero-mean-per-4x4-block checkerboard noise (+/-amplitude) to bright ROI. */
static inline void fill_bright_noise(const test_mem_source *src, test_mem_source *dst, int amplitude)
{
    uint32_t x;
    uint32_t y;

    copy_frame(src, dst);
    for (y = 0; y < 32u; ++y) {
        for (x = 32u; x < TEST_W; ++x) {
            int base = (int)src->storage[(size_t)y * src->stride_y + x];
            int delta = (((x + y) & 1u) != 0u) ? amplitude : -amplitude;
            set_luma(dst, x, y, base + delta);
        }
    }
}

/* HDR counterexample: dark improves but bright is clipped to the ceiling. */
static inline void fill_hdr_clipped_bright(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    fill_improved_frame(ms);
    for (y = 0; y < 32u; ++y) {
        for (x = 32u; x < TEST_W; ++x) {
            set_luma(ms, x, y, 235);
        }
    }
}

/* WDR counterexample: dark improves but bright detail is flattened. */
static inline void fill_wdr_lost_bright_detail(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    fill_improved_frame(ms);
    for (y = 0; y < 32u; ++y) {
        for (x = 32u; x < TEST_W; ++x) {
            set_luma(ms, x, y, 200);
        }
    }
}

/* Guard strip (y>=32) gets strong 4x4 block checkerboard halo/overshoot. */
static inline void degrade_guard_strip(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    for (y = 32u; y < TEST_H; ++y) {
        for (x = 0; x < TEST_W; ++x) {
            int bx = (int)(x / 4u);
            int by = (int)(y / 4u);
            int value = (((bx + by) & 1) == 0) ? 178 : 78;
            set_luma(ms, x, y, value);
        }
    }
}

static inline const isp_eval_metric_result *find_metric(const isp_eval_module_result *result, const char *id)
{
    size_t i;

    for (i = 0; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static inline double metric_delta(const isp_eval_module_result *result, const char *id)
{
    const isp_eval_metric_result *m = find_metric(result, id);
    if (m == NULL || !m->valid) {
        return 0.0;
    }
    return isp_eval_metric_delta(m);
}

static inline isp_eval_status run_eval(isp_eval_status (*fn)(const isp_eval_eval_input *,
                                                             isp_eval_module_result *, isp_eval_error *),
                                       const isp_eval_manifest *manifest, test_mem_source *arm_a,
                                       test_mem_source *arm_b, isp_eval_module_result *result, isp_eval_error *err)
{
    isp_eval_eval_input input;

    memset(&input, 0, sizeof(input));
    input.manifest = manifest;
    input.arm_a = arm_a != NULL ? &arm_a->source : NULL;
    input.arm_b = arm_b != NULL ? &arm_b->source : NULL;
    isp_eval_error_clear(err);
    memset(result, 0, sizeof(*result));
    return fn(&input, result, err);
}

static inline int test_report(const char *suite_name)
{
    if (g_failures != 0) {
        fprintf(stderr, "%s: %d of %d checks failed\n", suite_name, g_failures, g_checks);
        return 1;
    }
    printf("%s: %d checks passed\n", suite_name, g_checks);
    return 0;
}

#endif /* ISP_EVAL_TEST_HDRWDR_SUPPORT_H */
