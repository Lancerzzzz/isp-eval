/*
 * gamma evaluator tests (pure C11, in-memory NV12/RGB24 sources).
 *
 * Suites:
 *   positive  - improvement, no change, reverse/blind enhance, inversion,
 *               clipping, banding, guard cost and missing guard evidence
 *   reference - missing/invalid/unopened/bad-format/bad-dimension refs and
 *               degenerate gray-ramp target references (all UNVERIFIED)
 *   stride    - padded/different strides, sentinel padding, edge and 1-px
 *               ROIs, start_frame skipping
 *   abnormal  - API misuse, A/B mismatch, sequence rejection, ROI checks,
 *               malformed frame views and source errors
 */
#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdint.h>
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

static double t_abs(double v)
{
    return v < 0.0 ? -v : v;
}

#define CHECK_NEAR(actual, expected, tol)                                                            \
    do {                                                                                             \
        double a_ = (double)(actual);                                                                \
        double e_ = (double)(expected);                                                              \
        double t_ = (double)(tol);                                                                   \
        ++g_checks;                                                                                  \
        if (!(t_abs(a_ - e_) <= t_)) {                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s = %.6f, expected %.6f +/- %.6f\n", __FILE__, __LINE__,   \
                    #actual, a_, e_, t_);                                                            \
        }                                                                                            \
    } while (0)

#define TW 64u
#define TH 32u
#define RGBBUF (TW * TH * 3u)
#define GB_METRIC_COUNT 11u

/* ---------------------------------------------------------------------- */
/* Frame buffers, NV12 encoder and in-memory sources                       */
/* ---------------------------------------------------------------------- */

typedef struct t_frame {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    size_t frame_bytes;
    uint8_t *data;
} t_frame;

typedef struct t_mem_source {
    isp_eval_source base;
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    const uint8_t *data;
    size_t frame_bytes;
    uint32_t view_width;
    uint32_t view_height;
    uint32_t view_stride_y;
    uint32_t view_stride_uv;
    isp_eval_pixel_format view_format;
    isp_eval_status info_error;
    isp_eval_status reset_error;
    isp_eval_status next_error;
    int next_calls;
} t_mem_source;

typedef struct t_env {
    isp_eval_manifest manifest;
    t_mem_source arm_a;
    t_mem_source arm_b;
    t_mem_source ref;
    isp_eval_eval_input input;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
} t_env;

static uint8_t t_round_u8(double v)
{
    if (!(v > 0.0)) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (uint8_t)(v + 0.5);
}

static void t_rgb_set(uint8_t *img, uint32_t stride, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p = img + (size_t)y * (size_t)stride + (size_t)x * 3u;
    p[0] = r;
    p[1] = g;
    p[2] = b;
}

static void t_rgb_set_gray(uint8_t *img, uint32_t stride, uint32_t x, uint32_t y, uint8_t v)
{
    t_rgb_set(img, stride, x, y, v, v, v);
}

static void t_rgb_get(const uint8_t *img, uint32_t stride, uint32_t x, uint32_t y, uint8_t out[3])
{
    const uint8_t *p = img + (size_t)y * (size_t)stride + (size_t)x * 3u;
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
}

static bool t_frame_alloc_nv12(t_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride_y,
                               uint32_t stride_uv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    size_t total;

    memset(f, 0, sizeof(*f));
    if (width < 2u || height < 2u || (width % 2u) != 0u || (height % 2u) != 0u || frames < 1u ||
        stride_y < width || stride_uv < width || (stride_uv % 2u) != 0u) {
        return false;
    }
    f->format = ISP_EVAL_PIX_NV12;
    f->width = width;
    f->height = height;
    f->frame_count = frames;
    f->stride_y = stride_y;
    f->stride_uv = stride_uv;
    f->range = range;
    f->matrix = matrix;
    f->frame_bytes = (size_t)stride_y * (size_t)height + (size_t)stride_uv * (size_t)(height / 2u);
    total = f->frame_bytes * (size_t)frames;
    f->data = (uint8_t *)malloc(total);
    if (f->data == NULL) {
        return false;
    }
    memset(f->data, 0xA5, total);
    return true;
}

static bool t_frame_alloc_rgb24(t_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride)
{
    size_t total;

    memset(f, 0, sizeof(*f));
    if (width < 1u || height < 1u || frames < 1u || width > 0xFFFFFFFFu / 3u || stride < width * 3u) {
        return false;
    }
    f->format = ISP_EVAL_PIX_RGB24;
    f->width = width;
    f->height = height;
    f->frame_count = frames;
    f->stride_y = stride;
    f->stride_uv = 0u;
    f->range = ISP_EVAL_RANGE_FULL;
    f->matrix = ISP_EVAL_MATRIX_RGB;
    f->frame_bytes = (size_t)stride * (size_t)height;
    total = f->frame_bytes * (size_t)frames;
    f->data = (uint8_t *)malloc(total);
    if (f->data == NULL) {
        return false;
    }
    memset(f->data, 0xA5, total);
    return true;
}

static void t_frame_free(t_frame *f)
{
    free(f->data);
    f->data = NULL;
}

static void t_encode_nv12_frame(t_frame *dst, uint32_t frame_index, const uint8_t *rgb, uint32_t rgb_stride)
{
    uint8_t *base = dst->data + (size_t)frame_index * dst->frame_bytes;
    double kr;
    double kb;
    double kg;
    uint32_t x;
    uint32_t y;

    if (dst->matrix == ISP_EVAL_MATRIX_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    kg = 1.0 - kr - kb;

    for (y = 0u; y < dst->height; ++y) {
        uint8_t *yrow = base + (size_t)y * (size_t)dst->stride_y;
        for (x = 0u; x < dst->width; ++x) {
            uint8_t c[3];
            double yn;
            double ycode;

            t_rgb_get(rgb, rgb_stride, x, y, c);
            yn = kr * (double)c[0] + kg * (double)c[1] + kb * (double)c[2];
            ycode = dst->range == ISP_EVAL_RANGE_LIMITED ? 16.0 + yn * (219.0 / 255.0) : yn;
            yrow[x] = t_round_u8(ycode);
        }
    }
    {
        uint32_t by;
        for (by = 0u; by < dst->height / 2u; ++by) {
            uint8_t *uvrow = base + (size_t)dst->stride_y * (size_t)dst->height +
                             (size_t)by * (size_t)dst->stride_uv;
            for (x = 0u; x < dst->width / 2u; ++x) {
                uint8_t c0[3];
                uint8_t c1[3];
                uint8_t c2[3];
                uint8_t c3[3];
                double r;
                double g;
                double b;
                double yn;
                double cb;
                double cr;
                double u;
                double v;

                t_rgb_get(rgb, rgb_stride, x * 2u, by * 2u, c0);
                t_rgb_get(rgb, rgb_stride, x * 2u + 1u, by * 2u, c1);
                t_rgb_get(rgb, rgb_stride, x * 2u, by * 2u + 1u, c2);
                t_rgb_get(rgb, rgb_stride, x * 2u + 1u, by * 2u + 1u, c3);
                r = ((double)c0[0] + (double)c1[0] + (double)c2[0] + (double)c3[0]) / 4.0;
                g = ((double)c0[1] + (double)c1[1] + (double)c2[1] + (double)c3[1]) / 4.0;
                b = ((double)c0[2] + (double)c1[2] + (double)c2[2] + (double)c3[2]) / 4.0;
                yn = kr * r + kg * g + kb * b;
                cb = (b - yn) / (2.0 * (1.0 - kb));
                cr = (r - yn) / (2.0 * (1.0 - kr));
                if (dst->range == ISP_EVAL_RANGE_LIMITED) {
                    u = 128.0 + cb * (224.0 / 255.0);
                    v = 128.0 + cr * (224.0 / 255.0);
                } else {
                    u = 128.0 + cb;
                    v = 128.0 + cr;
                }
                uvrow[x * 2u] = t_round_u8(u);
                uvrow[x * 2u + 1u] = t_round_u8(v);
            }
        }
    }
}

static isp_eval_status t_mem_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                  isp_eval_error *err)
{
    const t_mem_source *ms = (const t_mem_source *)source->impl;

    if (ms->info_error != ISP_EVAL_OK) {
        return isp_eval_error_set(err, ms->info_error, "injected info error");
    }
    *out_info = ms->info;
    return ISP_EVAL_OK;
}

static isp_eval_status t_mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    t_mem_source *ms = (t_mem_source *)source->impl;

    if (ms->reset_error != ISP_EVAL_OK) {
        return isp_eval_error_set(err, ms->reset_error, "injected reset error");
    }
    ms->next_index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status t_mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    t_mem_source *ms = (t_mem_source *)source->impl;
    const uint8_t *base;
    uint32_t w;
    uint32_t h;
    isp_eval_pixel_format fmt;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (ms->next_error != ISP_EVAL_OK) {
        return isp_eval_error_set(err, ms->next_error, "injected next error");
    }
    if (ms->next_index >= ms->actual_frames) {
        return ISP_EVAL_EOF;
    }
    base = ms->data + (size_t)ms->next_index * ms->frame_bytes;
    fmt = ms->view_format != ISP_EVAL_PIX_UNKNOWN ? ms->view_format : ms->info.format;
    w = ms->view_width != 0u ? ms->view_width : ms->info.width;
    h = ms->view_height != 0u ? ms->view_height : ms->info.height;
    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->format = fmt;
    out_frame->width = w;
    out_frame->height = h;
    out_frame->data[0] = base;
    if (fmt == ISP_EVAL_PIX_RGB24) {
        out_frame->data[1] = NULL;
        out_frame->stride[0] = ms->view_stride_y != 0u ? ms->view_stride_y : ms->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        out_frame->data[1] = base + (size_t)ms->stride_y * (size_t)ms->info.height;
        out_frame->stride[0] = ms->view_stride_y != 0u ? ms->view_stride_y : ms->stride_y;
        out_frame->stride[1] = ms->view_stride_uv != 0u ? ms->view_stride_uv : ms->stride_uv;
        out_frame->range = ms->info.range;
        out_frame->matrix = ms->info.matrix;
    }
    ++ms->next_index;
    ++ms->next_calls;
    return ISP_EVAL_OK;
}

static void t_mem_close(isp_eval_source *source)
{
    (void)source;
}

static const isp_eval_source_ops k_mem_ops = { t_mem_info, t_mem_reset, t_mem_next, t_mem_close };

static void t_source_init_common(t_mem_source *s, const t_frame *f)
{
    memset(s, 0, sizeof(*s));
    s->base.ops = &k_mem_ops;
    s->base.impl = s;
    s->info.format = f->format;
    s->info.width = f->width;
    s->info.height = f->height;
    s->info.frame_count = f->frame_count;
    s->info.range = f->range;
    s->info.matrix = f->matrix;
    s->stride_y = f->stride_y;
    s->stride_uv = f->stride_uv;
    s->actual_frames = f->frame_count;
    s->data = f->data;
    s->frame_bytes = f->frame_bytes;
}

static void t_source_init_nv12(t_mem_source *s, const t_frame *f)
{
    t_source_init_common(s, f);
}

static void t_source_init_rgb24(t_mem_source *s, const t_frame *f)
{
    t_source_init_common(s, f);
}

/* ---------------------------------------------------------------------- */
/* Manifest / env helpers                                                  */
/* ---------------------------------------------------------------------- */

static void t_set_spec(isp_eval_source_spec *spec, isp_eval_pixel_format format, uint32_t width, uint32_t height,
                       uint32_t frames)
{
    memset(spec, 0, sizeof(*spec));
    (void)snprintf(spec->path, sizeof(spec->path), "%s", "memory");
    spec->format = format;
    spec->width = width;
    spec->height = height;
    spec->frames = frames;
    if (format == ISP_EVAL_PIX_RGB24) {
        spec->stride_y = width * 3u;
        spec->stride_uv = 0u;
        spec->range = ISP_EVAL_RANGE_FULL;
        spec->matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        spec->stride_y = width;
        spec->stride_uv = width;
        spec->range = ISP_EVAL_RANGE_FULL;
        spec->matrix = ISP_EVAL_MATRIX_BT601;
    }
}

static void t_manifest_init(isp_eval_manifest *m, uint32_t width, uint32_t height)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "%s", "gamma_mem_test");
    m->module = ISP_EVAL_MODULE_GAMMA;
    t_set_spec(&m->arm_a, ISP_EVAL_PIX_NV12, width, height, 1u);
    t_set_spec(&m->arm_b, ISP_EVAL_PIX_NV12, width, height, 1u);
    m->refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    m->refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
    t_set_spec(&m->refs[ISP_EVAL_REF_FULL_COLOR].source, ISP_EVAL_PIX_RGB24, width, height, 1u);
    m->switch_confirmed = true;
    m->start_frame = 0u;
    m->frame_count = 1u;
    m->warmup_frames = 0u;
    m->roi_count = 0u;
}

static void t_add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t width,
                      uint32_t height, isp_eval_roi_role role)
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
    roi->width = width;
    roi->height = height;
    roi->role = role;
    ++m->roi_count;
}

static void t_env_bind(t_env *env)
{
    memset(&env->input, 0, sizeof(env->input));
    env->input.manifest = &env->manifest;
    env->input.arm_a = &env->arm_a.base;
    env->input.arm_b = &env->arm_b.base;
    env->input.refs[ISP_EVAL_REF_FULL_COLOR] = &env->ref.base;
}

static void t_prepare_custom(t_env *env, t_frame *fa, t_frame *fb, t_frame *fref, const uint8_t *a_rgb,
                             const uint8_t *b_rgb, const uint8_t *ref_rgb, uint32_t width, uint32_t height,
                             uint32_t rgb_stride, uint32_t frames, uint32_t stride_y, uint32_t stride_uv,
                             uint32_t ref_stride, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    uint32_t y;

    memset(env, 0, sizeof(*env));
    t_manifest_init(&env->manifest, width, height);
    env->manifest.arm_a.frames = frames;
    env->manifest.arm_b.frames = frames;
    (void)t_frame_alloc_nv12(fa, width, height, frames, stride_y, stride_uv, range, matrix);
    (void)t_frame_alloc_nv12(fb, width, height, frames, stride_y, stride_uv, range, matrix);
    (void)t_frame_alloc_rgb24(fref, width, height, 1u, ref_stride);
    if (frames > 0u && a_rgb != NULL && b_rgb != NULL) {
        t_encode_nv12_frame(fa, 0u, a_rgb, rgb_stride);
        t_encode_nv12_frame(fb, 0u, b_rgb, rgb_stride);
    }
    if (ref_rgb != NULL) {
        for (y = 0u; y < height; ++y) {
            memcpy(fref->data + (size_t)y * (size_t)ref_stride,
                   ref_rgb + (size_t)y * (size_t)rgb_stride, (size_t)width * 3u);
        }
    }
    t_source_init_nv12(&env->arm_a, fa);
    t_source_init_nv12(&env->arm_b, fb);
    t_source_init_rgb24(&env->ref, fref);
    t_env_bind(env);
}

static void t_prepare_default(t_env *env, t_frame *fa, t_frame *fb, t_frame *fref, const uint8_t *a_rgb,
                              const uint8_t *b_rgb, const uint8_t *ref_rgb, isp_eval_yuv_range range,
                              isp_eval_yuv_matrix matrix)
{
    t_prepare_custom(env, fa, fb, fref, a_rgb, b_rgb, ref_rgb, TW, TH, TW * 3u, 1u, TW, TW, TW * 3u, range,
                     matrix);
    t_add_roi(&env->manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env->manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
}

static void t_exec(t_env *env)
{
    isp_eval_error_clear(&env->err);
    env->status = isp_eval_eval_gamma(&env->input, &env->result, &env->err);
}

static void t_release(t_frame *fa, t_frame *fb, t_frame *fref)
{
    t_frame_free(fa);
    t_frame_free(fb);
    t_frame_free(fref);
}

static void t_poison_padding(t_frame *f)
{
    uint32_t frame;

    for (frame = 0u; frame < f->frame_count; ++frame) {
        uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
        uint32_t row;

        if (f->format == ISP_EVAL_PIX_NV12) {
            for (row = 0u; row < f->height; ++row) {
                uint8_t *r = base + (size_t)row * (size_t)f->stride_y;
                uint32_t x;
                for (x = f->width; x < f->stride_y; ++x) {
                    r[x] = 0xFFu;
                }
            }
            for (row = 0u; row < f->height / 2u; ++row) {
                uint8_t *r = base + (size_t)f->stride_y * (size_t)f->height +
                             (size_t)row * (size_t)f->stride_uv;
                uint32_t x;
                for (x = f->width; x < f->stride_uv; ++x) {
                    r[x] = 0xFFu;
                }
            }
        } else {
            for (row = 0u; row < f->height; ++row) {
                uint8_t *r = base + (size_t)row * (size_t)f->stride_y;
                uint32_t x;
                for (x = f->width * 3u; x < f->stride_y; ++x) {
                    r[x] = 0xFFu;
                }
            }
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Standard 64x32 fixture content                                          */
/* ---------------------------------------------------------------------- */

static const uint8_t k_palette[8][3] = {
    { 198u, 72u, 60u },  { 64u, 176u, 88u },  { 72u, 104u, 196u }, { 192u, 164u, 64u },
    { 168u, 96u, 168u }, { 96u, 168u, 168u }, { 176u, 120u, 88u }, { 88u, 128u, 176u }
};

static uint8_t t_gamma_target_value(uint32_t x)
{
    uint32_t q = (x * 255u) / (TW - 1u);
    return (uint8_t)((q * q) / 255u);
}

static uint8_t t_linear_value(uint32_t x)
{
    return (uint8_t)((x * 255u) / (TW - 1u));
}

static void t_fill_ref(uint8_t *img)
{
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(img, TW * 3u, x, y, t_gamma_target_value(x));
        }
    }
    for (y = TH / 2u; y < TH; ++y) {
        uint32_t gy = (y - TH / 2u) / 8u;
        for (x = 0u; x < TW; ++x) {
            uint32_t bx = x / 8u;
            uint32_t idx = (bx + gy * 3u) % 8u;
            t_rgb_set(img, TW * 3u, x, y, k_palette[idx][0], k_palette[idx][1], k_palette[idx][2]);
        }
    }
}

static void t_fill_copy(uint8_t *dst, const uint8_t *src)
{
    memcpy(dst, src, RGBBUF);
}

static void t_fill_primary_map(uint8_t *dst, const uint8_t *ref, double gain, double offset)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            uint8_t c[3];
            double v;

            t_rgb_get(ref, TW * 3u, x, y, c);
            v = 128.0 + offset + gain * ((double)c[0] - 128.0);
            t_rgb_set_gray(dst, TW * 3u, x, y, t_round_u8(v));
        }
    }
}

static void t_fill_primary_linear_brighter(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(dst, TW * 3u, x, y, t_linear_value(x));
        }
    }
}

static void t_fill_primary_reverse(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(dst, TW * 3u, x, y, t_gamma_target_value(TW - 1u - x));
        }
    }
}

static void t_fill_primary_posterize(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            uint8_t c[3];
            uint32_t q;
            uint8_t v;

            t_rgb_get(ref, TW * 3u, x, y, c);
            q = (uint32_t)(((uint32_t)c[0] * 4u) / 256u);
            v = (uint8_t)(q * 85u);
            t_rgb_set_gray(dst, TW * 3u, x, y, v);
        }
    }
}

static void t_fill_primary_clip(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            uint8_t c[3];
            uint8_t v;

            t_rgb_get(ref, TW * 3u, x, y, c);
            if (c[0] < 32u) {
                v = 0u;
            } else if (c[0] > 223u) {
                v = 255u;
            } else {
                v = c[0];
            }
            t_rgb_set_gray(dst, TW * 3u, x, y, v);
        }
    }
}

static void t_fill_guard_tint(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = TH / 2u; y < TH; ++y) {
        for (x = 0u; x < TW; ++x) {
            uint8_t c[3];

            t_rgb_get(ref, TW * 3u, x, y, c);
            t_rgb_set(dst, TW * 3u, x, y, t_round_u8((double)c[0] + 30.0), c[1],
                      t_round_u8((double)c[2] - 30.0));
        }
    }
}

static void t_fill_guard_clip_color(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = TH / 2u; y < TH; ++y) {
        for (x = 0u; x < TW; ++x) {
            uint8_t c[3];

            t_rgb_get(ref, TW * 3u, x, y, c);
            t_rgb_set(dst, TW * 3u, x, y, t_round_u8((double)c[0] + 80.0), c[1],
                      t_round_u8((double)c[2] - 80.0));
        }
    }
}

static void t_fill_guard_uniform_gray(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = TH / 2u; y < TH; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(dst, TW * 3u, x, y, 128u);
        }
    }
}

static void t_fill_guard_crush(uint8_t *dst, const uint8_t *ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(dst, ref);
    for (y = TH / 2u; y < TH; ++y) {
        for (x = 0u; x < TW; ++x) {
            if (((x / 8u) % 2u) == 0u) {
                t_rgb_set(dst, TW * 3u, x, y, 0u, 0u, 0u);
            } else {
                t_rgb_set(dst, TW * 3u, x, y, 255u, 255u, 255u);
            }
        }
    }
}

static void t_fill_ref_flat(uint8_t *img, uint8_t v)
{
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < TH; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(img, TW * 3u, x, y, v);
        }
    }
}

static void t_fill_ref_primary_two_levels(uint8_t *img, const uint8_t *normal_ref)
{
    uint32_t x;
    uint32_t y;

    t_fill_copy(img, normal_ref);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(img, TW * 3u, x, y, x < TW / 2u ? 64u : 192u);
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Result helpers                                                          */
/* ---------------------------------------------------------------------- */

static const isp_eval_metric_result *t_find_metric(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0u; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

static bool t_value_finite(double v)
{
    return v == v && v <= 1.0e308 && v >= -1.0e308;
}

static void t_check_unverified(const t_env *env, const char *needle)
{
    size_t i;

    CHECK(env->status == ISP_EVAL_OK);
    CHECK(env->result.module == ISP_EVAL_MODULE_GAMMA);
    CHECK(env->result.metric_count == GB_METRIC_COUNT);
    CHECK(env->result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    if (strstr(env->result.verdict_reason, needle) == NULL) {
        fprintf(stderr, "  unverified reason='%s' expected needle='%s'\n", env->result.verdict_reason, needle);
    }
    CHECK(strstr(env->result.verdict_reason, needle) != NULL);
    CHECK(env->result.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(env->result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(env->result.side_effect_note, "not_measured") != NULL);
    for (i = 0u; i < env->result.metric_count; ++i) {
        CHECK(!env->result.metrics[i].valid);
        CHECK(strstr(env->result.metrics[i].invalid_reason, needle) != NULL);
    }
}

static void t_check_success_metrics(const t_env *env, isp_eval_verdict verdict, isp_eval_outcome outcome,
                                    isp_eval_side_effect_status side, const char *reason)
{
    size_t i;

    CHECK(env->status == ISP_EVAL_OK);
    CHECK(env->result.module == ISP_EVAL_MODULE_GAMMA);
    CHECK(env->result.metric_count == GB_METRIC_COUNT);
    CHECK(env->result.verdict == verdict);
    CHECK(env->result.target_outcome == outcome);
    CHECK(env->result.side_effect_status == side);
    CHECK_STR_EQ(env->result.verdict_reason, reason);
    CHECK(env->result.side_effect_note[0] != '\0');
    for (i = 0u; i < env->result.metric_count; ++i) {
        const isp_eval_metric_result *m = &env->result.metrics[i];
        CHECK(m->valid);
        CHECK(m->invalid_reason[0] == '\0');
        CHECK(t_value_finite(m->a_value));
        CHECK(t_value_finite(m->b_value));
    }
}

/* ---------------------------------------------------------------------- */
/* Suite: positive                                                         */
/* ---------------------------------------------------------------------- */

static void test_improved_clean(isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    const isp_eval_metric_result *mae;
    const isp_eval_metric_result *rmse;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, range, matrix);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    mae = t_find_metric(&env.result, "gamma_gray_curve_mae");
    rmse = t_find_metric(&env.result, "gamma_gray_curve_rmse");
    CHECK(mae != NULL && rmse != NULL);
    CHECK(mae->a_value > mae->b_value + 5.0);
    CHECK(mae->b_value < 2.0);
    CHECK(rmse->a_value > rmse->b_value + 5.0);
    CHECK(env.result.metrics[0].role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(env.result.metrics[0].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    t_release(&fa, &fb, &fref);
}

static void test_no_change_cases(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    const isp_eval_metric_result *m;

    t_fill_ref(ref);
    t_fill_copy(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE,
                            ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
                            "target_no_significant_change");
    m = t_find_metric(&env.result, "gamma_gray_curve_mae");
    CHECK(m != NULL);
    CHECK_NEAR(m->a_value, 0.0, 1e-9);
    CHECK_NEAR(m->b_value, 0.0, 1e-9);
    t_release(&fa, &fb, &fref);

    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, a);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE,
                            ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
                            "target_no_significant_change");
    m = t_find_metric(&env.result, "gamma_gray_curve_mae");
    CHECK(m != NULL);
    CHECK(m->a_value > 5.0);
    CHECK_NEAR(m->a_value, m->b_value, 1e-9);
    t_release(&fa, &fb, &fref);
}

static void test_reverse_cases(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    const isp_eval_metric_result *inv;
    const isp_eval_metric_result *clip;
    const isp_eval_metric_result *band;

    t_fill_ref(ref);

    /* A matches target; blind lift moves away. */
    t_fill_copy(a, ref);
    t_fill_primary_map(b, ref, 1.0, 30.0);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_WORSE,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_outcome_worse");
    t_release(&fa, &fb, &fref);

    /* A matches target; blind contrast boost moves away. */
    t_fill_copy(a, ref);
    t_fill_primary_map(b, ref, 1.35, 0.0);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_WORSE,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_outcome_worse");
    t_release(&fa, &fb, &fref);

    /* Spatial gray-ramp reversal must be flagged, not treated as gamma fit. */
    t_fill_copy(a, ref);
    t_fill_primary_reverse(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_WORSE,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_outcome_worse");
    inv = t_find_metric(&env.result, "gamma_gray_inversion_pct");
    CHECK(inv != NULL);
    CHECK(inv->a_value < 0.5);
    CHECK(inv->b_value > 50.0);
    t_release(&fa, &fb, &fref);

    /* Output clipping on the ramp must be flagged. */
    t_fill_copy(a, ref);
    t_fill_primary_clip(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_WORSE,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_outcome_worse");
    clip = t_find_metric(&env.result, "gamma_gray_extra_clip_pct");
    CHECK(clip != NULL);
    CHECK(clip->a_value < 0.5);
    CHECK(clip->b_value > 1.0);
    t_release(&fa, &fb, &fref);

    /* Posterization/banding on the ramp must be flagged. */
    t_fill_copy(a, ref);
    t_fill_primary_posterize(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_WORSE,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_outcome_worse");
    band = t_find_metric(&env.result, "gamma_gray_banding_pct");
    CHECK(band != NULL);
    CHECK(band->a_value < 0.5);
    CHECK(band->b_value > 10.0);
    t_release(&fa, &fb, &fref);

    /* Constant offset from target is not improvement. */
    t_fill_primary_map(a, ref, 1.0, 25.0);
    t_fill_primary_map(b, ref, 1.0, 25.0);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE,
                            ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
                            "target_no_significant_change");
    t_release(&fa, &fb, &fref);
}

static void test_banding_improvement(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    const isp_eval_metric_result *band;

    t_fill_ref(ref);
    t_fill_primary_posterize(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    band = t_find_metric(&env.result, "gamma_gray_banding_pct");
    CHECK(band != NULL);
    CHECK(band->a_value > 10.0);
    CHECK(band->b_value < 0.5);
    t_release(&fa, &fb, &fref);
}

static void test_guard_cost_cases(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    const isp_eval_metric_result *m;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);

    /* Cost: color cast in color_guard. */
    t_fill_guard_tint(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_COST, "target_improved_with_side_effect_cost");
    m = t_find_metric(&env.result, "gamma_guard_color_error");
    CHECK(m != NULL && m->b_value >= m->a_value + 5.0);
    CHECK(strstr(env.result.side_effect_note, "guard_cost") != NULL);
    t_release(&fa, &fb, &fref);

    /* Cost: extra color channel clipping. */
    t_fill_guard_clip_color(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_COST, "target_improved_with_side_effect_cost");
    m = t_find_metric(&env.result, "gamma_guard_color_clip_pct");
    CHECK(m != NULL && m->a_value < 0.5 && m->b_value > 20.0);
    t_release(&fa, &fb, &fref);

    /* Cost: detail loss and color banding. */
    t_fill_guard_uniform_gray(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_COST, "target_improved_with_side_effect_cost");
    m = t_find_metric(&env.result, "gamma_guard_color_detail_rms");
    CHECK(m != NULL && m->a_value > 5.0 && m->b_value < 0.5);
    m = t_find_metric(&env.result, "gamma_guard_color_banding_pct");
    CHECK(m != NULL && m->a_value < 0.5 && m->b_value > 50.0);
    t_release(&fa, &fb, &fref);

    /* Cost: extra black/white clipping in guard. */
    t_fill_guard_crush(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_COST, "target_improved_with_side_effect_cost");
    {
        const isp_eval_metric_result *blk = t_find_metric(&env.result, "gamma_guard_black_clip_pct");
        const isp_eval_metric_result *wht = t_find_metric(&env.result, "gamma_guard_white_clip_pct");
        CHECK(blk != NULL && wht != NULL);
        CHECK(blk->a_value < 0.5 && blk->b_value > 20.0);
        CHECK(wht->a_value < 0.5 && wht->b_value > 20.0);
    }
    t_release(&fa, &fb, &fref);

    /* No target change + guard cost -> worse. */
    t_fill_copy(a, ref);
    t_fill_guard_uniform_gray(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_WORSE, ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE,
                            ISP_EVAL_SIDE_EFFECT_COST, "side_effect_cost_without_target_improvement");
    t_release(&fa, &fb, &fref);
}

static void test_guard_evidence_missing(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    /* Shrink color_guard to a single pixel: insufficient guard evidence. */
    env.manifest.rois[1].width = 1u;
    env.manifest.rois[1].height = 1u;
    t_exec(&env);
    CHECK(env.status == ISP_EVAL_OK);
    CHECK(env.result.module == ISP_EVAL_MODULE_GAMMA);
    CHECK(env.result.metric_count == GB_METRIC_COUNT);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_STR_EQ(env.result.verdict_reason, "side_effect_not_measured");
    CHECK(env.result.metrics[0].valid);
    CHECK(env.result.metrics[5].valid);
    CHECK(env.result.metrics[6].valid);
    CHECK(env.result.metrics[7].valid);
    CHECK(env.result.metrics[8].valid);
    CHECK(!env.result.metrics[9].valid);
    CHECK_STR_EQ(env.result.metrics[9].invalid_reason, "no_adjacent_pairs_in_color_guard");
    CHECK(!env.result.metrics[10].valid);
    CHECK_STR_EQ(env.result.metrics[10].invalid_reason, "no_gradient_pairs_in_color_guard");
    CHECK(strstr(env.result.side_effect_note, "insufficient_guard_evidence") != NULL);
    t_release(&fa, &fb, &fref);
}

static void test_extra_rois_ignored(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    isp_eval_module_result baseline;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    baseline = env.result;
    t_add_roi(&env.manifest, "extra_primary", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "extra_guard", 0u, 16u, 8u, 8u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    CHECK(env.result.verdict == baseline.verdict);
    CHECK_STR_EQ(env.result.verdict_reason, baseline.verdict_reason);
    CHECK(env.result.metric_count == baseline.metric_count);
    {
        size_t i;
        for (i = 0u; i < baseline.metric_count; ++i) {
            CHECK_NEAR(env.result.metrics[i].a_value, baseline.metrics[i].a_value, 1e-9);
            CHECK_NEAR(env.result.metrics[i].b_value, baseline.metrics[i].b_value, 1e-9);
        }
    }
    t_release(&fa, &fb, &fref);
}

static void suite_positive(void)
{
    test_improved_clean(ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    test_improved_clean(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    test_no_change_cases();
    test_reverse_cases();
    test_banding_improvement();
    test_guard_cost_cases();
    test_guard_evidence_missing();
    test_extra_rois_ignored();
}

/* ---------------------------------------------------------------------- */
/* Suite: reference                                                        */
/* ---------------------------------------------------------------------- */

static void test_reference_failures(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = false;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    t_exec(&env);
    t_check_unverified(&env, "missing_reference:full_color");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    (void)snprintf(env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason,
                   sizeof(env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason), "%s",
                   "bad reference capture");
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    t_exec(&env);
    t_check_unverified(&env, "invalid_reference:full_color:bad reference capture");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    t_exec(&env);
    t_check_unverified(&env, "reference_not_opened:full_color");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.info.format = ISP_EVAL_PIX_NV12;
    env.ref.info.range = ISP_EVAL_RANGE_FULL;
    env.ref.info.matrix = ISP_EVAL_MATRIX_BT601;
    t_exec(&env);
    t_check_unverified(&env, "unsupported_format:full_color_reference_must_be_ppm_single_frame");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.info.frame_count = 2u;
    env.ref.actual_frames = 1u;
    t_exec(&env);
    t_check_unverified(&env, "unsupported_format:full_color_reference_must_be_ppm_single_frame");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.info.width = 32u;
    env.ref.info.height = 16u;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch:reference_dimensions");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.reset_error = ISP_EVAL_ERR_IO;
    t_exec(&env);
    t_check_unverified(&env, "reference_reset_failed");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.next_error = ISP_EVAL_ERR_IO;
    t_exec(&env);
    t_check_unverified(&env, "reference_read_failed");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.actual_frames = 0u;
    t_exec(&env);
    t_check_unverified(&env, "reference_read_failed");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.view_stride_y = TW;
    t_exec(&env);
    t_check_unverified(&env, "invalid_reference_frame");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.ref.view_width = 32u;
    env.ref.view_height = 16u;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch:reference_frame");
    t_release(&fa, &fb, &fref);
}

static void test_degenerate_reference(void)
{
    uint8_t ref[RGBBUF];
    uint8_t normal[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    uint32_t x;
    uint32_t y;

    t_fill_ref(normal);
    /* Flat target. */
    t_fill_ref_flat(ref, 128u);
    t_fill_copy(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_unverified(&env, "degenerate_reference:gray_ramp_flat_or_low_range");
    t_release(&fa, &fb, &fref);

    /* Two-level target ramp is not a valid gray ramp. */
    t_fill_ref_primary_two_levels(ref, normal);
    t_fill_copy(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_unverified(&env, "degenerate_reference:gray_ramp_flat_or_low_range");
    t_release(&fa, &fb, &fref);

    /* Primary flat while guard is colorful. */
    t_fill_copy(ref, normal);
    for (y = 0u; y < TH / 2u; ++y) {
        for (x = 0u; x < TW; ++x) {
            t_rgb_set_gray(ref, TW * 3u, x, y, 96u);
        }
    }
    t_fill_copy(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&env);
    t_check_unverified(&env, "degenerate_reference:gray_ramp_flat_or_low_range");
    t_release(&fa, &fb, &fref);
}

static void suite_reference(void)
{
    test_reference_failures();
    test_degenerate_reference();
}

/* ---------------------------------------------------------------------- */
/* Suite: stride / boundaries                                              */
/* ---------------------------------------------------------------------- */

static void compare_results(const isp_eval_module_result *x, const isp_eval_module_result *y, double tol)
{
    size_t i;

    CHECK(x->verdict == y->verdict);
    CHECK_STR_EQ(x->verdict_reason, y->verdict_reason);
    CHECK(x->metric_count == y->metric_count);
    for (i = 0u; i < x->metric_count && i < y->metric_count; ++i) {
        CHECK_STR_EQ(x->metrics[i].id, y->metrics[i].id);
        CHECK(x->metrics[i].valid == y->metrics[i].valid);
        if (x->metrics[i].valid) {
            CHECK_NEAR(x->metrics[i].a_value, y->metrics[i].a_value, tol);
            CHECK_NEAR(x->metrics[i].b_value, y->metrics[i].b_value, tol);
        }
    }
}

static void test_stride_equivalence(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_frame fa2;
    t_frame fb2;
    t_frame fref2;
    t_env tight;
    t_env padded;
    isp_eval_module_result tight_result;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_guard_tint(b, ref);
    t_prepare_default(&tight, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&tight);
    tight_result = tight.result;
    t_release(&fa, &fb, &fref);
    t_prepare_custom(&padded, &fa2, &fb2, &fref2, a, b, ref, TW, TH, TW * 3u, 1u, TW + 8u, TW + 12u,
                     TW * 3u + 7u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_add_roi(&padded.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&padded.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    t_poison_padding(&fa2);
    t_poison_padding(&fb2);
    t_poison_padding(&fref2);
    t_exec(&padded);
    compare_results(&tight_result, &padded.result, 1e-9);
    CHECK(tight_result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    t_release(&fa2, &fb2, &fref2);
}

static void test_different_strides_ab(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env base_env;
    t_env mixed;
    t_frame fa2;
    t_frame fb2;
    t_frame fref2;
    isp_eval_module_result base_result;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&base_env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_exec(&base_env);
    base_result = base_env.result;
    t_release(&fa, &fb, &fref);

    memset(&mixed, 0, sizeof(mixed));
    t_manifest_init(&mixed.manifest, TW, TH);
    t_add_roi(&mixed.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&mixed.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    (void)t_frame_alloc_nv12(&fa2, TW, TH, 1u, TW + 6u, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    (void)t_frame_alloc_nv12(&fb2, TW, TH, 1u, TW, TW + 16u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    (void)t_frame_alloc_rgb24(&fref2, TW, TH, 1u, TW * 3u + 11u);
    t_encode_nv12_frame(&fa2, 0u, a, TW * 3u);
    t_encode_nv12_frame(&fb2, 0u, b, TW * 3u);
    {
        uint32_t y;
        for (y = 0u; y < TH; ++y) {
            memcpy(fref2.data + (size_t)y * (size_t)fref2.stride_y, ref + (size_t)y * TW * 3u, TW * 3u);
        }
    }
    t_poison_padding(&fa2);
    t_poison_padding(&fb2);
    t_poison_padding(&fref2);
    t_source_init_nv12(&mixed.arm_a, &fa2);
    t_source_init_nv12(&mixed.arm_b, &fb2);
    t_source_init_rgb24(&mixed.ref, &fref2);
    t_env_bind(&mixed);
    t_exec(&mixed);
    compare_results(&base_result, &mixed.result, 1e-9);
    t_release(&fa2, &fb2, &fref2);
}

static void test_edge_roi(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);
    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.roi_count = 0u;
    t_add_roi(&env.manifest, "gray_ramp", 32u, 0u, 32u, 16u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 32u, 16u, 32u, 16u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    t_release(&fa, &fb, &fref);
}

static void test_single_column_roi(void)
{
    enum { SW = 8, SH = 8 };
    uint8_t ref[SW * SH * 3];
    uint8_t a[SW * SH * 3];
    uint8_t b[SW * SH * 3];
    static const uint8_t ramp[4] = { 16u, 80u, 160u, 240u };
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    uint32_t x;
    uint32_t y;

    memset(ref, 0, sizeof(ref));
    for (y = 0u; y < 4u; ++y) {
        t_rgb_set_gray(ref, SW * 3u, 7u, y, ramp[y]);
    }
    for (y = 4u; y < SH; ++y) {
        for (x = 0u; x < SW; ++x) {
            uint32_t idx = (x / 4u) % 2u;
            t_rgb_set(ref, SW * 3u, x, y, k_palette[idx][0], k_palette[idx][1], k_palette[idx][2]);
        }
    }
    memcpy(a, ref, sizeof(ref));
    memcpy(b, ref, sizeof(ref));
    for (y = 0u; y < 4u; ++y) {
        uint8_t v = t_round_u8((double)ramp[y] - 20.0);
        t_rgb_set_gray(a, SW * 3u, 7u, y, v);
    }
    t_prepare_custom(&env, &fa, &fb, &fref, a, b, ref, SW, SH, SW * 3u, 1u, SW, SW, SW * 3u,
                     ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_add_roi(&env.manifest, "gray_ramp", 7u, 0u, 1u, 4u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, 4u, SW, 4u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    t_release(&fa, &fb, &fref);
}

static void test_single_row_guard(void)
{
    enum { SW = 16, SH = 8 };
    uint8_t ref[SW * SH * 3];
    uint8_t a[SW * SH * 3];
    uint8_t b[SW * SH * 3];
    static const uint8_t bars[4] = { 16u, 96u, 176u, 240u };
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    uint32_t x;
    uint32_t y;

    memset(ref, 0, sizeof(ref));
    for (y = 0u; y < 4u; ++y) {
        for (x = 0u; x < SW; ++x) {
            t_rgb_set_gray(ref, SW * 3u, x, y, bars[(x / 4u) % 4u]);
        }
    }
    for (x = 0u; x < SW; ++x) {
        uint32_t idx = (x / 4u) % 8u;
        t_rgb_set(ref, SW * 3u, x, 7u, k_palette[idx][0], k_palette[idx][1], k_palette[idx][2]);
        t_rgb_set(ref, SW * 3u, x, 6u, k_palette[idx][0], k_palette[idx][1], k_palette[idx][2]);
    }
    memcpy(a, ref, sizeof(ref));
    memcpy(b, ref, sizeof(ref));
    for (y = 0u; y < 4u; ++y) {
        for (x = 0u; x < SW; ++x) {
            uint8_t c[3];
            double v;
            t_rgb_get(ref, SW * 3u, x, y, c);
            v = 128.0 + 0.5 * ((double)c[0] - 128.0);
            t_rgb_set_gray(a, SW * 3u, x, y, t_round_u8(v));
        }
    }
    t_prepare_custom(&env, &fa, &fb, &fref, a, b, ref, SW, SH, SW * 3u, 1u, SW, SW, SW * 3u,
                     ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, SW, 4u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, 7u, SW, 1u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    t_release(&fa, &fb, &fref);
}

static void test_start_frame_skip(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a0[RGBBUF];
    uint8_t b0[RGBBUF];
    uint8_t a1[RGBBUF];
    uint8_t b1[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    uint32_t y;

    t_fill_ref(ref);
    t_fill_primary_map(a0, ref, 1.0, 70.0);
    t_fill_primary_map(b0, ref, 1.0, -70.0);
    t_fill_primary_linear_brighter(a1, ref);
    t_fill_copy(b1, ref);
    memset(&env, 0, sizeof(env));
    t_manifest_init(&env.manifest, TW, TH);
    env.manifest.start_frame = 1u;
    env.manifest.frame_count = 1u;
    env.manifest.warmup_frames = 0u;
    env.manifest.arm_a.frames = 2u;
    env.manifest.arm_b.frames = 2u;
    (void)t_frame_alloc_nv12(&fa, TW, TH, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    (void)t_frame_alloc_nv12(&fb, TW, TH, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    (void)t_frame_alloc_rgb24(&fref, TW, TH, 1u, TW * 3u);
    t_encode_nv12_frame(&fa, 0u, a0, TW * 3u);
    t_encode_nv12_frame(&fb, 0u, b0, TW * 3u);
    t_encode_nv12_frame(&fa, 1u, a1, TW * 3u);
    t_encode_nv12_frame(&fb, 1u, b1, TW * 3u);
    for (y = 0u; y < TH; ++y) {
        memcpy(fref.data + (size_t)y * TW * 3u, ref + (size_t)y * TW * 3u, TW * 3u);
    }
    t_source_init_nv12(&env.arm_a, &fa);
    t_source_init_nv12(&env.arm_b, &fb);
    t_source_init_rgb24(&env.ref, &fref);
    t_env_bind(&env);
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_success_metrics(&env, ISP_EVAL_VERDICT_IMPROVED, ISP_EVAL_OUTCOME_IMPROVED,
                            ISP_EVAL_SIDE_EFFECT_CLEAN, "target_improved");
    t_release(&fa, &fb, &fref);
}

static void suite_stride(void)
{
    test_stride_equivalence();
    test_different_strides_ab();
    test_edge_roi();
    test_single_column_roi();
    test_single_row_guard();
    test_start_frame_skip();
}

/* ---------------------------------------------------------------------- */
/* Suite: abnormal                                                         */
/* ---------------------------------------------------------------------- */

static void test_api_and_source_failures(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;
    isp_eval_module_result out;
    isp_eval_error err;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_gamma(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_gamma(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    isp_eval_error_clear(&env.err);
    env.status = isp_eval_eval_gamma(&env.input, NULL, &env.err);
    CHECK(env.status == ISP_EVAL_ERR_INVALID_ARG);
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.input.manifest = NULL;
    t_exec(&env);
    t_check_unverified(&env, "missing_manifest");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.input.arm_a = NULL;
    t_exec(&env);
    t_check_unverified(&env, "missing_source:arm_a");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.input.arm_b = NULL;
    t_exec(&env);
    t_check_unverified(&env, "missing_source:arm_b");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.switch_confirmed = false;
    t_exec(&env);
    t_check_unverified(&env, "switch_not_confirmed");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.info_error = ISP_EVAL_ERR_IO;
    t_exec(&env);
    t_check_unverified(&env, "injected info error");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.reset_error = ISP_EVAL_ERR_IO;
    t_exec(&env);
    t_check_unverified(&env, "injected reset error");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.next_error = ISP_EVAL_ERR_IO;
    t_exec(&env);
    t_check_unverified(&env, "injected next error");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.actual_frames = 0u;
    t_exec(&env);
    t_check_unverified(&env, "source_eof_before_expected_frame");
    t_release(&fa, &fb, &fref);
}

static void test_sequence_and_format_failures(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);

    t_prepare_custom(&env, &fa, &fb, &fref, a, b, ref, TW, TH, TW * 3u, 2u, TW, TW, TW * 3u,
                     ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    env.manifest.frame_count = 2u;
    env.arm_a.actual_frames = 2u;
    env.arm_b.actual_frames = 2u;
    t_exec(&env);
    t_check_unverified(&env, "unsupported_sequence");
    t_release(&fa, &fb, &fref);

    t_prepare_custom(&env, &fa, &fb, &fref, a, b, ref, TW, TH, TW * 3u, 2u, TW, TW, TW * 3u,
                     ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    env.manifest.start_frame = 1u;
    env.manifest.frame_count = 1u;
    env.manifest.warmup_frames = 1u;
    env.arm_a.actual_frames = 2u;
    env.arm_b.actual_frames = 2u;
    t_exec(&env);
    t_check_unverified(&env, "unsupported_sequence");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.start_frame = 5u;
    t_exec(&env);
    t_check_unverified(&env, "sequence_out_of_range");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.frame_count = 0u;
    t_exec(&env);
    t_check_unverified(&env, "sequence_invalid");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.info.format = ISP_EVAL_PIX_RGB24;
    env.arm_a.info.range = ISP_EVAL_RANGE_FULL;
    env.arm_a.info.matrix = ISP_EVAL_MATRIX_RGB;
    env.arm_a.stride_y = TW * 3u;
    env.arm_b.info.format = ISP_EVAL_PIX_RGB24;
    env.arm_b.info.range = ISP_EVAL_RANGE_FULL;
    env.arm_b.info.matrix = ISP_EVAL_MATRIX_RGB;
    env.arm_b.stride_y = TW * 3u;
    t_exec(&env);
    t_check_unverified(&env, "unsupported_format:expected_nv12:got=ppm");
    t_release(&fa, &fb, &fref);
}

static void test_roi_failures(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.roi_count = 0u;
    t_add_roi(&env.manifest, "other_primary", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_unverified(&env, "missing_roi:gray_ramp");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.roi_count = 0u;
    t_add_roi(&env.manifest, "other_primary", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    t_add_roi(&env.manifest, "color_guard", 0u, TH / 2u, TW, TH / 2u, ISP_EVAL_ROI_GUARD);
    t_exec(&env);
    t_check_unverified(&env, "roi_role_invalid:gray_ramp:expected_primary");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.roi_count = 0u;
    t_add_roi(&env.manifest, "gray_ramp", 0u, 0u, TW, TH / 2u, ISP_EVAL_ROI_PRIMARY);
    t_exec(&env);
    t_check_unverified(&env, "missing_roi:color_guard");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    t_exec(&env);
    t_check_unverified(&env, "roi_role_invalid:color_guard:expected_guard");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.roi_count = 0u;
    t_exec(&env);
    t_check_unverified(&env, "missing_roi");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.rois[0].width = TW + 1u;
    t_exec(&env);
    t_check_unverified(&env, "invalid_roi");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.manifest.rois[0].width = 1u;
    env.manifest.rois[0].height = 2u;
    t_exec(&env);
    t_check_unverified(&env, "insufficient_target_evidence:gray_ramp_too_small");
    t_release(&fa, &fb, &fref);
}

static void test_frame_view_failures(void)
{
    uint8_t ref[RGBBUF];
    uint8_t a[RGBBUF];
    uint8_t b[RGBBUF];
    t_frame fa;
    t_frame fb;
    t_frame fref;
    t_env env;

    t_fill_ref(ref);
    t_fill_primary_linear_brighter(a, ref);
    t_fill_copy(b, ref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.view_width = 3u;
    t_exec(&env);
    t_check_unverified(&env, "invalid_frame_view");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.view_width = 32u;
    env.arm_b.view_height = 16u;
    t_exec(&env);
    t_check_unverified(&env, "source_info_mismatch");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.info.range = ISP_EVAL_RANGE_LIMITED;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch: range");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.info.matrix = ISP_EVAL_MATRIX_BT709;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch: matrix");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.info.width = 32u;
    env.arm_b.info.height = 16u;
    env.arm_b.stride_y = 32u;
    env.arm_b.stride_uv = 32u;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch: dimensions");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_b.info.frame_count = 2u;
    t_exec(&env);
    t_check_unverified(&env, "ab_mismatch: frame_count");
    t_release(&fa, &fb, &fref);

    t_prepare_default(&env, &fa, &fb, &fref, a, b, ref, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    env.arm_a.info.width = 63u;
    env.arm_b.info.width = 63u;
    t_exec(&env);
    t_check_unverified(&env, "source_info_invalid");
    t_release(&fa, &fb, &fref);
}

static void suite_abnormal(void)
{
    test_api_and_source_failures();
    test_sequence_and_format_failures();
    test_roi_failures();
    test_frame_view_failures();
}

int main(int argc, char **argv)
{
    const char *suite = argc > 1 ? argv[1] : NULL;
    int run_all = suite == NULL;

    if (run_all || strcmp(suite, "positive") == 0) {
        suite_positive();
    }
    if (run_all || strcmp(suite, "reference") == 0) {
        suite_reference();
    }
    if (run_all || strcmp(suite, "stride") == 0) {
        suite_stride();
    }
    if (run_all || strcmp(suite, "abnormal") == 0) {
        suite_abnormal();
    }
    if (!run_all && strcmp(suite, "positive") != 0 && strcmp(suite, "reference") != 0 &&
        strcmp(suite, "stride") != 0 && strcmp(suite, "abnormal") != 0) {
        fprintf(stderr, "unknown suite: %s\n", suite);
        return 2;
    }
    if (g_failures != 0) {
        fprintf(stderr, "gamma test (%s): %d checks, %d FAILED\n", suite != NULL ? suite : "all", g_checks,
                g_failures);
        return 1;
    }
    printf("gamma test (%s): %d checks passed\n", suite != NULL ? suite : "all", g_checks);
    return 0;
}
