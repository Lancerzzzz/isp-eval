/*
 * Sharpness evaluator tests: pure C11, in-memory NV12 sources only.
 * Covers improvement, no change, degradation, over-sharpening cost,
 * overshoot/undershoot, noise amplification, clipping, flat/no-edge
 * invalidity, polarity/orientation, ROI boundaries, padding strides and
 * failure/UNVERIFIED paths.
 */

#include "isp_eval/analysis.h"
#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Minimal in-memory NV12/RGB24 source (no dependency on io / file sources). */
/* ------------------------------------------------------------------------- */

typedef struct test_frame {
    uint8_t *y;
    uint8_t *uv;
} test_frame;

typedef struct test_source {
    isp_eval_source base; /* must be first for ops->close() */
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    test_frame *frames;
    bool fail_next;
} test_source;

static isp_eval_status ts_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const test_source *s = (const test_source *)source->impl;
    (void)err;
    *out_info = s->info;
    return ISP_EVAL_OK;
}

static isp_eval_status ts_reset(isp_eval_source *source, isp_eval_error *err)
{
    test_source *s = (test_source *)source->impl;
    (void)err;
    s->next_index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status ts_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    test_source *s = (test_source *)source->impl;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (s->fail_next) {
        s->fail_next = false;
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "injected_source_read_failure");
    }
    if (s->next_index >= s->actual_frames) {
        return ISP_EVAL_EOF;
    }
    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->format = s->info.format;
    out_frame->width = s->info.width;
    out_frame->height = s->info.height;
    out_frame->data[0] = s->frames[s->next_index].y;
    out_frame->data[1] = s->frames[s->next_index].uv;
    out_frame->stride[0] = s->stride_y;
    out_frame->stride[1] = s->stride_uv;
    out_frame->range = s->info.range;
    out_frame->matrix = s->info.matrix;
    ++s->next_index;
    return ISP_EVAL_OK;
}

static void ts_close(isp_eval_source *source)
{
    test_source *s = (test_source *)source->impl;
    uint32_t i;

    if (s == NULL) {
        return;
    }
    for (i = 0; i < s->actual_frames; ++i) {
        free(s->frames[i].y);
        free(s->frames[i].uv);
    }
    free(s->frames);
    free(s);
}

static const isp_eval_source_ops TS_OPS = {ts_info, ts_reset, ts_next, ts_close};

static test_source *ts_create(uint32_t width, uint32_t height, uint32_t declared_frames, uint32_t actual_frames,
                              uint32_t stride_y, uint32_t stride_uv, isp_eval_pixel_format format)
{
    test_source *s;
    uint32_t i;

    s = (test_source *)calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->base.ops = &TS_OPS;
    s->base.impl = s;
    s->info.format = format;
    s->info.width = width;
    s->info.height = height;
    s->info.frame_count = declared_frames;
    s->info.range = format == ISP_EVAL_PIX_RGB24 ? ISP_EVAL_RANGE_FULL : ISP_EVAL_RANGE_LIMITED;
    s->info.matrix = format == ISP_EVAL_PIX_RGB24 ? ISP_EVAL_MATRIX_RGB : ISP_EVAL_MATRIX_BT709;
    s->actual_frames = actual_frames;
    if (format == ISP_EVAL_PIX_RGB24) {
        s->stride_y = width * 3u;
        s->stride_uv = 0u;
    } else {
        s->stride_y = stride_y;
        s->stride_uv = stride_uv;
    }
    s->frames = (test_frame *)calloc(actual_frames > 0u ? actual_frames : 1u, sizeof(*s->frames));
    if (s->frames == NULL) {
        free(s);
        return NULL;
    }
    for (i = 0; i < actual_frames; ++i) {
        size_t y_size = (size_t)s->stride_y * (size_t)height;
        uint32_t row;
        s->frames[i].y = (uint8_t *)malloc(y_size);
        if (s->frames[i].y == NULL) {
            ts_close(&s->base);
            return NULL;
        }
        /* Padding bytes outside the valid width stay 0xCD sentinels. */
        memset(s->frames[i].y, 0xCD, y_size);
        for (row = 0; row < height; ++row) {
            memset(s->frames[i].y + (size_t)row * (size_t)s->stride_y, 128,
                   format == ISP_EVAL_PIX_RGB24 ? (size_t)width * 3u : (size_t)width);
        }
        if (format == ISP_EVAL_PIX_NV12) {
            size_t uv_size = (size_t)s->stride_uv * (size_t)(height / 2u);
            s->frames[i].uv = (uint8_t *)malloc(uv_size);
            if (s->frames[i].uv == NULL) {
                ts_close(&s->base);
                return NULL;
            }
            memset(s->frames[i].uv, 0xAB, uv_size);
        }
    }
    return s;
}

static test_source *ts_create_nv12(uint32_t width, uint32_t height, uint32_t frames, uint32_t stride_y,
                                   uint32_t stride_uv)
{
    return ts_create(width, height, frames, frames, stride_y, stride_uv, ISP_EVAL_PIX_NV12);
}

static void ts_free(test_source *s)
{
    if (s != NULL) {
        isp_eval_source_close(&s->base);
    }
}

/* ------------------------------------------------------------------------- */
/* Test checks, manifest and scene construction helpers.                     */
/* ------------------------------------------------------------------------- */

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                                  \
    } while (0)

#define REQUIRE(cond)                                                                      \
    do {                                                                                   \
        int require_ok = (cond) ? 1 : 0;                                                   \
        CHECK(require_ok);                                                                 \
        if (!require_ok) {                                                                 \
            return 1;                                                                      \
        }                                                                                  \
    } while (0)

#define TEST_W 48u
#define TEST_H 32u

static uint8_t clamp_u8(double v)
{
    if (v <= 0.0) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (uint8_t)(v + 0.5);
}

static void manifest_setup(isp_eval_manifest *m, uint32_t width, uint32_t height, uint32_t source_frames,
                           uint32_t start_frame, uint32_t frame_count, uint32_t warmup_frames)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_sharpness_test");
    m->module = ISP_EVAL_MODULE_SHARPNESS;
    (void)snprintf(m->scene, sizeof(m->scene), "test_edge_scene");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/sharpness");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu",
                   (unsigned long)(source_frames > 0u ? source_frames - 1u : 0u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "sharpness=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "sharpness=on");
    m->switch_confirmed = true;
    m->start_frame = start_frame;
    m->frame_count = frame_count;
    m->warmup_frames = warmup_frames;
    m->arm_a.format = ISP_EVAL_PIX_NV12;
    m->arm_a.width = width;
    m->arm_a.height = height;
    m->arm_a.frames = source_frames;
    m->arm_a.stride_y = width;
    m->arm_a.stride_uv = width;
    m->arm_a.range = ISP_EVAL_RANGE_LIMITED;
    m->arm_a.matrix = ISP_EVAL_MATRIX_BT709;
    m->arm_b = m->arm_a;
}

static void manifest_add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t width,
                             uint32_t height, isp_eval_roi_role role)
{
    isp_eval_roi *roi;

    if (m->roi_count >= ISP_EVAL_MAX_ROIS) {
        return;
    }
    roi = &m->rois[m->roi_count++];
    memset(roi, 0, sizeof(*roi));
    (void)snprintf(roi->name, sizeof(roi->name), "%s", name);
    roi->x = x;
    roi->y = y;
    roi->width = width;
    roi->height = height;
    roi->role = role;
}

static isp_eval_status eval_run(const isp_eval_manifest *m, test_source *a, test_source *b,
                                isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_eval_input input;

    memset(&input, 0, sizeof(input));
    input.manifest = m;
    input.arm_a = a != NULL ? &a->base : NULL;
    input.arm_b = b != NULL ? &b->base : NULL;
    isp_eval_error_clear(err);
    return isp_eval_eval_sharpness(&input, out, err);
}

static const isp_eval_metric_result *metric_by_id(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

static void fill_rect_y(uint8_t *y, uint32_t stride, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                        uint8_t value)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < h; ++dy) {
        uint8_t *row = y + (size_t)(y0 + dy) * (size_t)stride + (size_t)x0;
        for (dx = 0; dx < w; ++dx) {
            row[dx] = value;
        }
    }
}

/* Vertical edge inside an ROI: x <= a takes left level, x >= b right level. */
static void draw_v_edge(uint8_t *y, uint32_t stride, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh,
                        uint32_t a, uint32_t b, double left, double right)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < rh; ++dy) {
        uint8_t *row = y + (size_t)(ry + dy) * (size_t)stride + (size_t)rx;
        for (dx = 0; dx < rw; ++dx) {
            double v;
            if (dx <= a) {
                v = left;
            } else if (dx >= b) {
                v = right;
            } else {
                double t = (double)(dx - a) / (double)(b - a);
                v = left + (right - left) * t;
            }
            row[dx] = clamp_u8(v);
        }
    }
}

/* Horizontal edge inside an ROI: y <= a takes top level, y >= b bottom level. */
static void draw_h_edge(uint8_t *y, uint32_t stride, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh,
                        uint32_t a, uint32_t b, double top, double bottom)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < rh; ++dy) {
        uint8_t *row = y + (size_t)(ry + dy) * (size_t)stride + (size_t)rx;
        for (dx = 0; dx < rw; ++dx) {
            double v;
            if (dy <= a) {
                v = top;
            } else if (dy >= b) {
                v = bottom;
            } else {
                double t = (double)(dy - a) / (double)(b - a);
                v = top + (bottom - top) * t;
            }
            row[dx] = clamp_u8(v);
        }
    }
}

/* B = clamp(A + amount * (A - box5(A))) inside the ROI (horizontal 5-tap box). */
static void apply_unsharp_v(const uint8_t *a_y, uint32_t a_stride, uint8_t *b_y, uint32_t b_stride, uint32_t rx,
                            uint32_t ry, uint32_t rw, uint32_t rh, double amount)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < rh; ++dy) {
        const uint8_t *arow = a_y + (size_t)(ry + dy) * (size_t)a_stride + (size_t)rx;
        uint8_t *brow = b_y + (size_t)(ry + dy) * (size_t)b_stride + (size_t)rx;
        for (dx = 0; dx < rw; ++dx) {
            double sum = 0.0;
            double a = (double)arow[dx];
            int k;
            for (k = -2; k <= 2; ++k) {
                int xx = (int)dx + k;
                if (xx < 0) {
                    xx = 0;
                } else if ((uint32_t)xx >= rw) {
                    xx = (int)rw - 1;
                }
                sum += (double)arow[xx];
            }
            brow[dx] = clamp_u8(a + amount * (a - sum / 5.0));
        }
    }
}

/* B = clamp(pivot + (A - pivot) * gain) inside the ROI. */
static void apply_contrast_stretch(const uint8_t *a_y, uint32_t a_stride, uint8_t *b_y, uint32_t b_stride,
                                   uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh, double gain, double pivot)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < rh; ++dy) {
        const uint8_t *arow = a_y + (size_t)(ry + dy) * (size_t)a_stride + (size_t)rx;
        uint8_t *brow = b_y + (size_t)(ry + dy) * (size_t)b_stride + (size_t)rx;
        for (dx = 0; dx < rw; ++dx) {
            double v = pivot + ((double)arow[dx] - pivot) * gain;
            brow[dx] = clamp_u8(v);
        }
    }
}

static uint32_t noise_hash(uint32_t x, uint32_t y, uint32_t seed)
{
    uint32_t h = (x + 1u) * 374761393u ^ (y + 1u) * 668265263u ^ (seed + 0x9E3779B9u);
    h ^= h >> 13;
    h *= 1274126177u;
    h ^= h >> 16;
    return h;
}

/*
 * Fill both arms' guard ROI with deterministic flat noise. A value is
 * 128 + n, B value is 128 + scale_b * n with the same n pattern.
 */
static void fill_guard_noise_pair(test_source *a, test_source *b, uint32_t rx, uint32_t ry, uint32_t rw,
                                  uint32_t rh, int amp, int scale_b, uint32_t seed)
{
    uint8_t *ay = a->frames[0].y;
    uint8_t *by = b->frames[0].y;
    uint32_t dy;
    uint32_t dx;
    uint32_t range = (uint32_t)(2 * amp + 1);

    for (dy = 0; dy < rh; ++dy) {
        uint8_t *arow = ay + (size_t)(ry + dy) * (size_t)a->stride_y + (size_t)rx;
        uint8_t *brow = by + (size_t)(ry + dy) * (size_t)b->stride_y + (size_t)rx;
        for (dx = 0; dx < rw; ++dx) {
            uint32_t h = noise_hash(rx + dx, ry + dy, seed);
            int n = amp > 0 ? (int)(h % range) - amp : 0;
            arow[dx] = clamp_u8(128.0 + (double)n);
            brow[dx] = clamp_u8(128.0 + (double)(scale_b * n));
        }
    }
}

static void add_standard_rois(isp_eval_manifest *m)
{
    manifest_add_roi(m, "edge", 0u, 0u, 32u, 32u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(m, "flat", 32u, 0u, 16u, 32u, ISP_EVAL_ROI_GUARD);
}

static int check_common_metric_metadata(const isp_eval_module_result *r)
{
    const isp_eval_metric_result *m;

    REQUIRE(r->module != ISP_EVAL_MODULE_UNKNOWN);
    REQUIRE(r->module == ISP_EVAL_MODULE_SHARPNESS);
    REQUIRE(strcmp(isp_eval_module_name(r->module), "sharpness") == 0);
    REQUIRE(r->metric_count == 6u);

    m = metric_by_id(r, "edge_width_10_90");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
    REQUIRE(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    REQUIRE(strcmp(m->unit, "px") == 0);

    m = metric_by_id(r, "edge_contrast");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    REQUIRE(m->direction == ISP_EVAL_DIR_NONE);
    REQUIRE(strcmp(m->unit, "Y code") == 0);

    m = metric_by_id(r, "edge_overshoot");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    REQUIRE(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    REQUIRE(strcmp(m->unit, "ratio") == 0);

    m = metric_by_id(r, "edge_undershoot");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    REQUIRE(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    REQUIRE(strcmp(m->unit, "ratio") == 0);

    m = metric_by_id(r, "primary_clip_fraction");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    REQUIRE(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    REQUIRE(strcmp(m->unit, "fraction") == 0);

    m = metric_by_id(r, "guard_noise_sigma");
    REQUIRE(m != NULL);
    REQUIRE(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    REQUIRE(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    REQUIRE(strcmp(m->unit, "Y code") == 0);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                     */
/* ------------------------------------------------------------------------- */

/* Improvement: A wide linear ramp, B sharp step, clean guard noise unchanged. */
static int test_improvement_clean(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *contrast;
    const isp_eval_metric_result *over;
    const isp_eval_metric_result *under;
    const isp_eval_metric_result *clip;
    const isp_eval_metric_result *noise;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);

    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 7u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    if (check_common_metric_metadata(&r) != 0) {
        ts_free(a);
        ts_free(b);
        return 1;
    }
    width = metric_by_id(&r, "edge_width_10_90");
    contrast = metric_by_id(&r, "edge_contrast");
    over = metric_by_id(&r, "edge_overshoot");
    under = metric_by_id(&r, "edge_undershoot");
    clip = metric_by_id(&r, "primary_clip_fraction");
    noise = metric_by_id(&r, "guard_noise_sigma");

    REQUIRE(width->valid);
    REQUIRE(contrast->valid);
    REQUIRE(over->valid);
    REQUIRE(under->valid);
    REQUIRE(clip->valid);
    REQUIRE(noise->valid);
    CHECK(fabs(width->a_value - 6.4) < 0.12);
    CHECK(fabs(width->b_value - 0.8) < 0.05);
    CHECK(width->b_value < width->a_value);
    CHECK(fabs(contrast->a_value - 188.0) < 1.0);
    CHECK(fabs(contrast->b_value - 188.0) < 1.0);
    CHECK(over->a_value < 0.02 && over->b_value < 0.02);
    CHECK(under->a_value < 0.02 && under->b_value < 0.02);
    CHECK(clip->a_value == 0.0 && clip->b_value == 0.0);
    CHECK(noise->a_value > 0.5 && fabs(noise->b_value - noise->a_value) < 1e-9);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(r.verdict_reason, "target_improved") == 0);
    CHECK(strstr(r.side_effect_note, "clean:") != NULL);

    ts_free(a);
    ts_free(b);
    return 0;
}

/* No change: A and B identical, plus contrast-only stretch must not be improved. */
static int test_no_change_and_contrast_masquerade(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *contrast;

    /* Identical arms. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 11u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    CHECK(fabs(width->a_value - width->b_value) < 1e-12);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(r.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ts_free(a);
    ts_free(b);

    /* Pure contrast stretch: same normalized width, higher contrast, not improved. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 60.0, 160.0);
    apply_contrast_stretch(a->frames[0].y, a->stride_y, b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 1.5, 128.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 13u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    contrast = metric_by_id(&r, "edge_contrast");
    REQUIRE(width != NULL && contrast != NULL);
    REQUIRE(width->valid && contrast->valid);
    CHECK(fabs(width->a_value - 4.0) < 0.1);
    CHECK(fabs(width->b_value - width->a_value) < 0.05);
    CHECK(contrast->b_value > contrast->a_value + 30.0);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(r.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED && r.verdict != ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    ts_free(a);
    ts_free(b);

    /* Clipped contrast stretch: cost detected, still never improved. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 60.0, 160.0);
    apply_contrast_stretch(a->frames[0].y, a->stride_y, b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 3.0, 128.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 17u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    {
        const isp_eval_metric_result *clip = metric_by_id(&r, "primary_clip_fraction");
        REQUIRE(clip != NULL && clip->valid);
        CHECK(clip->b_value > 0.1);
        CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strcmp(r.verdict_reason, "anti_misjudgment:contrast_inflation") == 0);
        CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED && r.verdict != ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    }
    ts_free(a);
    ts_free(b);

    /* Falling-polarity pure contrast stretch: width unchanged, not improved. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 160.0, 60.0);
    apply_contrast_stretch(a->frames[0].y, a->stride_y, b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 1.5, 128.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 14u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    contrast = metric_by_id(&r, "edge_contrast");
    REQUIRE(width != NULL && contrast != NULL);
    REQUIRE(width->valid && contrast->valid);
    CHECK(fabs(width->a_value - 4.0) < 0.1);
    CHECK(fabs(width->b_value - width->a_value) < 0.05);
    CHECK(contrast->b_value > contrast->a_value + 30.0);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(r.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED && r.verdict != ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    ts_free(a);
    ts_free(b);
    return 0;
}

/*
 * Regression for the edbd6a0 synthetic_sharpness_sidefx ROI geometry:
 * primary ROI (width 16) has only 4 low/high plateau pixels in A and in B
 * the 8-pixel bright half is entirely overshoot (220) with no steady 184
 * plateau inside the ROI. ROI-local contrast genuinely rises 112 -> 148,
 * overshoot/undershoot are zero by definition, and the anti-misjudgment
 * contrast_inflation rule must keep the result unverified (never improved)
 * while the guard noise cost is still reported.
 */
static int test_sidefx_roi_without_steady_plateau_not_improved(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *contrast;
    const isp_eval_metric_result *over;
    const isp_eval_metric_result *under;
    const isp_eval_metric_result *clip;
    const isp_eval_metric_result *noise;
    uint32_t dy;
    uint32_t dx;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "edge", 0u, 0u, 16u, 32u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 16u, 0u, 32u, 32u, ISP_EVAL_ROI_GUARD);

    for (dy = 0; dy < 32u; ++dy) {
        uint8_t *arow = a->frames[0].y + (size_t)dy * (size_t)a->stride_y;
        uint8_t *brow = b->frames[0].y + (size_t)dy * (size_t)b->stride_y;
        for (dx = 0; dx < 16u; ++dx) {
            double va;
            if (dx <= 3u) {
                va = 72.0;
            } else if (dx >= 12u) {
                va = 184.0;
            } else {
                va = 79.0 + (double)(dx - 4u) * 14.0;
            }
            arow[dx] = clamp_u8(va);
            brow[dx] = dx < 8u ? 72u : 220u;
        }
        for (dx = 16u; dx < 48u; ++dx) {
            uint32_t n;
            arow[dx] = 184u;
            if (dx <= 23u) {
                brow[dx] = clamp_u8(216.0 - (double)(dx - 16u) * 4.0);
            } else {
                n = noise_hash(dx, dy, 0x7401u) % 15u;
                brow[dx] = clamp_u8(184.0 + (double)((int)n - 7));
            }
        }
    }

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    contrast = metric_by_id(&r, "edge_contrast");
    over = metric_by_id(&r, "edge_overshoot");
    under = metric_by_id(&r, "edge_undershoot");
    clip = metric_by_id(&r, "primary_clip_fraction");
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(width != NULL && contrast != NULL && over != NULL && under != NULL && clip != NULL && noise != NULL);
    REQUIRE(width->valid && contrast->valid && over->valid && under->valid && clip->valid && noise->valid);
    CHECK(fabs(width->a_value - 6.4) < 0.12);
    CHECK(fabs(width->b_value - 0.8) < 0.05);
    CHECK(fabs(contrast->a_value - 112.0) < 0.5);
    CHECK(fabs(contrast->b_value - 148.0) < 0.5);
    CHECK(over->a_value == 0.0 && over->b_value == 0.0);
    CHECK(under->a_value == 0.0 && under->b_value == 0.0);
    CHECK(clip->a_value == 0.0 && clip->b_value == 0.0);
    CHECK(noise->a_value == 0.0);
    CHECK(noise->b_value > 1.5);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(r.verdict_reason, "anti_misjudgment:contrast_inflation") == 0);
    CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED && r.verdict != ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strstr(r.side_effect_note, "noise") != NULL);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Degradation: B is blurred relative to A. */
static int test_degradation_blur(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 11u, 21u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 19u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    CHECK(fabs(width->a_value - 0.8) < 0.05);
    CHECK(fabs(width->b_value - 8.0) < 0.15);
    CHECK(width->b_value > width->a_value);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(r.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(r.verdict_reason, "target_outcome_worse") == 0);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    ts_free(a);
    ts_free(b);
    return 0;
}

/* Over-sharpening: width improves, but overshoot+undershoot cost is detected. */
static int test_oversharpening_ringing_cost(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *over;
    const isp_eval_metric_result *under;
    const isp_eval_metric_result *noise;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 48.0, 208.0);
    apply_unsharp_v(a->frames[0].y, a->stride_y, b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 1.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 23u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    over = metric_by_id(&r, "edge_overshoot");
    under = metric_by_id(&r, "edge_undershoot");
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(width != NULL && over != NULL && under != NULL && noise != NULL);
    REQUIRE(width->valid && over->valid && under->valid && noise->valid);
    CHECK(fabs(width->a_value - 4.0) < 0.12);
    CHECK(width->b_value < width->a_value - 0.2);
    CHECK(over->a_value < 0.02);
    CHECK(over->b_value >= 0.08);
    CHECK(over->b_value - over->a_value >= 0.02);
    CHECK(under->a_value < 0.02);
    CHECK(under->b_value >= 0.08);
    CHECK(under->b_value - under->a_value >= 0.02);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(r.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(strstr(r.side_effect_note, "overshoot") != NULL);
    CHECK(strstr(r.side_effect_note, "undershoot") != NULL);

    ts_free(a);
    ts_free(b);
    return 0;
}

/* Noise amplification in the flat guard region is a side-effect cost. */
static int test_noise_amplification_cost(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *noise;
    const isp_eval_metric_result *width;

    /* Same sharp edge, guard noise doubled -> target unchanged, verdict worse. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 4, 2, 29u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(noise != NULL && noise->valid);
    CHECK(noise->a_value > 0.5);
    CHECK(noise->b_value - noise->a_value >= 1.0);
    CHECK((noise->b_value - noise->a_value) / noise->a_value >= 0.25);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(r.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    CHECK(strstr(r.side_effect_note, "noise") != NULL);
    ts_free(a);
    ts_free(b);

    /* Sharper edge + amplified guard noise -> improved_with_cost. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 14u, 17u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 4, 2, 31u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(width != NULL && noise != NULL);
    REQUIRE(width->valid && noise->valid);
    CHECK(width->b_value < width->a_value);
    CHECK(noise->b_value > noise->a_value);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strstr(r.side_effect_note, "noise") != NULL);
    ts_free(a);
    ts_free(b);

    /* Zero-baseline guard: flat constant guard in A, noise only in B. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 33u);
    fill_rect_y(a->frames[0].y, a->stride_y, 32u, 0u, 16u, 32u, 128u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(noise != NULL && noise->valid);
    CHECK(noise->a_value <= 0.5);
    CHECK(noise->b_value - noise->a_value >= 1.5);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(r.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Clipping at raw Y 0/255 in the primary ROI is a side-effect cost. */
static int test_clipping_cost(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *clip;
    const isp_eval_metric_result *over;
    const isp_eval_metric_result *width;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 13u, 18u, 16.0, 235.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 16.0, 255.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 37u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    clip = metric_by_id(&r, "primary_clip_fraction");
    over = metric_by_id(&r, "edge_overshoot");
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(clip != NULL && over != NULL && width != NULL);
    REQUIRE(clip->valid && over->valid && width->valid);
    CHECK(clip->a_value == 0.0);
    CHECK(clip->b_value > 0.4);
    CHECK(over->b_value < 0.02);
    CHECK(width->b_value < width->a_value);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strstr(r.side_effect_note, "clip") != NULL);

    ts_free(a);
    ts_free(b);
    return 0;
}

/* Flat/no-edge/insufficient-evidence primaries must never judge improvement. */
static int test_flat_and_insufficient_edges(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;

    /* Both flat. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    fill_rect_y(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 128u);
    fill_rect_y(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 128u);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 41u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL);
    CHECK(!width->valid);
    CHECK(strcmp(width->invalid_reason, "no_valid_edges") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(r.verdict_reason, "no_valid_edges") == 0);
    CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    {
        const isp_eval_metric_result *clip = metric_by_id(&r, "primary_clip_fraction");
        const isp_eval_metric_result *noise = metric_by_id(&r, "guard_noise_sigma");
        REQUIRE(clip != NULL && noise != NULL);
        CHECK(clip->valid);
        CHECK(noise->valid);
    }
    ts_free(a);
    ts_free(b);

    /* A flat, B has a strong edge: B-only edge cannot create an improvement. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    fill_rect_y(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 128u);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 16.0, 240.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 43u);

    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strcmp(width->invalid_reason, "no_valid_edges") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    ts_free(a);
    ts_free(b);

    /* Noise-only primary (no edge contrast >= 32). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    fill_guard_noise_pair(a, b, 0u, 0u, 32u, 32u, 3, 1, 47u);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 53u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strcmp(width->invalid_reason, "no_valid_edges") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    ts_free(a);
    ts_free(b);

    /* Fewer than 4 paired edges (2x2 primary with one vertical step -> 2 rows). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "tiny", 0u, 0u, 2u, 2u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 32u, 0u, 16u, 32u, ISP_EVAL_ROI_GUARD);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 2u, 2u, 0u, 1u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 2u, 2u, 0u, 1u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 59u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strcmp(width->invalid_reason, "insufficient_valid_edges") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    ts_free(a);
    ts_free(b);

    /* B destroys A's edge completely: must not be improved. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    fill_rect_y(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 128u);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 61u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strcmp(width->invalid_reason, "b_edge_transition_lost") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(r.verdict != ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* 1x1 primary ROI: no gradient, invalid not improved. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "pixel", 0u, 0u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 32u, 0u, 16u, 32u, ISP_EVAL_ROI_GUARD);
    a->frames[0].y[0] = 32u;
    b->frames[0].y[0] = 220u;
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 67u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strcmp(width->invalid_reason, "no_valid_edges") == 0);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Both edge polarities and both scan orientations behave symmetrically. */
static int test_polarity_and_orientation(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    double rising_wa = 0.0;
    double rising_wb = 0.0;
    double falling_wa = 0.0;
    double falling_wb = 0.0;

    /* Dark -> bright vertical edge (rising). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 71u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    rising_wa = width->a_value;
    rising_wb = width->b_value;
    CHECK(fabs(rising_wa - 6.4) < 0.12);
    CHECK(fabs(rising_wb - 0.8) < 0.05);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* Bright -> dark vertical edge (falling). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 220.0, 32.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 220.0, 32.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 73u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    falling_wa = width->a_value;
    falling_wb = width->b_value;
    CHECK(fabs(falling_wa - rising_wa) < 1e-9);
    CHECK(fabs(falling_wb - rising_wb) < 1e-9);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* Horizontal dark -> bright edge (vertical scan). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_h_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_h_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 79u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    CHECK(fabs(width->a_value - rising_wa) < 1e-9);
    CHECK(fabs(width->b_value - rising_wb) < 1e-9);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* Horizontal bright -> dark edge (vertical scan). */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    draw_h_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 220.0, 32.0);
    draw_h_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 220.0, 32.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 83u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && width->valid);
    CHECK(fabs(width->a_value - rising_wa) < 1e-9);
    CHECK(fabs(width->b_value - rising_wb) < 1e-9);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Two edges per scanline (one rising, one falling) are paired and pooled. */
static int test_two_edges_per_scanline(void)
{
    test_source *a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    test_source *b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *contrast;
    uint32_t dy;
    uint32_t dx;

    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    for (dy = 0; dy < 32u; ++dy) {
        uint8_t *arow = a->frames[0].y + (size_t)dy * (size_t)a->stride_y;
        uint8_t *brow = b->frames[0].y + (size_t)dy * (size_t)b->stride_y;
        for (dx = 0; dx < 32u; ++dx) {
            double va;
            double vb;
            if (dx <= 3u) {
                va = 32.0;
            } else if (dx >= 9u && dx <= 20u) {
                va = 220.0;
            } else if (dx >= 26u) {
                va = 32.0;
            } else if (dx < 9u) {
                va = 32.0 + 188.0 * (double)(dx - 3u) / 6.0;
            } else {
                va = 220.0 - 188.0 * (double)(dx - 20u) / 6.0;
            }
            if (dx <= 4u) {
                vb = 32.0;
            } else if (dx >= 8u && dx <= 21u) {
                vb = 220.0;
            } else if (dx >= 25u) {
                vb = 32.0;
            } else if (dx < 8u) {
                vb = 32.0 + 188.0 * (double)(dx - 4u) / 4.0;
            } else {
                vb = 220.0 - 188.0 * (double)(dx - 21u) / 4.0;
            }
            arow[dx] = clamp_u8(va);
            brow[dx] = clamp_u8(vb);
        }
    }
    fill_guard_noise_pair(a, b, 32u, 0u, 16u, 32u, 3, 1, 89u);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    contrast = metric_by_id(&r, "edge_contrast");
    REQUIRE(width != NULL && contrast != NULL);
    REQUIRE(width->valid && contrast->valid);
    /* Ramp widths: A 0.8*6=4.8, B 0.8*4=3.2 (both edges symmetric per row). */
    CHECK(fabs(width->a_value - 4.8) < 0.15);
    CHECK(fabs(width->b_value - 3.2) < 0.15);
    CHECK(width->b_value < width->a_value);
    CHECK(fabs(contrast->a_value - 188.0) < 1.0);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Padding stride, A/B different strides, ROI isolation and edge/corner ROIs. */
static int test_padding_stride_and_boundaries(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r_ref;
    isp_eval_module_result r_pad;
    isp_eval_error err;
    const isp_eval_metric_result *w_ref;
    const isp_eval_metric_result *w_pad;
    const isp_eval_metric_result *n_ref;
    const isp_eval_metric_result *n_pad;
    const isp_eval_metric_result *c_ref;
    const isp_eval_metric_result *c_pad;

    /* Tight stride reference scene. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "edge", 0u, 0u, 32u, 32u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 32u, 0u, 8u, 32u, ISP_EVAL_ROI_GUARD);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 32u, 0u, 8u, 32u, 3, 1, 97u);
    REQUIRE(eval_run(&m, a, b, &r_ref, &err) == ISP_EVAL_OK);
    w_ref = metric_by_id(&r_ref, "edge_width_10_90");
    n_ref = metric_by_id(&r_ref, "guard_noise_sigma");
    c_ref = metric_by_id(&r_ref, "primary_clip_fraction");
    REQUIRE(w_ref != NULL && n_ref != NULL && c_ref != NULL);
    REQUIRE(w_ref->valid && n_ref->valid && c_ref->valid);
    ts_free(a);
    ts_free(b);

    /*
     * Padded stride: A stride_y=64/uv=64, B stride_y=56/uv=60, padding filled
     * with contrasting sentinel bytes. Guard ROI is [32,0,8,32], so x=40..47
     * is valid frame area outside both ROIs and is poisoned with 0/255 to
     * verify ROIs are strictly isolated.
     */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, 64u, 64u);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, 56u, 60u);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "edge", 0u, 0u, 32u, 32u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 32u, 0u, 8u, 32u, ISP_EVAL_ROI_GUARD);
    {
        uint32_t y;
        draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
        draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
        fill_guard_noise_pair(a, b, 32u, 0u, 8u, 32u, 3, 1, 97u);
        for (y = 0; y < TEST_H; ++y) {
            uint8_t *arow = a->frames[0].y + (size_t)y * (size_t)a->stride_y;
            uint8_t *brow = b->frames[0].y + (size_t)y * (size_t)b->stride_y;
            memset(arow + 40u, (y % 2u) == 0u ? 0x00u : 0xFFu, 8u);
            memset(brow + 40u, (y % 2u) == 0u ? 0xFFu : 0x00u, 8u);
            memset(arow + TEST_W, (y % 2u) == 0u ? 0xFFu : 0x00u, (size_t)(a->stride_y - TEST_W));
            memset(brow + TEST_W, (y % 2u) == 0u ? 0x00u : 0xFFu, (size_t)(b->stride_y - TEST_W));
        }
    }
    REQUIRE(eval_run(&m, a, b, &r_pad, &err) == ISP_EVAL_OK);
    w_pad = metric_by_id(&r_pad, "edge_width_10_90");
    n_pad = metric_by_id(&r_pad, "guard_noise_sigma");
    c_pad = metric_by_id(&r_pad, "primary_clip_fraction");
    REQUIRE(w_pad != NULL && n_pad != NULL && c_pad != NULL);
    REQUIRE(w_pad->valid && n_pad->valid && c_pad->valid);
    CHECK(fabs(w_pad->a_value - w_ref->a_value) < 1e-9);
    CHECK(fabs(w_pad->b_value - w_ref->b_value) < 1e-9);
    CHECK(fabs(n_pad->a_value - n_ref->a_value) < 1e-9);
    CHECK(fabs(n_pad->b_value - n_ref->b_value) < 1e-9);
    CHECK(c_pad->a_value == c_ref->a_value && c_pad->b_value == c_ref->b_value);
    CHECK(r_pad.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* ROI at bottom-right frame corner, edge near ROI border. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "corner", 40u, 24u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD);
    draw_v_edge(a->frames[0].y, a->stride_y, 40u, 24u, 8u, 8u, 2u, 6u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 40u, 24u, 8u, 8u, 3u, 4u, 32.0, 220.0);
    fill_guard_noise_pair(a, b, 0u, 0u, 16u, 16u, 3, 1, 101u);
    REQUIRE(eval_run(&m, a, b, &r_ref, &err) == ISP_EVAL_OK);
    w_ref = metric_by_id(&r_ref, "edge_width_10_90");
    REQUIRE(w_ref != NULL && w_ref->valid);
    CHECK(fabs(w_ref->a_value - 3.2) < 0.2);
    CHECK(fabs(w_ref->b_value - 0.8) < 0.1);
    CHECK(r_ref.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);
    return 0;
}

/* Missing/invalid guard, missing primary, unsupported format/frame count, warmup. */
static int test_guard_and_failure_paths(void)
{
    test_source *a;
    test_source *b;
    isp_eval_manifest m;
    isp_eval_module_result r;
    isp_eval_error err;
    const isp_eval_metric_result *width;
    const isp_eval_metric_result *noise;

    /* Missing guard: target improves but side effect unmeasured -> unverified. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "edge", 0u, 0u, 32u, 32u, ISP_EVAL_ROI_PRIMARY);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(width != NULL && noise != NULL);
    CHECK(width->valid);
    CHECK(r.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(!noise->valid);
    CHECK(strcmp(noise->invalid_reason, "missing_roi:guard") == 0);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(r.verdict_reason, "side_effect_not_measured") == 0);
    ts_free(a);
    ts_free(b);

    /* 1x1 guard: no adjacent pixel pairs -> noise unmeasured -> unverified. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "edge", 0u, 0u, 32u, 32u, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&m, "flat", 40u, 0u, 1u, 1u, ISP_EVAL_ROI_GUARD);
    draw_v_edge(a->frames[0].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[0].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(noise != NULL && !noise->valid);
    CHECK(strcmp(noise->invalid_reason, "no_guard_noise_samples") == 0);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(r.verdict_reason, "side_effect_not_measured") == 0);
    ts_free(a);
    ts_free(b);

    /* Missing primary ROI: pair_reader_open rejects before analysis. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    manifest_add_roi(&m, "flat", 32u, 0u, 16u, 32u, ISP_EVAL_ROI_GUARD);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    CHECK(strstr(width->invalid_reason, "missing_primary_roi") != NULL);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    ts_free(a);
    ts_free(b);

    /* switch_confirmed = false. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    m.switch_confirmed = false;
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "switch_not_confirmed") != NULL);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    ts_free(a);
    ts_free(b);

    /* Unsupported format (RGB24). */
    a = ts_create(TEST_W, TEST_H, 1u, 1u, TEST_W, TEST_W, ISP_EVAL_PIX_RGB24);
    b = ts_create(TEST_W, TEST_H, 1u, 1u, TEST_W, TEST_W, ISP_EVAL_PIX_RGB24);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "unsupported_format") != NULL);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    ts_free(a);
    ts_free(b);

    /* Unsupported multi-frame manifest. */
    a = ts_create_nv12(TEST_W, TEST_H, 2u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 2u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 2u, 0u, 2u, 0u);
    add_standard_rois(&m);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "unsupported_frame_count") != NULL);
    ts_free(a);
    ts_free(b);

    /* Source truncated before expected frame. */
    a = ts_create(TEST_W, TEST_H, 1u, 0u, TEST_W, TEST_W, ISP_EVAL_PIX_NV12);
    b = ts_create(TEST_W, TEST_H, 1u, 0u, TEST_W, TEST_W, ISP_EVAL_PIX_NV12);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "source_eof_before_expected_frame") != NULL);
    width = metric_by_id(&r, "edge_width_10_90");
    REQUIRE(width != NULL && !width->valid);
    ts_free(a);
    ts_free(b);

    /* Injected read failure. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    a->fail_next = true;
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "injected_source_read_failure") != NULL);
    ts_free(a);
    ts_free(b);

    /* Warmup skipped: frame 0 is flat garbage, frame 1 holds the scene. */
    a = ts_create_nv12(TEST_W, TEST_H, 2u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 2u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 2u, 1u, 1u, 1u);
    add_standard_rois(&m);
    draw_v_edge(a->frames[1].y, a->stride_y, 0u, 0u, 32u, 32u, 12u, 20u, 32.0, 220.0);
    draw_v_edge(b->frames[1].y, b->stride_y, 0u, 0u, 32u, 32u, 15u, 16u, 32.0, 220.0);
    {
        uint32_t dy;
        for (dy = 0; dy < 32u; ++dy) {
            uint8_t *arow = a->frames[0].y + (size_t)dy * (size_t)a->stride_y;
            uint8_t *brow = b->frames[0].y + (size_t)dy * (size_t)b->stride_y;
            memset(arow, 0, 32u);
            memset(brow, 255, 32u);
        }
        /* Frame 0 guard region is flat; frame 1 guard noise is shared. */
        fill_rect_y(a->frames[1].y, a->stride_y, 32u, 0u, 16u, 32u, 128u);
        fill_rect_y(b->frames[1].y, b->stride_y, 32u, 0u, 16u, 32u, 128u);
    }
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    width = metric_by_id(&r, "edge_width_10_90");
    noise = metric_by_id(&r, "guard_noise_sigma");
    REQUIRE(width != NULL && noise != NULL);
    REQUIRE(width->valid && noise->valid);
    CHECK(fabs(width->a_value - 6.4) < 0.12);
    CHECK(fabs(width->b_value - 0.8) < 0.05);
    CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    ts_free(a);
    ts_free(b);

    /* API misuse: null out / null input are hard errors. */
    {
        isp_eval_error e;
        isp_eval_module_result res;
        REQUIRE(isp_eval_eval_sharpness(NULL, &res, &e) == ISP_EVAL_ERR_INVALID_ARG);
        REQUIRE(isp_eval_eval_sharpness(NULL, NULL, &e) == ISP_EVAL_ERR_INVALID_ARG);
    }

    /* Missing manifest and A/B dimension mismatch -> UNVERIFIED. */
    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    REQUIRE(a != NULL && b != NULL);
    add_standard_rois(&m);
    {
        isp_eval_eval_input input;
        isp_eval_error e;
        memset(&input, 0, sizeof(input));
        input.manifest = NULL;
        input.arm_a = &a->base;
        input.arm_b = &b->base;
        REQUIRE(isp_eval_eval_sharpness(&input, &r, &e) == ISP_EVAL_OK);
        CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(r.verdict_reason, "missing_manifest") != NULL);
    }
    ts_free(a);
    ts_free(b);

    a = ts_create_nv12(TEST_W, TEST_H, 1u, TEST_W, TEST_W);
    b = ts_create_nv12(40u, TEST_H, 1u, 40u, 40u);
    REQUIRE(a != NULL && b != NULL);
    manifest_setup(&m, TEST_W, TEST_H, 1u, 0u, 1u, 0u);
    add_standard_rois(&m);
    REQUIRE(eval_run(&m, a, b, &r, &err) == ISP_EVAL_OK);
    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(r.verdict_reason, "ab_mismatch") != NULL);
    ts_free(a);
    ts_free(b);
    return 0;
}

int main(void)
{
    int rc = 0;

    rc |= test_improvement_clean();
    rc |= test_no_change_and_contrast_masquerade();
    rc |= test_sidefx_roi_without_steady_plateau_not_improved();
    rc |= test_degradation_blur();
    rc |= test_oversharpening_ringing_cost();
    rc |= test_noise_amplification_cost();
    rc |= test_clipping_cost();
    rc |= test_flat_and_insufficient_edges();
    rc |= test_polarity_and_orientation();
    rc |= test_two_edges_per_scanline();
    rc |= test_padding_stride_and_boundaries();
    rc |= test_guard_and_failure_paths();

    if (g_failures != 0) {
        fprintf(stderr, "sharpness tests: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("sharpness tests: %d checks passed\n", g_checks);
    return rc == 0 ? 0 : 1;
}
