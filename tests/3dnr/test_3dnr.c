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
    isp_eval_source base; /* must be first for ops->close() */
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    mem_frame *frames;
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
    s->next_index = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    mem_source *s = (mem_source *)source->impl;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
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

static void mem_close(isp_eval_source *source)
{
    mem_source *s = (mem_source *)source->impl;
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

static const isp_eval_source_ops MEM_OPS = {mem_info, mem_reset, mem_next, mem_close};

static mem_source *mem_create(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                              uint32_t stride_y, uint32_t stride_uv, isp_eval_pixel_format format,
                              isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    mem_source *s;
    uint32_t i;

    s = (mem_source *)calloc(1, sizeof(*s));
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
    s->frames = (mem_frame *)calloc(actual_frames > 0 ? actual_frames : 1u, sizeof(*s->frames));
    if (s->frames == NULL) {
        free(s);
        return NULL;
    }
    for (i = 0; i < actual_frames; ++i) {
        uint64_t y_size = (uint64_t)s->stride_y * (uint64_t)height;
        if (y_size == 0 || y_size > (uint64_t)((size_t)-1)) {
            mem_close(&s->base);
            return NULL;
        }
        s->frames[i].y = (uint8_t *)malloc((size_t)y_size);
        if (s->frames[i].y == NULL) {
            mem_close(&s->base);
            return NULL;
        }
        memset(s->frames[i].y, 128, (size_t)y_size);
        if (format == ISP_EVAL_PIX_NV12) {
            uint64_t uv_size = (uint64_t)s->stride_uv * (uint64_t)(height / 2u);
            if (uv_size == 0 || uv_size > (uint64_t)((size_t)-1)) {
                mem_close(&s->base);
                return NULL;
            }
            s->frames[i].uv = (uint8_t *)malloc((size_t)uv_size);
            if (s->frames[i].uv == NULL) {
                mem_close(&s->base);
                return NULL;
            }
            memset(s->frames[i].uv, 128, (size_t)uv_size);
        }
    }
    return s;
}

static mem_source *mem_create_nv12(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                                   uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                                   isp_eval_yuv_matrix matrix)
{
    return mem_create(width, height, actual_frames, declared_frames, stride_y, stride_uv, ISP_EVAL_PIX_NV12, range,
                      matrix);
}

static void mem_free(mem_source *s)
{
    if (s != NULL) {
        isp_eval_source_close(&s->base);
    }
}

/* ------------------------------------------------------------------------- */
/* Test checks and scene construction helpers.                               */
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

#define TW 24u
#define TH 16u
#define TSY 32u
#define TSU 28u

static uint32_t rng_next(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static void manifest_setup(isp_eval_manifest *m, uint32_t width, uint32_t height, uint32_t source_frames,
                           uint32_t start_frame, uint32_t frame_count, uint32_t warmup_frames)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_3dnr_test");
    m->module = ISP_EVAL_MODULE_3DNR;
    (void)snprintf(m->scene, sizeof(m->scene), "test_scene");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/test");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu", (unsigned long)(source_frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "3dnr=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "3dnr=on");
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
    m->arm_a.range = ISP_EVAL_RANGE_FULL;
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

static uint8_t clamp_u8(int v)
{
    if (v < 0) {
        return 0;
    }
    if (v > 255) {
        return 255;
    }
    return (uint8_t)v;
}

static void paint_const(mem_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
                        uint8_t value)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        for (dx = 0; dx < width; ++dx) {
            row[dx] = value;
        }
    }
}

static void paint_noise(mem_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
                        uint8_t base, int amp, uint32_t *rng)
{
    int lo = (int)base - amp;
    int hi = (int)base + amp;
    uint32_t span;
    uint32_t dy;
    uint32_t dx;

    if (lo < 0) {
        lo = 0;
    }
    if (hi > 255) {
        hi = 255;
    }
    if (hi < lo) {
        hi = lo;
    }
    span = (uint32_t)(hi - lo + 1);
    for (dy = 0; dy < height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        for (dx = 0; dx < width; ++dx) {
            int v = lo + (int)(rng_next(rng) % span);
            row[dx] = clamp_u8(v);
        }
    }
}

static void fill_primary_noise(mem_source *s, uint32_t frames, const isp_eval_roi *roi, uint8_t base, int amp,
                               uint32_t seed)
{
    uint32_t rng = seed;
    uint32_t t;

    for (t = 0; t < frames; ++t) {
        paint_noise(s, t, roi->x, roi->y, roi->width, roi->height, base, amp, &rng);
    }
}

static void paint_guard_motion(mem_source *s, uint32_t frame, const isp_eval_roi *roi, uint8_t bg, uint8_t fg)
{
    uint32_t bw;
    uint32_t bh;
    uint32_t range_x;
    uint32_t range_y;
    uint32_t bx;
    uint32_t by;

    paint_const(s, frame, roi->x, roi->y, roi->width, roi->height, bg);
    bw = roi->width / 2u;
    bh = roi->height / 2u;
    if (bw < 1u) {
        bw = 1u;
    }
    if (bh < 1u) {
        bh = 1u;
    }
    if (bw > roi->width) {
        bw = roi->width;
    }
    if (bh > roi->height) {
        bh = roi->height;
    }
    range_x = roi->width - bw + 1u;
    range_y = roi->height - bh + 1u;
    bx = range_x > 1u ? (frame % range_x) : 0u;
    by = range_y > 1u ? (frame % range_y) : 0u;
    paint_const(s, frame, roi->x + bx, roi->y + by, bw, bh, fg);
}

static void fill_guard_motion(mem_source *s, uint32_t frames, const isp_eval_roi *roi)
{
    uint32_t t;

    for (t = 0; t < frames; ++t) {
        paint_guard_motion(s, t, roi, 80, 200);
    }
}

static void copy_roi_pixels(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t x0, uint32_t y0,
                            uint32_t width, uint32_t height)
{
    uint32_t dy;

    for (dy = 0; dy < height; ++dy) {
        const uint8_t *src_row =
            src->frames[frame].y + (size_t)(y0 + dy) * (size_t)src->stride_y + (size_t)x0;
        uint8_t *dst_row = dst->frames[frame].y + (size_t)(y0 + dy) * (size_t)dst->stride_y + (size_t)x0;
        memcpy(dst_row, src_row, (size_t)width);
    }
}

static void copy_all_y(mem_source *dst, const mem_source *src, uint32_t frames)
{
    uint32_t t;

    for (t = 0; t < frames; ++t) {
        copy_roi_pixels(dst, src, t, 0u, 0u, src->info.width, src->info.height);
    }
}

static void copy_roi_temporal_blend(mem_source *dst, const mem_source *src, const isp_eval_roi *roi, uint32_t frames)
{
    uint32_t t;
    uint32_t dy;
    uint32_t dx;

    for (t = 0; t < frames; ++t) {
        for (dy = 0; dy < roi->height; ++dy) {
            uint32_t y = roi->y + dy;
            const uint8_t *cur_row = src->frames[t].y + (size_t)y * (size_t)src->stride_y + (size_t)roi->x;
            uint8_t *dst_row = dst->frames[t].y + (size_t)y * (size_t)dst->stride_y + (size_t)roi->x;
            if (t == 0u) {
                memcpy(dst_row, cur_row, (size_t)roi->width);
            } else {
                const uint8_t *prev_row =
                    src->frames[t - 1u].y + (size_t)y * (size_t)src->stride_y + (size_t)roi->x;
                for (dx = 0; dx < roi->width; ++dx) {
                    dst_row[dx] = (uint8_t)(((int)cur_row[dx] + (int)prev_row[dx] + 1) / 2);
                }
            }
        }
    }
}

static void blur_roi_frame(mem_source *dst, const mem_source *src, const isp_eval_roi *roi, uint32_t frame)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < roi->height; ++dy) {
        for (dx = 0; dx < roi->width; ++dx) {
            int sy0 = (int)dy - 1;
            int sy1 = (int)dy + 1;
            int sx0 = (int)dx - 1;
            int sx1 = (int)dx + 1;
            int sum = 0;
            int count = 0;
            int yy;
            int xx;
            uint8_t *dst_row = dst->frames[frame].y + (size_t)(roi->y + dy) * (size_t)dst->stride_y +
                               (size_t)roi->x;

            if (sy0 < 0) {
                sy0 = 0;
            }
            if (sy1 >= (int)roi->height) {
                sy1 = (int)roi->height - 1;
            }
            if (sx0 < 0) {
                sx0 = 0;
            }
            if (sx1 >= (int)roi->width) {
                sx1 = (int)roi->width - 1;
            }
            for (yy = sy0; yy <= sy1; ++yy) {
                const uint8_t *src_row = src->frames[frame].y + (size_t)(roi->y + (uint32_t)yy) *
                                                                     (size_t)src->stride_y +
                                         (size_t)roi->x;
                for (xx = sx0; xx <= sx1; ++xx) {
                    sum += (int)src_row[xx];
                    ++count;
                }
            }
            dst_row[dx] = (uint8_t)((sum + count / 2) / count);
        }
    }
}

static void blur_roi_all_frames(mem_source *dst, const mem_source *src, const isp_eval_roi *roi, uint32_t frames)
{
    uint32_t t;

    for (t = 0; t < frames; ++t) {
        blur_roi_frame(dst, src, roi, t);
    }
}

static void copy_roi_temporal_blend_alpha(mem_source *dst, const mem_source *src, const isp_eval_roi *roi,
                                         uint32_t frames, int alpha_percent)
{
    uint32_t t;
    uint32_t dy;
    uint32_t dx;

    for (t = 0; t < frames; ++t) {
        for (dy = 0; dy < roi->height; ++dy) {
            uint32_t y = roi->y + dy;
            const uint8_t *cur_row = src->frames[t].y + (size_t)y * (size_t)src->stride_y + (size_t)roi->x;
            uint8_t *dst_row = dst->frames[t].y + (size_t)y * (size_t)dst->stride_y + (size_t)roi->x;
            if (t == 0u || alpha_percent <= 0) {
                memcpy(dst_row, cur_row, (size_t)roi->width);
            } else {
                const uint8_t *prev_row =
                    src->frames[t - 1u].y + (size_t)y * (size_t)src->stride_y + (size_t)roi->x;
                for (dx = 0; dx < roi->width; ++dx) {
                    int v = ((100 - alpha_percent) * (int)cur_row[dx] + alpha_percent * (int)prev_row[dx] + 50) /
                            100;
                    dst_row[dx] = clamp_u8(v);
                }
            }
        }
    }
}

static uint32_t test_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static int test_noise(uint32_t seed, uint32_t x, uint32_t y, uint32_t frame, int amp)
{
    uint32_t h;
    int span;

    if (amp <= 0) {
        return 0;
    }
    h = test_hash_u32(seed ^ (x * 0x9e3779b1u) ^ (y * 0x85ebca6bu) ^ (frame * 0xc2b2ae35u));
    span = 2 * amp + 1;
    return (int)(h % (uint32_t)span) - amp;
}

static int round_to_int(double v)
{
    return v >= 0.0 ? (int)(v + 0.5) : (int)(v - 0.5);
}

static void paint_guard_bar_noisy(mem_source *s, uint32_t frame, const isp_eval_roi *roi, uint32_t lx, uint32_t ly,
                                  uint32_t bw, uint32_t bh, uint8_t bg, uint8_t fg, int amp, uint32_t seed)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < roi->height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(roi->y + dy) * (size_t)s->stride_y + (size_t)roi->x;
        for (dx = 0; dx < roi->width; ++dx) {
            row[dx] = clamp_u8((int)bg + test_noise(seed, roi->x + dx, roi->y + dy, frame, amp));
        }
    }
    paint_const(s, frame, roi->x + lx, roi->y + ly, bw, bh, fg);
}

static void paint_guard_bar_clean(mem_source *s, uint32_t frame, const isp_eval_roi *roi, uint32_t lx, uint32_t ly,
                                  uint32_t bw, uint32_t bh, uint8_t bg, uint8_t fg)
{
    paint_const(s, frame, roi->x, roi->y, roi->width, roi->height, bg);
    paint_const(s, frame, roi->x + lx, roi->y + ly, bw, bh, fg);
}

static void paint_guard_bar_ghost_clean(mem_source *s, uint32_t frame, const isp_eval_roi *roi, uint32_t lx,
                                        uint32_t ly, bool has_prev, uint32_t plx, uint32_t ply, bool has_prev2,
                                        uint32_t p2lx, uint32_t p2ly, uint32_t bw, uint32_t bh, uint8_t bg, uint8_t fg,
                                        uint8_t ghost1, uint8_t ghost2)
{
    paint_const(s, frame, roi->x, roi->y, roi->width, roi->height, bg);
    if (has_prev2) {
        paint_const(s, frame, roi->x + p2lx, roi->y + p2ly, bw, bh, ghost2);
    }
    if (has_prev) {
        paint_const(s, frame, roi->x + plx, roi->y + ply, bw, bh, ghost1);
    }
    paint_const(s, frame, roi->x + lx, roi->y + ly, bw, bh, fg);
}

static void bar_pos(uint32_t frame, int dir_x, int dir_y, int speed, int start_x, int start_y, uint32_t *lx,
                    uint32_t *ly)
{
    int x = start_x + dir_x * speed * (int)frame;
    int y = start_y + dir_y * speed * (int)frame;

    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    *lx = (uint32_t)x;
    *ly = (uint32_t)y;
}

static void adjust_roi_brightness(mem_source *s, uint32_t frames, const isp_eval_roi *roi, double gain, int offset)
{
    uint32_t t;
    uint32_t dy;
    uint32_t dx;

    for (t = 0; t < frames; ++t) {
        for (dy = 0; dy < roi->height; ++dy) {
            uint8_t *row = s->frames[t].y + (size_t)(roi->y + dy) * (size_t)s->stride_y + (size_t)roi->x;
            for (dx = 0; dx < roi->width; ++dx) {
                row[dx] = clamp_u8(round_to_int(gain * (double)row[dx] + (double)offset));
            }
        }
    }
}

static int mild_blur_roi_all_frames(mem_source *s, const isp_eval_roi *roi, uint32_t frames, int blend_percent)
{
    size_t w = (size_t)roi->width;
    size_t h = (size_t)roi->height;
    uint8_t *orig = (uint8_t *)malloc(w * h);
    uint32_t t;

    if (orig == NULL) {
        return 0;
    }
    for (t = 0; t < frames; ++t) {
        size_t dy;
        size_t dx;
        for (dy = 0; dy < h; ++dy) {
            const uint8_t *row =
                s->frames[t].y + (size_t)(roi->y + (uint32_t)dy) * (size_t)s->stride_y + (size_t)roi->x;
            memcpy(orig + dy * w, row, w);
        }
        for (dy = 0; dy < h; ++dy) {
            uint8_t *row =
                s->frames[t].y + (size_t)(roi->y + (uint32_t)dy) * (size_t)s->stride_y + (size_t)roi->x;
            for (dx = 0; dx < w; ++dx) {
                size_t y0 = dy > 0 ? dy - 1 : 0;
                size_t y1 = dy + 1 < h ? dy + 1 : h - 1;
                size_t x0 = dx > 0 ? dx - 1 : 0;
                size_t x1 = dx + 1 < w ? dx + 1 : w - 1;
                int sum = 0;
                int count = 0;
                size_t yy;
                size_t xx;
                int blurred;
                int mixed;

                for (yy = y0; yy <= y1; ++yy) {
                    for (xx = x0; xx <= x1; ++xx) {
                        sum += (int)orig[yy * w + xx];
                        ++count;
                    }
                }
                blurred = (sum + count / 2) / count;
                mixed = ((100 - blend_percent) * (int)orig[dy * w + dx] + blend_percent * blurred + 50) / 100;
                row[dx] = clamp_u8(mixed);
            }
        }
    }
    free(orig);
    return 1;
}

#define BAR_W 32u
#define BAR_H 20u
#define BAR_SY 40u
#define BAR_SU 36u
#define BAR_FRAMES 4u
#define BAR_BAR_W 6u
#define BAR_BAR_H 8u

static isp_eval_status run_scene(const isp_eval_manifest *m, mem_source *a, mem_source *b,
                                 isp_eval_module_result *out, isp_eval_error *err);

typedef struct bar_scene_opts {
    int dir_x;
    int dir_y;
    int speed;
    int start_x;
    int start_y;
    uint8_t bg;
    uint8_t fg;
    int noise_amp;
    uint32_t noise_seed;
    bool ghost;
    double ghost_alpha1;
    double ghost_alpha2;
    int mild_blur_percent;
    double global_gain;
    int global_offset;
} bar_scene_opts;

static void bar_opts_default(bar_scene_opts *o)
{
    memset(o, 0, sizeof(*o));
    o->dir_x = 1;
    o->dir_y = 0;
    o->speed = 2;
    o->start_x = 1;
    o->start_y = 1;
    o->bg = 80u;
    o->fg = 200u;
    o->noise_amp = 9;
    o->noise_seed = 7001u;
    o->ghost = false;
    o->ghost_alpha1 = 0.5;
    o->ghost_alpha2 = 0.25;
    o->mild_blur_percent = 0;
    o->global_gain = 1.0;
    o->global_offset = 0;
}

static isp_eval_status run_bar_scene(const bar_scene_opts *o, isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    const isp_eval_roi *primary;
    const isp_eval_roi *guard;
    isp_eval_status st;
    uint8_t ghost1;
    uint8_t ghost2;
    uint32_t t;

    manifest_setup(&m, BAR_W, BAR_H, BAR_FRAMES, 0u, BAR_FRAMES, 0u);
    if (add_roi(&m, "wall", 2u, 2u, 8u, 12u, ISP_EVAL_ROI_PRIMARY) == (size_t)-1 ||
        add_roi(&m, "moving", 12u, 2u, 18u, 14u, ISP_EVAL_ROI_GUARD) == (size_t)-1) {
        return ISP_EVAL_ERR_INTERNAL;
    }
    primary = &m.rois[0];
    guard = &m.rois[1];
    a = mem_create_nv12(BAR_W, BAR_H, BAR_FRAMES, BAR_FRAMES, BAR_SY, BAR_SU, ISP_EVAL_RANGE_FULL,
                        ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(BAR_W, BAR_H, BAR_FRAMES, BAR_FRAMES, BAR_SY, BAR_SU, ISP_EVAL_RANGE_FULL,
                        ISP_EVAL_MATRIX_BT709);
    if (a == NULL || b == NULL) {
        mem_free(a);
        mem_free(b);
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    fill_primary_noise(a, BAR_FRAMES, primary, 100u, 6, 6001u);
    fill_primary_noise(b, BAR_FRAMES, primary, 100u, 1, 6002u);
    ghost1 = clamp_u8(round_to_int((double)o->bg + ((double)o->fg - (double)o->bg) * o->ghost_alpha1));
    ghost2 = clamp_u8(round_to_int((double)o->bg + ((double)o->fg - (double)o->bg) * o->ghost_alpha2));

    for (t = 0; t < BAR_FRAMES; ++t) {
        uint32_t lx;
        uint32_t ly;

        bar_pos(t, o->dir_x, o->dir_y, o->speed, o->start_x, o->start_y, &lx, &ly);
        paint_guard_bar_noisy(a, t, guard, lx, ly, BAR_BAR_W, BAR_BAR_H, o->bg, o->fg, o->noise_amp,
                              o->noise_seed);
        if (o->ghost) {
            uint32_t plx = 0u;
            uint32_t ply = 0u;
            uint32_t p2lx = 0u;
            uint32_t p2ly = 0u;
            bool has_prev = t >= 1u;
            bool has_prev2 = t >= 2u;
            if (has_prev) {
                bar_pos(t - 1u, o->dir_x, o->dir_y, o->speed, o->start_x, o->start_y, &plx, &ply);
            }
            if (has_prev2) {
                bar_pos(t - 2u, o->dir_x, o->dir_y, o->speed, o->start_x, o->start_y, &p2lx, &p2ly);
            }
            paint_guard_bar_ghost_clean(b, t, guard, lx, ly, has_prev, plx, ply, has_prev2, p2lx, p2ly,
                                        BAR_BAR_W, BAR_BAR_H, o->bg, o->fg, ghost1, ghost2);
        } else {
            paint_guard_bar_clean(b, t, guard, lx, ly, BAR_BAR_W, BAR_BAR_H, o->bg, o->fg);
        }
    }
    if (!o->ghost && o->mild_blur_percent > 0) {
        if (!mild_blur_roi_all_frames(b, guard, BAR_FRAMES, o->mild_blur_percent)) {
            mem_free(a);
            mem_free(b);
            return ISP_EVAL_ERR_NO_MEMORY;
        }
    }
    if (!o->ghost && (o->global_gain != 1.0 || o->global_offset != 0)) {
        adjust_roi_brightness(b, BAR_FRAMES, guard, o->global_gain, o->global_offset);
    }

    st = run_scene(&m, a, b, out, err);
    mem_free(a);
    mem_free(b);
    return st;
}

static double expected_roi_std(const mem_source *s, const isp_eval_roi *roi, uint32_t start, uint32_t count)
{
    double total_std = 0.0;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < roi->height; ++dy) {
        for (dx = 0; dx < roi->width; ++dx) {
            double sum = 0.0;
            double sumsq = 0.0;
            double mean;
            double var;
            uint32_t t;
            for (t = 0; t < count; ++t) {
                double v = (double)s->frames[start + t].y[(size_t)(roi->y + dy) * (size_t)s->stride_y +
                                                           (size_t)(roi->x + dx)];
                sum += v;
                sumsq += v * v;
            }
            mean = sum / (double)count;
            var = sumsq / (double)count - mean * mean;
            if (var < 0.0) {
                var = 0.0;
            }
            total_std += sqrt(var);
        }
    }
    return total_std / ((double)roi->width * (double)roi->height);
}

static double expected_roi_mean(const mem_source *s, const isp_eval_roi *roi, uint32_t start, uint32_t count)
{
    double sum = 0.0;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0; dy < roi->height; ++dy) {
        for (dx = 0; dx < roi->width; ++dx) {
            uint32_t t;
            for (t = 0; t < count; ++t) {
                sum += (double)s->frames[start + t].y[(size_t)(roi->y + dy) * (size_t)s->stride_y +
                                                        (size_t)(roi->x + dx)];
            }
        }
    }
    return sum / ((double)roi->width * (double)roi->height * (double)count);
}

static const isp_eval_metric_result *metric_of(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

static int note_contains(const isp_eval_module_result *r, const char *text)
{
    return strstr(r->side_effect_note, text) != NULL;
}

static isp_eval_status run_scene(const isp_eval_manifest *m, mem_source *a, mem_source *b,
                                 isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_eval_input input;

    memset(&input, 0, sizeof(input));
    input.manifest = m;
    input.arm_a = &a->base;
    input.arm_b = &b->base;
    isp_eval_error_clear(err);
    return isp_eval_eval_3dnr(&input, out, err);
}

/* ------------------------------------------------------------------------- */
/* Individual tests.                                                         */
/* ------------------------------------------------------------------------- */

static int test_improved_clean(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mg;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *mm;
    const isp_eval_metric_result *mtex;
    const isp_eval_metric_result *ml;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 111u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    fill_primary_noise(b, 6u, &m.rois[0], 100u, 1, 222u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_3DNR);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(note_contains(&res, "motion_present"));

    mt = metric_of(&res, "temporal_std");
    mg = metric_of(&res, "guard_ghost_ratio");
    md = metric_of(&res, "guard_detail_gradient");
    mm = metric_of(&res, "primary_mean_luma");
    mtex = metric_of(&res, "primary_spatial_texture");
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(mt != NULL && mt->valid && mt->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(mt->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(strcmp(mt->unit, "Y code") == 0);
    CHECK(mt->a_value > mt->b_value + 1.0);
    CHECK(fabs(mt->a_value - expected_roi_std(a, &m.rois[0], 0u, 6u)) < 1.0e-9);
    CHECK(fabs(mt->b_value - expected_roi_std(b, &m.rois[0], 0u, 6u)) < 1.0e-9);
    CHECK(mg != NULL && mg->valid && fabs(mg->a_value) < 1.0e-12 && fabs(mg->b_value) < 1.0e-12);
    CHECK(md != NULL && md->valid && fabs(md->a_value - md->b_value) < 1.0e-9);
    CHECK(mm != NULL && mm->valid && fabs(mm->a_value - mm->b_value) < 2.0);
    CHECK(mtex != NULL && mtex->valid);
    CHECK(ml != NULL && ml->valid && fabs(ml->a_value) < 1.0e-12 && fabs(ml->b_value) < 0.15);
    CHECK(ml->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(ml->unit, "ratio") == 0);
    CHECK(res.metric_count == 8u);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_change_identical(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mg;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 333u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mt = metric_of(&res, "temporal_std");
    mg = metric_of(&res, "guard_ghost_ratio");
    CHECK(mt != NULL && mt->valid && fabs(mt->a_value - mt->b_value) < 1.0e-9);
    CHECK(mg != NULL && mg->valid && fabs(mg->b_value) < 1.0e-12);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_regression_reverse(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 1, 444u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    fill_primary_noise(b, 6u, &m.rois[0], 100u, 6, 555u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid && mt->b_value > mt->a_value + 1.0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_ghosting_cost(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mg;
    const isp_eval_metric_result *ml;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 666u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    fill_primary_noise(b, 6u, &m.rois[0], 100u, 1, 777u);
    copy_roi_temporal_blend(b, a, &m.rois[1], 6u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(note_contains(&res, "guard_lag_residual_coeff"));
    mg = metric_of(&res, "guard_ghost_ratio");
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(mg != NULL && mg->valid);
    CHECK(fabs(mg->a_value) < 1.0e-12);
    CHECK(mg->b_value >= 0.40);
    CHECK(ml != NULL && ml->valid && fabs(ml->a_value) < 1.0e-12 && ml->b_value >= 0.15);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_overblur_detail_cost(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *ml;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 888u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    fill_primary_noise(b, 6u, &m.rois[0], 100u, 1, 999u);
    blur_roi_all_frames(b, a, &m.rois[1], 6u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(note_contains(&res, "guard_detail_loss"));
    CHECK(!note_contains(&res, "guard_lag_residual_coeff"));
    md = metric_of(&res, "guard_detail_gradient");
    CHECK(md != NULL && md->valid && md->a_value > md->b_value);
    CHECK((md->a_value - md->b_value) / md->a_value >= 0.20);
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(ml != NULL && ml->valid && ml->b_value < 0.15);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_ghost_without_target_improvement(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 4, 1212u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    copy_roi_temporal_blend(b, a, &m.rois[1], 6u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_freeze_anti_misjudgment(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mf;
    uint32_t t;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 1414u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    /* B repeats A's frame 0 for every scoring frame (frozen whole-frame output). */
    {
        uint32_t dy;
        for (t = 0; t < 6u; ++t) {
            for (dy = 0; dy < TH; ++dy) {
                memcpy(b->frames[t].y + (size_t)dy * (size_t)b->stride_y,
                       a->frames[0].y + (size_t)dy * (size_t)a->stride_y, (size_t)TW);
            }
        }
    }

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "anti_misjudgment:") != NULL);
    CHECK(strstr(res.verdict_reason, "b_frozen_guard") != NULL);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(note_contains(&res, "b_guard_frozen"));
    mt = metric_of(&res, "temporal_std");
    mf = metric_of(&res, "guard_freeze_fraction");
    CHECK(mt != NULL && mt->valid && mt->b_value < 1.0e-6);
    CHECK(mf != NULL && mf->valid && mf->b_value >= 0.999);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_mean_darkening_anti_misjudgment(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mm;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 1515u);
    fill_guard_motion(a, 6u, &m.rois[1]);
    copy_all_y(b, a, 6u);
    fill_primary_noise(b, 6u, &m.rois[0], 60u, 2, 1616u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "anti_misjudgment:") != NULL);
    CHECK(strstr(res.verdict_reason, "primary_mean_shift") != NULL);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(note_contains(&res, "primary_mean_shift"));
    CHECK(note_contains(&res, "darkened"));
    mt = metric_of(&res, "temporal_std");
    mm = metric_of(&res, "primary_mean_luma");
    CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
    CHECK(mm != NULL && mm->valid && mm->b_value < mm->a_value - 30.0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_zero_baseline(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    isp_eval_roi primary;
    uint32_t t;

    manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    primary = m.rois[0];
    a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    for (t = 0; t < 6u; ++t) {
        paint_const(a, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u);
        paint_guard_motion(a, t, &m.rois[1], 80u, 200u);
    }
    copy_all_y(b, a, 6u);

    /* Zero baseline, no difference: must not be improved. */
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid && mt->a_value < 1.0e-6 && mt->b_value < 1.0e-6);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Zero baseline and B adds fluctuation: worse, still never improved. */
    {
        uint32_t rng = 1717u;
        for (t = 0; t < 6u; ++t) {
            paint_noise(b, t, primary.x, primary.y, primary.width, primary.height, 100u, 3, &rng);
        }
    }
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid && mt->a_value < 1.0e-6 && mt->b_value > 0.25);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_warmup_skip_and_exact_metric(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    double expected_a;
    double expected_b;
    uint32_t t;

    manifest_setup(&m, TW, TH, 8u, 2u, 4u, 2u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 8u, 8u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 8u, 8u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);

    for (t = 0; t < 8u; ++t) {
        paint_guard_motion(a, t, &m.rois[1], 80u, 200u);
    }
    copy_all_y(b, a, 8u);
    {
        uint32_t rng_a = 1818u;
        uint32_t rng_b = 1919u;
        for (t = 2u; t < 6u; ++t) {
            paint_noise(a, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 6, &rng_a);
            paint_noise(b, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 1, &rng_b);
        }
    }
    /* Warmup frames 0..1 carry extreme, completely different content. */
    paint_const(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 0u);
    paint_const(a, 1u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 255u);
    paint_const(b, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 255u);
    paint_const(b, 1u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 0u);

    expected_a = expected_roi_std(a, &m.rois[0], 2u, 4u);
    expected_b = expected_roi_std(b, &m.rois[0], 2u, 4u);
    CHECK(expected_a > 2.0);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    mt = metric_of(&res, "temporal_std");
    CHECK(mt != NULL && mt->valid);
    CHECK(fabs(mt->a_value - expected_a) < 1.0e-9);
    CHECK(fabs(mt->b_value - expected_b) < 1.0e-9);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_sequence_errors(void)
{
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;

    /* (a) frame_count = 1: short sequence -> UNVERIFIED. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 1u, 1u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 1u, 1u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 1u, &m.rois[0], 100u, 6, 2020u);
        fill_primary_noise(b, 1u, &m.rois[0], 100u, 1, 2021u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "insufficient_frames") != NULL);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        mt = metric_of(&res, "temporal_std");
        CHECK(mt != NULL && !mt->valid && strstr(mt->invalid_reason, "insufficient_frames") != NULL);
        mem_free(a);
        mem_free(b);
    }

    /* (b) sequence_out_of_range -> UNVERIFIED with pair reader message. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 5u, 2u, 4u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 5u, 5u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 5u, 5u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 5u, &m.rois[0], 100u, 6, 2030u);
        fill_guard_motion(a, 5u, &m.rois[1]);
        copy_all_y(b, a, 5u);
        fill_primary_noise(b, 5u, &m.rois[0], 100u, 1, 2031u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "sequence_out_of_range") != NULL);
        mt = metric_of(&res, "temporal_std");
        CHECK(mt != NULL && !mt->valid);
        mem_free(a);
        mem_free(b);
    }

    /* (c) warmup_frames > start_frame (out-of-order boundary) -> UNVERIFIED. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 6u, 0u, 4u, 1u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "sequence_invalid") != NULL);
        CHECK(strstr(res.verdict_reason, "warmup") != NULL);
        mem_free(a);
        mem_free(b);
    }

    /* (d) switch_confirmed = false -> UNVERIFIED. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 6u, 0u, 4u, 0u);
        m.switch_confirmed = false;
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "switch_not_confirmed") != NULL);
        mem_free(a);
        mem_free(b);
    }

    /* (e) truncated source: read error mid-stream -> UNVERIFIED, no partial gain. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 5u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 3u, 5u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 3u, 5u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 3u, &m.rois[0], 100u, 6, 2040u);
        fill_guard_motion(a, 3u, &m.rois[1]);
        copy_all_y(b, a, 3u);
        fill_primary_noise(b, 3u, &m.rois[0], 100u, 1, 2041u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "source_eof_before_expected_frame") != NULL);
        mt = metric_of(&res, "temporal_std");
        CHECK(mt != NULL && !mt->valid);
        mem_free(a);
        mem_free(b);
    }

    /* (f) A/B mismatch -> UNVERIFIED with ab_mismatch reason. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 6u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW + 2u, TH, 6u, 6u, TSY + 2u, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "ab_mismatch") != NULL);
        mem_free(a);
        mem_free(b);
    }

    /* (g) missing primary ROI -> UNVERIFIED. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 6u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "missing_primary_roi") != NULL);
        mem_free(a);
        mem_free(b);
    }

    /* (h) non-NV12 format -> UNVERIFIED unsupported_format, before analysis. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        a = mem_create(TW, TH, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
        b = mem_create(TW, TH, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
        CHECK(a != NULL && b != NULL);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "unsupported_format") != NULL);
        CHECK(strstr(res.verdict_reason, "nv12") != NULL);
        mt = metric_of(&res, "temporal_std");
        CHECK(mt != NULL && !mt->valid);
        mem_free(a);
        mem_free(b);
    }

    /* (i) API misuse -> INVALID_ARG hard error. */
    {
        st = isp_eval_eval_3dnr(NULL, &res, &err);
        CHECK(st == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
        st = isp_eval_eval_3dnr(NULL, NULL, &err);
        CHECK(st == ISP_EVAL_ERR_INVALID_ARG);
    }

    return 0;
}

static int test_no_guard_and_no_motion(void)
{
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mg;
    uint32_t t;

    /* (a) Missing guard ROI: target improved but side effect unmeasured -> UNVERIFIED. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 2121u);
        copy_all_y(b, a, 6u);
        fill_primary_noise(b, 6u, &m.rois[0], 100u, 1, 2122u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
        CHECK(note_contains(&res, "missing_roi:guard"));
        mt = metric_of(&res, "temporal_std");
        mg = metric_of(&res, "guard_ghost_ratio");
        CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "missing_roi:guard") == 0);
        mg = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "missing_roi:guard") == 0);
        mem_free(a);
        mem_free(b);
    }

    /* (b) Guard present but static noisy content: no motion evidence, never clean. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        uint32_t rng_a = 2221u;
        uint32_t rng_b = 2222u;
        manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "static_guard", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        for (t = 0; t < 6u; ++t) {
            paint_noise(a, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 6, &rng_a);
            paint_noise(a, t, m.rois[1].x, m.rois[1].y, m.rois[1].width, m.rois[1].height, 110u, 6, &rng_a);
        }
        copy_all_y(b, a, 6u);
        for (t = 0; t < 6u; ++t) {
            paint_noise(b, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 1, &rng_b);
        }
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
        CHECK(note_contains(&res, "no_motion_evidence"));
        mg = metric_of(&res, "guard_ghost_ratio");
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "no_motion_evidence") == 0);
        mg = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "no_motion_evidence") == 0);
        mem_free(a);
        mem_free(b);
    }

    /* (c) No motion but measured blur cost on static textured guard -> COST, not clean. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        uint32_t rng_a = 2323u;
        uint32_t rng_b = 2324u;
        manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "texture_guard", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        for (t = 0; t < 6u; ++t) {
            uint32_t dx;
            uint32_t dy;
            paint_noise(a, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 6, &rng_a);
            /* Static vertical stripes: spatial texture, zero temporal change. */
            for (dy = 0; dy < m.rois[1].height; ++dy) {
                uint8_t *row = a->frames[t].y + (size_t)(m.rois[1].y + dy) * (size_t)a->stride_y +
                               (size_t)m.rois[1].x;
                for (dx = 0; dx < m.rois[1].width; ++dx) {
                    row[dx] = ((dx / 2u) % 2u) == 0u ? 80u : 180u;
                }
            }
        }
        copy_all_y(b, a, 6u);
        for (t = 0; t < 6u; ++t) {
            paint_noise(b, t, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, 100u, 1, &rng_b);
            blur_roi_frame(b, a, &m.rois[1], t);
        }
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        CHECK(note_contains(&res, "guard_detail_loss"));
        CHECK(note_contains(&res, "motion_not_observed"));
        mg = metric_of(&res, "guard_ghost_ratio");
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "no_motion_evidence") == 0);
        mg = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mg != NULL && !mg->valid && strcmp(mg->invalid_reason, "no_motion_evidence") == 0);
        mem_free(a);
        mem_free(b);
    }

    return 0;
}

static int test_spatial_texture_distinguished(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mtex;
    uint32_t t;
    uint32_t dy;
    uint32_t dx;

    manifest_setup(&m, 16u, 8u, 4u, 0u, 4u, 0u);
    CHECK(add_roi(&m, "wall", 0u, 0u, 8u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 8u, 0u, 8u, 4u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(16u, 8u, 4u, 4u, 20u, 16u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(16u, 8u, 4u, 4u, 20u, 16u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    for (t = 0; t < 4u; ++t) {
        /* Static high-contrast spatial texture, constant across frames. */
        for (dy = 0; dy < m.rois[0].height; ++dy) {
            uint8_t *row =
                a->frames[t].y + (size_t)(m.rois[0].y + dy) * (size_t)a->stride_y + (size_t)m.rois[0].x;
            for (dx = 0; dx < m.rois[0].width; ++dx) {
                row[dx] = (dx % 2u) == 0u ? 60u : 160u;
            }
        }
        paint_guard_motion(a, t, &m.rois[1], 80u, 200u);
    }
    copy_all_y(b, a, 4u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    mt = metric_of(&res, "temporal_std");
    mtex = metric_of(&res, "primary_spatial_texture");
    CHECK(mt != NULL && mt->valid && mt->a_value < 1.0e-9 && mt->b_value < 1.0e-9);
    CHECK(mtex != NULL && mtex->valid && mtex->a_value > 50.0 && mtex->b_value > 50.0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_stride_and_boundary(void)
{
    /* (a) Same logical scene, packed vs padded strides (and mixed A/B strides). */
    {
        const uint32_t w = 16u;
        const uint32_t h = 8u;
        const uint32_t n = 4u;
        mem_source *a[3];
        mem_source *b[3];
        isp_eval_manifest m;
        isp_eval_module_result res;
        isp_eval_error err;
        isp_eval_status st;
        uint32_t sy[3] = {16u, 24u, 16u};
        uint32_t su[3] = {16u, 20u, 16u};
        uint32_t sy_b[3] = {16u, 16u, 32u};
        uint32_t su_b[3] = {16u, 16u, 20u};
        int run;
        double base_temporal_a = 0.0;
        double base_temporal_b = 0.0;
        double base_guard_ghost = 0.0;
        double base_detail_a = 0.0;

        manifest_setup(&m, w, h, n, 0u, n, 0u);
        CHECK(add_roi(&m, "wall", 8u, 4u, 8u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 0u, 4u, 8u, 4u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        for (run = 0; run < 3; ++run) {
            uint32_t t;
            a[run] = mem_create_nv12(w, h, n, n, sy[run], su[run], ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
            b[run] = mem_create_nv12(w, h, n, n, sy_b[run], su_b[run], ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
            CHECK(a[run] != NULL && b[run] != NULL);
            fill_primary_noise(a[run], n, &m.rois[0], 100u, 6, 3131u);
            fill_guard_motion(a[run], n, &m.rois[1]);
            copy_all_y(b[run], a[run], n);
            fill_primary_noise(b[run], n, &m.rois[0], 100u, 1, 3132u);
            /* Corrupt all row padding and chroma bytes; analyzer must ignore them. */
            for (t = 0; t < n; ++t) {
                uint32_t y;
                for (y = 0; y < h; ++y) {
                    uint8_t *row = a[run]->frames[t].y + (size_t)y * (size_t)a[run]->stride_y;
                    if (a[run]->stride_y > w) {
                        memset(row + w, 0x5A, (size_t)(a[run]->stride_y - w));
                    }
                    row = b[run]->frames[t].y + (size_t)y * (size_t)b[run]->stride_y;
                    if (b[run]->stride_y > w) {
                        memset(row + w, 0xA5, (size_t)(b[run]->stride_y - w));
                    }
                }
                memset(a[run]->frames[t].uv, 0xFF, (size_t)a[run]->stride_uv * (size_t)(h / 2u));
                memset(b[run]->frames[t].uv, 0x00, (size_t)b[run]->stride_uv * (size_t)(h / 2u));
            }
            st = run_scene(&m, a[run], b[run], &res, &err);
            CHECK(st == ISP_EVAL_OK);
            CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
            {
                const isp_eval_metric_result *mt = metric_of(&res, "temporal_std");
                const isp_eval_metric_result *mgg = metric_of(&res, "guard_ghost_ratio");
                const isp_eval_metric_result *md = metric_of(&res, "guard_detail_gradient");
                CHECK(mt != NULL && mt->valid);
                CHECK(mgg != NULL && mgg->valid);
                CHECK(md != NULL && md->valid);
                if (run == 0) {
                    base_temporal_a = mt->a_value;
                    base_temporal_b = mt->b_value;
                    base_guard_ghost = mgg->b_value;
                    base_detail_a = md->a_value;
                } else {
                    CHECK(fabs(mt->a_value - base_temporal_a) < 1.0e-12);
                    CHECK(fabs(mt->b_value - base_temporal_b) < 1.0e-12);
                    CHECK(fabs(mgg->b_value - base_guard_ghost) < 1.0e-12);
                    CHECK(fabs(md->a_value - base_detail_a) < 1.0e-12);
                }
            }
        }
        for (run = 0; run < 3; ++run) {
            mem_free(a[run]);
            mem_free(b[run]);
        }
    }

    /* (b) 1x1 primary at bottom-right corner + 2x2 guard at the edge. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        isp_eval_module_result res;
        isp_eval_error err;
        isp_eval_status st;
        const isp_eval_metric_result *mt;
        const isp_eval_metric_result *mtex;
        const isp_eval_metric_result *mg;

        manifest_setup(&m, 4u, 4u, 4u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "corner", 3u, 0u, 1u, 1u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "edge_guard", 2u, 2u, 2u, 2u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(4u, 4u, 4u, 4u, 8u, 4u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(4u, 4u, 4u, 4u, 8u, 4u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_guard_motion(a, 4u, &m.rois[1]);
        copy_all_y(b, a, 4u);
        {
            const uint8_t a_vals[4] = {94u, 106u, 94u, 106u};
            const uint8_t b_vals[4] = {100u, 100u, 100u, 100u};
            uint32_t t;
            for (t = 0; t < 4u; ++t) {
                size_t off = (size_t)m.rois[0].y * (size_t)a->stride_y + (size_t)m.rois[0].x;
                a->frames[t].y[off] = a_vals[t];
                off = (size_t)m.rois[0].y * (size_t)b->stride_y + (size_t)m.rois[0].x;
                b->frames[t].y[off] = b_vals[t];
            }
        }

        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        mt = metric_of(&res, "temporal_std");
        mtex = metric_of(&res, "primary_spatial_texture");
        mg = metric_of(&res, "guard_ghost_ratio");
        CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value);
        CHECK(mtex != NULL && mtex->valid && fabs(mtex->a_value) < 1.0e-12 && fabs(mtex->b_value) < 1.0e-12);
        CHECK(mg != NULL && mg->valid && fabs(mg->b_value) < 1.0e-12);
        mem_free(a);
        mem_free(b);
    }

    return 0;
}

static int test_multiple_primary_pooling(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mm;
    double expected_a;
    double expected_b;
    double expected_mean_a;
    double expected_mean_b;
    uint32_t t;

    manifest_setup(&m, TW, TH, 4u, 0u, 4u, 0u);
    CHECK(add_roi(&m, "wall1", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "wall2", 14u, 2u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 2u, 10u, 10u, 4u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 4u, &m.rois[0], 100u, 6, 4141u);
    for (t = 0; t < 4u; ++t) {
        paint_const(a, t, m.rois[1].x, m.rois[1].y, m.rois[1].width, m.rois[1].height, 100u);
    }
    fill_guard_motion(a, 4u, &m.rois[2]);
    copy_all_y(b, a, 4u);
    fill_primary_noise(b, 4u, &m.rois[0], 100u, 1, 4142u);

    expected_a = (expected_roi_std(a, &m.rois[0], 0u, 4u) * 64.0 + expected_roi_std(a, &m.rois[1], 0u, 4u) * 16.0) /
                 80.0;
    expected_b = (expected_roi_std(b, &m.rois[0], 0u, 4u) * 64.0 + expected_roi_std(b, &m.rois[1], 0u, 4u) * 16.0) /
                 80.0;
    expected_mean_a = (expected_roi_mean(a, &m.rois[0], 0u, 4u) * 64.0 +
                       expected_roi_mean(a, &m.rois[1], 0u, 4u) * 16.0) /
                      80.0;
    expected_mean_b = (expected_roi_mean(b, &m.rois[0], 0u, 4u) * 64.0 +
                       expected_roi_mean(b, &m.rois[1], 0u, 4u) * 16.0) /
                      80.0;

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    mt = metric_of(&res, "temporal_std");
    mm = metric_of(&res, "primary_mean_luma");
    CHECK(mt != NULL && mt->valid);
    CHECK(fabs(mt->a_value - expected_a) < 1.0e-9);
    CHECK(fabs(mt->b_value - expected_b) < 1.0e-9);
    CHECK(mm != NULL && mm->valid);
    CHECK(fabs(mm->a_value - expected_mean_a) < 1.0e-9);
    CHECK(fabs(mm->b_value - expected_mean_b) < 1.0e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_minimum_two_frames(void)
{
    isp_eval_manifest m;
    mem_source *a;
    mem_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;
    const isp_eval_metric_result *mg;

    manifest_setup(&m, TW, TH, 2u, 0u, 2u, 0u);
    CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 2u, 2u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 2u, 2u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_primary_noise(a, 2u, &m.rois[0], 100u, 6, 4242u);
    fill_guard_motion(a, 2u, &m.rois[1]);
    copy_all_y(b, a, 2u);
    fill_primary_noise(b, 2u, &m.rois[0], 100u, 1, 4243u);

    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mt = metric_of(&res, "temporal_std");
    mg = metric_of(&res, "guard_ghost_ratio");
    CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
    CHECK(mg != NULL && mg->valid && fabs(mg->b_value) < 1.0e-12);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_lag_motion_directions_speeds(void)
{
    static const struct {
        int dir_x;
        int dir_y;
        int speed;
        int start_x;
        int start_y;
    } cases[] = {
        {1, 0, 1, 1, 2},  /* right, 1 px/frame */
        {1, 0, 3, 0, 2},  /* right, 3 px/frame */
        {-1, 0, 2, 8, 2}, /* left, 2 px/frame */
        {0, 1, 1, 4, 1},  /* down, 1 px/frame */
        {0, -1, 2, 3, 6}, /* up, 2 px/frame */
        {1, 1, 1, 2, 1},  /* diagonal right-down */
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        bar_scene_opts o;
        isp_eval_module_result res;
        isp_eval_error err;
        isp_eval_status st;
        const isp_eval_metric_result *mt;
        const isp_eval_metric_result *ml;

        bar_opts_default(&o);
        o.dir_x = cases[i].dir_x;
        o.dir_y = cases[i].dir_y;
        o.speed = cases[i].speed;
        o.start_x = cases[i].start_x;
        o.start_y = cases[i].start_y;
        o.ghost = false;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        mt = metric_of(&res, "temporal_std");
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
        CHECK(ml != NULL && ml->valid && fabs(ml->a_value) < 1.0e-12 && ml->b_value < 0.15);
        CHECK(ml->b_value > -0.15);
        CHECK(note_contains(&res, "motion_present"));
        CHECK(!note_contains(&res, "guard_lag_residual_coeff"));

        o.ghost = true;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        CHECK(note_contains(&res, "guard_lag_residual_coeff"));
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && ml->valid && fabs(ml->a_value) < 1.0e-12 && ml->b_value >= 0.15);
    }

    /* Inverted polarity: dark moving bar on a bright background. */
    {
        bar_scene_opts o;
        isp_eval_module_result res;
        isp_eval_error err;
        isp_eval_status st;
        const isp_eval_metric_result *ml;

        bar_opts_default(&o);
        o.dir_x = -1;
        o.speed = 2;
        o.start_x = 8;
        o.start_y = 2;
        o.bg = 170u;
        o.fg = 60u;
        o.noise_amp = 9;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && ml->valid && ml->b_value < 0.15 && ml->b_value > -0.15);

        o.ghost = true;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && ml->valid && ml->b_value >= 0.15);
    }
    return 0;
}

static int test_lag_noise_levels(void)
{
    static const int noise_levels[] = {0, 5, 9, 15};
    size_t i;

    for (i = 0; i < sizeof(noise_levels) / sizeof(noise_levels[0]); ++i) {
        bar_scene_opts o;
        isp_eval_module_result res;
        isp_eval_error err;
        isp_eval_status st;
        const isp_eval_metric_result *ml;

        bar_opts_default(&o);
        o.noise_amp = noise_levels[i];
        o.noise_seed = 7100u + (uint32_t)i * 17u;
        o.ghost = false;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && ml->valid && ml->b_value < 0.15 && ml->b_value > -0.15);

        o.ghost = true;
        st = run_bar_scene(&o, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && ml->valid && ml->b_value >= 0.15);
    }
    return 0;
}

static int test_lag_false_positive_filters(void)
{
    bar_scene_opts o;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *ml;
    const isp_eval_metric_result *mt;

    /* Global guard offset must not be projected as temporal lag. */
    bar_opts_default(&o);
    o.global_offset = 20;
    st = run_bar_scene(&o, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(ml != NULL && ml->valid && fabs(ml->b_value) < 0.15);
    CHECK(!note_contains(&res, "guard_lag_residual_coeff"));

    /* Global guard gain (darkening / brightening) must not be projected as lag. */
    bar_opts_default(&o);
    o.global_gain = 0.9;
    st = run_bar_scene(&o, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(ml != NULL && ml->valid && fabs(ml->b_value) < 0.15);

    bar_opts_default(&o);
    o.global_gain = 1.1;
    st = run_bar_scene(&o, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(ml != NULL && ml->valid && fabs(ml->b_value) < 0.15);

    /* Mild spatial smoothing is modeled by the spatial nuisance term, not lag. */
    bar_opts_default(&o);
    o.mild_blur_percent = 15;
    st = run_bar_scene(&o, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    ml = metric_of(&res, "guard_lag_residual_coeff");
    CHECK(ml != NULL && ml->valid && fabs(ml->b_value) < 0.15);
    CHECK(!note_contains(&res, "guard_lag_residual_coeff"));

    /* Mild temporal smoothing below the empirical lag threshold: not a cost. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;

        manifest_setup(&m, TW, TH, 6u, 0u, 6u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 10u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 6u, 6u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 6u, &m.rois[0], 100u, 6, 7201u);
        fill_guard_motion(a, 6u, &m.rois[1]);
        copy_all_y(b, a, 6u);
        fill_primary_noise(b, 6u, &m.rois[0], 100u, 1, 7202u);
        copy_roi_temporal_blend_alpha(b, a, &m.rois[1], 6u, 10);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        mt = metric_of(&res, "temporal_std");
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
        CHECK(ml != NULL && ml->valid && ml->b_value < 0.15 && ml->b_value > 0.02);
        mem_free(a);
        mem_free(b);
    }
    return 0;
}

static int test_lag_invalid_evidence(void)
{
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *ml;
    const isp_eval_metric_result *mt;
    uint32_t t;

    /* (a) Guard ROI moves on every pixel between every scoring pair:
       no static control pixels -> global brightness cannot be separated. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        manifest_setup(&m, TW, TH, 4u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 8u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 4u, &m.rois[0], 100u, 6, 7301u);
        for (t = 0; t < 4u; ++t) {
            paint_const(a, t, m.rois[1].x, m.rois[1].y, m.rois[1].width, m.rois[1].height,
                        (t % 2u) == 0u ? 80u : 200u);
        }
        copy_all_y(b, a, 4u);
        fill_primary_noise(b, 4u, &m.rois[0], 100u, 1, 7302u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        CHECK(note_contains(&res, "insufficient_static_control"));
        CHECK(note_contains(&res, "not clean"));
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(ml != NULL && !ml->valid && strcmp(ml->invalid_reason, "insufficient_static_control") == 0);
        mem_free(a);
        mem_free(b);
    }

    /* (b) Static control exists and motion exists, but the only transition is
       toward foreground (no vacated background pixel) -> no lag projection. */
    {
        isp_eval_manifest m;
        mem_source *a;
        mem_source *b;
        uint32_t dy;
        uint32_t dx;
        manifest_setup(&m, TW, TH, 4u, 0u, 4u, 0u);
        CHECK(add_roi(&m, "wall", 2u, 2u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
        CHECK(add_roi(&m, "moving", 12u, 2u, 10u, 4u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
        a = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        b = mem_create_nv12(TW, TH, 4u, 4u, TSY, TSU, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        CHECK(a != NULL && b != NULL);
        fill_primary_noise(a, 4u, &m.rois[0], 100u, 6, 7311u);
        for (t = 0; t < 4u; ++t) {
            for (dy = 0; dy < m.rois[1].height; ++dy) {
                uint8_t *row = a->frames[t].y + (size_t)(m.rois[1].y + dy) * (size_t)a->stride_y +
                               (size_t)m.rois[1].x;
                for (dx = 0; dx < m.rois[1].width; ++dx) {
                    if (dx < 5u) {
                        row[dx] = 80u;
                    } else {
                        row[dx] = (t == 0u) ? 80u : 200u;
                    }
                }
            }
        }
        copy_all_y(b, a, 4u);
        fill_primary_noise(b, 4u, &m.rois[0], 100u, 1, 7312u);
        st = run_scene(&m, a, b, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        CHECK(note_contains(&res, "insufficient_vacated_motion_evidence"));
        CHECK(note_contains(&res, "not clean"));
        mt = metric_of(&res, "temporal_std");
        ml = metric_of(&res, "guard_lag_residual_coeff");
        CHECK(mt != NULL && mt->valid && mt->a_value > mt->b_value + 1.0);
        CHECK(ml != NULL && !ml->valid &&
              strcmp(ml->invalid_reason, "insufficient_vacated_motion_evidence") == 0);
        mem_free(a);
        mem_free(b);
    }
    return 0;
}

int main(void)
{
    int failed = 0;

    failed |= test_improved_clean();
    failed |= test_no_change_identical();
    failed |= test_regression_reverse();
    failed |= test_ghosting_cost();
    failed |= test_overblur_detail_cost();
    failed |= test_ghost_without_target_improvement();
    failed |= test_freeze_anti_misjudgment();
    failed |= test_mean_darkening_anti_misjudgment();
    failed |= test_zero_baseline();
    failed |= test_warmup_skip_and_exact_metric();
    failed |= test_sequence_errors();
    failed |= test_no_guard_and_no_motion();
    failed |= test_spatial_texture_distinguished();
    failed |= test_stride_and_boundary();
    failed |= test_multiple_primary_pooling();
    failed |= test_minimum_two_frames();
    failed |= test_lag_motion_directions_speeds();
    failed |= test_lag_noise_levels();
    failed |= test_lag_false_positive_filters();
    failed |= test_lag_invalid_evidence();

    if (failed) {
        printf("3dnr test: FAILED (%d checks before failure)\n", g_checks);
        return 1;
    }
    printf("3dnr test: %d checks passed\n", g_checks);
    return 0;
}
