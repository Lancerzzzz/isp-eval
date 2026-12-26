/*
 * Dehaze evaluator tests (pure C11, in-memory NV12/RGB24 sources only).
 *
 * Suites:
 *   positive  - improvement/clean (limited BT.709, full BT.601), A==B
 *               no-change, regression, module identity, start_frame skip
 *   counter   - over-contrast, blind brightening, blind saturation and
 *               mismatched/over-enhanced outputs must not be improved
 *   cost      - target improvement with guard cost (noise amplification,
 *               halo/overshoot, colour cast, clipping/over-enhancement)
 *   reference - missing/invalid/unopened/wrong/mismatched/degenerate target,
 *               scene_not_triggered, missing/wrong/small/no-evidence ROIs
 *   stride    - padded Y/UV strides, sentinel padding, different A/B
 *               strides, ROIs touching frame edges, odd-sized edge ROIs
 *   abnormal  - API misuse, pair-reader failures, unsupported format or
 *               sequence, A/B mismatch, truncated source, malformed views
 */
#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                                  \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                     \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (strcmp((actual), (expected)) != 0) {                                           \
            ++g_failures;                                                                  \
            fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (actual), \
                    (expected));                                                           \
        }                                                                                  \
    } while (0)

static double t_abs(double v)
{
    return v < 0.0 ? -v : v;
}

#define CHECK_NEAR(actual, expected, tol)                                                   \
    do {                                                                                    \
        double a_ = (double)(actual);                                                       \
        double e_ = (double)(expected);                                                     \
        double t_ = (double)(tol);                                                          \
        ++g_checks;                                                                         \
        if (!(t_abs(a_ - e_) <= t_)) {                                                      \
            ++g_failures;                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s = %.6f, expected %.6f +/- %.6f\n", __FILE__,   \
                    __LINE__, #actual, a_, e_, t_);                                         \
        }                                                                                   \
    } while (0)

/* ---------------------------------------------------------------------- */
/* In-memory frame buffers and sources                                     */
/* ---------------------------------------------------------------------- */

#define TEST_W 96u
#define TEST_H 64u
#define RGB_STRIDE (TEST_W * 3u)
#define RGB_BYTES ((size_t)RGB_STRIDE * (size_t)TEST_H)

static const uint32_t k_haze_rect[4] = { 4u, 4u, 52u, 32u };
static const uint32_t k_guard_rect[4] = { 4u, 40u, 52u, 20u };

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
    bool fail_reset;
    bool fail_next;
} t_mem_source;

static bool tst_frame_init_nv12(t_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride_y,
                                uint32_t stride_uv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    size_t total;

    memset(f, 0, sizeof(*f));
    if (width < 2u || height < 2u || (width % 2u) != 0u || (height % 2u) != 0u || frames < 1u || stride_y < width ||
        stride_uv < width || (stride_uv % 2u) != 0u) {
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

static bool tst_frame_init_rgb24(t_frame *f, uint32_t width, uint32_t height, uint32_t stride)
{
    size_t total;

    memset(f, 0, sizeof(*f));
    if (width < 1u || height < 1u || width > 0xFFFFFFFFu / 3u || stride < width * 3u) {
        return false;
    }
    f->format = ISP_EVAL_PIX_RGB24;
    f->width = width;
    f->height = height;
    f->frame_count = 1u;
    f->stride_y = stride;
    f->stride_uv = 0u;
    f->range = ISP_EVAL_RANGE_FULL;
    f->matrix = ISP_EVAL_MATRIX_RGB;
    f->frame_bytes = (size_t)stride * (size_t)height;
    total = f->frame_bytes;
    f->data = (uint8_t *)malloc(total);
    if (f->data == NULL) {
        return false;
    }
    memset(f->data, 0xA5, total);
    return true;
}

static void tst_frame_free(t_frame *f)
{
    free(f->data);
    f->data = NULL;
}

static uint8_t *frame_y_ptr(const t_frame *f, uint32_t frame)
{
    return f->data + (size_t)frame * f->frame_bytes;
}

static uint8_t *frame_uv_ptr(const t_frame *f, uint32_t frame)
{
    return frame_y_ptr(f, frame) + (size_t)f->stride_y * (size_t)f->height;
}

static isp_eval_status tst_mem_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                    isp_eval_error *err)
{
    const t_mem_source *ms = (const t_mem_source *)source->impl;

    (void)err;
    *out_info = ms->info;
    return ISP_EVAL_OK;
}

static isp_eval_status tst_mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    t_mem_source *ms = (t_mem_source *)source->impl;

    if (ms->fail_reset) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_reset_failure");
    }
    ms->next_index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status tst_mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    t_mem_source *ms = (t_mem_source *)source->impl;
    const uint8_t *base;
    uint32_t w;
    uint32_t h;
    isp_eval_pixel_format fmt;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (ms->fail_next) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_read_failure");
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
    return ISP_EVAL_OK;
}

static void tst_mem_close(isp_eval_source *source)
{
    t_mem_source *ms = (t_mem_source *)source->impl;

    free(ms);
    free(source);
}

static const isp_eval_source_ops k_mem_ops = { tst_mem_info, tst_mem_reset, tst_mem_next, tst_mem_close };

static isp_eval_source *tst_wrap_source(const t_frame *f)
{
    t_mem_source *ms = (t_mem_source *)calloc(1u, sizeof(*ms));
    isp_eval_source *source;

    if (ms == NULL) {
        return NULL;
    }
    ms->base.ops = &k_mem_ops;
    ms->base.impl = ms;
    ms->info.format = f->format;
    ms->info.width = f->width;
    ms->info.height = f->height;
    ms->info.frame_count = f->frame_count;
    ms->info.range = f->range;
    ms->info.matrix = f->matrix;
    ms->stride_y = f->stride_y;
    ms->stride_uv = f->stride_uv;
    ms->actual_frames = f->frame_count;
    ms->data = f->data;
    ms->frame_bytes = f->frame_bytes;
    source = (isp_eval_source *)calloc(1u, sizeof(*source));
    if (source == NULL) {
        free(ms);
        return NULL;
    }
    source->ops = &k_mem_ops;
    source->impl = ms;
    return source;
}

static isp_eval_source *tst_wrap_source_full(const t_frame *f, uint32_t actual_frames, uint32_t view_width,
                                             uint32_t view_height, uint32_t view_stride_y, uint32_t view_stride_uv,
                                             isp_eval_pixel_format view_format)
{
    isp_eval_source *source = tst_wrap_source(f);
    t_mem_source *ms;

    if (source == NULL) {
        return NULL;
    }
    ms = (t_mem_source *)source->impl;
    ms->actual_frames = actual_frames;
    ms->view_width = view_width;
    ms->view_height = view_height;
    ms->view_stride_y = view_stride_y;
    ms->view_stride_uv = view_stride_uv;
    ms->view_format = view_format;
    return source;
}

static void tst_source_set_flags(isp_eval_source *source, bool fail_reset, bool fail_next)
{
    t_mem_source *ms = (t_mem_source *)source->impl;

    ms->fail_reset = fail_reset;
    ms->fail_next = fail_next;
}

/* ---------------------------------------------------------------------- */
/* RGB -> NV12 test encoder (inverse of frozen contract conversion)        */
/* ---------------------------------------------------------------------- */

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (uint8_t)(v + 0.5);
}

static void rgb_to_yuv_codes(const double rgb[3], isp_eval_yuv_range range, isp_eval_yuv_matrix matrix,
                             uint8_t *y_out, uint8_t *u_out, uint8_t *v_out)
{
    double kr;
    double kb;
    double kg;
    double r;
    double g;
    double b;
    double ylin;
    double cb;
    double cr;

    if (matrix == ISP_EVAL_MATRIX_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    kg = 1.0 - kr - kb;
    r = rgb[0] / 255.0;
    g = rgb[1] / 255.0;
    b = rgb[2] / 255.0;
    ylin = kr * r + kg * g + kb * b;
    cb = (b - ylin) / (2.0 * (1.0 - kb));
    cr = (r - ylin) / (2.0 * (1.0 - kr));
    if (range == ISP_EVAL_RANGE_LIMITED) {
        *y_out = clamp_round_u8(16.0 + 219.0 * ylin);
        *u_out = clamp_round_u8(128.0 + 224.0 * cb);
        *v_out = clamp_round_u8(128.0 + 224.0 * cr);
    } else {
        *y_out = clamp_round_u8(255.0 * ylin);
        *u_out = clamp_round_u8(128.0 + 255.0 * cb);
        *v_out = clamp_round_u8(128.0 + 255.0 * cr);
    }
}

static void encode_rgb_to_nv12(t_frame *dst, uint32_t frame_index, const uint8_t *rgb, uint32_t rgb_stride)
{
    uint8_t *yp = frame_y_ptr(dst, frame_index);
    uint8_t *uvp = frame_uv_ptr(dst, frame_index);
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < dst->height; ++y) {
        const uint8_t *row = rgb + (size_t)y * (size_t)rgb_stride;
        for (x = 0u; x < dst->width; ++x) {
            double pix[3];
            uint8_t yy;
            uint8_t uu;
            uint8_t vv;

            pix[0] = (double)row[(size_t)x * 3u];
            pix[1] = (double)row[(size_t)x * 3u + 1u];
            pix[2] = (double)row[(size_t)x * 3u + 2u];
            rgb_to_yuv_codes(pix, dst->range, dst->matrix, &yy, &uu, &vv);
            yp[(size_t)y * (size_t)dst->stride_y + (size_t)x] = yy;
        }
    }
    for (y = 0u; y < dst->height / 2u; ++y) {
        for (x = 0u; x < dst->width / 2u; ++x) {
            double acc[3] = { 0.0, 0.0, 0.0 };
            uint32_t dy;
            uint32_t dx;
            uint8_t yy;
            uint8_t uu;
            uint8_t vv;

            for (dy = 0u; dy < 2u; ++dy) {
                const uint8_t *row = rgb + (size_t)(y * 2u + dy) * (size_t)rgb_stride;
                for (dx = 0u; dx < 2u; ++dx) {
                    const uint8_t *p = row + (size_t)(x * 2u + dx) * 3u;
                    acc[0] += (double)p[0];
                    acc[1] += (double)p[1];
                    acc[2] += (double)p[2];
                }
            }
            acc[0] *= 0.25;
            acc[1] *= 0.25;
            acc[2] *= 0.25;
            rgb_to_yuv_codes(acc, dst->range, dst->matrix, &yy, &uu, &vv);
            uvp[(size_t)y * (size_t)dst->stride_uv + (size_t)x * 2u] = uu;
            uvp[(size_t)y * (size_t)dst->stride_uv + (size_t)x * 2u + 1u] = vv;
        }
    }
}

static bool decode_nv12_frame_to_rgb24(const t_frame *src, uint32_t frame_index, t_frame *rgb_out)
{
    isp_eval_frame_view view;
    isp_eval_error err;
    isp_eval_status status;
    const uint8_t *base = src->data + (size_t)frame_index * src->frame_bytes;

    memset(&view, 0, sizeof(view));
    view.format = src->format;
    view.width = src->width;
    view.height = src->height;
    view.data[0] = base;
    view.data[1] = base + (size_t)src->stride_y * (size_t)src->height;
    view.stride[0] = src->stride_y;
    view.stride[1] = src->stride_uv;
    view.range = src->range;
    view.matrix = src->matrix;

    isp_eval_error_clear(&err);
    status = isp_eval_frame_to_rgb8(&view, 0u, 0u, src->width, src->height, rgb_out->data, rgb_out->stride_y, &err);
    return status == ISP_EVAL_OK;
}

/* ---------------------------------------------------------------------- */
/* Synthetic scenes                                                        */
/* ---------------------------------------------------------------------- */

static void rgb_put(uint8_t *rgb, uint32_t stride, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p = rgb + (size_t)y * (size_t)stride + (size_t)x * 3u;

    p[0] = r;
    p[1] = g;
    p[2] = b;
}

typedef enum scene_b_mode {
    B_TARGET = 0,
    B_SAME_HAZY,
    B_MORE_HAZY,
    B_OVER_CONTRAST,
    B_BRIGHTEN,
    B_SATURATE,
    B_GUARD_NOISE,
    B_GUARD_HALO,
    B_GUARD_CAST,
    B_GUARD_CLIP,
    B_GUARD_RAMP,
    B_GUARD_FLAT,
    B_GUARD_CHECKER
} scene_b_mode;

static void scene_standard_target(uint8_t *rgb, uint32_t stride)
{
    static const uint8_t band_colors[4][3] = {
        { 48u, 48u, 48u }, { 96u, 64u, 40u }, { 80u, 128u, 168u }, { 208u, 196u, 176u }
    };
    uint32_t x;
    uint32_t y;
    uint32_t i;

    for (y = 0u; y < TEST_H; ++y) {
        for (x = 0u; x < TEST_W; ++x) {
            rgb_put(rgb, stride, x, y, 128u, 128u, 128u);
        }
    }
    for (i = 0u; i < 4u; ++i) {
        uint32_t y0 = k_haze_rect[1] + i * 8u;
        uint32_t y1 = y0 + 8u;
        for (y = y0; y < y1; ++y) {
            for (x = k_haze_rect[0]; x < k_haze_rect[0] + k_haze_rect[2]; ++x) {
                rgb_put(rgb, stride, x, y, band_colors[i][0], band_colors[i][1], band_colors[i][2]);
            }
        }
    }
    for (y = k_guard_rect[1]; y < k_guard_rect[1] + k_guard_rect[3]; ++y) {
        for (x = k_guard_rect[0]; x < k_guard_rect[0] + k_guard_rect[2]; ++x) {
            if (x < k_guard_rect[0] + 44u) {
                uint32_t stripe = (x - k_guard_rect[0]) / 4u;
                uint8_t v = ((stripe % 2u) == 0u) ? 40u : 210u;
                rgb_put(rgb, stride, x, y, v, v, v);
            } else {
                rgb_put(rgb, stride, x, y, 120u, 120u, 120u);
            }
        }
    }
}

static void scene_boundary_target(uint8_t *rgb, uint32_t stride)
{
    static const uint8_t block_colors[4][3] = {
        { 48u, 48u, 48u }, { 96u, 64u, 40u }, { 80u, 128u, 168u }, { 208u, 196u, 176u }
    };
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < TEST_H; ++y) {
        for (x = 0u; x < TEST_W; ++x) {
            uint32_t idx = ((x / 24u) + (y / 16u)) % 4u;
            rgb_put(rgb, stride, x, y, block_colors[idx][0], block_colors[idx][1], block_colors[idx][2]);
        }
    }
}

static void make_hazy_rgb(const uint8_t *target, uint8_t *out, uint32_t stride, const uint32_t rect[4],
                          double keep)
{
    uint32_t x;
    uint32_t y;

    memcpy(out, target, RGB_BYTES);
    for (y = rect[1]; y < rect[1] + rect[3]; ++y) {
        for (x = rect[0]; x < rect[0] + rect[2]; ++x) {
            const uint8_t *p = target + (size_t)y * (size_t)stride + (size_t)x * 3u;
            uint8_t *q = out + (size_t)y * (size_t)stride + (size_t)x * 3u;
            int c;

            for (c = 0; c < 3; ++c) {
                q[c] = clamp_round_u8(keep * (double)p[c] + (1.0 - keep) * 150.0);
            }
        }
    }
}

static void apply_target_transform(uint8_t *rgb, uint32_t stride, const uint32_t rect[4], scene_b_mode mode)
{
    static const uint8_t colors[4][3] = {
        { 48u, 48u, 48u }, { 96u, 64u, 40u }, { 80u, 128u, 168u }, { 208u, 196u, 176u }
    };
    uint32_t x;
    uint32_t y;

    (void)colors;
    for (y = rect[1]; y < rect[1] + rect[3]; ++y) {
        for (x = rect[0]; x < rect[0] + rect[2]; ++x) {
            uint8_t *p = rgb + (size_t)y * (size_t)stride + (size_t)x * 3u;

            if (mode == B_OVER_CONTRAST) {
                int c;
                for (c = 0; c < 3; ++c) {
                    p[c] = clamp_round_u8(128.0 + 1.5 * ((double)p[c] - 128.0));
                }
            } else if (mode == B_BRIGHTEN) {
                int c;
                for (c = 0; c < 3; ++c) {
                    p[c] = clamp_round_u8((double)p[c] + 55.0);
                }
            } else if (mode == B_SATURATE) {
                double r = (double)p[0];
                double g = (double)p[1];
                double b = (double)p[2];
                double yy = 0.299 * r + 0.587 * g + 0.114 * b;
                double cb = -0.168736 * r - 0.331264 * g + 0.5 * b;
                double cr = 0.5 * r - 0.418688 * g - 0.081312 * b;

                cb *= 1.8;
                cr *= 1.8;
                p[0] = clamp_round_u8(yy + 1.402 * cr);
                p[1] = clamp_round_u8(yy - 0.344136 * cb - 0.714136 * cr);
                p[2] = clamp_round_u8(yy + 1.772 * cb);
            }
        }
    }
}

static void apply_guard_variant(const uint8_t *target, uint8_t *out, uint32_t stride, const uint32_t rect[4],
                                scene_b_mode mode)
{
    uint32_t x;
    uint32_t y;

    memcpy(out, target, RGB_BYTES);
    for (y = rect[1]; y < rect[1] + rect[3]; ++y) {
        for (x = rect[0]; x < rect[0] + rect[2]; ++x) {
            const uint8_t *tp = target + (size_t)y * (size_t)stride + (size_t)x * 3u;
            uint8_t *q = out + (size_t)y * (size_t)stride + (size_t)x * 3u;

            if (mode == B_GUARD_NOISE) {
                int d = (((x + y) & 1u) != 0u) ? 18 : -18;
                int c;
                for (c = 0; c < 3; ++c) {
                    q[c] = clamp_round_u8((double)tp[c] + (double)d);
                }
            } else if (mode == B_GUARD_HALO) {
                if (x + 1u < rect[0] + rect[2]) {
                    const uint8_t *rp = target + (size_t)y * (size_t)stride + (size_t)(x + 1u) * 3u;
                    double y0 = 0.299 * tp[0] + 0.587 * tp[1] + 0.114 * tp[2];
                    double y1 = 0.299 * rp[0] + 0.587 * rp[1] + 0.114 * rp[2];

                    if (y1 - y0 >= 40.0) {
                        int c;
                        for (c = 0; c < 3; ++c) {
                            q[c] = clamp_round_u8((double)tp[c] - 35.0);
                        }
                    } else if (y0 - y1 >= 40.0) {
                        int c;
                        for (c = 0; c < 3; ++c) {
                            q[c] = clamp_round_u8((double)tp[c] + 35.0);
                        }
                    }
                }
            } else if (mode == B_GUARD_CAST) {
                q[0] = clamp_round_u8((double)tp[0] + 20.0);
                q[1] = clamp_round_u8((double)tp[1] - 6.0);
                q[2] = clamp_round_u8((double)tp[2] - 20.0);
            } else if (mode == B_GUARD_CLIP) {
                int c;
                for (c = 0; c < 3; ++c) {
                    q[c] = clamp_round_u8(1.5 * (double)tp[c]);
                }
            } else if (mode == B_GUARD_RAMP) {
                uint32_t v = 40u + 4u * (x - rect[0]);
                if (v > 244u) {
                    v = 244u;
                }
                q[0] = (uint8_t)v;
                q[1] = (uint8_t)v;
                q[2] = (uint8_t)v;
            } else if (mode == B_GUARD_FLAT) {
                q[0] = 120u;
                q[1] = 120u;
                q[2] = 120u;
            } else if (mode == B_GUARD_CHECKER) {
                uint8_t v = (((x + y) & 1u) != 0u) ? 40u : 210u;
                q[0] = v;
                q[1] = v;
                q[2] = v;
            }
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Test case fixture and manifest helpers                                  */
/* ---------------------------------------------------------------------- */

typedef struct test_case {
    uint8_t *target;
    uint8_t *a_rgb;
    uint8_t *b_rgb;
    t_frame fa;
    t_frame fb;
    t_frame fref;
    bool fa_ok;
    bool fb_ok;
    bool fref_ok;
} test_case;

static bool encode_pair(t_frame *fa, t_frame *fb, const uint8_t *a_rgb, const uint8_t *b_rgb, uint32_t sy_a,
                        uint32_t suv_a, uint32_t sy_b, uint32_t suv_b, isp_eval_yuv_range range,
                        isp_eval_yuv_matrix matrix)
{
    if (!tst_frame_init_nv12(fa, TEST_W, TEST_H, 1u, sy_a, suv_a, range, matrix)) {
        return false;
    }
    if (!tst_frame_init_nv12(fb, TEST_W, TEST_H, 1u, sy_b, suv_b, range, matrix)) {
        tst_frame_free(fa);
        return false;
    }
    encode_rgb_to_nv12(fa, 0u, a_rgb, RGB_STRIDE);
    encode_rgb_to_nv12(fb, 0u, b_rgb, RGB_STRIDE);
    return true;
}

static bool init_ref_rgb(t_frame *fref, const uint8_t *rgb)
{
    if (!tst_frame_init_rgb24(fref, TEST_W, TEST_H, RGB_STRIDE)) {
        return false;
    }
    memcpy(fref->data, rgb, RGB_BYTES);
    return true;
}

static bool case_init_standard(test_case *tc, scene_b_mode mode)
{
    memset(tc, 0, sizeof(*tc));
    tc->target = (uint8_t *)malloc(RGB_BYTES);
    tc->a_rgb = (uint8_t *)malloc(RGB_BYTES);
    tc->b_rgb = (uint8_t *)malloc(RGB_BYTES);
    if (tc->target == NULL || tc->a_rgb == NULL || tc->b_rgb == NULL) {
        free(tc->target);
        free(tc->a_rgb);
        free(tc->b_rgb);
        memset(tc, 0, sizeof(*tc));
        return false;
    }
    scene_standard_target(tc->target, RGB_STRIDE);
    make_hazy_rgb(tc->target, tc->a_rgb, RGB_STRIDE, k_haze_rect, 0.55);
    if (mode == B_TARGET) {
        memcpy(tc->b_rgb, tc->target, RGB_BYTES);
    } else if (mode == B_SAME_HAZY) {
        memcpy(tc->b_rgb, tc->a_rgb, RGB_BYTES);
    } else if (mode == B_MORE_HAZY) {
        make_hazy_rgb(tc->target, tc->b_rgb, RGB_STRIDE, k_haze_rect, 0.30);
    } else if (mode == B_OVER_CONTRAST || mode == B_BRIGHTEN || mode == B_SATURATE) {
        memcpy(tc->b_rgb, tc->target, RGB_BYTES);
        apply_target_transform(tc->b_rgb, RGB_STRIDE, k_haze_rect, mode);
    } else {
        apply_guard_variant(tc->target, tc->b_rgb, RGB_STRIDE, k_guard_rect, mode);
    }
    tc->fa_ok = encode_pair(&tc->fa, &tc->fb, tc->a_rgb, tc->b_rgb, TEST_W, TEST_W, TEST_W, TEST_W,
                            ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    tc->fb_ok = tc->fa_ok;
    tc->fref_ok = init_ref_rgb(&tc->fref, tc->target);
    return tc->fa_ok && tc->fref_ok;
}

/* Target, A and B share the same special guard pattern so only the guard
 * evidence masks differ (used for no-edge / no-flat / no-evidence checks). */
static bool case_init_guard_pattern(test_case *tc, scene_b_mode mode)
{
    memset(tc, 0, sizeof(*tc));
    tc->target = (uint8_t *)malloc(RGB_BYTES);
    tc->a_rgb = (uint8_t *)malloc(RGB_BYTES);
    tc->b_rgb = (uint8_t *)malloc(RGB_BYTES);
    if (tc->target == NULL || tc->a_rgb == NULL || tc->b_rgb == NULL) {
        free(tc->target);
        free(tc->a_rgb);
        free(tc->b_rgb);
        memset(tc, 0, sizeof(*tc));
        return false;
    }
    scene_standard_target(tc->target, RGB_STRIDE);
    apply_guard_variant(tc->target, tc->a_rgb, RGB_STRIDE, k_guard_rect, mode);
    memcpy(tc->target, tc->a_rgb, RGB_BYTES);
    make_hazy_rgb(tc->target, tc->a_rgb, RGB_STRIDE, k_haze_rect, 0.55);
    memcpy(tc->b_rgb, tc->target, RGB_BYTES);
    tc->fa_ok = encode_pair(&tc->fa, &tc->fb, tc->a_rgb, tc->b_rgb, TEST_W, TEST_W, TEST_W, TEST_W,
                            ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    tc->fb_ok = tc->fa_ok;
    tc->fref_ok = init_ref_rgb(&tc->fref, tc->target);
    return tc->fa_ok && tc->fref_ok;
}

static void case_free(test_case *tc)
{
    if (tc->fa_ok) {
        tst_frame_free(&tc->fa);
    }
    if (tc->fb_ok) {
        tst_frame_free(&tc->fb);
    }
    if (tc->fref_ok) {
        tst_frame_free(&tc->fref);
    }
    free(tc->target);
    free(tc->a_rgb);
    free(tc->b_rgb);
    memset(tc, 0, sizeof(*tc));
}

static isp_eval_source_spec spec_from_frame(const t_frame *f, const char *path)
{
    isp_eval_source_spec spec;

    memset(&spec, 0, sizeof(spec));
    spec.format = f->format;
    spec.width = f->width;
    spec.height = f->height;
    spec.frames = f->frame_count;
    spec.stride_y = f->stride_y;
    spec.stride_uv = f->stride_uv;
    spec.range = f->range;
    spec.matrix = f->matrix;
    (void)snprintf(spec.path, sizeof(spec.path), "%s", path);
    return spec;
}

static isp_eval_manifest make_manifest(const t_frame *fa, const t_frame *fb, const t_frame *fref, bool with_ref)
{
    isp_eval_manifest m;

    memset(&m, 0, sizeof(m));
    m.schema_version = 1u;
    m.provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m.case_id, "dehaze_mem_case");
    m.module = ISP_EVAL_MODULE_DEHAZE;
    strcpy(m.scene, "haze_bands_clear_detail");
    strcpy(m.source_id, "mem-fixture/dehaze");
    strcpy(m.source_frames, "frame 0");
    strcpy(m.exposure_group, "single");
    strcpy(m.arm_a_config, "dehaze=off");
    strcpy(m.arm_b_config, "dehaze=on");
    m.switch_confirmed = true;
    m.start_frame = 0u;
    m.frame_count = 1u;
    m.warmup_frames = 0u;
    m.arm_a = spec_from_frame(fa, "mem_a");
    m.arm_b = spec_from_frame(fb, "mem_b");
    if (with_ref && fref != NULL) {
        m.refs[ISP_EVAL_REF_FULL_COLOR].present = true;
        m.refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
        m.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason[0] = '\0';
        m.refs[ISP_EVAL_REF_FULL_COLOR].source = spec_from_frame(fref, "mem_ref");
    }
    return m;
}

static void add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    isp_eval_roi_role role)
{
    isp_eval_roi *r;

    if (m->roi_count >= ISP_EVAL_MAX_ROIS) {
        return;
    }
    r = &m->rois[m->roi_count];
    memset(r, 0, sizeof(*r));
    (void)snprintf(r->name, sizeof(r->name), "%s", name);
    r->x = x;
    r->y = y;
    r->width = w;
    r->height = h;
    r->role = role;
    ++m->roi_count;
}

static void add_standard_rois(isp_eval_manifest *m)
{
    add_roi(m, "haze_region", k_haze_rect[0], k_haze_rect[1], k_haze_rect[2], k_haze_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_GUARD);
}

static isp_eval_status eval_sources_ref(isp_eval_manifest *m, isp_eval_source *sa, isp_eval_source *sb,
                                        isp_eval_source *sref, isp_eval_module_result *out)
{
    isp_eval_eval_input in;
    isp_eval_error err;

    memset(&in, 0, sizeof(in));
    in.manifest = m;
    in.arm_a = sa;
    in.arm_b = sb;
    in.refs[ISP_EVAL_REF_FULL_COLOR] = sref;
    isp_eval_error_clear(&err);
    return isp_eval_eval_dehaze(&in, out, &err);
}

static isp_eval_status eval_case_frames(isp_eval_manifest *m, const t_frame *fa, const t_frame *fb,
                                        const t_frame *fref, isp_eval_module_result *out)
{
    isp_eval_source *sa = tst_wrap_source(fa);
    isp_eval_source *sb = tst_wrap_source(fb);
    isp_eval_source *sref = fref != NULL ? tst_wrap_source(fref) : NULL;
    isp_eval_status status;

    if (sa == NULL || sb == NULL || (fref != NULL && sref == NULL)) {
        if (sa != NULL) {
            isp_eval_source_close(sa);
        }
        if (sb != NULL) {
            isp_eval_source_close(sb);
        }
        if (sref != NULL) {
            isp_eval_source_close(sref);
        }
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    status = eval_sources_ref(m, sa, sb, sref, out);
    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    if (sref != NULL) {
        isp_eval_source_close(sref);
    }
    return status;
}

static isp_eval_status eval_standard_case(test_case *tc, isp_eval_manifest *m, isp_eval_module_result *out)
{
    *m = make_manifest(&tc->fa, &tc->fb, &tc->fref, true);
    add_standard_rois(m);
    return eval_case_frames(m, &tc->fa, &tc->fb, &tc->fref, out);
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0u; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

static const char *const k_all_metric_ids[8] = {
    "dehaze_region_luma_mae",     "dehaze_region_contrast_error", "dehaze_region_color_error",
    "detail_guard_target_error",  "detail_guard_halo",            "detail_guard_noise",
    "detail_guard_color_error",   "detail_guard_clip_pct"
};

static void check_metric_descriptors(const isp_eval_module_result *r)
{
    static const isp_eval_metric_role roles[8] = {
        ISP_EVAL_METRIC_ROLE_TARGET,  ISP_EVAL_METRIC_ROLE_TARGET,      ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT
    };
    static const isp_eval_metric_direction dirs[8] = {
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER
    };
    static const char *const units[8] = {
        "code8", "code8", "code8", "code8", "code8", "code8", "code8", "% pixels"
    };
    size_t i;

    CHECK(r->metric_count == 8u);
    for (i = 0u; i < 8u; ++i) {
        const isp_eval_metric_result *m = find_metric(r, k_all_metric_ids[i]);
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->role == roles[i]);
            CHECK(m->direction == dirs[i]);
            CHECK_STR_EQ(m->unit, units[i]);
            CHECK(m->id[0] != '\0');
            CHECK(m->label[0] != '\0');
        }
    }
}

static void check_all_metrics_valid(const isp_eval_module_result *r)
{
    size_t i;

    CHECK(r->metric_count == 8u);
    for (i = 0u; i < 8u; ++i) {
        const isp_eval_metric_result *m = find_metric(r, k_all_metric_ids[i]);
        ++g_checks;
        if (m == NULL || !m->valid) {
            ++g_failures;
            fprintf(stderr, "FAIL %s:%d: metric %s not valid\n", __FILE__, __LINE__, k_all_metric_ids[i]);
        }
    }
}

static void check_all_metrics_invalid(const isp_eval_module_result *r, const char *reason_substr)
{
    size_t i;

    CHECK(r->metric_count == 8u);
    CHECK(r->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(r->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(r->side_effect_note[0] != '\0');
    CHECK(strstr(r->verdict_reason, reason_substr) != NULL);
    for (i = 0u; i < r->metric_count; ++i) {
        CHECK(!r->metrics[i].valid);
        CHECK(strstr(r->metrics[i].invalid_reason, reason_substr) != NULL);
    }
}

static void check_metric_valid(const isp_eval_module_result *r, const char *id)
{
    const isp_eval_metric_result *m = find_metric(r, id);
    ++g_checks;
    if (m == NULL || !m->valid) {
        ++g_failures;
        fprintf(stderr, "FAIL %s:%d: metric %s should be valid\n", __FILE__, __LINE__, id);
    }
}

static void check_metric_invalid_contains(const isp_eval_module_result *r, const char *id,
                                          const char *reason_substr)
{
    const isp_eval_metric_result *m = find_metric(r, id);
    ++g_checks;
    if (m == NULL || m->valid || strstr(m->invalid_reason, reason_substr) == NULL) {
        ++g_failures;
        fprintf(stderr, "FAIL %s:%d: metric %s should be invalid containing '%s'\n", __FILE__, __LINE__, id,
                reason_substr);
    }
}

#define CHECK_METRIC_IMPROVED(res_ptr, id_str)                                                     \
    do {                                                                                           \
        const isp_eval_metric_result *m_ = find_metric((res_ptr), (id_str));                       \
        ++g_checks;                                                                                \
        if (m_ == NULL || !m_->valid || !(m_->b_value < m_->a_value)) {                            \
            ++g_failures;                                                                          \
            fprintf(stderr, "FAIL %s:%d: metric %s expected B<A, got valid=%d a=%.4f b=%.4f\n",    \
                    __FILE__, __LINE__, (id_str), m_ == NULL ? 0 : (int)m_->valid,                  \
                    m_ == NULL ? 0.0 : m_->a_value, m_ == NULL ? 0.0 : m_->b_value);               \
        }                                                                                          \
    } while (0)

#define CHECK_METRIC_WORSE(res_ptr, id_str)                                                        \
    do {                                                                                           \
        const isp_eval_metric_result *m_ = find_metric((res_ptr), (id_str));                       \
        ++g_checks;                                                                                \
        if (m_ == NULL || !m_->valid || !(m_->b_value > m_->a_value)) {                            \
            ++g_failures;                                                                          \
            fprintf(stderr, "FAIL %s:%d: metric %s expected B>A, got valid=%d a=%.4f b=%.4f\n",    \
                    __FILE__, __LINE__, (id_str), m_ == NULL ? 0 : (int)m_->valid,                  \
                    m_ == NULL ? 0.0 : m_->a_value, m_ == NULL ? 0.0 : m_->b_value);               \
        }                                                                                          \
    } while (0)

/* ---------------------------------------------------------------------- */
/* Positive suite                                                          */
/* ---------------------------------------------------------------------- */

static void test_improved_clean_limited(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *luma;
    const isp_eval_metric_result *contrast;
    const isp_eval_metric_result *color;
    size_t i;

    CHECK(case_init_standard(&tc, B_TARGET));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_DEHAZE);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    CHECK(strstr(res.side_effect_note, "clean:") != NULL);

    CHECK_METRIC_IMPROVED(&res, "dehaze_region_luma_mae");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_contrast_error");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_color_error");
    luma = find_metric(&res, "dehaze_region_luma_mae");
    contrast = find_metric(&res, "dehaze_region_contrast_error");
    color = find_metric(&res, "dehaze_region_color_error");
    CHECK(luma != NULL && luma->a_value > 5.0 && luma->b_value < 3.0);
    CHECK(contrast != NULL && contrast->a_value > 5.0 && contrast->b_value < 3.0);
    CHECK(color != NULL && color->a_value > 1.0 && color->b_value < 2.0);
    CHECK(luma != NULL && t_abs(isp_eval_metric_delta(luma) + (luma->a_value - luma->b_value)) < 1e-9);

    /* Guard bytes are identical in A and B, so every guard value matches. */
    for (i = 3u; i < 8u; ++i) {
        const isp_eval_metric_result *g = find_metric(&res, k_all_metric_ids[i]);
        CHECK(g != NULL && g->valid);
        if (g != NULL) {
            CHECK_NEAR(g->a_value, g->b_value, 1e-12);
        }
    }
    case_free(&tc);
}

static void test_improved_clean_full_bt601(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(case_init_standard(&tc, B_TARGET));
    tst_frame_free(&tc.fa);
    tst_frame_free(&tc.fb);
    tc.fa_ok = encode_pair(&tc.fa, &tc.fb, tc.a_rgb, tc.b_rgb, TEST_W, TEST_W, TEST_W, TEST_W,
                           ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    CHECK(tc.fa_ok);
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_luma_mae");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_contrast_error");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_color_error");
    case_free(&tc);
}

static void test_identical_ab_no_change(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    size_t i;

    CHECK(case_init_standard(&tc, B_SAME_HAZY));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");
    for (i = 0u; i < 8u; ++i) {
        const isp_eval_metric_result *mm = find_metric(&res, k_all_metric_ids[i]);
        CHECK(mm != NULL && mm->valid);
        if (mm != NULL) {
            CHECK_NEAR(mm->a_value, mm->b_value, 1e-12);
            CHECK_NEAR(isp_eval_metric_delta(mm), 0.0, 1e-12);
        }
    }
    case_free(&tc);
}

static void test_regression_worse(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(case_init_standard(&tc, B_MORE_HAZY));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    CHECK_METRIC_WORSE(&res, "dehaze_region_luma_mae");
    CHECK_METRIC_WORSE(&res, "dehaze_region_contrast_error");
    CHECK_METRIC_WORSE(&res, "dehaze_region_color_error");
    case_free(&tc);
}

static void test_module_identity(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module parsed = ISP_EVAL_MODULE_UNKNOWN;
    size_t i;
    size_t j;

    CHECK(isp_eval_module_from_name("dehaze", &parsed));
    CHECK(parsed == ISP_EVAL_MODULE_DEHAZE);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_DEHAZE), "dehaze") == 0);

    CHECK(case_init_standard(&tc, B_TARGET));
    m = make_manifest(&tc.fa, &tc.fb, &tc.fref, true);
    add_standard_rois(&m);
    m.module = ISP_EVAL_MODULE_HSV; /* evaluator must still report DEHAZE */
    CHECK(eval_case_frames(&m, &tc.fa, &tc.fb, &tc.fref, &res) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_DEHAZE);
    CHECK(res.module != ISP_EVAL_MODULE_HSV);
    CHECK(strcmp(isp_eval_module_name(res.module), "dehaze") == 0);
    for (i = 0u; i < res.metric_count; ++i) {
        CHECK(strncmp(res.metrics[i].id, "dehaze_region_", 14u) == 0 ||
              strncmp(res.metrics[i].id, "detail_guard_", 13u) == 0);
        for (j = i + 1u; j < res.metric_count; ++j) {
            CHECK(strcmp(res.metrics[i].id, res.metrics[j].id) != 0);
        }
    }
    case_free(&tc);
}

static void test_start_frame_selection(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    test_case baseline;
    isp_eval_module_result base_res;
    t_frame fa3;
    t_frame fb3;
    const isp_eval_metric_result *ma;
    const isp_eval_metric_result *mb;
    size_t i;

    CHECK(case_init_standard(&tc, B_TARGET));
    CHECK(case_init_standard(&baseline, B_TARGET));
    CHECK(eval_standard_case(&baseline, &m, &base_res) == ISP_EVAL_OK);

    CHECK(tst_frame_init_nv12(&fa3, TEST_W, TEST_H, 3u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb3, TEST_W, TEST_H, 3u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    memcpy(frame_y_ptr(&fa3, 2u), tc.fa.data, tc.fa.frame_bytes);
    memcpy(frame_y_ptr(&fb3, 2u), tc.fb.data, tc.fb.frame_bytes);

    m = make_manifest(&fa3, &fb3, &tc.fref, true);
    m.start_frame = 2u;
    m.frame_count = 1u;
    m.warmup_frames = 0u;
    add_standard_rois(&m);
    CHECK(eval_case_frames(&m, &fa3, &fb3, &tc.fref, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    for (i = 0u; i < 8u; ++i) {
        ma = find_metric(&res, k_all_metric_ids[i]);
        mb = find_metric(&base_res, k_all_metric_ids[i]);
        CHECK(ma != NULL && mb != NULL);
        if (ma != NULL && mb != NULL) {
            CHECK_NEAR(ma->a_value, mb->a_value, 1e-12);
            CHECK_NEAR(ma->b_value, mb->b_value, 1e-12);
        }
    }
    tst_frame_free(&fa3);
    tst_frame_free(&fb3);
    case_free(&tc);
    case_free(&baseline);
}

static void suite_positive(void)
{
    test_improved_clean_limited();
    test_improved_clean_full_bt601();
    test_identical_ab_no_change();
    test_regression_worse();
    test_module_identity();
    test_start_frame_selection();
}

/* ---------------------------------------------------------------------- */
/* Counterexample suite (blind / over-enhancement)                         */
/* ---------------------------------------------------------------------- */

static void test_over_contrast_rejected(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *contrast;
    const isp_eval_metric_result *luma;

    CHECK(case_init_standard(&tc, B_OVER_CONTRAST));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    contrast = find_metric(&res, "dehaze_region_contrast_error");
    luma = find_metric(&res, "dehaze_region_luma_mae");
    CHECK(contrast != NULL && contrast->valid && contrast->b_value > contrast->a_value);
    CHECK(luma != NULL && luma->valid);
    /* Even if luma MAE happens to drop, overshooting target contrast is worse. */
    if (luma != NULL && luma->valid) {
        CHECK(luma->b_value < luma->a_value);
    }
    case_free(&tc);
}

static void test_blind_brighten_rejected(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(case_init_standard(&tc, B_BRIGHTEN));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_METRIC_WORSE(&res, "dehaze_region_luma_mae");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_contrast_error");
    case_free(&tc);
}

static void test_blind_saturation_rejected(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(case_init_standard(&tc, B_SATURATE));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_METRIC_WORSE(&res, "dehaze_region_color_error");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_luma_mae");
    case_free(&tc);
}

static void test_mismatched_target_not_improved(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    uint8_t *other;
    t_frame fref_other;
    const isp_eval_metric_result *luma;

    /* Reference describes a different (darker) scene; B moves toward the
     * declared target? No: neither arm matches this target and boosting
     * contrast/brightness away from it must never count as improvement. */
    CHECK(case_init_standard(&tc, B_BRIGHTEN));
    other = (uint8_t *)malloc(RGB_BYTES);
    CHECK(other != NULL);
    if (other != NULL) {
        uint32_t i;
        scene_standard_target(other, RGB_STRIDE);
        for (i = 0u; i < RGB_BYTES; ++i) {
            other[i] = (uint8_t)(other[i] / 2u);
        }
        CHECK(init_ref_rgb(&fref_other, other));
        m = make_manifest(&tc.fa, &tc.fb, &fref_other, true);
        add_standard_rois(&m);
        CHECK(eval_case_frames(&m, &tc.fa, &tc.fb, &fref_other, &res) == ISP_EVAL_OK);
        check_metric_descriptors(&res);
        check_all_metrics_valid(&res);
        CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
        luma = find_metric(&res, "dehaze_region_luma_mae");
        CHECK(luma != NULL && luma->valid && luma->b_value > luma->a_value);
        tst_frame_free(&fref_other);
    }
    free(other);
    case_free(&tc);
}

static void suite_counter(void)
{
    test_over_contrast_rejected();
    test_blind_brighten_rejected();
    test_blind_saturation_rejected();
    test_mismatched_target_not_improved();
}

/* ---------------------------------------------------------------------- */
/* Guard cost suite                                                        */
/* ---------------------------------------------------------------------- */

static void run_guard_cost_case(scene_b_mode mode, const char *expected_note_token, const char *cost_metric_id)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *cm;

    CHECK(case_init_standard(&tc, mode));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(res.verdict_reason, "target_improved_with_side_effect_cost");
    CHECK(strstr(res.side_effect_note, "cost:") != NULL);
    CHECK(strstr(res.side_effect_note, expected_note_token) != NULL);
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_luma_mae");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_contrast_error");
    CHECK_METRIC_IMPROVED(&res, "dehaze_region_color_error");
    cm = find_metric(&res, cost_metric_id);
    CHECK(cm != NULL && cm->valid && cm->b_value > cm->a_value);
    if (cm != NULL && cm->valid) {
        CHECK(cm->b_value > cm->a_value);
    }
    case_free(&tc);
}

static void suite_cost(void)
{
    run_guard_cost_case(B_GUARD_NOISE, "guard_noise_amplified", "detail_guard_noise");
    run_guard_cost_case(B_GUARD_HALO, "guard_halo_increase", "detail_guard_halo");
    run_guard_cost_case(B_GUARD_CAST, "guard_color_error_increase", "detail_guard_color_error");
    run_guard_cost_case(B_GUARD_CLIP, "guard_clip_increase", "detail_guard_clip_pct");
}

/* ---------------------------------------------------------------------- */
/* Reference / ROI evidence suite                                          */
/* ---------------------------------------------------------------------- */

static void test_reference_gaps(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_source *sa;
    isp_eval_source *sb;
    isp_eval_source *sref;

    CHECK(case_init_standard(&tc, B_TARGET));
    sa = tst_wrap_source(&tc.fa);
    sb = tst_wrap_source(&tc.fb);
    CHECK(sa != NULL && sb != NULL);

    /* Missing reference section and NULL ref source. */
    m = make_manifest(&tc.fa, &tc.fb, NULL, false);
    add_standard_rois(&m);
    CHECK(eval_sources_ref(&m, sa, sb, NULL, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_reference:full_color");
    CHECK(res.module == ISP_EVAL_MODULE_DEHAZE);
    CHECK(strstr(res.side_effect_note, "not_measured: missing_reference:full_color") != NULL);

    /* Present but valid=no. */
    m.refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    m.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    strcpy(m.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason, "no haze-free capture");
    CHECK(eval_sources_ref(&m, sa, sb, NULL, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "invalid_reference:full_color:no haze-free capture");

    /* Present and valid=yes but the CLI did not open it. */
    m.refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
    m.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason[0] = '\0';
    CHECK(eval_sources_ref(&m, sa, sb, NULL, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "reference_not_opened:full_color");

    /* Reference reset failure and read failure. */
    sref = tst_wrap_source(&tc.fref);
    CHECK(sref != NULL);
    tst_source_set_flags(sref, true, false);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "reference_reset_failed: mem_reset_failure");
    isp_eval_source_close(sref);

    sref = tst_wrap_source(&tc.fref);
    CHECK(sref != NULL);
    tst_source_set_flags(sref, false, true);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "reference_read_failed: mem_read_failure");
    isp_eval_source_close(sref);

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    case_free(&tc);
}

static void test_reference_format_dimension_degenerate(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    t_frame wrong_dim;
    t_frame wrong_fmt;
    t_frame flat_ref;
    isp_eval_source *sref;
    isp_eval_source *sa;
    isp_eval_source *sb;
    uint8_t *flat_rgb;

    CHECK(case_init_standard(&tc, B_TARGET));
    sa = tst_wrap_source(&tc.fa);
    sb = tst_wrap_source(&tc.fb);
    CHECK(sa != NULL && sb != NULL);

    /* Wrong reference dimensions. */
    CHECK(tst_frame_init_rgb24(&wrong_dim, 64u, 48u, 64u * 3u));
    memset(wrong_dim.data, 128, wrong_dim.frame_bytes);
    m = make_manifest(&tc.fa, &tc.fb, &wrong_dim, true);
    add_standard_rois(&m);
    sref = tst_wrap_source(&wrong_dim);
    CHECK(sref != NULL);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "ab_mismatch: reference dimensions");
    isp_eval_source_close(sref);
    tst_frame_free(&wrong_dim);

    /* Wrong reference format (NV12 instead of PPM). */
    CHECK(tst_frame_init_nv12(&wrong_fmt, TEST_W, TEST_H, 1u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    encode_rgb_to_nv12(&wrong_fmt, 0u, tc.target, RGB_STRIDE);
    m = make_manifest(&tc.fa, &tc.fb, &wrong_fmt, true);
    add_standard_rois(&m);
    sref = tst_wrap_source(&wrong_fmt);
    CHECK(sref != NULL);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "unsupported_format: full_color reference must be ppm single frame");
    isp_eval_source_close(sref);
    tst_frame_free(&wrong_fmt);

    /* Constant (degenerate) target reference. */
    flat_rgb = (uint8_t *)malloc(RGB_BYTES);
    CHECK(flat_rgb != NULL);
    if (flat_rgb != NULL) {
        memset(flat_rgb, 128, RGB_BYTES);
        CHECK(init_ref_rgb(&flat_ref, flat_rgb));
        m = make_manifest(&tc.fa, &tc.fb, &flat_ref, true);
        add_standard_rois(&m);
        sref = tst_wrap_source(&flat_ref);
        CHECK(sref != NULL);
        CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "degenerate_reference:full_color_low_contrast_in_haze_region");
        isp_eval_source_close(sref);
        tst_frame_free(&flat_ref);
    }
    free(flat_rgb);

    /* Low-contrast (nearly flat) target reference. */
    flat_rgb = (uint8_t *)malloc(RGB_BYTES);
    CHECK(flat_rgb != NULL);
    if (flat_rgb != NULL) {
        uint32_t i;
        memset(flat_rgb, 120, RGB_BYTES);
        for (i = 0u; i < RGB_BYTES; i += 7u) {
            flat_rgb[i] = 123u;
        }
        CHECK(init_ref_rgb(&flat_ref, flat_rgb));
        m = make_manifest(&tc.fa, &tc.fb, &flat_ref, true);
        add_standard_rois(&m);
        sref = tst_wrap_source(&flat_ref);
        CHECK(sref != NULL);
        CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "degenerate_reference:full_color_low_contrast_in_haze_region");
        isp_eval_source_close(sref);
        tst_frame_free(&flat_ref);
    }
    free(flat_rgb);

    /* Reference identical to arm A output -> scene_not_triggered. */
    {
        t_frame decoded_ref;
        CHECK(tst_frame_init_rgb24(&decoded_ref, TEST_W, TEST_H, RGB_STRIDE));
        CHECK(decode_nv12_frame_to_rgb24(&tc.fa, 0u, &decoded_ref));
        m = make_manifest(&tc.fa, &tc.fb, &decoded_ref, true);
        add_standard_rois(&m);
        sref = tst_wrap_source(&decoded_ref);
        CHECK(sref != NULL);
        CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "scene_not_triggered:arm_a_matches_target_reference");
        isp_eval_source_close(sref);
        tst_frame_free(&decoded_ref);
    }

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    case_free(&tc);
}

static void test_roi_gaps(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_source *sa;
    isp_eval_source *sb;
    isp_eval_source *sref;

    CHECK(case_init_standard(&tc, B_TARGET));
    sa = tst_wrap_source(&tc.fa);
    sb = tst_wrap_source(&tc.fb);
    sref = tst_wrap_source(&tc.fref);
    CHECK(sa != NULL && sb != NULL && sref != NULL);

    /* Missing haze_region (dummy primary keeps pair reader happy). */
    m = make_manifest(&tc.fa, &tc.fb, &tc.fref, true);
    add_roi(&m, "dummy", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_GUARD);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_roi:haze_region");

    /* No primary ROI at all -> pair reader missing_primary_roi. */
    m.roi_count = 0u;
    add_roi(&m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_GUARD);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_primary_roi");

    /* haze_region has guard role. */
    m.roi_count = 0u;
    add_roi(&m, "haze_region", k_haze_rect[0], k_haze_rect[1], k_haze_rect[2], k_haze_rect[3], ISP_EVAL_ROI_GUARD);
    add_roi(&m, "dummy", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_GUARD);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "roi_role_invalid:haze_region:expected_primary");

    /* haze_region too small. */
    m.roi_count = 0u;
    add_roi(&m, "haze_region", 4u, 4u, 2u, 2u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_GUARD);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "no_target_evidence:haze_region_too_small");

    /* Missing detail_guard: target valid/improved but side effect unmeasured. */
    m.roi_count = 0u;
    add_roi(&m, "haze_region", k_haze_rect[0], k_haze_rect[1], k_haze_rect[2], k_haze_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_metric_valid(&res, "dehaze_region_luma_mae");
    check_metric_valid(&res, "dehaze_region_contrast_error");
    check_metric_valid(&res, "dehaze_region_color_error");
    check_metric_invalid_contains(&res, "detail_guard_target_error", "missing_roi:detail_guard");
    check_metric_invalid_contains(&res, "detail_guard_halo", "missing_roi:detail_guard");
    check_metric_invalid_contains(&res, "detail_guard_noise", "missing_roi:detail_guard");
    check_metric_invalid_contains(&res, "detail_guard_color_error", "missing_roi:detail_guard");
    check_metric_invalid_contains(&res, "detail_guard_clip_pct", "missing_roi:detail_guard");
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "missing_roi:detail_guard") != NULL);

    /* detail_guard with primary role. */
    m.roi_count = 0u;
    add_roi(&m, "haze_region", k_haze_rect[0], k_haze_rect[1], k_haze_rect[2], k_haze_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "detail_guard", k_guard_rect[0], k_guard_rect[1], k_guard_rect[2], k_guard_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    check_metric_invalid_contains(&res, "detail_guard_target_error",
                                  "roi_role_invalid:detail_guard:expected_guard");
    CHECK(strstr(res.side_effect_note, "roi_role_invalid:detail_guard:expected_guard") != NULL);

    /* 1x1 detail_guard -> guard_too_small. */
    m.roi_count = 0u;
    add_roi(&m, "haze_region", k_haze_rect[0], k_haze_rect[1], k_haze_rect[2], k_haze_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "detail_guard", 40u, 40u, 1u, 1u, ISP_EVAL_ROI_GUARD);
    CHECK(eval_sources_ref(&m, sa, sb, sref, &res) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    check_metric_invalid_contains(&res, "detail_guard_target_error", "no_guard_evidence:guard_too_small");
    CHECK(strstr(res.side_effect_note, "not_measured: no_guard_evidence:guard_too_small") != NULL);

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    isp_eval_source_close(sref);
    case_free(&tc);
}

static void test_roi_evidence_edges(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;

    /* Guard is a smooth ramp: neither flat (<=2) nor edge (>=12) evidence. */
    CHECK(case_init_guard_pattern(&tc, B_GUARD_RAMP));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_descriptors(&res);
    check_metric_valid(&res, "dehaze_region_luma_mae");
    check_metric_valid(&res, "detail_guard_target_error");
    check_metric_valid(&res, "detail_guard_color_error");
    check_metric_valid(&res, "detail_guard_clip_pct");
    check_metric_invalid_contains(&res, "detail_guard_halo", "no_guard_edge_evidence");
    check_metric_invalid_contains(&res, "detail_guard_noise", "no_guard_flat_evidence");
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "no_guard_detail_evidence") != NULL);
    case_free(&tc);

    /* Guard is pure flat: noise evidence exists, halo not measurable. */
    CHECK(case_init_guard_pattern(&tc, B_GUARD_FLAT));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_invalid_contains(&res, "detail_guard_halo", "no_guard_edge_evidence");
    check_metric_valid(&res, "detail_guard_noise");
    check_metric_valid(&res, "detail_guard_target_error");
    check_metric_valid(&res, "detail_guard_color_error");
    check_metric_valid(&res, "detail_guard_clip_pct");
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strstr(res.side_effect_note, "guard_halo=not_measured") != NULL);
    case_free(&tc);

    /* Guard is a 1px checker: halo evidence exists, flat/noise not measurable. */
    CHECK(case_init_guard_pattern(&tc, B_GUARD_CHECKER));
    CHECK(eval_standard_case(&tc, &m, &res) == ISP_EVAL_OK);
    check_metric_valid(&res, "detail_guard_halo");
    check_metric_invalid_contains(&res, "detail_guard_noise", "no_guard_flat_evidence");
    check_metric_valid(&res, "detail_guard_target_error");
    check_metric_valid(&res, "detail_guard_color_error");
    check_metric_valid(&res, "detail_guard_clip_pct");
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strstr(res.side_effect_note, "guard_noise=not_measured") != NULL);
    case_free(&tc);
}

static void suite_reference(void)
{
    test_reference_gaps();
    test_reference_format_dimension_degenerate();
    test_roi_gaps();
    test_roi_evidence_edges();
}

/* ---------------------------------------------------------------------- */
/* Stride / boundary suite                                                 */
/* ---------------------------------------------------------------------- */

static void test_padded_strides_standard(void)
{
    test_case compact;
    test_case padded;
    test_case mixed;
    isp_eval_manifest m;
    isp_eval_module_result rc;
    isp_eval_module_result rp;
    isp_eval_module_result rm;
    size_t i;
    const isp_eval_metric_result *mc;
    const isp_eval_metric_result *mp;
    size_t sentinel_offset;

    CHECK(case_init_standard(&compact, B_TARGET));
    {
        t_frame fa;
        t_frame fb;
        t_frame fref;
        uint8_t *a_copy;
        uint8_t *b_copy;
        uint8_t *t_copy;

        a_copy = (uint8_t *)malloc(RGB_BYTES);
        b_copy = (uint8_t *)malloc(RGB_BYTES);
        t_copy = (uint8_t *)malloc(RGB_BYTES);
        CHECK(a_copy != NULL && b_copy != NULL && t_copy != NULL);
        if (a_copy == NULL || b_copy == NULL || t_copy == NULL) {
            free(a_copy);
            free(b_copy);
            free(t_copy);
            case_free(&compact);
            return;
        }
        memcpy(a_copy, compact.a_rgb, RGB_BYTES);
        memcpy(b_copy, compact.b_rgb, RGB_BYTES);
        memcpy(t_copy, compact.target, RGB_BYTES);

        /* Padded strides (Y 112, UV 104) with 0xA5 sentinel padding. */
        CHECK(encode_pair(&fa, &fb, a_copy, b_copy, 112u, 104u, 112u, 104u, ISP_EVAL_RANGE_LIMITED,
                          ISP_EVAL_MATRIX_BT709));
        CHECK(init_ref_rgb(&fref, t_copy));
        memset(&padded, 0, sizeof(padded));
        padded.target = t_copy;
        padded.a_rgb = a_copy;
        padded.b_rgb = b_copy;
        padded.fa = fa;
        padded.fb = fb;
        padded.fref = fref;
        padded.fa_ok = true;
        padded.fb_ok = true;
        padded.fref_ok = true;

        /* Mixed strides: A 112/104, B 120/112. */
        {
            t_frame fa2;
            t_frame fb2;

            CHECK(encode_pair(&fa2, &fb2, a_copy, b_copy, 112u, 104u, 120u, 112u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
            memset(&mixed, 0, sizeof(mixed));
            mixed.target = NULL;
            mixed.a_rgb = NULL;
            mixed.b_rgb = NULL;
            mixed.fa = fa2;
            mixed.fb = fb2;
            mixed.fref = fref;
            mixed.fa_ok = true;
            mixed.fb_ok = true;
            mixed.fref_ok = false;
            m = make_manifest(&mixed.fa, &mixed.fb, &padded.fref, true);
            add_standard_rois(&m);
            CHECK(eval_case_frames(&m, &mixed.fa, &mixed.fb, &padded.fref, &rm) == ISP_EVAL_OK);
        }

        CHECK(eval_standard_case(&compact, &m, &rc) == ISP_EVAL_OK);
        {
            isp_eval_manifest m2;

            m2 = make_manifest(&padded.fa, &padded.fb, &padded.fref, true);
            add_standard_rois(&m2);
            CHECK(eval_case_frames(&m2, &padded.fa, &padded.fb, &padded.fref, &rp) == ISP_EVAL_OK);
        }
        check_all_metrics_valid(&rc);
        check_all_metrics_valid(&rp);
        check_all_metrics_valid(&rm);
        CHECK(rc.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(rp.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(rm.verdict == ISP_EVAL_VERDICT_IMPROVED);
        for (i = 0u; i < 8u; ++i) {
            mc = find_metric(&rc, k_all_metric_ids[i]);
            mp = find_metric(&rp, k_all_metric_ids[i]);
            CHECK(mc != NULL && mp != NULL);
            if (mc != NULL && mp != NULL) {
                CHECK(mp->valid == mc->valid);
                CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
                CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
            }
            mp = find_metric(&rm, k_all_metric_ids[i]);
            CHECK(mc != NULL && mp != NULL);
            if (mc != NULL && mp != NULL) {
                CHECK(mp->valid == mc->valid);
                CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
                CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
            }
        }
        /* Padding sentinels must not have been modified by evaluation. */
        sentinel_offset = (size_t)padded.fa.stride_y;
        CHECK(padded.fa.data[sentinel_offset - 1u] == 0xA5u);
        CHECK(padded.fa.data[(size_t)padded.fa.stride_y * (size_t)TEST_H - 1u] == 0xA5u);

        tst_frame_free(&mixed.fa);
        tst_frame_free(&mixed.fb);
        /* padded shares fref with compact; only free its own NV12 frames. */
        tst_frame_free(&padded.fa);
        tst_frame_free(&padded.fb);
        tst_frame_free(&padded.fref);
        free(a_copy);
        free(b_copy);
        free(t_copy);
        case_free(&compact);
    }
}

static void test_padded_strides_edge_rois(void)
{
    static const uint32_t haze_even[4] = { 40u, 40u, 56u, 24u };
    static const uint32_t guard_even[4] = { 0u, 0u, 48u, 32u };
    static const uint32_t haze_odd[4] = { 41u, 41u, 55u, 23u };
    static const uint32_t guard_odd[4] = { 1u, 1u, 31u, 29u };
    uint8_t *target;
    uint8_t *a_rgb;
    uint8_t *b_rgb;
    t_frame fref;
    isp_eval_manifest m;
    isp_eval_module_result res_compact;
    isp_eval_module_result res_padded;
    isp_eval_module_result res_odd_compact;
    isp_eval_module_result res_odd_padded;
    const isp_eval_metric_result *mc;
    const isp_eval_metric_result *mp;
    size_t i;

    target = (uint8_t *)malloc(RGB_BYTES);
    a_rgb = (uint8_t *)malloc(RGB_BYTES);
    b_rgb = (uint8_t *)malloc(RGB_BYTES);
    CHECK(target != NULL && a_rgb != NULL && b_rgb != NULL);
    if (target == NULL || a_rgb == NULL || b_rgb == NULL) {
        free(target);
        free(a_rgb);
        free(b_rgb);
        return;
    }
    scene_boundary_target(target, RGB_STRIDE);
    make_hazy_rgb(target, a_rgb, RGB_STRIDE, haze_even, 0.55);
    memcpy(b_rgb, target, RGB_BYTES);
    CHECK(init_ref_rgb(&fref, target));

    {
        t_frame fa_c;
        t_frame fb_c;
        t_frame fa_p;
        t_frame fb_p;
        isp_eval_manifest mp_manifest;

        CHECK(encode_pair(&fa_c, &fb_c, a_rgb, b_rgb, TEST_W, TEST_W, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                          ISP_EVAL_MATRIX_BT709));
        CHECK(encode_pair(&fa_p, &fb_p, a_rgb, b_rgb, 112u, 104u, 112u, 104u, ISP_EVAL_RANGE_LIMITED,
                          ISP_EVAL_MATRIX_BT709));

        /* Even ROIs touching right and bottom frame edges. */
        m = make_manifest(&fa_c, &fb_c, &fref, true);
        add_roi(&m, "haze_region", haze_even[0], haze_even[1], haze_even[2], haze_even[3],
                ISP_EVAL_ROI_PRIMARY);
        add_roi(&m, "detail_guard", guard_even[0], guard_even[1], guard_even[2], guard_even[3],
                ISP_EVAL_ROI_GUARD);
        CHECK(eval_case_frames(&m, &fa_c, &fb_c, &fref, &res_compact) == ISP_EVAL_OK);
        check_all_metrics_valid(&res_compact);
        CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

        mp_manifest = make_manifest(&fa_p, &fb_p, &fref, true);
        add_roi(&mp_manifest, "haze_region", haze_even[0], haze_even[1], haze_even[2], haze_even[3],
                ISP_EVAL_ROI_PRIMARY);
        add_roi(&mp_manifest, "detail_guard", guard_even[0], guard_even[1], guard_even[2], guard_even[3],
                ISP_EVAL_ROI_GUARD);
        CHECK(eval_case_frames(&mp_manifest, &fa_p, &fb_p, &fref, &res_padded) == ISP_EVAL_OK);
        check_all_metrics_valid(&res_padded);
        CHECK(res_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
        for (i = 0u; i < 8u; ++i) {
            mc = find_metric(&res_compact, k_all_metric_ids[i]);
            mp = find_metric(&res_padded, k_all_metric_ids[i]);
            CHECK(mc != NULL && mp != NULL);
            if (mc != NULL && mp != NULL) {
                CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
                CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
            }
        }

        /* Odd-sized ROIs touching right/bottom and top/left frame edges. */
        {
            uint8_t *a_odd = (uint8_t *)malloc(RGB_BYTES);
            uint8_t *b_odd = (uint8_t *)malloc(RGB_BYTES);
            t_frame fa_o;
            t_frame fb_o;
            t_frame fa_op;
            t_frame fb_op;

            CHECK(a_odd != NULL && b_odd != NULL);
            if (a_odd != NULL && b_odd != NULL) {
                isp_eval_manifest mo;
                isp_eval_manifest mo2;

                make_hazy_rgb(target, a_odd, RGB_STRIDE, haze_odd, 0.55);
                memcpy(b_odd, target, RGB_BYTES);
                CHECK(encode_pair(&fa_o, &fb_o, a_odd, b_odd, TEST_W, TEST_W, TEST_W, TEST_W,
                                  ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709));
                CHECK(encode_pair(&fa_op, &fb_op, a_odd, b_odd, 112u, 104u, 112u, 104u, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
                mo = make_manifest(&fa_o, &fb_o, &fref, true);
                add_roi(&mo, "haze_region", haze_odd[0], haze_odd[1], haze_odd[2], haze_odd[3],
                        ISP_EVAL_ROI_PRIMARY);
                add_roi(&mo, "detail_guard", guard_odd[0], guard_odd[1], guard_odd[2], guard_odd[3],
                        ISP_EVAL_ROI_GUARD);
                CHECK(eval_case_frames(&mo, &fa_o, &fb_o, &fref, &res_odd_compact) == ISP_EVAL_OK);
                check_all_metrics_valid(&res_odd_compact);
                CHECK(res_odd_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

                mo2 = make_manifest(&fa_op, &fb_op, &fref, true);
                add_roi(&mo2, "haze_region", haze_odd[0], haze_odd[1], haze_odd[2], haze_odd[3],
                        ISP_EVAL_ROI_PRIMARY);
                add_roi(&mo2, "detail_guard", guard_odd[0], guard_odd[1], guard_odd[2], guard_odd[3],
                        ISP_EVAL_ROI_GUARD);
                CHECK(eval_case_frames(&mo2, &fa_op, &fb_op, &fref, &res_odd_padded) == ISP_EVAL_OK);
                check_all_metrics_valid(&res_odd_padded);
                CHECK(res_odd_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
                for (i = 0u; i < 8u; ++i) {
                    mc = find_metric(&res_odd_compact, k_all_metric_ids[i]);
                    mp = find_metric(&res_odd_padded, k_all_metric_ids[i]);
                    CHECK(mc != NULL && mp != NULL);
                    if (mc != NULL && mp != NULL) {
                        CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
                        CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
                    }
                }
                tst_frame_free(&fa_o);
                tst_frame_free(&fb_o);
                tst_frame_free(&fa_op);
                tst_frame_free(&fb_op);
            }
            free(a_odd);
            free(b_odd);
        }

        tst_frame_free(&fa_c);
        tst_frame_free(&fb_c);
        tst_frame_free(&fa_p);
        tst_frame_free(&fb_p);
    }
    tst_frame_free(&fref);
    free(target);
    free(a_rgb);
    free(b_rgb);
}

static void suite_stride(void)
{
    test_padded_strides_standard();
    test_padded_strides_edge_rois();
}

/* ---------------------------------------------------------------------- */
/* Abnormal input suite                                                    */
/* ---------------------------------------------------------------------- */

static void test_abnormal_inputs(void)
{
    test_case tc;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_eval_input in;
    isp_eval_error err;
    isp_eval_source *sa;
    isp_eval_source *sb;
    isp_eval_source *sref;

    /* API misuse. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_dehaze(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_dehaze(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_dehaze(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    CHECK(case_init_standard(&tc, B_TARGET));
    sa = tst_wrap_source(&tc.fa);
    sb = tst_wrap_source(&tc.fb);
    sref = tst_wrap_source(&tc.fref);
    CHECK(sa != NULL && sb != NULL && sref != NULL);
    m = make_manifest(&tc.fa, &tc.fb, &tc.fref, true);
    add_standard_rois(&m);

    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = sa;
    in.arm_b = sb;
    in.refs[ISP_EVAL_REF_FULL_COLOR] = sref;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_DEHAZE);

    /* Missing manifest / sources. */
    in.manifest = NULL;
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_manifest");
    in.manifest = &m;

    in.arm_b = NULL;
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_source:arm_b");
    in.arm_b = sb;

    /* switch_confirmed = no. */
    m.switch_confirmed = false;
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "switch_not_confirmed");
    m.switch_confirmed = true;

    /* ROI out of bounds. */
    m.roi_count = 0u;
    add_standard_rois(&m);
    m.rois[1].x = TEST_W - 4u;
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "invalid_roi");
    m.roi_count = 0u;
    add_standard_rois(&m);

    /* frame_count=0 rejected by pair reader. */
    m.frame_count = 0u;
    CHECK(isp_eval_eval_dehaze(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "sequence_invalid");
    m.frame_count = 1u;

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    isp_eval_source_close(sref);
    case_free(&tc);

    /* PPM/RGB24 arms are unsupported. */
    {
        t_frame ra;
        t_frame rb;
        t_frame fref;

        CHECK(tst_frame_init_rgb24(&ra, TEST_W, TEST_H, RGB_STRIDE));
        CHECK(tst_frame_init_rgb24(&rb, TEST_W, TEST_H, RGB_STRIDE));
        memset(ra.data, 64, ra.frame_bytes);
        memset(rb.data, 64, rb.frame_bytes);
        CHECK(tst_frame_init_rgb24(&fref, TEST_W, TEST_H, RGB_STRIDE));
        memset(fref.data, 128, fref.frame_bytes);
        m = make_manifest(&ra, &rb, &fref, true);
        add_standard_rois(&m);
        CHECK(eval_case_frames(&m, &ra, &rb, &fref, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_format:expected_nv12:got=ppm");
        tst_frame_free(&ra);
        tst_frame_free(&rb);
        tst_frame_free(&fref);
    }

    /* Multi-frame and warmup sequences are unsupported. */
    {
        t_frame fa2;
        t_frame fb2;
        t_frame fref;
        uint8_t *target = (uint8_t *)malloc(RGB_BYTES);
        uint8_t *a_rgb = (uint8_t *)malloc(RGB_BYTES);
        uint8_t *b_rgb = (uint8_t *)malloc(RGB_BYTES);

        CHECK(target != NULL && a_rgb != NULL && b_rgb != NULL);
        if (target != NULL && a_rgb != NULL && b_rgb != NULL) {
            scene_standard_target(target, RGB_STRIDE);
            make_hazy_rgb(target, a_rgb, RGB_STRIDE, k_haze_rect, 0.55);
            memcpy(b_rgb, target, RGB_BYTES);
            CHECK(tst_frame_init_nv12(&fa2, TEST_W, TEST_H, 2u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT709));
            CHECK(tst_frame_init_nv12(&fb2, TEST_W, TEST_H, 2u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT709));
            encode_rgb_to_nv12(&fa2, 0u, a_rgb, RGB_STRIDE);
            encode_rgb_to_nv12(&fa2, 1u, a_rgb, RGB_STRIDE);
            encode_rgb_to_nv12(&fb2, 0u, b_rgb, RGB_STRIDE);
            encode_rgb_to_nv12(&fb2, 1u, b_rgb, RGB_STRIDE);
            CHECK(init_ref_rgb(&fref, target));

            m = make_manifest(&fa2, &fb2, &fref, true);
            add_standard_rois(&m);
            m.frame_count = 2u;
            CHECK(eval_case_frames(&m, &fa2, &fb2, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "unsupported_sequence:");
            CHECK(strstr(res.verdict_reason, "dehaze_evaluates_single_scoring_frame") != NULL);

            m.frame_count = 1u;
            m.start_frame = 1u;
            m.warmup_frames = 1u;
            CHECK(eval_case_frames(&m, &fa2, &fb2, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "unsupported_sequence:");

            tst_frame_free(&fa2);
            tst_frame_free(&fb2);
            tst_frame_free(&fref);
        }
        free(target);
        free(a_rgb);
        free(b_rgb);
    }

    /* A/B dimension and format mismatch. */
    {
        t_frame ma;
        t_frame mb;
        t_frame fref;
        uint8_t *target = (uint8_t *)malloc(RGB_BYTES);
        uint8_t *a_rgb = (uint8_t *)malloc(RGB_BYTES);

        CHECK(target != NULL && a_rgb != NULL);
        if (target != NULL && a_rgb != NULL) {
            scene_standard_target(target, RGB_STRIDE);
            make_hazy_rgb(target, a_rgb, RGB_STRIDE, k_haze_rect, 0.55);
            CHECK(tst_frame_init_nv12(&ma, TEST_W, TEST_H, 1u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT709));
            CHECK(tst_frame_init_nv12(&mb, 62u, TEST_H, 1u, 62u, 62u, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT709));
            encode_rgb_to_nv12(&ma, 0u, a_rgb, RGB_STRIDE);
            memset(mb.data, 80, mb.frame_bytes);
            CHECK(init_ref_rgb(&fref, target));
            m = make_manifest(&ma, &mb, &fref, true);
            add_standard_rois(&m);
            CHECK(eval_case_frames(&m, &ma, &mb, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "ab_mismatch");

            /* range mismatch */
            tst_frame_free(&mb);
            CHECK(tst_frame_init_nv12(&mb, TEST_W, TEST_H, 1u, TEST_W, TEST_W, ISP_EVAL_RANGE_FULL,
                                      ISP_EVAL_MATRIX_BT709));
            encode_rgb_to_nv12(&mb, 0u, a_rgb, RGB_STRIDE);
            m = make_manifest(&ma, &mb, &fref, true);
            add_standard_rois(&m);
            CHECK(eval_case_frames(&m, &ma, &mb, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "ab_mismatch");

            /* matrix mismatch */
            tst_frame_free(&mb);
            CHECK(tst_frame_init_nv12(&mb, TEST_W, TEST_H, 1u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT601));
            encode_rgb_to_nv12(&mb, 0u, a_rgb, RGB_STRIDE);
            m = make_manifest(&ma, &mb, &fref, true);
            add_standard_rois(&m);
            CHECK(eval_case_frames(&m, &ma, &mb, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "ab_mismatch");

            tst_frame_free(&ma);
            tst_frame_free(&mb);
            tst_frame_free(&fref);
        }
        free(target);
        free(a_rgb);
    }

    /* A/B format mismatch NV12 vs RGB24. */
    {
        t_frame na;
        t_frame nb;
        t_frame fref;
        uint8_t *target = (uint8_t *)malloc(RGB_BYTES);
        uint8_t *a_rgb = (uint8_t *)malloc(RGB_BYTES);

        CHECK(target != NULL && a_rgb != NULL);
        if (target != NULL && a_rgb != NULL) {
            scene_standard_target(target, RGB_STRIDE);
            make_hazy_rgb(target, a_rgb, RGB_STRIDE, k_haze_rect, 0.55);
            CHECK(tst_frame_init_nv12(&na, TEST_W, TEST_H, 1u, TEST_W, TEST_W, ISP_EVAL_RANGE_LIMITED,
                                      ISP_EVAL_MATRIX_BT709));
            CHECK(tst_frame_init_rgb24(&nb, TEST_W, TEST_H, RGB_STRIDE));
            encode_rgb_to_nv12(&na, 0u, a_rgb, RGB_STRIDE);
            memcpy(nb.data, target, RGB_BYTES);
            CHECK(init_ref_rgb(&fref, target));
            m = make_manifest(&na, &nb, &fref, true);
            add_standard_rois(&m);
            CHECK(eval_case_frames(&m, &na, &nb, &fref, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "ab_mismatch");
            tst_frame_free(&na);
            tst_frame_free(&nb);
            tst_frame_free(&fref);
        }
        free(target);
        free(a_rgb);
    }

    /* Truncated / malformed frame views. */
    {
        test_case late_tc;
        isp_eval_source *esa;
        isp_eval_source *esb;

        CHECK(case_init_standard(&late_tc, B_TARGET));
        m = make_manifest(&late_tc.fa, &late_tc.fb, &late_tc.fref, true);
        add_standard_rois(&m);

        esa = tst_wrap_source_full(&late_tc.fa, 0u, 0u, 0u, 0u, 0u, ISP_EVAL_PIX_UNKNOWN);
        esb = tst_wrap_source(&late_tc.fb);
        CHECK(esa != NULL && esb != NULL);
        {
            isp_eval_source *esr = tst_wrap_source(&late_tc.fref);

            CHECK(esr != NULL);
            CHECK(eval_sources_ref(&m, esa, esb, esr, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "source_eof_before_expected_frame");
            isp_eval_source_close(esr);
        }
        isp_eval_source_close(esa);
        isp_eval_source_close(esb);

        /* Invalid Y/UV stride view (UV stride odd/smaller). */
        esa = tst_wrap_source_full(&late_tc.fa, 1u, 0u, 0u, TEST_W, 62u, ISP_EVAL_PIX_UNKNOWN);
        esb = tst_wrap_source(&late_tc.fb);
        CHECK(esa != NULL && esb != NULL);
        {
            isp_eval_source *esr = tst_wrap_source(&late_tc.fref);

            CHECK(esr != NULL);
            CHECK(eval_sources_ref(&m, esa, esb, esr, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "invalid_frame_view");
            isp_eval_source_close(esr);
        }
        isp_eval_source_close(esa);
        isp_eval_source_close(esb);

        /* Frame view dimensions disagree with source info. */
        esa = tst_wrap_source_full(&late_tc.fa, 1u, 60u, TEST_H, TEST_W, TEST_W, ISP_EVAL_PIX_UNKNOWN);
        esb = tst_wrap_source(&late_tc.fb);
        CHECK(esa != NULL && esb != NULL);
        {
            isp_eval_source *esr = tst_wrap_source(&late_tc.fref);

            CHECK(esr != NULL);
            CHECK(eval_sources_ref(&m, esa, esb, esr, &res) == ISP_EVAL_OK);
            check_all_metrics_invalid(&res, "frame_view_mismatch");
            isp_eval_source_close(esr);
        }
        isp_eval_source_close(esa);
        isp_eval_source_close(esb);

        case_free(&late_tc);
    }
}

static void suite_abnormal(void)
{
    test_abnormal_inputs();
}

/* ---------------------------------------------------------------------- */
/* Runner                                                                  */
/* ---------------------------------------------------------------------- */

typedef struct test_suite {
    const char *name;
    void (*fn)(void);
} test_suite;

static const test_suite k_suites[] = {
    { "positive", suite_positive },   { "counter", suite_counter },     { "cost", suite_cost },
    { "reference", suite_reference }, { "stride", suite_stride },       { "abnormal", suite_abnormal }
};

int main(int argc, char **argv)
{
    size_t i;

    if (argc > 2) {
        fprintf(stderr, "usage: %s [suite]\n", argv[0]);
        return 2;
    }
    if (argc == 2) {
        for (i = 0u; i < sizeof(k_suites) / sizeof(k_suites[0]); ++i) {
            if (strcmp(argv[1], k_suites[i].name) == 0) {
                g_checks = 0;
                g_failures = 0;
                k_suites[i].fn();
                printf("dehaze suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks, g_failures);
                return g_failures == 0 ? 0 : 1;
            }
        }
        fprintf(stderr, "unknown suite: %s\n", argv[1]);
        return 2;
    }
    for (i = 0u; i < sizeof(k_suites) / sizeof(k_suites[0]); ++i) {
        int c0 = g_checks;
        int f0 = g_failures;
        k_suites[i].fn();
        printf("dehaze suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks - c0, g_failures - f0);
    }
    printf("dehaze test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
