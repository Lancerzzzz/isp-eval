#include "isp_eval/analysis.h"
#include "isp_eval/isp_eval.h"
#include "isp_eval/metric.h"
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

typedef struct mem_frame {
    uint8_t *y;
    uint8_t *uv;
} mem_frame;

typedef struct mem_source {
    isp_eval_source base;
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    mem_frame *frames;
    uint32_t view_width;
    uint32_t view_height;
    uint32_t view_stride_y;
    uint32_t view_stride_uv;
    isp_eval_pixel_format view_format;
} mem_source;

static isp_eval_status mem_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const mem_source *s = (const mem_source *)source->impl;

    (void)err;
    *out_info = s->info;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    mem_source *s = (mem_source *)source->impl;

    (void)err;
    s->next_index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    mem_source *s = (mem_source *)source->impl;
    uint32_t w;
    uint32_t h;
    isp_eval_pixel_format format;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (s->next_index >= s->actual_frames) {
        return ISP_EVAL_EOF;
    }
    memset(out_frame, 0, sizeof(*out_frame));
    format = s->view_format != ISP_EVAL_PIX_UNKNOWN ? s->view_format : s->info.format;
    w = s->view_width != 0u ? s->view_width : s->info.width;
    h = s->view_height != 0u ? s->view_height : s->info.height;
    out_frame->format = format;
    out_frame->width = w;
    out_frame->height = h;
    out_frame->data[0] = s->frames[s->next_index].y;
    if (format == ISP_EVAL_PIX_RGB24) {
        out_frame->data[1] = NULL;
        out_frame->stride[0] = s->view_stride_y != 0u ? s->view_stride_y : s->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        out_frame->data[1] = s->frames[s->next_index].uv;
        out_frame->stride[0] = s->view_stride_y != 0u ? s->view_stride_y : s->stride_y;
        out_frame->stride[1] = s->view_stride_uv != 0u ? s->view_stride_uv : s->stride_uv;
        out_frame->range = s->info.range;
        out_frame->matrix = s->info.matrix;
    }
    ++s->next_index;
    return ISP_EVAL_OK;
}

static void mem_close(isp_eval_source *source)
{
    mem_source *s = (mem_source *)source->impl;
    uint32_t i;

    if (s == NULL) {
        return;
    }
    for (i = 0u; i < s->actual_frames; ++i) {
        free(s->frames[i].y);
        free(s->frames[i].uv);
    }
    free(s->frames);
    free(s);
}

static const isp_eval_source_ops MEM_OPS = {mem_info, mem_reset, mem_next, mem_close};

static mem_source *mem_create(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                              uint32_t stride_y, uint32_t stride_uv, isp_eval_pixel_format format,
                              isp_eval_yuv_range range, isp_eval_yuv_matrix matrix, uint8_t padding)
{
    mem_source *s;
    uint32_t i;

    s = (mem_source *)calloc(1u, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->base.ops = &MEM_OPS;
    s->base.impl = s;
    s->info.format = format;
    s->info.width = width;
    s->info.height = height;
    s->info.frame_count = declared_frames;
    s->info.range = range;
    s->info.matrix = matrix;
    s->actual_frames = actual_frames;
    if (format == ISP_EVAL_PIX_RGB24) {
        s->stride_y = width * 3u;
        s->stride_uv = 0u;
    } else {
        s->stride_y = stride_y;
        s->stride_uv = stride_uv;
    }
    s->frames = (mem_frame *)calloc(actual_frames > 0u ? actual_frames : 1u, sizeof(*s->frames));
    if (s->frames == NULL) {
        free(s);
        return NULL;
    }
    for (i = 0u; i < actual_frames; ++i) {
        uint64_t y_size = (uint64_t)s->stride_y * (uint64_t)height;

        if (y_size == 0u || y_size > (uint64_t)((size_t)-1)) {
            mem_close(&s->base);
            return NULL;
        }
        s->frames[i].y = (uint8_t *)malloc((size_t)y_size);
        if (s->frames[i].y == NULL) {
            mem_close(&s->base);
            return NULL;
        }
        memset(s->frames[i].y, padding, (size_t)y_size);
        if (format == ISP_EVAL_PIX_NV12) {
            uint64_t uv_size = (uint64_t)s->stride_uv * (uint64_t)(height / 2u);

            if (uv_size == 0u || uv_size > (uint64_t)((size_t)-1)) {
                mem_close(&s->base);
                return NULL;
            }
            s->frames[i].uv = (uint8_t *)malloc((size_t)uv_size);
            if (s->frames[i].uv == NULL) {
                mem_close(&s->base);
                return NULL;
            }
            memset(s->frames[i].uv, padding, (size_t)uv_size);
        }
    }
    return s;
}

static mem_source *mem_create_nv12(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                                   uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range, uint8_t padding)
{
    return mem_create(width, height, actual_frames, declared_frames, stride_y, stride_uv, ISP_EVAL_PIX_NV12, range,
                      ISP_EVAL_MATRIX_BT709, padding);
}

static void mem_set_view(mem_source *s, uint32_t width, uint32_t height, uint32_t stride_y, uint32_t stride_uv,
                         isp_eval_pixel_format format)
{
    s->view_width = width;
    s->view_height = height;
    s->view_stride_y = stride_y;
    s->view_stride_uv = stride_uv;
    s->view_format = format;
}

static void mem_free(mem_source *s)
{
    if (s != NULL) {
        isp_eval_source_close(&s->base);
    }
}

/* ------------------------------------------------------------------------- */
/* Checks, manifest helpers and chroma fixtures.                             */
/* ------------------------------------------------------------------------- */

static int g_checks = 0;

static int test_check(int condition, const char *expr, int line)
{
    ++g_checks;
    if (!condition) {
        printf("FAIL line %d: %s\n", line, expr);
        return 0;
    }
    return 1;
}

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!test_check((cond) ? 1 : 0, #cond, __LINE__)) {                                                            \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

#define CHECK_NEAR(actual, expected, eps)                                                                              \
    do {                                                                                                               \
        double a_ = (double)(actual);                                                                                  \
        double e_ = (double)(expected);                                                                                \
        double d_ = a_ - e_;                                                                                           \
        if (d_ < 0.0) {                                                                                                \
            d_ = -d_;                                                                                                  \
        }                                                                                                              \
        if (!test_check(d_ <= (double)(eps), #actual " ~= " #expected, __LINE__)) {                                    \
            printf("  actual=%.12g expected=%.12g\n", a_, e_);                                                         \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static uint32_t rng_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static int test_noise(uint32_t seed, uint32_t x, uint32_t y, int amp)
{
    uint32_t h;
    int span;

    if (amp <= 0) {
        return 0;
    }
    h = rng_hash(seed ^ (x * 0x9e3779b1u) ^ (y * 0x85ebca6bu));
    span = 2 * amp + 1;
    return (int)(h % (uint32_t)span) - amp;
}

static uint8_t clamp_u8(int v)
{
    if (v < 0) {
        return 0u;
    }
    if (v > 255) {
        return 255u;
    }
    return (uint8_t)v;
}

static void manifest_setup(isp_eval_manifest *m, uint32_t width, uint32_t height, uint32_t frames,
                           uint32_t start_frame, uint32_t frame_count, uint32_t warmup_frames,
                           isp_eval_yuv_range range)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_chroma_nr_test");
    m->module = ISP_EVAL_MODULE_CHROMA_NR;
    (void)snprintf(m->scene, sizeof(m->scene), "flat_color_and_color_edge");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/chroma_nr");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu", (unsigned long)(frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "chroma_nr=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "chroma_nr=on");
    m->switch_confirmed = true;
    m->start_frame = start_frame;
    m->frame_count = frame_count;
    m->warmup_frames = warmup_frames;
    m->arm_a.format = ISP_EVAL_PIX_NV12;
    m->arm_a.width = width;
    m->arm_a.height = height;
    m->arm_a.frames = frames;
    m->arm_a.stride_y = width;
    m->arm_a.stride_uv = width;
    m->arm_a.range = range;
    m->arm_a.matrix = ISP_EVAL_MATRIX_BT709;
    m->arm_b = m->arm_a;
    (void)snprintf(m->arm_a.path, sizeof(m->arm_a.path), "memory_a.nv12");
    (void)snprintf(m->arm_b.path, sizeof(m->arm_b.path), "memory_b.nv12");
}

static size_t add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                      isp_eval_roi_role role)
{
    size_t idx = m->roi_count;
    isp_eval_roi *roi;

    if (idx >= ISP_EVAL_MAX_ROIS) {
        return (size_t)-1;
    }
    roi = &m->rois[idx];
    memset(roi, 0, sizeof(*roi));
    (void)snprintf(roi->name, sizeof(roi->name), "%s", name);
    roi->x = x;
    roi->y = y;
    roi->width = width;
    roi->height = height;
    roi->role = role;
    m->roi_count++;
    return idx;
}

static void roi_chroma_box(const isp_eval_roi *roi, uint32_t *cx, uint32_t *cy, uint32_t *cw, uint32_t *ch)
{
    uint32_t x1 = roi->x + roi->width - 1u;
    uint32_t y1 = roi->y + roi->height - 1u;
    uint32_t cx1 = x1 / 2u;
    uint32_t cy1 = y1 / 2u;

    *cx = roi->x / 2u;
    *cy = roi->y / 2u;
    *cw = cx1 - *cx + 1u;
    *ch = cy1 - *cy + 1u;
}

static uint8_t *uv_sample(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy)
{
    return s->frames[frame].uv + (size_t)cy * (size_t)s->stride_uv + (size_t)cx * 2u;
}

static void fill_y_all(mem_source *s, uint32_t frame, uint8_t value)
{
    uint32_t dy;

    for (dy = 0u; dy < s->info.height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)dy * (size_t)s->stride_y;
        memset(row, value, (size_t)s->info.width);
    }
}

static void fill_uv_all(mem_source *s, uint32_t frame, uint8_t u, uint8_t v)
{
    uint32_t cy;
    uint32_t cx;

    for (cy = 0u; cy < s->info.height / 2u; ++cy) {
        for (cx = 0u; cx < s->info.width / 2u; ++cx) {
            uint8_t *p = uv_sample(s, frame, cx, cy);
            p[0] = u;
            p[1] = v;
        }
    }
}

static void paint_uv_const(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                           uint8_t u, uint8_t v)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        for (dx = 0u; dx < cw; ++dx) {
            uint8_t *p = uv_sample(s, frame, cx + dx, cy + dy);
            p[0] = u;
            p[1] = v;
        }
    }
}

static void paint_uv_noise(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                           uint8_t base_u, uint8_t base_v, int amp, uint32_t seed)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        for (dx = 0u; dx < cw; ++dx) {
            uint8_t *p = uv_sample(s, frame, cx + dx, cy + dy);
            int nu = test_noise(seed, cx + dx, cy + dy, amp);
            int nv = test_noise(seed ^ 0x5bd1e995u, cx + dx, cy + dy, amp);
            p[0] = clamp_u8((int)base_u + nu);
            p[1] = clamp_u8((int)base_v + nv);
        }
    }
}

static void paint_uv_guard_edge(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                                int amp, uint32_t seed)
{
    uint32_t split = cw / 2u;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        for (dx = 0u; dx < cw; ++dx) {
            uint8_t *p = uv_sample(s, frame, cx + dx, cy + dy);
            uint8_t base_u = dx < split ? 64u : 192u;
            int nu = test_noise(seed, cx + dx, cy + dy, amp);
            int nv = test_noise(seed ^ 0x5bd1e995u, cx + dx, cy + dy, amp);
            p[0] = clamp_u8((int)base_u + nu);
            p[1] = clamp_u8(128 + nv);
        }
    }
}

static void copy_uv_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    uint32_t cy;

    for (cy = 0u; cy < src->info.height / 2u; ++cy) {
        const uint8_t *srow = src->frames[frame].uv + (size_t)cy * (size_t)src->stride_uv;
        uint8_t *drow = dst->frames[frame].uv + (size_t)cy * (size_t)dst->stride_uv;
        memcpy(drow, srow, (size_t)src->info.width);
    }
}

static void copy_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    uint32_t dy;

    for (dy = 0u; dy < src->info.height; ++dy) {
        const uint8_t *srow = src->frames[frame].y + (size_t)dy * (size_t)src->stride_y;
        uint8_t *drow = dst->frames[frame].y + (size_t)dy * (size_t)dst->stride_y;
        memcpy(drow, srow, (size_t)src->info.width);
    }
    copy_uv_all(dst, src, frame);
}

static void blur_uv_box(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t cx, uint32_t cy,
                        uint32_t cw, uint32_t ch)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        int yy0 = dy > 0u ? (int)dy - 1 : 0;
        int yy1 = dy + 1u < ch ? (int)dy + 1 : (int)ch - 1;
        for (dx = 0u; dx < cw; ++dx) {
            int xx0 = dx > 0u ? (int)dx - 1 : 0;
            int xx1 = dx + 1u < cw ? (int)dx + 1 : (int)cw - 1;
            int sum_u = 0;
            int sum_v = 0;
            int count = 0;
            int yy;
            int xx;
            uint8_t *dp;

            for (yy = yy0; yy <= yy1; ++yy) {
                const uint8_t *row = src->frames[frame].uv +
                                     (size_t)(cy + (uint32_t)yy) * (size_t)src->stride_uv +
                                     (size_t)(cx + (uint32_t)xx0) * 2u;
                for (xx = xx0; xx <= xx1; ++xx) {
                    const uint8_t *sp = row + (size_t)(xx - xx0) * 2u;
                    sum_u += (int)sp[0];
                    sum_v += (int)sp[1];
                    ++count;
                }
            }
            dp = dst->frames[frame].uv + (size_t)(cy + dy) * (size_t)dst->stride_uv + (size_t)(cx + dx) * 2u;
            dp[0] = (uint8_t)((sum_u + count / 2) / count);
            dp[1] = (uint8_t)((sum_v + count / 2) / count);
        }
    }
}

static void desaturate_uv_box(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t cx, uint32_t cy,
                              uint32_t cw, uint32_t ch, double factor)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        for (dx = 0u; dx < cw; ++dx) {
            const uint8_t *sp = src->frames[frame].uv + (size_t)(cy + dy) * (size_t)src->stride_uv +
                                (size_t)(cx + dx) * 2u;
            uint8_t *dp = dst->frames[frame].uv + (size_t)(cy + dy) * (size_t)dst->stride_uv +
                          (size_t)(cx + dx) * 2u;
            dp[0] = clamp_u8(128 + (int)(((double)sp[0] - 128.0) * factor + (sp[0] >= 128u ? 0.5 : -0.5)));
            dp[1] = clamp_u8(128 + (int)(((double)sp[1] - 128.0) * factor + (sp[1] >= 128u ? 0.5 : -0.5)));
        }
    }
}

static void desaturate_uv_all(mem_source *dst, const mem_source *src, uint32_t frame, double factor)
{
    uint32_t cy;
    uint32_t cx;

    for (cy = 0u; cy < src->info.height / 2u; ++cy) {
        for (cx = 0u; cx < src->info.width / 2u; ++cx) {
            const uint8_t *sp = src->frames[frame].uv + (size_t)cy * (size_t)src->stride_uv +
                                (size_t)cx * 2u;
            uint8_t *dp = dst->frames[frame].uv + (size_t)cy * (size_t)dst->stride_uv + (size_t)cx * 2u;
            dp[0] = clamp_u8(128 + (int)(((double)sp[0] - 128.0) * factor + (sp[0] >= 128u ? 0.5 : -0.5)));
            dp[1] = clamp_u8(128 + (int)(((double)sp[1] - 128.0) * factor + (sp[1] >= 128u ? 0.5 : -0.5)));
        }
    }
}

/* Old saturation definition: mean per-sample chroma magnitude from neutral. */
static double old_mean_chroma_magnitude(const mem_source *src, uint32_t frame, const isp_eval_roi *roi)
{
    uint32_t cx;
    uint32_t cy;
    uint32_t cw;
    uint32_t ch;
    uint32_t dy;
    uint32_t dx;
    double sum = 0.0;
    uint32_t count = 0u;

    roi_chroma_box(roi, &cx, &cy, &cw, &ch);
    for (dy = 0u; dy < ch; ++dy) {
        const uint8_t *row = src->frames[frame].uv + (size_t)(cy + dy) * (size_t)src->stride_uv +
                             (size_t)cx * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            double du = (double)row[dx * 2u] - 128.0;
            double dv = (double)row[dx * 2u + 1u] - 128.0;
            sum += sqrt(du * du + dv * dv);
            ++count;
        }
    }
    return count > 0u ? sum / (double)count : 0.0;
}

/* Spatial signed mean chroma vector modulus over one or more ROIs. */
static double global_mean_vector_magnitude(const mem_source *src, uint32_t frame, const isp_eval_roi *rois,
                                           size_t count)
{
    double sum_u = 0.0;
    double sum_v = 0.0;
    uint32_t samples = 0u;
    size_t i;

    for (i = 0u; i < count; ++i) {
        uint32_t cx;
        uint32_t cy;
        uint32_t cw;
        uint32_t ch;
        uint32_t dy;
        uint32_t dx;

        roi_chroma_box(&rois[i], &cx, &cy, &cw, &ch);
        for (dy = 0u; dy < ch; ++dy) {
            const uint8_t *row = src->frames[frame].uv + (size_t)(cy + dy) * (size_t)src->stride_uv +
                                 (size_t)cx * 2u;
            for (dx = 0u; dx < cw; ++dx) {
                sum_u += (double)row[dx * 2u] - 128.0;
                sum_v += (double)row[dx * 2u + 1u] - 128.0;
                ++samples;
            }
        }
    }
    if (samples == 0u) {
        return 0.0;
    }
    sum_u /= (double)samples;
    sum_v /= (double)samples;
    return sqrt(sum_u * sum_u + sum_v * sum_v);
}

/* Standard fixture geometry (48x32 NV12, luma coordinates). */
#define STD_W 48u
#define STD_H 32u
#define P_CX 0u
#define P_CY 0u
#define P_CW 8u
#define P_CH 8u
#define G_CX 8u
#define G_CY 4u
#define G_CW 16u
#define G_CH 12u

static void build_primary_region(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                                 uint8_t base_u, uint8_t base_v, int amp, uint32_t seed)
{
    paint_uv_noise(s, frame, cx, cy, cw, ch, base_u, base_v, amp, seed);
}

static void build_chroma_pair(uint32_t frame, mem_source *a, mem_source *b)
{
    fill_y_all(a, frame, 100u);
    fill_y_all(b, frame, 100u);
    fill_uv_all(a, frame, 128u, 128u);
    fill_uv_all(b, frame, 128u, 128u);
    /* Flat colored primary: U/V offset from neutral 128 with spatial noise. */
    build_primary_region(a, frame, P_CX, P_CY, P_CW, P_CH, 176u, 80u, 5, 111u);
    build_primary_region(b, frame, P_CX, P_CY, P_CW, P_CH, 176u, 80u, 1, 111u);
    /* Saturated vertical chroma edge (U=64 vs U=192, V=128). */
    paint_uv_guard_edge(a, frame, G_CX, G_CY, G_CW, G_CH, 4, 222u);
    paint_uv_guard_edge(b, frame, G_CX, G_CY, G_CW, G_CH, 1, 222u);
}

/*
 * Saturated multi-color guard (red / neutral / blue / neutral / green bars),
 * mirroring the synthetic_chroma_nr guard geometry. Used by counterexample
 * tests that need a strong color-edge guard under heavy primary noise.
 */
static void paint_uv_guard_bars(mem_source *s, uint32_t frame, uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
                                int amp, uint32_t seed)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        for (dx = 0u; dx < cw; ++dx) {
            uint32_t pos = cw > 0u ? (dx * 16u) / cw : 0u;
            uint8_t base_u;
            uint8_t base_v;
            uint8_t *p = s->frames[frame].uv + (size_t)(cy + dy) * (size_t)s->stride_uv +
                         (size_t)(cx + dx) * 2u;

            if (pos < 4u) {
                base_u = 88u;
                base_v = 204u;
            } else if (pos < 6u) {
                base_u = 128u;
                base_v = 128u;
            } else if (pos < 10u) {
                base_u = 204u;
                base_v = 84u;
            } else if (pos < 12u) {
                base_u = 128u;
                base_v = 128u;
            } else {
                base_u = 72u;
                base_v = 78u;
            }
            p[0] = clamp_u8((int)base_u + test_noise(seed, cx + dx, cy + dy, amp));
            p[1] = clamp_u8((int)base_v + test_noise(seed ^ 0x5bd1e995u, cx + dx, cy + dy, amp));
        }
    }
}

static isp_eval_status run_eval(mem_source *a, mem_source *b, isp_eval_manifest *m, isp_eval_module_result *res,
                                isp_eval_error *err)
{
    isp_eval_eval_input in;

    memset(&in, 0, sizeof(in));
    in.manifest = m;
    in.arm_a = &a->base;
    in.arm_b = &b->base;
    isp_eval_error_clear(err);
    return isp_eval_eval_chroma_nr(&in, res, err);
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *res, const char *id)
{
    size_t i;

    for (i = 0u; i < res->metric_count; ++i) {
        if (strcmp(res->metrics[i].id, id) == 0) {
            return &res->metrics[i];
        }
    }
    return NULL;
}

static int metric_meta_ok(const isp_eval_module_result *res, const char *id, isp_eval_metric_role role,
                          isp_eval_metric_direction direction, const char *unit)
{
    const isp_eval_metric_result *m = find_metric(res, id);

    return m != NULL && m->role == role && m->direction == direction && strcmp(m->unit, unit) == 0;
}

static int reason_starts_with(const char *reason, const char *prefix)
{
    return strncmp(reason, prefix, strlen(prefix)) == 0;
}

static void add_standard_rois(isp_eval_manifest *m)
{
    (void)add_roi(m, "flat_color", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY);
    (void)add_roi(m, "color_edge", 16u, 8u, 32u, 24u, ISP_EVAL_ROI_GUARD);
}

/* ------------------------------------------------------------------------- */
/* Tests.                                                                    */
/* ------------------------------------------------------------------------- */

static int test_positive_improved_clean(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *ge;
    const isp_eval_metric_result *ps;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(m.roi_count == 2u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(reason_starts_with(res.side_effect_note, "color_edge_present:"));
    CHECK(metric_meta_ok(&res, "primary_chroma_noise", ISP_EVAL_METRIC_ROLE_TARGET,
                         ISP_EVAL_DIR_LOWER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "primary_chroma_texture", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "C code"));
    CHECK(metric_meta_ok(&res, "primary_chroma_saturation", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "primary_chroma_saturation_floor", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_NONE, "C code"));
    CHECK(metric_meta_ok(&res, "primary_chroma_clipped_fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_NONE, "fraction"));
    CHECK(metric_meta_ok(&res, "guard_chroma_edge_gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation_floor", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_NONE, "C code"));
    tn = find_metric(&res, "primary_chroma_noise");
    ge = find_metric(&res, "guard_chroma_edge_gradient");
    ps = find_metric(&res, "primary_chroma_saturation");
    CHECK(tn != NULL && tn->valid && tn->a_value > 1.5 && tn->b_value < 1.0);
    CHECK(tn->b_value < tn->a_value);
    CHECK(ge != NULL && ge->valid && ge->a_value > 5.0 && ge->b_value > 0.9 * ge->a_value);
    CHECK(ps != NULL && ps->valid && ps->a_value > 50.0 && ps->b_value > 0.9 * ps->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_change(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    copy_all(b, a, 0u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    for (i = 0u; i < res.metric_count; ++i) {
        const isp_eval_metric_result *mm = &res.metrics[i];
        CHECK(mm->valid);
        CHECK_NEAR(mm->a_value, mm->b_value, 1e-12);
        CHECK_NEAR(isp_eval_metric_delta(mm), 0.0, 1e-12);
    }
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_reverse_worse(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    build_primary_region(a, 0u, P_CX, P_CY, P_CW, P_CH, 176u, 80u, 1, 111u);
    build_primary_region(b, 0u, P_CX, P_CY, P_CW, P_CH, 176u, 80u, 6, 111u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    tn = find_metric(&res, "primary_chroma_noise");
    CHECK(tn != NULL && tn->valid && tn->b_value > tn->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_improved_with_cost_edge_blur(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *ge;
    const isp_eval_metric_result *gs;
    uint32_t pcx;
    uint32_t pcy;
    uint32_t pcw;
    uint32_t pch;
    uint32_t gcx;
    uint32_t gcy;
    uint32_t gcw;
    uint32_t gch;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    copy_all(b, a, 0u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    roi_chroma_box(&m.rois[0], &pcx, &pcy, &pcw, &pch);
    roi_chroma_box(&m.rois[1], &gcx, &gcy, &gcw, &gch);
    CHECK(pcx == P_CX && pcy == P_CY && pcw == P_CW && pch == P_CH);
    CHECK(gcx == G_CX && gcy == G_CY && gcw == G_CW && gch == G_CH);
    blur_uv_box(b, a, 0u, pcx, pcy, pcw, pch);
    blur_uv_box(b, a, 0u, gcx, gcy, gcw, gch);

    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_edge_loss=") != NULL);
    tn = find_metric(&res, "primary_chroma_noise");
    ge = find_metric(&res, "guard_chroma_edge_gradient");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    CHECK(ge != NULL && ge->valid && ge->b_value < 0.88 * ge->a_value);
    CHECK(gs != NULL && gs->valid);
    CHECK((gs->a_value - gs->b_value) / gs->a_value < 0.15);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_desaturation_anti_misjudgment(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *ps;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    copy_all(b, a, 0u);
    desaturate_uv_box(b, a, 0u, P_CX, P_CY, P_CW, P_CH, 0.75);
    desaturate_uv_box(b, a, 0u, G_CX, G_CY, G_CW, G_CH, 0.75);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:chroma_saturation_loss") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    tn = find_metric(&res, "primary_chroma_noise");
    ps = find_metric(&res, "primary_chroma_saturation");
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    CHECK(ps != NULL && ps->valid && (ps->a_value - ps->b_value) > 1.0);
    CHECK((ps->a_value - ps->b_value) / ps->a_value >= 0.15);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_missing_guard_evidence(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *ge;
    const isp_eval_metric_result *gs;
    const isp_eval_metric_result *tn;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat_color", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
    ge = find_metric(&res, "guard_chroma_edge_gradient");
    gs = find_metric(&res, "guard_chroma_saturation");
    tn = find_metric(&res, "primary_chroma_noise");
    CHECK(ge != NULL && !ge->valid && strcmp(ge->invalid_reason, "missing_roi:guard") == 0);
    CHECK(gs != NULL && !gs->valid && strcmp(gs->invalid_reason, "missing_roi:guard") == 0);
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_guard_no_chroma_evidence(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *ge;
    const isp_eval_metric_result *gs;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    /* Guard has no chroma edge and no saturation. */
    paint_uv_const(a, 0u, G_CX, G_CY, G_CW, G_CH, 128u, 128u);
    paint_uv_const(b, 0u, G_CX, G_CY, G_CW, G_CH, 128u, 128u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "no_chroma_guard_evidence") != NULL);
    ge = find_metric(&res, "guard_chroma_edge_gradient");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(ge != NULL && !ge->valid && strcmp(ge->invalid_reason, "no_chroma_guard_evidence") == 0);
    CHECK(gs != NULL && gs->valid && gs->a_value < 0.001);
    mem_free(a);
    mem_free(b);

    /* Colored but flat (no real edge) noisy guard also lacks edge evidence. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    paint_uv_noise(a, 0u, G_CX, G_CY, G_CW, G_CH, 176u, 80u, 4, 333u);
    paint_uv_noise(b, 0u, G_CX, G_CY, G_CW, G_CH, 176u, 80u, 4, 333u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    ge = find_metric(&res, "guard_chroma_edge_gradient");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(ge != NULL && !ge->valid && strcmp(ge->invalid_reason, "no_chroma_guard_evidence") == 0);
    CHECK(gs != NULL && gs->valid && gs->a_value > 50.0);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_primary_flat_anomaly(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t dy;
    uint32_t dx;
    size_t i;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    for (dy = 0u; dy < P_CH; ++dy) {
        for (dx = 0u; dx < P_CW; ++dx) {
            uint8_t u = (((dx / 2u) + (dy / 2u)) & 1u) != 0u ? 192u : 64u;
            uint8_t *pa = uv_sample(a, 0u, P_CX + dx, P_CY + dy);
            uint8_t *pb = uv_sample(b, 0u, P_CX + dx, P_CY + dy);
            pa[0] = u;
            pa[1] = 128u;
            pb[0] = u;
            pb[1] = 128u;
        }
    }
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_not_flat:"));
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    for (i = 0u; i < res.metric_count; ++i) {
        CHECK(!res.metrics[i].valid);
        CHECK(strcmp(res.metrics[i].invalid_reason, res.verdict_reason) == 0);
    }
    mem_free(a);
    mem_free(b);

    /* Clipped primary in full range (all U/V = 255). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    paint_uv_const(a, 0u, P_CX, P_CY, P_CW, P_CH, 255u, 255u);
    paint_uv_const(b, 0u, P_CX, P_CY, P_CW, P_CH, 255u, 255u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_clipped:"));
    mem_free(a);
    mem_free(b);

    /* Clipped primary in limited range (U=16, V=240). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    paint_uv_const(a, 0u, P_CX, P_CY, P_CW, P_CH, 16u, 240u);
    paint_uv_const(b, 0u, P_CX, P_CY, P_CW, P_CH, 16u, 240u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_LIMITED);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_clipped:"));
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_insufficient_inputs(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_eval_input in;

    /* Unsupported multi-frame input (single-frame evaluator). */
    a = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    build_chroma_pair(1u, a, b);
    manifest_setup(&m, STD_W, STD_H, 2u, 0u, 2u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "unsupported_frame_count:expected_1:got=2") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    mem_free(a);
    mem_free(b);

    /* switch_confirmed = false. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    m.switch_confirmed = false;
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "switch_not_confirmed") == 0);
    mem_free(a);
    mem_free(b);

    /* Truncated source (declared 1 frame, actually empty). */
    a = mem_create_nv12(STD_W, STD_H, 0u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, b, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "source_eof_before_expected_frame") != NULL);
    mem_free(a);
    mem_free(b);

    /* Non-NV12 (RGB24) input is rejected with explicit reason. */
    a = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    b = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    CHECK(a != NULL && b != NULL);
    manifest_setup(&m, 8u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "unsupported_format:expected_nv12:got="));
    mem_free(a);
    mem_free(b);

    /* API misuse: NULL out / NULL input. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_chroma_nr(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_chroma_nr(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    return 0;
}

static int test_zero_baseline(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    paint_uv_const(a, 0u, P_CX, P_CY, P_CW, P_CH, 176u, 80u);
    paint_uv_const(b, 0u, P_CX, P_CY, P_CW, P_CH, 176u, 80u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Zero baseline on A, B adds noise -> worse, never improved. */
    paint_uv_noise(b, 0u, P_CX, P_CY, P_CW, P_CH, 176u, 80u, 3, 444u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_warmup_skip(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *a1 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b1 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module_result res1;
    isp_eval_error err;
    const isp_eval_metric_result *t0;
    const isp_eval_metric_result *t1;

    CHECK(a != NULL && b != NULL && a1 != NULL && b1 != NULL);
    fill_y_all(a, 0u, 255u);
    fill_y_all(b, 0u, 0u);
    fill_uv_all(a, 0u, 64u, 192u);
    fill_uv_all(b, 0u, 192u, 64u);
    build_chroma_pair(1u, a, b);
    build_chroma_pair(0u, a1, b1);

    manifest_setup(&m, STD_W, STD_H, 2u, 1u, 1u, 1u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a1, b1, &m, &res1, &err) == ISP_EVAL_OK);
    CHECK(res1.verdict == ISP_EVAL_VERDICT_IMPROVED);
    t0 = find_metric(&res, "primary_chroma_noise");
    t1 = find_metric(&res1, "primary_chroma_noise");
    CHECK(t0 != NULL && t1 != NULL && t0->valid && t1->valid);
    CHECK_NEAR(t0->a_value, t1->a_value, 1e-12);
    CHECK_NEAR(t0->b_value, t1->b_value, 1e-12);
    mem_free(a);
    mem_free(b);
    mem_free(a1);
    mem_free(b1);
    return 0;
}

static int test_stride_padding_and_boundaries(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x11u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x22u);
    mem_source *ap = mem_create_nv12(STD_W, STD_H, 1u, 1u, 55u, 62u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bp = mem_create_nv12(STD_W, STD_H, 1u, 1u, 57u, 64u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *ap2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, 55u, 62u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *bp2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, 55u, 62u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *mix_b = mem_create_nv12(STD_W, STD_H, 1u, 1u, 57u, 64u, ISP_EVAL_RANGE_FULL, 0xFFu);
    isp_eval_manifest m;
    isp_eval_module_result res_compact;
    isp_eval_module_result res_padded;
    isp_eval_module_result res;
    isp_eval_module_result res_mix;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL && ap != NULL && bp != NULL && ap2 != NULL && bp2 != NULL && mix_b != NULL);
    build_chroma_pair(0u, a, b);
    build_chroma_pair(0u, ap, bp);
    build_chroma_pair(0u, ap2, bp2);
    build_chroma_pair(0u, a, mix_b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    /* Guard ROI touches the right and bottom frame boundaries. */
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res_compact, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap, bp, &m, &res_padded, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap2, bp2, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(run_eval(a, mix_b, &m, &res_mix, &err) == ISP_EVAL_OK);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_mix.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_compact.metric_count == res_padded.metric_count);
    for (i = 0u; i < res_compact.metric_count; ++i) {
        const isp_eval_metric_result *mc = &res_compact.metrics[i];
        const isp_eval_metric_result *mp = &res_padded.metrics[i];
        const isp_eval_metric_result *ms = &res.metrics[i];
        const isp_eval_metric_result *mm = &res_mix.metrics[i];
        CHECK(strcmp(mc->id, mp->id) == 0 && strcmp(mc->id, ms->id) == 0 && strcmp(mc->id, mm->id) == 0);
        CHECK(mc->valid == mp->valid && mp->valid == ms->valid && ms->valid == mm->valid);
        if (mc->valid) {
            CHECK_NEAR(mc->a_value, mp->a_value, 1e-12);
            CHECK_NEAR(mc->b_value, mp->b_value, 1e-12);
            CHECK_NEAR(mc->a_value, ms->a_value, 1e-12);
            CHECK_NEAR(mc->b_value, ms->b_value, 1e-12);
            CHECK_NEAR(mc->a_value, mm->a_value, 1e-12);
            CHECK_NEAR(mc->b_value, mm->b_value, 1e-12);
        }
    }

    /* Invalid stride in frame view (< width) -> pair reader rejects view. */
    mem_set_view(ap, 0u, 0u, 46u, 0u, ISP_EVAL_PIX_UNKNOWN);
    CHECK(run_eval(ap, bp, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "invalid_frame_view") != NULL);
    /* Frame-view dimension mismatch against source info. */
    ap->view_width = 0u;
    ap->view_height = 0u;
    ap->view_stride_y = 0u;
    ap->view_stride_uv = 0u;
    ap->view_format = ISP_EVAL_PIX_UNKNOWN;
    mem_set_view(ap, 44u, STD_H, 55u, 44u, ISP_EVAL_PIX_UNKNOWN);
    CHECK(run_eval(ap, bp, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "frame_view_mismatch:"));

    mem_free(a);
    mem_free(b);
    mem_free(ap);
    mem_free(bp);
    mem_free(ap2);
    mem_free(bp2);
    mem_free(mix_b);
    return 0;
}

static int test_abnormal_sizes_and_multi_roi(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module_result single;
    isp_eval_error err;
    const isp_eval_metric_result *t_multi;
    const isp_eval_metric_result *t_single;
    uint32_t dy;
    uint32_t dx;

    /* Multi-primary pooling equals the combined 8x8 chroma block grid. */
    a = mem_create_nv12(64u, STD_H, 1u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(64u, STD_H, 1u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_uv_noise(a, 0u, 0u, 0u, 16u, 8u, 176u, 80u, 5, 555u);
    paint_uv_noise(b, 0u, 0u, 0u, 16u, 8u, 176u, 80u, 1, 555u);
    paint_uv_guard_edge(a, 0u, 16u, 4u, 16u, 12u, 4, 666u);
    paint_uv_guard_edge(b, 0u, 16u, 4u, 16u, 12u, 1, 666u);
    manifest_setup(&m, 64u, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat_l", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "flat_r", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_edge", 32u, 8u, 32u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    manifest_setup(&m, 64u, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 32u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_edge", 32u, 8u, 32u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &single, &err) == ISP_EVAL_OK);
    t_multi = find_metric(&res, "primary_chroma_noise");
    t_single = find_metric(&single, "primary_chroma_noise");
    CHECK(t_multi != NULL && t_single != NULL && t_multi->valid && t_single->valid);
    CHECK_NEAR(t_multi->a_value, t_single->a_value, 1e-12);
    CHECK_NEAR(t_multi->b_value, t_single->b_value, 1e-12);
    mem_free(a);
    mem_free(b);

    /* Primary chroma box smaller than 3x3 samples (4x4 luma -> 2x2 UV). */
    a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    manifest_setup(&m, 16u, 16u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "tiny", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "edge", 8u, 8u, 8u, 8u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_too_small:"));
    mem_free(a);
    mem_free(b);

    /* Guard ROI with a single chroma sample: no edges -> no_chroma_guard_evidence. */
    a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_uv_noise(a, 0u, 0u, 0u, 4u, 4u, 176u, 80u, 5, 111u);
    paint_uv_noise(b, 0u, 0u, 0u, 4u, 4u, 176u, 80u, 1, 111u);
    manifest_setup(&m, 16u, 16u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "one_sample", 8u, 8u, 2u, 2u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(strstr(res.side_effect_note, "no_chroma_guard_evidence") != NULL);
    mem_free(a);
    mem_free(b);

    /* Odd NV12 width rejected by pair reader as invalid source info. */
    a = mem_create_nv12(7u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(7u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    manifest_setup(&m, 7u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "source_info_invalid:"));
    mem_free(a);
    mem_free(b);

    /* Odd ROI origin still maps to native chroma samples without out-of-bounds. */
    a = mem_create_nv12(24u, 16u, 1u, 1u, 24u, 24u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(24u, 16u, 1u, 1u, 24u, 24u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    for (dy = 0u; dy < 6u; ++dy) {
        for (dx = 0u; dx < 6u; ++dx) {
            uint8_t *pa = uv_sample(a, 0u, 0u + dx, 0u + dy);
            uint8_t *pb = uv_sample(b, 0u, 0u + dx, 0u + dy);
            pa[0] = clamp_u8(176 + test_noise(777u, dx, dy, 5));
            pa[1] = clamp_u8(80 + test_noise(778u, dx, dy, 5));
            pb[0] = clamp_u8(176 + test_noise(777u, dx, dy, 1));
            pb[1] = clamp_u8(80 + test_noise(778u, dx, dy, 1));
        }
    }
    for (dy = 0u; dy < 6u; ++dy) {
        for (dx = 0u; dx < 6u; ++dx) {
            uint8_t *pa = uv_sample(a, 0u, 6u + dx, 2u + dy);
            uint8_t *pb = uv_sample(b, 0u, 6u + dx, 2u + dy);
            uint8_t base_u = dx < 3u ? 64u : 192u;
            pa[0] = base_u;
            pa[1] = 128u;
            pb[0] = base_u;
            pb[1] = 128u;
        }
    }
    manifest_setup(&m, 24u, 16u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    /* ROI [1,1,11,11] -> chroma samples [0..5]x[0..5]. */
    CHECK(add_roi(&m, "odd_flat", 1u, 1u, 11u, 11u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    /* ROI [12,5,11,11] -> chroma samples [6..11]x[2..7]. */
    CHECK(add_roi(&m, "odd_edge", 12u, 5u, 11u, 11u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_module_identity_and_no_confusion(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_module parsed_luma = ISP_EVAL_MODULE_UNKNOWN;
    isp_eval_module parsed_chroma = ISP_EVAL_MODULE_UNKNOWN;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);

    /* Public manifest tokens and frozen enum ids are distinct and correct. */
    CHECK(isp_eval_module_from_name("luma_nr", &parsed_luma));
    CHECK(isp_eval_module_from_name("chroma_nr", &parsed_chroma));
    CHECK(parsed_luma == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(parsed_chroma == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(parsed_luma != parsed_chroma);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_LUMA_NR), "luma_nr") == 0);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_CHROMA_NR), "chroma_nr") == 0);

    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(m.roi_count == 2u);
    CHECK(m.module == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(res.module != ISP_EVAL_MODULE_LUMA_NR);
    CHECK(res.module != ISP_EVAL_MODULE_3DNR);
    CHECK(strcmp(isp_eval_module_name(res.module), "chroma_nr") == 0);
    CHECK(res.metric_count == 8u);
    CHECK(find_metric(&res, "primary_chroma_noise") != NULL);
    CHECK(find_metric(&res, "primary_detrended_noise") == NULL);
    CHECK(find_metric(&res, "primary_spatial_texture") == NULL);
    CHECK(find_metric(&res, "guard_detail_gradient") == NULL);
    CHECK(find_metric(&res, "primary_mean_luma") == NULL);

    /* Result identity comes from the chroma_nr evaluator itself, not a
     * mislabelled manifest module field. */
    m.module = ISP_EVAL_MODULE_LUMA_NR;
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(strcmp(isp_eval_module_name(res.module), "chroma_nr") == 0);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_gray_wall_noise_vs_deterministic_saturation(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *ps;
    const isp_eval_metric_result *pf;
    const isp_eval_metric_result *gs;
    double old_a;
    double old_b;
    double old_loss_rel;

    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 128u);
    fill_y_all(b, 0u, 128u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    /* Neutral gray wall with strong random UV noise -> gentle denoise. */
    paint_uv_noise(a, 0u, P_CX, P_CY, P_CW, P_CH, 128u, 128u, 18, 901u);
    paint_uv_noise(b, 0u, P_CX, P_CY, P_CW, P_CH, 128u, 128u, 1, 901u);
    paint_uv_guard_bars(a, 0u, G_CX, G_CY, G_CW, G_CH, 0, 222u);
    paint_uv_guard_bars(b, 0u, G_CX, G_CY, G_CW, G_CH, 0, 222u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    /* The old per-sample magnitude metric sees a large apparent saturation
     * drop purely because the random noise cloud shrinks. */
    old_a = old_mean_chroma_magnitude(a, 0u, &m.rois[0]);
    old_b = old_mean_chroma_magnitude(b, 0u, &m.rois[0]);
    old_loss_rel = old_a > 0.0 ? (old_a - old_b) / old_a : 0.0;
    CHECK(old_a > 10.0 && old_b < 2.0);
    CHECK(old_loss_rel > 0.5);

    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    tn = find_metric(&res, "primary_chroma_noise");
    ps = find_metric(&res, "primary_chroma_saturation");
    pf = find_metric(&res, "primary_chroma_saturation_floor");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(tn != NULL && tn->valid && tn->a_value > 8.0 && tn->b_value < 1.5);
    CHECK(ps != NULL && ps->valid && ps->a_value < 1.0 && ps->b_value < 1.0);
    CHECK(pf != NULL && pf->valid && pf->a_value > 4.0 && pf->b_value < 2.0);
    CHECK(gs != NULL && gs->valid && gs->a_value > 50.0 && gs->b_value > 50.0);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss") == NULL);

    /* Guard color bars erased to neutral gray: recognized as cost, target
     * improvement remains improved_with_cost (no false primary saturation
     * anti-misjudgment on the neutral noisy primary). */
    paint_uv_const(b, 0u, G_CX, G_CY, G_CW, G_CH, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "guard_chroma_edge_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") == NULL);
    ps = find_metric(&res, "primary_chroma_saturation");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(ps != NULL && ps->valid && ps->a_value < 1.0 && ps->b_value < 1.0);
    CHECK(gs != NULL && gs->valid && gs->a_value > 50.0 && gs->b_value < 0.001);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_low_saturation_bandnoise_and_real_desaturation(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *ps;
    const isp_eval_metric_result *pf;
    const isp_eval_metric_result *gs;
    double old_a;
    double old_b;
    double old_loss_rel;

    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 128u);
    fill_y_all(b, 0u, 128u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    /* Low deterministic chroma (offset 4 C code) buried in strong noise. */
    paint_uv_noise(a, 0u, P_CX, P_CY, P_CW, P_CH, 132u, 128u, 18, 902u);
    paint_uv_noise(b, 0u, P_CX, P_CY, P_CW, P_CH, 132u, 128u, 1, 902u);
    paint_uv_guard_bars(a, 0u, G_CX, G_CY, G_CW, G_CH, 0, 222u);
    paint_uv_guard_bars(b, 0u, G_CX, G_CY, G_CW, G_CH, 0, 222u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    old_a = old_mean_chroma_magnitude(a, 0u, &m.rois[0]);
    old_b = old_mean_chroma_magnitude(b, 0u, &m.rois[0]);
    old_loss_rel = old_a > 0.0 ? (old_a - old_b) / old_a : 0.0;
    CHECK(old_loss_rel > 0.15);

    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ps = find_metric(&res, "primary_chroma_saturation");
    pf = find_metric(&res, "primary_chroma_saturation_floor");
    CHECK(ps != NULL && ps->valid && pf != NULL && pf->valid);
    CHECK(pf->a_value > 4.0 && pf->b_value < 2.0);
    CHECK(ps->a_value - ps->b_value < 1.0);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss") == NULL);

    /* Low-saturation colored plane genuinely desaturated by 25% while its
     * random noise is also reduced: real color loss must still be detected. */
    paint_uv_noise(a, 0u, P_CX, P_CY, P_CW, P_CH, 144u, 128u, 18, 903u);
    paint_uv_noise(b, 0u, P_CX, P_CY, P_CW, P_CH, 140u, 128u, 1, 903u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:chroma_saturation_loss") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") != NULL);
    ps = find_metric(&res, "primary_chroma_saturation");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(ps != NULL && ps->valid && gs != NULL && gs->valid);
    CHECK(ps->a_value > 12.0 && ps->b_value > 10.0);
    CHECK((ps->a_value - ps->b_value) / ps->a_value >= 0.15);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_spatial_color_cancellation(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *ps;
    const isp_eval_metric_result *gs;
    double mean_vec_a;
    double mean_vec_b;
    double old_a;
    double old_b;
    double old_loss_rel;

    /* Guard with two equal opposite chroma halves: signed ROI mean cancels. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 128u);
    fill_y_all(b, 0u, 128u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_uv_noise(a, 0u, P_CX, P_CY, P_CW, P_CH, 128u, 128u, 6, 904u);
    paint_uv_guard_edge(a, 0u, G_CX, G_CY, G_CW, G_CH, 0, 222u);
    copy_all(b, a, 0u);
    paint_uv_noise(b, 0u, P_CX, P_CY, P_CW, P_CH, 128u, 128u, 1, 904u);
    desaturate_uv_box(b, a, 0u, G_CX, G_CY, G_CW, G_CH, 0.75);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    mean_vec_a = global_mean_vector_magnitude(a, 0u, &m.rois[1], 1u);
    mean_vec_b = global_mean_vector_magnitude(b, 0u, &m.rois[1], 1u);
    CHECK(mean_vec_a < 0.001 && mean_vec_b < 0.001);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    ps = find_metric(&res, "primary_chroma_saturation");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(ps != NULL && ps->valid && ps->a_value < 1.0 && ps->b_value < 1.0);
    CHECK(gs != NULL && gs->valid && gs->a_value > 60.0 && gs->b_value > 45.0 && gs->b_value < 52.0);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") == NULL);
    mem_free(a);
    mem_free(b);

    /* Two primary ROIs with opposite chroma offsets: combined signed mean
     * cancels, but per-block deterministic saturation still detects 25%
     * desaturation on both colored planes. */
    a = mem_create_nv12(64u, STD_H, 1u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(64u, STD_H, 1u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 128u);
    fill_y_all(b, 0u, 128u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    /* Primary ROI 1: UV box (0,0,8,8), offset (+32, 0). */
    paint_uv_noise(a, 0u, 0u, 0u, 8u, 8u, 160u, 128u, 5, 905u);
    /* Primary ROI 2: UV box (8,0,8,8), offset (-32, 0). */
    paint_uv_noise(a, 0u, 8u, 0u, 8u, 8u, 96u, 128u, 5, 906u);
    paint_uv_guard_bars(a, 0u, 16u, 0u, 12u, 12u, 0, 222u);
    copy_all(b, a, 0u);
    desaturate_uv_box(b, a, 0u, 0u, 0u, 8u, 8u, 0.75);
    desaturate_uv_box(b, a, 0u, 8u, 0u, 8u, 8u, 0.75);
    manifest_setup(&m, 64u, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat_pos", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "flat_neg", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_edge", 32u, 0u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);

    mean_vec_a = global_mean_vector_magnitude(a, 0u, m.rois, 2u);
    mean_vec_b = global_mean_vector_magnitude(b, 0u, m.rois, 2u);
    CHECK(mean_vec_a < 2.0 && mean_vec_b < 2.0);
    old_a = old_mean_chroma_magnitude(a, 0u, &m.rois[0]);
    old_b = old_mean_chroma_magnitude(b, 0u, &m.rois[0]);
    old_loss_rel = old_a > 0.0 ? (old_a - old_b) / old_a : 0.0;
    CHECK(old_loss_rel > 0.15);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:chroma_saturation_loss") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") != NULL);
    ps = find_metric(&res, "primary_chroma_saturation");
    CHECK(ps != NULL && ps->valid && ps->a_value > 25.0 && ps->b_value > 18.0 && ps->b_value < 28.0);
    CHECK((ps->a_value - ps->b_value) / ps->a_value >= 0.15);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_global_desaturation(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *ps;
    const isp_eval_metric_result *gs;
    double old_a;
    double old_b;
    double old_loss_rel;

    CHECK(a != NULL && b != NULL);
    build_chroma_pair(0u, a, b);
    copy_all(b, a, 0u);
    desaturate_uv_all(b, a, 0u, 0.75);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    old_a = old_mean_chroma_magnitude(a, 0u, &m.rois[0]);
    old_b = old_mean_chroma_magnitude(b, 0u, &m.rois[0]);
    old_loss_rel = old_a > 0.0 ? (old_a - old_b) / old_a : 0.0;
    CHECK(old_loss_rel > 0.15);

    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:chroma_saturation_loss") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_chroma_saturation_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    CHECK(strstr(res.side_effect_note, "guard_chroma_edge_loss=") != NULL);
    tn = find_metric(&res, "primary_chroma_noise");
    ps = find_metric(&res, "primary_chroma_saturation");
    gs = find_metric(&res, "guard_chroma_saturation");
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    CHECK(ps != NULL && ps->valid && ps->a_value > 50.0 && ps->b_value > 40.0);
    CHECK((ps->a_value - ps->b_value) / ps->a_value >= 0.15);
    CHECK(gs != NULL && gs->valid && gs->a_value > 50.0 && gs->b_value > 35.0);
    CHECK((gs->a_value - gs->b_value) / gs->a_value >= 0.15);
    mem_free(a);
    mem_free(b);
    return 0;
}

int main(void)
{
    int failures = 0;

    failures += test_positive_improved_clean();
    failures += test_no_change();
    failures += test_reverse_worse();
    failures += test_improved_with_cost_edge_blur();
    failures += test_desaturation_anti_misjudgment();
    failures += test_missing_guard_evidence();
    failures += test_guard_no_chroma_evidence();
    failures += test_primary_flat_anomaly();
    failures += test_insufficient_inputs();
    failures += test_zero_baseline();
    failures += test_warmup_skip();
    failures += test_stride_padding_and_boundaries();
    failures += test_abnormal_sizes_and_multi_roi();
    failures += test_module_identity_and_no_confusion();
    failures += test_gray_wall_noise_vs_deterministic_saturation();
    failures += test_low_saturation_bandnoise_and_real_desaturation();
    failures += test_spatial_color_cancellation();
    failures += test_global_desaturation();
    if (failures != 0) {
        printf("chroma_nr tests failed: %d group(s)\n", failures);
        return 1;
    }
    printf("chroma_nr: %d checks passed\n", g_checks);
    return 0;
}
