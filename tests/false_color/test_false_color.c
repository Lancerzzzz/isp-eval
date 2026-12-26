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
/* Minimal in-memory NV12/RGB24 source (no dependency on io/file sources).   */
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

static void mem_reset_view(mem_source *s)
{
    mem_set_view(s, 0u, 0u, 0u, 0u, ISP_EVAL_PIX_UNKNOWN);
}

static void mem_free(mem_source *s)
{
    if (s != NULL) {
        isp_eval_source_close(&s->base);
    }
}

/* ------------------------------------------------------------------------- */
/* Checks, manifest helpers and false-color fixtures.                        */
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

static uint8_t clamp_u8(int v)
{
    if (v < 0) {
        return 0u;
    }
    if (255 < v) {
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
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_false_color_test");
    m->module = ISP_EVAL_MODULE_FALSE_COLOR;
    (void)snprintf(m->scene, sizeof(m->scene), "neutral_edges_and_color_detail");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/false_color");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu", (unsigned long)(frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "false_color=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "false_color=on");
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

#define STD_W 64u
#define STD_H 48u
#define P_X 0u
#define P_Y 0u
#define P_W 32u
#define P_H 32u
#define G_X 32u
#define G_Y 0u
#define G_W 32u
#define G_H 48u

static void add_standard_rois(isp_eval_manifest *m)
{
    (void)add_roi(m, "neutral_edges", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY);
    (void)add_roi(m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD);
}

static void fill_y_rect(mem_source *s, uint32_t frame, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t value)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y + dy) * (size_t)s->stride_y + (size_t)x;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = value;
        }
    }
}

static void fill_y_all(mem_source *s, uint32_t frame, uint8_t value)
{
    fill_y_rect(s, frame, 0u, 0u, s->info.width, s->info.height, value);
}

static void fill_uv_all(mem_source *s, uint32_t frame, uint8_t u, uint8_t v)
{
    uint32_t cy;
    uint32_t cx;

    for (cy = 0u; cy < s->info.height / 2u; ++cy) {
        uint8_t *row = s->frames[frame].uv + (size_t)cy * (size_t)s->stride_uv;
        for (cx = 0u; cx < s->info.width / 2u; ++cx) {
            row[cx * 2u] = u;
            row[cx * 2u + 1u] = v;
        }
    }
}

static void fill_uv_rect(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw, uint32_t ch,
                         uint8_t u, uint8_t v)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            row[dx * 2u] = u;
            row[dx * 2u + 1u] = v;
        }
    }
}

static void paint_checker_y(mem_source *s, uint32_t frame, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y + dy) * (size_t)s->stride_y + (size_t)x;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = (((x + dx + y + dy) & 1u) != 0u) ? bright : dark;
        }
    }
}

/* False color speckles alternating in sign on the native UV grid. */
static void paint_primary_false_color(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t rw,
                                      uint32_t rh, int du, int dv)
{
    uint32_t cx0 = rx / 2u;
    uint32_t cy0 = ry / 2u;
    uint32_t cx1 = (uint32_t)(((uint64_t)rx + (uint64_t)rw - 1u) / 2u);
    uint32_t cy1 = (uint32_t)(((uint64_t)ry + (uint64_t)rh - 1u) / 2u);
    uint32_t dy;
    uint32_t dx;

    for (dy = cy0; dy <= cy1; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)dy * (size_t)s->stride_uv;
        for (dx = cx0; dx <= cx1; ++dx) {
            int sign = (((dx + dy) & 1u) != 0u) ? 1 : -1;
            row[dx * 2u] = clamp_u8(128 + sign * du);
            row[dx * 2u + 1u] = clamp_u8(128 + sign * dv);
        }
    }
}

static void paint_false_color_parity(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t rw,
                                     uint32_t rh, int du, int dv, uint32_t parity)
{
    uint32_t cx0 = rx / 2u;
    uint32_t cy0 = ry / 2u;
    uint32_t cx1 = (uint32_t)(((uint64_t)rx + (uint64_t)rw - 1u) / 2u);
    uint32_t cy1 = (uint32_t)(((uint64_t)ry + (uint64_t)rh - 1u) / 2u);
    uint32_t dy;
    uint32_t dx;

    for (dy = cy0; dy <= cy1; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)dy * (size_t)s->stride_uv;
        for (dx = cx0; dx <= cx1; ++dx) {
            if (((dx + dy) & 1u) == parity) {
                row[dx * 2u] = clamp_u8(128 + du);
                row[dx * 2u + 1u] = clamp_u8(128 + dv);
            } else {
                row[dx * 2u] = 128u;
                row[dx * 2u + 1u] = 128u;
            }
        }
    }
}

/* 2x2 luma mesh; phase shift is in luma pixels relative to the chroma grid. */
static void paint_mesh_2x2_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w, uint32_t h,
                             uint32_t px_off, uint32_t py_off, uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        for (dx = 0u; dx < w; ++dx) {
            uint32_t bx = (dx + px_off) / 2u;
            uint32_t by = (dy + py_off) / 2u;
            row[dx] = (((bx + by) & 1u) != 0u) ? bright : dark;
        }
    }
}

static void paint_vertical_step_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w, uint32_t h,
                                  uint32_t split_x, uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = (rx + dx < split_x) ? dark : bright;
        }
    }
}

static void paint_horizontal_step_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w, uint32_t h,
                                    uint32_t split_y, uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        uint8_t v = (ry + dy < split_y) ? dark : bright;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = v;
        }
    }
}

static void paint_horizontal_stripes_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w,
                                       uint32_t h, uint8_t dark, uint8_t bright)
{
    uint32_t dy;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        uint8_t v = ((dy & 1u) != 0u) ? bright : dark;
        uint32_t dx;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = v;
        }
    }
}

static void paint_vertical_stripes_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w,
                                     uint32_t h, uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = ((dx & 1u) != 0u) ? bright : dark;
        }
    }
}

static void paint_diagonal_step_y(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t w, uint32_t h,
                                  uint32_t split, uint8_t dark, uint8_t bright)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(ry + dy) * (size_t)s->stride_y + (size_t)rx;
        for (dx = 0u; dx < w; ++dx) {
            row[dx] = (dx + dy < split) ? dark : bright;
        }
    }
}

static void paint_guard_color_detail(mem_source *s, uint32_t frame)
{
    uint32_t dy;
    uint32_t dx;

    paint_checker_y(s, frame, G_X, G_Y, G_W, G_H, 75u, 125u);
    for (dy = 0u; dy < G_H / 2u; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(G_Y / 2u + dy) * (size_t)s->stride_uv +
                       (size_t)(G_X / 2u) * 2u;
        for (dx = 0u; dx < G_W / 2u; ++dx) {
            uint32_t bar = (dx * 4u) / (G_W / 2u);
            uint8_t u;
            uint8_t v;
            if (bar == 0u) {
                u = 88u;
                v = 200u;
            } else if (bar == 1u) {
                u = 84u;
                v = 88u;
            } else if (bar == 2u) {
                u = 204u;
                v = 88u;
            } else {
                u = 80u;
                v = 204u;
            }
            row[dx * 2u] = u;
            row[dx * 2u + 1u] = v;
        }
    }
}

static void paint_color_detail_rect(mem_source *s, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t rw,
                                    uint32_t rh)
{
    uint32_t cx0 = rx / 2u;
    uint32_t cy0 = ry / 2u;
    uint32_t cx1 = (uint32_t)(((uint64_t)rx + (uint64_t)rw - 1u) / 2u);
    uint32_t cy1 = (uint32_t)(((uint64_t)ry + (uint64_t)rh - 1u) / 2u);
    uint32_t cw = cx1 - cx0 + 1u;
    uint32_t ch = cy1 - cy0 + 1u;
    uint32_t dy;
    uint32_t dx;

    paint_checker_y(s, frame, rx, ry, rw, rh, 75u, 125u);
    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            uint32_t bar = (dx * 4u) / cw;
            uint8_t u;
            uint8_t v;
            if (bar == 0u) {
                u = 88u;
                v = 200u;
            } else if (bar == 1u) {
                u = 84u;
                v = 88u;
            } else if (bar == 2u) {
                u = 204u;
                v = 88u;
            } else {
                u = 80u;
                v = 204u;
            }
            row[dx * 2u] = u;
            row[dx * 2u + 1u] = v;
        }
    }
}

static void roi_complete_cell_range(uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh, uint32_t *cx0, uint32_t *cy0,
                                    uint32_t *cw, uint32_t *ch)
{
    uint32_t cx_min = (rx + 1u) / 2u;
    uint32_t cx_max = (rx + rw - 2u) / 2u;
    uint32_t cy_min = (ry + 1u) / 2u;
    uint32_t cy_max = (ry + rh - 2u) / 2u;

    *cx0 = cx_min;
    *cy0 = cy_min;
    *cw = cx_max - cx_min + 1u;
    *ch = cy_max - cy_min + 1u;
}

static void paint_uv_cell_checker(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                  uint32_t ch, int du, int dv)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            int sign = (((cx0 + dx + cy0 + dy) & 1u) != 0u) ? 1 : -1;
            row[dx * 2u] = clamp_u8(128 + sign * du);
            row[dx * 2u + 1u] = clamp_u8(128 + sign * dv);
        }
    }
}

static void paint_uv_cell_parity(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                 uint32_t ch, int du, int dv, uint32_t parity)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            if (((cx0 + dx + cy0 + dy) & 1u) == parity) {
                row[dx * 2u] = clamp_u8(128 + du);
                row[dx * 2u + 1u] = clamp_u8(128 + dv);
            } else {
                row[dx * 2u] = 128u;
                row[dx * 2u + 1u] = 128u;
            }
        }
    }
}

static void paint_colored_texture_blocks(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                         uint32_t ch)
{
    static const int du_tab[4] = {2, 3, -2, -3};
    static const int dv_tab[4] = {1, -2, 2, -1};
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            uint32_t block = (((cx0 + dx) / 4u) + ((cy0 + dy) / 4u)) & 3u;
            row[dx * 2u] = clamp_u8(128 + du_tab[block]);
            row[dx * 2u + 1u] = clamp_u8(128 + dv_tab[block]);
        }
    }
}

static void paint_colored_texture_random(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                         uint32_t ch)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            uint32_t x = cx0 + dx;
            uint32_t y = cy0 + dy;
            int du = (int)((x * 7u + y * 11u) % 13u) - 6;
            int dv = (int)((x * 5u + y * 3u) % 11u) - 5;
            row[dx * 2u] = clamp_u8(128 + du);
            row[dx * 2u + 1u] = clamp_u8(128 + dv);
        }
    }
}

static void paint_chroma_noise(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw, uint32_t ch,
                               int amp, uint32_t seed)
{
    uint32_t state = seed;
    uint32_t dy;
    uint32_t dx;
    uint32_t span = (uint32_t)(2 * amp + 1);

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            state = state * 1664525u + 1013904223u;
            row[dx * 2u] = clamp_u8(128 + (int)((state >> 16) % span) - amp);
            state = state * 1664525u + 1013904223u;
            row[dx * 2u + 1u] = clamp_u8(128 + (int)((state >> 16) % span) - amp);
        }
    }
}

static void fill_base_scene(mem_source *a, mem_source *b, uint32_t frame)
{
    fill_y_all(a, frame, 120u);
    fill_uv_all(a, frame, 128u, 128u);
    fill_y_all(b, frame, 120u);
    fill_uv_all(b, frame, 128u, 128u);
    paint_guard_color_detail(a, frame);
    paint_guard_color_detail(b, frame);
}

static void copy_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    uint32_t dy;

    for (dy = 0u; dy < src->info.height; ++dy) {
        const uint8_t *srow = src->frames[frame].y + (size_t)dy * (size_t)src->stride_y;
        uint8_t *drow = dst->frames[frame].y + (size_t)dy * (size_t)dst->stride_y;
        memcpy(drow, srow, (size_t)src->info.width);
    }
    for (dy = 0u; dy < src->info.height / 2u; ++dy) {
        const uint8_t *srow = src->frames[frame].uv + (size_t)dy * (size_t)src->stride_uv;
        uint8_t *drow = dst->frames[frame].uv + (size_t)dy * (size_t)dst->stride_uv;
        memcpy(drow, srow, (size_t)src->info.width);
    }
}

static void blur_y_rect(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t rx, uint32_t ry, uint32_t rw,
                        uint32_t rh)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < rh; ++dy) {
        int yy0 = dy > 0u ? (int)dy - 1 : 0;
        int yy1 = dy + 1u < rh ? (int)dy + 1 : (int)rh - 1;
        uint8_t *drow = dst->frames[frame].y + (size_t)(ry + dy) * (size_t)dst->stride_y + (size_t)rx;
        for (dx = 0u; dx < rw; ++dx) {
            int xx0 = dx > 0u ? (int)dx - 1 : 0;
            int xx1 = dx + 1u < rw ? (int)dx + 1 : (int)rw - 1;
            int sum = 0;
            int count = 0;
            int yy;
            int xx;
            for (yy = yy0; yy <= yy1; ++yy) {
                const uint8_t *srow = src->frames[frame].y + (size_t)(ry + (uint32_t)yy) * (size_t)src->stride_y +
                                      (size_t)(rx + (uint32_t)xx0);
                for (xx = xx0; xx <= xx1; ++xx) {
                    sum += (int)srow[(size_t)(xx - xx0)];
                    ++count;
                }
            }
            drow[dx] = (uint8_t)((sum + count / 2) / count);
        }
    }
}

static void blur_uv_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    uint32_t w = src->info.width / 2u;
    uint32_t h = src->info.height / 2u;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        int yy0 = dy > 0u ? (int)dy - 1 : 0;
        int yy1 = dy + 1u < h ? (int)dy + 1 : (int)h - 1;
        uint8_t *drow = dst->frames[frame].uv + (size_t)dy * (size_t)dst->stride_uv;
        for (dx = 0u; dx < w; ++dx) {
            int xx0 = dx > 0u ? (int)dx - 1 : 0;
            int xx1 = dx + 1u < w ? (int)dx + 1 : (int)w - 1;
            int sum_u = 0;
            int sum_v = 0;
            int count = 0;
            int yy;
            int xx;
            for (yy = yy0; yy <= yy1; ++yy) {
                const uint8_t *srow = src->frames[frame].uv + (size_t)(uint32_t)yy * (size_t)src->stride_uv;
                for (xx = xx0; xx <= xx1; ++xx) {
                    sum_u += (int)srow[(size_t)xx * 2u];
                    sum_v += (int)srow[(size_t)xx * 2u + 1u];
                    ++count;
                }
            }
            drow[dx * 2u] = (uint8_t)((sum_u + count / 2) / count);
            drow[dx * 2u + 1u] = (uint8_t)((sum_v + count / 2) / count);
        }
    }
}

static void scale_uv_all(mem_source *dst, const mem_source *src, uint32_t frame, double factor)
{
    uint32_t cy;
    uint32_t cx;

    for (cy = 0u; cy < src->info.height / 2u; ++cy) {
        const uint8_t *srow = src->frames[frame].uv + (size_t)cy * (size_t)src->stride_uv;
        uint8_t *drow = dst->frames[frame].uv + (size_t)cy * (size_t)dst->stride_uv;
        for (cx = 0u; cx < src->info.width / 2u; ++cx) {
            int du = (int)srow[cx * 2u] - 128;
            int dv = (int)srow[cx * 2u + 1u] - 128;
            double ndu = (double)du * factor;
            double ndv = (double)dv * factor;
            int ru = (int)(ndu + (ndu >= 0.0 ? 0.5 : -0.5));
            int rv = (int)(ndv + (ndv >= 0.0 ? 0.5 : -0.5));
            drow[cx * 2u] = clamp_u8(128 + ru);
            drow[cx * 2u + 1u] = clamp_u8(128 + rv);
        }
    }
}

static void scale_uv_guard(mem_source *dst, const mem_source *src, uint32_t frame, double factor)
{
    uint32_t cy;
    uint32_t cx;

    for (cy = G_Y / 2u; cy < (G_Y + G_H) / 2u; ++cy) {
        const uint8_t *srow = src->frames[frame].uv + (size_t)cy * (size_t)src->stride_uv;
        uint8_t *drow = dst->frames[frame].uv + (size_t)cy * (size_t)dst->stride_uv;
        for (cx = G_X / 2u; cx < (G_X + G_W) / 2u; ++cx) {
            int du = (int)srow[cx * 2u] - 128;
            int dv = (int)srow[cx * 2u + 1u] - 128;
            double ndu = (double)du * factor;
            double ndv = (double)dv * factor;
            int ru = (int)(ndu + (ndu >= 0.0 ? 0.5 : -0.5));
            int rv = (int)(ndv + (ndv >= 0.0 ? 0.5 : -0.5));
            drow[cx * 2u] = clamp_u8(128 + ru);
            drow[cx * 2u + 1u] = clamp_u8(128 + rv);
        }
    }
}

static void offset_y_all(mem_source *dst, const mem_source *src, uint32_t frame, int delta)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < src->info.height; ++dy) {
        const uint8_t *srow = src->frames[frame].y + (size_t)dy * (size_t)src->stride_y;
        uint8_t *drow = dst->frames[frame].y + (size_t)dy * (size_t)dst->stride_y;
        for (dx = 0u; dx < src->info.width; ++dx) {
            drow[dx] = clamp_u8((int)srow[dx] + delta);
        }
    }
}

/* Build A/B scene: primary checker luma with false-color offsets du/dv, guard color bars. */
static void build_pair(uint32_t frame, mem_source *a, mem_source *b, int du_a, int dv_a, int du_b, int dv_b)
{
    fill_y_all(a, frame, 120u);
    fill_uv_all(a, frame, 128u, 128u);
    fill_y_all(b, frame, 120u);
    fill_uv_all(b, frame, 128u, 128u);
    paint_checker_y(a, frame, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, frame, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_primary_false_color(a, frame, P_X, P_Y, P_W, P_H, du_a, dv_a);
    paint_primary_false_color(b, frame, P_X, P_Y, P_W, P_H, du_b, dv_b);
    paint_guard_color_detail(a, frame);
    paint_guard_color_detail(b, frame);
}

static void build_standard_pair(uint32_t frame, mem_source *a, mem_source *b)
{
    build_pair(frame, a, b, 20, 15, 0, 0);
}

static isp_eval_status run_eval(mem_source *a, mem_source *b, isp_eval_manifest *m, isp_eval_module_result *res,
                                isp_eval_error *err)
{
    isp_eval_eval_input in;

    memset(&in, 0, sizeof(in));
    in.manifest = m;
    in.arm_a = a != NULL ? &a->base : NULL;
    in.arm_b = b != NULL ? &b->base : NULL;
    isp_eval_error_clear(err);
    return isp_eval_eval_false_color(&in, res, err);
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

static int all_metrics_invalid_with(const isp_eval_module_result *res, const char *reason)
{
    size_t i;

    for (i = 0u; i < res->metric_count; ++i) {
        if (res->metrics[i].valid || strcmp(res->metrics[i].invalid_reason, reason) != 0) {
            return 0;
        }
    }
    return res->metric_count > 0u;
}

static int expect_unverified_reason(const isp_eval_module_result *res, const char *reason)
{
    return res->verdict == ISP_EVAL_VERDICT_UNVERIFIED && strcmp(res->verdict_reason, reason) == 0 &&
           res->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED && all_metrics_invalid_with(res, reason);
}

/*
 * Source-ambiguity refusal keeps every already-measured value/validity and
 * the independently measured side effect. It implies only: unverified,
 * the given reason, and target outcome not claiming improvement.
 */
static int expect_ambiguous_unverified_preserving(const isp_eval_module_result *res)
{
    return res->verdict == ISP_EVAL_VERDICT_UNVERIFIED &&
           strcmp(res->verdict_reason, "scene_not_triggered:ambiguous_primary_chroma") == 0 &&
           res->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE;
}

/* Ambiguous source with no claimed improvement keeps the original A=A / no-change / worse verdict. */
static int expect_ambiguous_non_improved(const isp_eval_module_result *res, isp_eval_verdict verdict)
{
    return res->verdict == verdict && res->verdict_reason[0] != '\0' &&
           !(res->verdict == ISP_EVAL_VERDICT_IMPROVED) &&
           strcmp(res->verdict_reason, "scene_not_triggered:ambiguous_primary_chroma") != 0;
}

static int expect_no_change_preserving(const isp_eval_module_result *res)
{
    return res->verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE &&
           strcmp(res->verdict_reason, "target_no_significant_change") == 0 && res->metric_count == 9u &&
           find_metric(res, "primary_false_color") != NULL && find_metric(res, "primary_false_color")->valid;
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
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *edge;
    const isp_eval_metric_result *frac;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;
    const isp_eval_metric_result *luma_detail;
    isp_eval_module mod = ISP_EVAL_MODULE_UNKNOWN;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(m.roi_count == 2u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_FALSE_COLOR);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_FALSE_COLOR), "false_color") == 0);
    CHECK(isp_eval_module_from_name("false_color", &mod) && mod == ISP_EVAL_MODULE_FALSE_COLOR);
    CHECK(res.metric_count == 9u);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(reason_starts_with(res.side_effect_note, "color_detail_present:"));
    CHECK(metric_meta_ok(&res, "primary_false_color", ISP_EVAL_METRIC_ROLE_TARGET,
                         ISP_EVAL_DIR_LOWER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "primary_luma_edge_strength", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code"));
    CHECK(metric_meta_ok(&res, "primary_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code"));
    CHECK(metric_meta_ok(&res, "primary_edge_sample_fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "fraction"));
    CHECK(metric_meta_ok(&res, "guard_color_detail", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation_floor", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "C code"));
    CHECK(metric_meta_ok(&res, "guard_luma_detail", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code"));
    CHECK(metric_meta_ok(&res, "guard_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code"));
    fc = find_metric(&res, "primary_false_color");
    edge = find_metric(&res, "primary_luma_edge_strength");
    frac = find_metric(&res, "primary_edge_sample_fraction");
    detail = find_metric(&res, "guard_color_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    luma_detail = find_metric(&res, "guard_luma_detail");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 25.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(edge != NULL && edge->valid);
    CHECK_NEAR(edge->a_value, 160.0, 1e-9);
    CHECK_NEAR(edge->b_value, 160.0, 1e-9);
    CHECK(frac != NULL && frac->valid);
    CHECK_NEAR(frac->a_value, 1.0, 1e-12);
    CHECK(detail != NULL && detail->valid && detail->a_value > 10.0);
    CHECK_NEAR(detail->a_value, detail->b_value, 1e-12);
    CHECK(sat != NULL && sat->valid && sat->a_value > 30.0);
    CHECK_NEAR(sat->a_value, sat->b_value, 1e-12);
    CHECK(luma_detail != NULL && luma_detail->valid);
    CHECK_NEAR(luma_detail->a_value, 50.0, 1e-9);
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
    build_standard_pair(0u, a, b);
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
    const isp_eval_metric_result *fc;

    CHECK(a != NULL && b != NULL);
    build_pair(0u, a, b, 10, 0, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 10.0, 1e-9);
    CHECK_NEAR(fc->b_value, 25.0, 1e-9);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_improved_with_cost(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;
    const isp_eval_metric_result *luma_detail;

    /* Cost 1: whole-frame desaturation (guard loses saturation and chroma detail). */
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    scale_uv_all(b, a, 0u, 0.70);
    fill_uv_rect(b, 0u, P_X / 2u, P_Y / 2u, P_W / 2u, P_H / 2u, 128u, 128u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    fc = find_metric(&res, "primary_false_color");
    detail = find_metric(&res, "guard_color_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(fc != NULL && fc->valid && fc->b_value < fc->a_value);
    CHECK(detail != NULL && detail->valid && detail->b_value < 0.88 * detail->a_value);
    CHECK(sat != NULL && sat->valid && sat->b_value < 0.88 * sat->a_value);
    mem_free(a);
    mem_free(b);

    /* Cost 2: guard luma detail blurred while primary false color is removed. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    fill_uv_rect(b, 0u, P_X / 2u, P_Y / 2u, P_W / 2u, P_H / 2u, 128u, 128u);
    blur_y_rect(b, a, 0u, G_X, G_Y, G_W, G_H);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_luma_detail_loss=") != NULL);
    luma_detail = find_metric(&res, "guard_luma_detail");
    CHECK(luma_detail != NULL && luma_detail->valid && luma_detail->b_value < 0.88 * luma_detail->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_darkening_anti_misjudgment(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *primary_mean;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    fill_uv_rect(b, 0u, P_X / 2u, P_Y / 2u, P_W / 2u, P_H / 2u, 128u, 128u);
    offset_y_all(b, b, 0u, -25);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:luma_level_shift") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "luma_level_shift=") != NULL);
    fc = find_metric(&res, "primary_false_color");
    primary_mean = find_metric(&res, "primary_mean_luma");
    CHECK(fc != NULL && fc->valid && fc->b_value < fc->a_value);
    CHECK(primary_mean != NULL && primary_mean->valid);
    CHECK_NEAR(primary_mean->a_value - primary_mean->b_value, 25.0, 1e-9);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_blur_anti_fake_improvement(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *edge;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    blur_y_rect(b, a, 0u, 0u, 0u, STD_W, STD_H);
    blur_uv_all(b, a, 0u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict != ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    fc = find_metric(&res, "primary_false_color");
    edge = find_metric(&res, "primary_luma_edge_strength");
    detail = find_metric(&res, "guard_color_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(fc != NULL && fc->valid && fc->b_value < fc->a_value);
    CHECK(edge != NULL && edge->valid && edge->b_value < 0.90 * edge->a_value);
    CHECK(detail != NULL && detail->valid && detail->b_value < 0.88 * detail->a_value);
    CHECK(sat != NULL && sat->valid);
    CHECK(strstr(res.side_effect_note, "primary_luma_edge_loss=") != NULL);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_desaturation_without_target_change(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    scale_uv_guard(b, a, 0u, 0.70);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, fc->b_value, 1e-12);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_luma_edge_correspondence(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module_result res_left;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *frac;
    const isp_eval_metric_result *edge;

    /*
     * Single vertical luma edge at x=15/16 inside a 32x32 primary ROI. Only
     * chroma cells around the edge (raw cells cx7,8 plus one-chroma-sample
     * support = cx6..9, 64 of 256 cells) belong to the A-fixed edge mask.
     */
    CHECK(a != NULL && b != NULL);
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    paint_primary_false_color(b, 0u, P_X, P_Y, P_W, P_H, 20, 15);

    /* Removing false color only from far-flat cells (cx0..5, cx10..15) must not lower the target. */
    fill_uv_rect(b, 0u, 0u, 0u, 6u, 16u, 128u, 128u);
    fill_uv_rect(b, 0u, 10u, 0u, 6u, 16u, 128u, 128u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res_left, &err) == ISP_EVAL_OK);
    fc = find_metric(&res_left, "primary_false_color");
    frac = find_metric(&res_left, "primary_edge_sample_fraction");
    edge = find_metric(&res_left, "primary_luma_edge_strength");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 25.0, 1e-9);
    CHECK_NEAR(fc->b_value, 25.0, 1e-9);
    CHECK(frac != NULL && frac->valid);
    CHECK_NEAR(frac->a_value, 0.25, 1e-12);
    CHECK(edge != NULL && edge->valid && edge->a_value > 0.0);
    CHECK_NEAR(edge->a_value, edge->b_value, 1e-12);
    CHECK(res_left.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res_left.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Removing false color on the edge-associated cells lowers the target. */
    copy_all(b, a, 0u);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 25.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_edge_positions_orientations_and_phases(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *frac;
    const isp_eval_metric_result *edge;
    int pattern;

    CHECK(a != NULL && b != NULL);
    for (pattern = 0; pattern < 5; ++pattern) {
        fill_base_scene(a, b, 0u);
        switch (pattern) {
        case 0:
            /* 2x2 mesh aligned with the 2x2 chroma grid (synthetic sample phase). */
            paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            break;
        case 1:
            /* 2x2 mesh shifted 1 luma pixel relative to the chroma grid phase. */
            paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 1u, 0u, 40u, 192u);
            paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 1u, 0u, 40u, 192u);
            break;
        case 2:
            /* Horizontal bright/dark edges. */
            paint_horizontal_stripes_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 192u);
            paint_horizontal_stripes_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 192u);
            break;
        case 3:
            /* Vertical bright/dark edges. */
            paint_vertical_stripes_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 192u);
            paint_vertical_stripes_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 192u);
            break;
        default:
            /* Diagonal bright/dark boundary. */
            paint_diagonal_step_y(a, 0u, P_X, P_Y, P_W, P_H, 32u, 40u, 192u);
            paint_diagonal_step_y(b, 0u, P_X, P_Y, P_W, P_H, 32u, 40u, 192u);
            break;
        }
        paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
        manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
        add_standard_rois(&m);
        CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
        fc = find_metric(&res, "primary_false_color");
        frac = find_metric(&res, "primary_edge_sample_fraction");
        edge = find_metric(&res, "primary_luma_edge_strength");
        CHECK(fc != NULL && fc->valid);
        CHECK(fc->a_value > 1.0);
        CHECK_NEAR(fc->b_value, 0.0, 1e-9);
        CHECK(frac != NULL && frac->valid && frac->a_value > 0.0);
        CHECK(edge != NULL && edge->valid && edge->a_value > 20.0);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        if (pattern == 0 || pattern == 1) {
            /* Every chroma cell touches a 2x2 mesh boundary in both phases. */
            CHECK_NEAR(frac->a_value, 1.0, 1e-12);
            CHECK_NEAR(fc->a_value, 25.0, 1e-9);
        }
    }
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_chroma_intensity_and_phase(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;

    CHECK(a != NULL && b != NULL);
    /* Weak false color (sqrt(8) C code) on aligned 2x2 mesh still valid and improved. */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 2, 2);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 2.8284271247461903, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Strong false color intensity. */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 40, 30);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 50.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* Chroma false color present on bright-mesh phase only (alternating luma phase). */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_false_color_parity(a, 0u, P_X, P_Y, P_W, P_H, 13, 13, 1u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 13.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* Opposite chroma phase gives the same magnitude; guard stays clean. */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_false_color_parity(a, 0u, P_X, P_Y, P_W, P_H, 13, 13, 0u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 13.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_edges_and_subthreshold_edges(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *frac;

    CHECK(a != NULL && b != NULL);
    /* Flat luma primary (no edge) with false color: must stay UNVERIFIED. */
    fill_base_scene(a, b, 0u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    CHECK(all_metrics_invalid_with(&res, "scene_not_triggered:insufficient_neutral_edges"));

    /* Flat luma at odd ROI origin also has no edge evidence. */
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 1u, 1u, 30u, 30u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    paint_primary_false_color(a, 0u, 1u, 1u, 30u, 30u, 20, 15);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);

    /* Luma contrast 20 Y code is below the unchanged 24 Y code edge threshold. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 100u, 120u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 100u, 120u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    CHECK(all_metrics_invalid_with(&res, "scene_not_triggered:insufficient_neutral_edges"));

    /* Luma contrast exactly 24 Y code meets the threshold and is measurable. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 100u, 124u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 100u, 124u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    frac = find_metric(&res, "primary_edge_sample_fraction");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 25.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(frac != NULL && frac->valid && frac->a_value > 0.0);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_primary_luma_blur_counterexample(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *edge;

    CHECK(a != NULL && b != NULL);
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    copy_all(b, a, 0u);
    /* Damage primary luma edges only; false color itself is untouched. */
    blur_y_rect(b, a, 0u, P_X, P_Y, P_W, P_H);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    edge = find_metric(&res, "primary_luma_edge_strength");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, fc->b_value, 1e-12);
    CHECK(edge != NULL && edge->valid && edge->b_value < 0.90 * edge->a_value);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_luma_edge_loss=") != NULL);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_sample_geometry_roi_positions(void)
{
    mem_source *a = mem_create_nv12(96u, 64u, 1u, 1u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    mem_source *b = mem_create_nv12(96u, 64u, 1u, 1u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *frac;
    const isp_eval_metric_result *edge;

    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 128u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_y_all(b, 0u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    /* Exact v0.3 synthetic sample ROIs: neutral_edges (8,8,48,48), color_detail (64,8,24,48). */
    paint_mesh_2x2_y(a, 0u, 8u, 8u, 48u, 48u, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, 8u, 8u, 48u, 48u, 0u, 0u, 40u, 192u);
    paint_primary_false_color(a, 0u, 8u, 8u, 48u, 48u, 16, 16);
    paint_color_detail_rect(a, 0u, 64u, 8u, 24u, 48u);
    paint_color_detail_rect(b, 0u, 64u, 8u, 24u, 48u);
    manifest_setup(&m, 96u, 64u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_LIMITED);
    CHECK(add_roi(&m, "neutral_edges", 8u, 8u, 48u, 48u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", 64u, 8u, 24u, 48u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    frac = find_metric(&res, "primary_edge_sample_fraction");
    edge = find_metric(&res, "primary_luma_edge_strength");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, sqrt(512.0), 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(frac != NULL && frac->valid);
    CHECK_NEAR(frac->a_value, 1.0, 1e-12);
    CHECK(edge != NULL && edge->valid && edge->a_value > 50.0);
    CHECK_NEAR(edge->a_value, edge->b_value, 1e-12);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_odd_even_edge_phases(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *frac;
    int phase;

    CHECK(a != NULL && b != NULL);
    for (phase = 0; phase < 4; ++phase) {
        double expected_frac = (phase == 0 || phase == 2) ? 0.25 : (48.0 / 256.0);
        fill_base_scene(a, b, 0u);
        if (phase == 0) {
            paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
            paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
        } else if (phase == 1) {
            paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 15u, 40u, 200u);
            paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 15u, 40u, 200u);
        } else if (phase == 2) {
            paint_horizontal_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
            paint_horizontal_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
        } else {
            paint_horizontal_step_y(a, 0u, P_X, P_Y, P_W, P_H, 15u, 40u, 200u);
            paint_horizontal_step_y(b, 0u, P_X, P_Y, P_W, P_H, 15u, 40u, 200u);
        }
        paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
        manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
        add_standard_rois(&m);
        CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
        fc = find_metric(&res, "primary_false_color");
        frac = find_metric(&res, "primary_edge_sample_fraction");
        CHECK(fc != NULL && fc->valid);
        CHECK_NEAR(fc->a_value, 25.0, 1e-9);
        CHECK_NEAR(fc->b_value, 0.0, 1e-9);
        CHECK(frac != NULL && frac->valid);
        CHECK_NEAR(frac->a_value, expected_frac, 1e-12);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    }
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_frame_edge_roi_memory_safety(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x11u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x22u);
    mem_source *ap = mem_create_nv12(STD_W, STD_H, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, 0xFFu);
    mem_source *bp = mem_create_nv12(STD_W, STD_H, 1u, 1u, 76u, 70u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *a2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *ap2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bp2 = mem_create_nv12(STD_W, STD_H, 1u, 1u, 76u, 70u, ISP_EVAL_RANGE_FULL, 0xFFu);
    isp_eval_manifest m;
    isp_eval_module_result res_compact;
    isp_eval_module_result res_padded;
    isp_eval_module_result res_flat_compact;
    isp_eval_module_result res_flat_padded;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL && ap != NULL && bp != NULL);
    CHECK(a2 != NULL && b2 != NULL && ap2 != NULL && bp2 != NULL);

    /* Flat primary touching right/bottom frame edges: high-contrast padding must NOT create edge evidence. */
    fill_y_all(a, 0u, 120u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_y_all(b, 0u, 120u);
    fill_uv_all(b, 0u, 128u, 128u);
    fill_y_all(ap, 0u, 120u);
    fill_uv_all(ap, 0u, 128u, 128u);
    fill_y_all(bp, 0u, 120u);
    fill_uv_all(bp, 0u, 128u, 128u);
    paint_color_detail_rect(a, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(b, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(ap, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(bp, 0u, 0u, 0u, 24u, 48u);
    fill_y_rect(a, 0u, 32u, 16u, 32u, 32u, 120u);
    fill_y_rect(b, 0u, 32u, 16u, 32u, 32u, 120u);
    fill_y_rect(ap, 0u, 32u, 16u, 32u, 32u, 120u);
    fill_y_rect(bp, 0u, 32u, 16u, 32u, 32u, 120u);
    paint_primary_false_color(a, 0u, 32u, 16u, 32u, 32u, 20, 15);
    paint_primary_false_color(ap, 0u, 32u, 16u, 32u, 32u, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 32u, 16u, 32u, 32u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", 0u, 0u, 24u, 48u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res_flat_compact, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap, bp, &m, &res_flat_padded, &err) == ISP_EVAL_OK);
    CHECK(res_flat_compact.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(res_flat_padded.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res_flat_compact.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    CHECK(strcmp(res_flat_padded.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    CHECK(all_metrics_invalid_with(&res_flat_compact, "scene_not_triggered:insufficient_neutral_edges"));
    CHECK(all_metrics_invalid_with(&res_flat_padded, "scene_not_triggered:insufficient_neutral_edges"));

    /* 2x2 mesh in primary touching right/bottom frame edges: compact vs padded metrics identical. */
    fill_y_all(a2, 0u, 120u);
    fill_uv_all(a2, 0u, 128u, 128u);
    fill_y_all(b2, 0u, 120u);
    fill_uv_all(b2, 0u, 128u, 128u);
    fill_y_all(ap2, 0u, 120u);
    fill_uv_all(ap2, 0u, 128u, 128u);
    fill_y_all(bp2, 0u, 120u);
    fill_uv_all(bp2, 0u, 128u, 128u);
    paint_color_detail_rect(a2, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(b2, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(ap2, 0u, 0u, 0u, 24u, 48u);
    paint_color_detail_rect(bp2, 0u, 0u, 0u, 24u, 48u);
    paint_mesh_2x2_y(a2, 0u, 32u, 16u, 32u, 32u, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b2, 0u, 32u, 16u, 32u, 32u, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(ap2, 0u, 32u, 16u, 32u, 32u, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(bp2, 0u, 32u, 16u, 32u, 32u, 0u, 0u, 40u, 192u);
    paint_primary_false_color(a2, 0u, 32u, 16u, 32u, 32u, 20, 15);
    paint_primary_false_color(ap2, 0u, 32u, 16u, 32u, 32u, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 32u, 16u, 32u, 32u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", 0u, 0u, 24u, 48u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a2, b2, &m, &res_compact, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap2, bp2, &m, &res_padded, &err) == ISP_EVAL_OK);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_compact.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res_padded.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res_compact.metric_count == res_padded.metric_count);
    for (i = 0u; i < res_compact.metric_count; ++i) {
        const isp_eval_metric_result *mc = &res_compact.metrics[i];
        const isp_eval_metric_result *mp = &res_padded.metrics[i];
        CHECK(strcmp(mc->id, mp->id) == 0);
        CHECK(mc->valid == mp->valid);
        if (mc->valid) {
            CHECK_NEAR(mc->a_value, mp->a_value, 1e-12);
            CHECK_NEAR(mc->b_value, mp->b_value, 1e-12);
        }
    }
    mem_free(a);
    mem_free(b);
    mem_free(ap);
    mem_free(bp);
    mem_free(a2);
    mem_free(b2);
    mem_free(ap2);
    mem_free(bp2);
    return 0;
}

static int test_evidence_insufficient(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;

    /* Missing guard. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
    fc = find_metric(&res, "primary_false_color");
    detail = find_metric(&res, "guard_color_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(fc != NULL && fc->valid && fc->b_value < fc->a_value);
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "missing_roi:guard") == 0);
    CHECK(sat != NULL && !sat->valid && strcmp(sat->invalid_reason, "missing_roi:guard") == 0);
    mem_free(a);
    mem_free(b);

    /* Guard present but grayscale (no deterministic color detail). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    fill_uv_rect(a, 0u, G_X / 2u, G_Y / 2u, G_W / 2u, G_H / 2u, 128u, 128u);
    fill_uv_rect(b, 0u, G_X / 2u, G_Y / 2u, G_W / 2u, G_H / 2u, 128u, 128u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    detail = find_metric(&res, "guard_color_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "no_color_detail_evidence") == 0);
    CHECK(sat != NULL && sat->valid && sat->a_value < 0.01);
    mem_free(a);
    mem_free(b);

    /* Primary has no luma edges (flat luma, colorful false color): scene not triggered. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    fill_y_rect(a, 0u, P_X, P_Y, P_W, P_H, 120u);
    fill_y_rect(b, 0u, P_X, P_Y, P_W, P_H, 120u);
    paint_primary_false_color(a, 0u, P_X, P_Y, P_W, P_H, 20, 15);
    paint_primary_false_color(b, 0u, P_X, P_Y, P_W, P_H, 0, 0);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    CHECK(all_metrics_invalid_with(&res, "scene_not_triggered:insufficient_neutral_edges"));
    mem_free(a);
    mem_free(b);

    /* Primary has edges but no false color in A (UV neutral): scene not triggered. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_pair(0u, a, b, 0, 0, 20, 15);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:no_false_color_evidence") == 0);
    CHECK(all_metrics_invalid_with(&res, "scene_not_triggered:no_false_color_evidence"));
    mem_free(a);
    mem_free(b);

    /* 1x1 guard has no color detail samples: unmeasured, not clean. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", 63u, 47u, 1u, 1u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    detail = find_metric(&res, "guard_color_detail");
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "no_color_detail_evidence") == 0);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_abnormal_boundaries(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_eval_input in;
    const isp_eval_metric_result *fc;

    /* Primary too small (3x3 luma). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 0u, 0u, 3u, 3u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_too_small:roi=neutral_edges"));
    CHECK(all_metrics_invalid_with(&res, res.verdict_reason));
    mem_free(a);
    mem_free(b);

    /* 4x4 odd origin gives only 1 full 2x2 cell (< 4 edge samples). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 1u, 1u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:insufficient_neutral_edges") == 0);
    mem_free(a);
    mem_free(b);

    /* Odd ROI origin/size with enough cells: normal path. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 120u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_y_all(b, 0u, 120u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_checker_y(a, 0u, 1u, 1u, 30u, 30u, 40u, 200u);
    paint_checker_y(b, 0u, 1u, 1u, 30u, 30u, 40u, 200u);
    paint_primary_false_color(a, 0u, 1u, 1u, 30u, 30u, 20, 15);
    paint_primary_false_color(b, 0u, 1u, 1u, 30u, 30u, 0, 0);
    paint_guard_color_detail(a, 0u);
    paint_guard_color_detail(b, 0u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 1u, 1u, 30u, 30u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid && fc->a_value > 1.0 && fc->b_value < fc->a_value);
    mem_free(a);
    mem_free(b);

    /* ROI out of bounds. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", 60u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "invalid_roi:"));
    mem_free(a);
    mem_free(b);

    /* Multi-frame rejected. */
    a = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    build_standard_pair(1u, a, b);
    manifest_setup(&m, STD_W, STD_H, 2u, 0u, 2u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "unsupported_frame_count:expected_1:got=2") == 0);
    CHECK(all_metrics_invalid_with(&res, res.verdict_reason));
    mem_free(a);
    mem_free(b);

    /* switch_confirmed = false. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    m.switch_confirmed = false;
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "switch_not_confirmed") == 0);
    CHECK(all_metrics_invalid_with(&res, res.verdict_reason));
    mem_free(a);
    mem_free(b);

    /* Truncated source. */
    a = mem_create_nv12(STD_W, STD_H, 0u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, b, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "source_eof_before_expected_frame") != NULL);
    mem_free(a);
    mem_free(b);

    /* Non-NV12 rejected. */
    a = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    b = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    CHECK(a != NULL && b != NULL);
    manifest_setup(&m, 8u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "unsupported_format:expected_nv12:got="));
    mem_free(a);
    mem_free(b);

    /* Missing arm_a. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(NULL, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "missing_source:arm_a") == 0);
    mem_free(a);
    mem_free(b);

    /* Frame-view mismatch and invalid view stride. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    mem_set_view(a, 62u, STD_H, STD_W, STD_W, ISP_EVAL_PIX_NV12);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "frame_view_mismatch:"));
    mem_reset_view(a);
    mem_set_view(a, 0u, 0u, 63u, 0u, ISP_EVAL_PIX_UNKNOWN);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "invalid_frame_view") != NULL);
    mem_reset_view(a);
    mem_free(a);
    mem_free(b);

    /* API misuse. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_false_color(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_false_color(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    return 0;
}

static int test_padded_stride_and_warmup(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x11u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0x22u);
    mem_source *ap = mem_create_nv12(STD_W, STD_H, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bp = mem_create_nv12(STD_W, STD_H, 1u, 1u, 76u, 70u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *mix_b = mem_create_nv12(STD_W, STD_H, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, 0xFFu);
    mem_source *aw = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bw = mem_create_nv12(STD_W, STD_H, 2u, 2u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *aw1 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bw1 = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res_a;
    isp_eval_module_result res_b;
    isp_eval_module_result res_c;
    isp_eval_module_result res_w;
    isp_eval_module_result res_single;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL && ap != NULL && bp != NULL && mix_b != NULL);
    CHECK(aw != NULL && bw != NULL && aw1 != NULL && bw1 != NULL);
    build_standard_pair(0u, a, b);
    build_standard_pair(0u, ap, bp);
    build_standard_pair(0u, ap, mix_b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res_a, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap, bp, &m, &res_b, &err) == ISP_EVAL_OK);
    CHECK(run_eval(ap, mix_b, &m, &res_c, &err) == ISP_EVAL_OK);
    CHECK(res_a.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_b.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_c.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_a.metric_count == res_b.metric_count && res_a.metric_count == res_c.metric_count);
    for (i = 0u; i < res_a.metric_count; ++i) {
        const isp_eval_metric_result *ma = &res_a.metrics[i];
        const isp_eval_metric_result *mb = &res_b.metrics[i];
        const isp_eval_metric_result *mc = &res_c.metrics[i];
        CHECK(strcmp(ma->id, mb->id) == 0 && strcmp(ma->id, mc->id) == 0);
        CHECK(ma->valid == mb->valid && ma->valid == mc->valid);
        if (ma->valid) {
            CHECK_NEAR(ma->a_value, mb->a_value, 1e-12);
            CHECK_NEAR(ma->b_value, mb->b_value, 1e-12);
            CHECK_NEAR(ma->a_value, mc->a_value, 1e-12);
            CHECK_NEAR(ma->b_value, mc->b_value, 1e-12);
        }
    }

    /* Warmup frame is garbage; only scoring frame is analyzed. */
    fill_y_all(aw, 0u, 255u);
    fill_uv_all(aw, 0u, 64u, 192u);
    fill_y_all(bw, 0u, 0u);
    fill_uv_all(bw, 0u, 192u, 64u);
    build_standard_pair(1u, aw, bw);
    build_standard_pair(0u, aw1, bw1);
    manifest_setup(&m, STD_W, STD_H, 2u, 1u, 1u, 1u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(aw, bw, &m, &res_w, &err) == ISP_EVAL_OK);
    CHECK(res_w.verdict == ISP_EVAL_VERDICT_IMPROVED);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(aw1, bw1, &m, &res_single, &err) == ISP_EVAL_OK);
    CHECK(res_single.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_w.metric_count == res_single.metric_count);
    for (i = 0u; i < res_w.metric_count; ++i) {
        CHECK(strcmp(res_w.metrics[i].id, res_single.metrics[i].id) == 0);
        CHECK(res_w.metrics[i].valid == res_single.metrics[i].valid);
        if (res_w.metrics[i].valid) {
            CHECK_NEAR(res_w.metrics[i].a_value, res_single.metrics[i].a_value, 1e-12);
            CHECK_NEAR(res_w.metrics[i].b_value, res_single.metrics[i].b_value, 1e-12);
        }
    }
    mem_free(a);
    mem_free(b);
    mem_free(ap);
    mem_free(bp);
    mem_free(mix_b);
    mem_free(aw);
    mem_free(bw);
    mem_free(aw1);
    mem_free(bw1);
    return 0;
}

/*
 * New controlled counterexamples for A-side false-color evidence:
 * neutral gray baseline, low-saturation true color, narrow edge-local false
 * color, colored texture, weak/strong chroma noise and phase variants.
 */

static int test_neutral_gray_baseline(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;

    CHECK(a != NULL && b != NULL);
    fill_base_scene(a, b, 0u);
    paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_unverified_reason(&res, "scene_not_triggered:no_false_color_evidence"));
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_low_saturation_true_color_and_phases(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cw;
    uint32_t ch;
    uint32_t dy;
    uint32_t dx;

    CHECK(a != NULL && b != NULL);
    roi_complete_cell_range(P_X, P_Y, P_W, P_H, &cx0, &cy0, &cw, &ch);

    /* Warm low-saturation true-color cast across a neutral black/white checker. */
    fill_base_scene(a, b, 0u);
    paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 130u, 131u);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 130u, 131u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_non_improved(&res, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE));
    CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(find_metric(&res, "primary_false_color") != NULL && find_metric(&res, "primary_false_color")->valid);

    /* Local desaturation of the same real weak cast must not become an improvement. */
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    {
        const isp_eval_metric_result *fc = find_metric(&res, "primary_false_color");
        CHECK(fc != NULL && fc->valid);
        CHECK_NEAR(fc->a_value, sqrt(13.0), 1e-9);
        CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    }
    CHECK(!(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED));

    /* Opposite chroma sign/phase and mixed phase are equally rejected. */
    fill_base_scene(a, b, 0u);
    paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 126u, 125u);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 126u, 125u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    fill_base_scene(a, b, 0u);
    paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 131u, 126u);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 131u, 126u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Smooth low-saturation gradient (spatially coherent cast) is rejected. */
    fill_base_scene(a, b, 0u);
    paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = b->frames[0].uv + (size_t)(cy0 + dy) * (size_t)b->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            int du = 2 + (int)(dx / 8u);
            int dv = 1 + (int)(dy / 8u);
            row[dx * 2u] = clamp_u8(128 + du);
            row[dx * 2u + 1u] = clamp_u8(128 + dv);
        }
    }
    copy_all(a, b, 0u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));

    /* Uniform real cast across a partial-edge ROI (non-edge baseline also colored). */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 130u, 131u);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 130u, 131u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_narrow_false_color_and_phases(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    const isp_eval_metric_result *edge;
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cw;
    uint32_t ch;

    CHECK(a != NULL && b != NULL);
    roi_complete_cell_range(P_X, P_Y, P_W, P_H, &cx0, &cy0, &cw, &ch);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    /* Vertical luma step: edge-associated mask is cx6..9 x cy0..15. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_uv_cell_checker(a, 0u, 6u, 0u, 4u, 16u, 12, 9);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    edge = find_metric(&res, "primary_luma_edge_strength");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 15.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(edge != NULL && edge->valid && edge->a_value > 20.0);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Flipped alternating sign phase remains valid narrow false color. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_uv_cell_checker(a, 0u, 6u, 0u, 4u, 16u, -12, -9);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 15.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Same-sign narrow edge fringe (edge-local anomaly) is valid too. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    fill_uv_rect(a, 0u, 6u, 0u, 4u, 16u, 140u, 137u);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 15.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* One-sided narrow fringe (only cx6..7) still has edge-local evidence. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    fill_uv_rect(a, 0u, 6u, 0u, 2u, 16u, 140u, 137u);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, sqrt(0.5 * 225.0), 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Horizontal edge orientation and weak amplitude narrow fringe. */
    fill_base_scene(a, b, 0u);
    paint_horizontal_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_horizontal_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    fill_uv_rect(a, 0u, 0u, 6u, 16u, 4u, 140u, 137u);
    fill_uv_rect(b, 0u, 0u, 6u, 16u, 4u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 15.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_uv_cell_checker(a, 0u, 6u, 0u, 4u, 16u, 2, 2);
    fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, sqrt(8.0), 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Single-phase (checker parity) narrow false color in both phases. */
    {
        uint32_t parity;
        for (parity = 0u; parity < 2u; ++parity) {
            fill_base_scene(a, b, 0u);
            paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
            paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
            paint_uv_cell_parity(a, 0u, 6u, 0u, 4u, 16u, 13, 13, parity);
            fill_uv_rect(b, 0u, 6u, 0u, 4u, 16u, 128u, 128u);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            fc = find_metric(&res, "primary_false_color");
            CHECK(fc != NULL && fc->valid);
            CHECK_NEAR(fc->a_value, 13.0, 1e-9);
            CHECK_NEAR(fc->b_value, 0.0, 1e-9);
            CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
    }

    /* Odd ROI origin and 1-pixel edge phase: narrow alternating fringe. */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, 1u, 1u, 30u, 30u, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, 1u, 1u, 30u, 30u, 16u, 40u, 200u);
    {
        uint32_t rx = 1u;
        uint32_t ry = 1u;
        uint32_t rw = 30u;
        uint32_t rh = 30u;
        uint32_t ocx;
        uint32_t ocy;
        uint32_t ocw;
        uint32_t och;
        uint32_t y;
        uint32_t x;
        roi_complete_cell_range(rx, ry, rw, rh, &ocx, &ocy, &ocw, &och);
        for (y = ocy; y < ocy + och; ++y) {
            for (x = ocx + 5u; x <= ocx + 8u; ++x) {
                int sign = (((x + y) & 1u) != 0u) ? 1 : -1;
                size_t j = (size_t)y * (size_t)a->stride_uv + (size_t)x * 2u;
                a->frames[0].uv[j] = clamp_u8(128 + sign * 12);
                a->frames[0].uv[j + 1u] = clamp_u8(128 + sign * 9);
                b->frames[0].uv[j] = 128u;
                b->frames[0].uv[j + 1u] = 128u;
            }
        }
    }
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "neutral_edges", 1u, 1u, 30u, 30u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    fc = find_metric(&res, "primary_false_color");
    CHECK(fc != NULL && fc->valid);
    CHECK_NEAR(fc->a_value, 15.0, 1e-9);
    CHECK_NEAR(fc->b_value, 0.0, 1e-9);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_colored_texture_and_noise_rejected(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cw;
    uint32_t ch;

    CHECK(a != NULL && b != NULL);
    roi_complete_cell_range(P_X, P_Y, P_W, P_H, &cx0, &cy0, &cw, &ch);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    /* Smooth low-saturation colored texture on a 2x2 luma mesh. */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_colored_texture_blocks(a, 0u, cx0, cy0, cw, ch);
    paint_colored_texture_blocks(b, 0u, cx0, cy0, cw, ch);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* High-frequency colored texture (not edge-local, parity-balanced). */
    fill_base_scene(a, b, 0u);
    paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
    paint_colored_texture_random(a, 0u, cx0, cy0, cw, ch);
    paint_colored_texture_random(b, 0u, cx0, cy0, cw, ch);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Weak and strong unlocalized chroma noise on neutral mesh edges. */
    {
        const int amps[2] = {5, 15};
        const uint32_t seeds[2] = {0x5EED1234u, 0x12345678u};
        int k;
        for (k = 0; k < 2; ++k) {
            fill_base_scene(a, b, 0u);
            paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            paint_chroma_noise(a, 0u, cx0, cy0, cw, ch, amps[k], seeds[k]);
            paint_chroma_noise(b, 0u, cx0, cy0, cw, ch, amps[k], seeds[k]);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            CHECK(expect_no_change_preserving(&res));
            CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
            fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            CHECK(expect_ambiguous_unverified_preserving(&res));
            CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
    }

    /* Uniform chroma noise over a partial-edge ROI (edge and non-edge noise equal). */
    fill_base_scene(a, b, 0u);
    paint_vertical_step_y(a, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_vertical_step_y(b, 0u, P_X, P_Y, P_W, P_H, 16u, 40u, 200u);
    paint_chroma_noise(a, 0u, cx0, cy0, cw, ch, 15, 0x0BADF00Du);
    paint_chroma_noise(b, 0u, cx0, cy0, cw, ch, 15, 0x0BADF00Du);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_no_change_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(expect_ambiguous_unverified_preserving(&res));
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_phase_counterexamples(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cw;
    uint32_t ch;
    uint32_t parity;

    CHECK(a != NULL && b != NULL);
    roi_complete_cell_range(P_X, P_Y, P_W, P_H, &cx0, &cy0, &cw, &ch);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);

    /* Weak alternating false color on a 2x2 mesh: both sign phases accepted. */
    {
        const int signs[2] = {1, -1};
        int k;
        for (k = 0; k < 2; ++k) {
            fill_base_scene(a, b, 0u);
            paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
            paint_uv_cell_checker(a, 0u, cx0, cy0, cw, ch, signs[k] * 2, signs[k] * 2);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            fc = find_metric(&res, "primary_false_color");
            CHECK(fc != NULL && fc->valid);
            CHECK_NEAR(fc->a_value, sqrt(8.0), 1e-9);
            CHECK_NEAR(fc->b_value, 0.0, 1e-9);
            CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
    }

    /* Single-phase false color on the 2x2 mesh: both parity phases accepted. */
    for (parity = 0u; parity < 2u; ++parity) {
        fill_base_scene(a, b, 0u);
        paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
        paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
        paint_uv_cell_parity(a, 0u, cx0, cy0, cw, ch, 13, 13, parity);
        CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
        fc = find_metric(&res, "primary_false_color");
        CHECK(fc != NULL && fc->valid);
        CHECK_NEAR(fc->a_value, 13.0, 1e-9);
        CHECK_NEAR(fc->b_value, 0.0, 1e-9);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    }

    /* Low-saturation true-color cast: sign and phase flips all rejected. */
    {
        const int du[3] = {3, -3, 3};
        const int dv[3] = {2, -2, -2};
        int k;
        for (k = 0; k < 3; ++k) {
            fill_base_scene(a, b, 0u);
            paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
            paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
            fill_uv_rect(a, 0u, cx0, cy0, cw, ch, (uint8_t)(128 + du[k]), (uint8_t)(128 + dv[k]));
            fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            CHECK(expect_ambiguous_unverified_preserving(&res));
            CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
    }
    mem_free(a);
    mem_free(b);
    return 0;
}

static void cross_manifest_setup(isp_eval_manifest *m, bool with_guard)
{
    manifest_setup(m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    (void)add_roi(m, "neutral_edges", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY);
    if (with_guard) {
        (void)add_roi(m, "color_detail", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD);
    }
}

static void add_chroma_noise_rect(mem_source *s, uint32_t frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                  uint32_t ch, int amp, uint32_t seed)
{
    uint32_t state = seed;
    uint32_t span = (uint32_t)(2 * amp + 1);
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < ch; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)(cy0 + dy) * (size_t)s->stride_uv + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            state = state * 1664525u + 1013904223u;
            row[dx * 2u] = clamp_u8((int)row[dx * 2u] + (int)((state >> 16) % span) - amp);
            state = state * 1664525u + 1013904223u;
            row[dx * 2u + 1u] = clamp_u8((int)row[dx * 2u + 1u] + (int)((state >> 16) % span) - amp);
        }
    }
}

static int all_primary_metrics_valid(const isp_eval_module_result *res)
{
    static const char *ids[4] = {"primary_false_color", "primary_luma_edge_strength", "primary_mean_luma",
                                 "primary_edge_sample_fraction"};
    size_t i;

    if (res->metric_count != 9u) {
        return 0;
    }
    for (i = 0u; i < 4u; ++i) {
        const isp_eval_metric_result *m = find_metric(res, ids[i]);
        if (m == NULL || !m->valid) {
            return 0;
        }
    }
    return 1;
}

/*
 * Independent small cross-matrix inside the existing pure-C11 suite:
 * sources {ambiguous low-saturation true cast, explicit injected alternating
 * false color, ambiguous colored texture/noise} x changes {A=A, primary-only
 * local desaturation, global desaturation, guard luma smoothing with primary
 * improvement, guard-only saturation loss, missing guard, noise clearing}.
 */
static int test_source_ambiguity_cross_matrix(void)
{
    mem_source *a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *fc;
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cw;
    uint32_t ch;
    int sk;
    int ck;

    CHECK(a != NULL && b != NULL);
    roi_complete_cell_range(P_X, P_Y, P_W, P_H, &cx0, &cy0, &cw, &ch);

    for (sk = 0; sk < 3; ++sk) {
        for (ck = 0; ck < 7; ++ck) {
            bool with_guard = ck != 5;
            bool ambiguous = sk != 1;

            fill_base_scene(a, b, 0u);
            if (sk == 0) {
                paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
                paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
                fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 130u, 131u);
                fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 130u, 131u);
            } else if (sk == 1) {
                paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
                paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
                paint_uv_cell_checker(a, 0u, cx0, cy0, cw, ch, 20, 15);
            } else {
                paint_mesh_2x2_y(a, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
                paint_mesh_2x2_y(b, 0u, P_X, P_Y, P_W, P_H, 0u, 0u, 40u, 192u);
                paint_colored_texture_random(a, 0u, cx0, cy0, cw, ch);
                paint_colored_texture_random(b, 0u, cx0, cy0, cw, ch);
            }
            copy_all(b, a, 0u);

            if (ck == 1 || ck == 3 || ck == 6) {
                fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
            }
            if (ck == 2) {
                scale_uv_all(b, a, 0u, 0.5);
            }
            if (ck == 3) {
                blur_y_rect(b, a, 0u, G_X, G_Y, G_W, G_H);
            }
            if (ck == 4) {
                scale_uv_guard(b, a, 0u, 0.70);
            }
            if (ck == 6) {
                if (sk == 1) {
                    add_chroma_noise_rect(a, 0u, cx0, cy0, cw, ch, 5, 0x5EED1234u);
                } else {
                    paint_chroma_noise(a, 0u, cx0, cy0, cw, ch, 5, 0x5EED1234u);
                }
                copy_all(b, a, 0u);
                fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
            }
            cross_manifest_setup(&m, with_guard);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            CHECK(all_primary_metrics_valid(&res));
            fc = find_metric(&res, "primary_false_color");
            CHECK(fc != NULL && fc->valid);

            if (ambiguous && ck == 0) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
                CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                CHECK_NEAR(fc->a_value, fc->b_value, 1e-12);
            } else if (ambiguous && (ck == 1 || ck == 2 || ck == 3)) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                CHECK(strcmp(res.verdict_reason, "scene_not_triggered:ambiguous_primary_chroma") == 0);
                CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
                if (ck == 2) {
                    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                    CHECK(strstr(res.side_effect_note, "guard_color_detail_loss=") != NULL);
                    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
                } else if (ck == 3) {
                    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                    CHECK(strstr(res.side_effect_note, "guard_luma_detail_loss=") != NULL);
                } else {
                    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                    CHECK(strstr(res.side_effect_note, "color_detail_present:") != NULL);
                }
                if (ck != 2) {
                    CHECK_NEAR(fc->b_value, 0.0, 1e-12);
                } else {
                    CHECK(fc->b_value > 0.0 && fc->b_value < fc->a_value);
                }
            } else if (ambiguous && ck == 4) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
                CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
                CHECK_NEAR(fc->a_value, fc->b_value, 1e-12);
            } else if (ambiguous && ck == 5) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
                CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
                {
                    const isp_eval_metric_result *gd = find_metric(&res, "guard_color_detail");
                    CHECK(gd != NULL && !gd->valid);
                    CHECK(strcmp(gd->invalid_reason, "missing_roi:guard") == 0);
                }
            } else if (ambiguous && ck == 6) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                CHECK(strcmp(res.verdict_reason, "scene_not_triggered:ambiguous_primary_chroma") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                CHECK_NEAR(fc->b_value, 0.0, 1e-12);
            } else if (!ambiguous && ck == 0) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
                CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                CHECK_NEAR(fc->a_value, 25.0, 1e-9);
                CHECK_NEAR(fc->b_value, fc->a_value, 1e-12);
            } else if (!ambiguous && ck == 1) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
                CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                CHECK_NEAR(fc->a_value, 25.0, 1e-9);
                CHECK_NEAR(fc->b_value, 0.0, 1e-12);
            } else if (!ambiguous && ck == 2) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                CHECK(fc->b_value > 0.0 && fc->b_value < fc->a_value);
            } else if (!ambiguous && ck == 3) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                CHECK(strstr(res.side_effect_note, "guard_luma_detail_loss=") != NULL);
                CHECK_NEAR(fc->b_value, 0.0, 1e-12);
            } else if (!ambiguous && ck == 4) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
                CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
                CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
            } else if (!ambiguous && ck == 5) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
                CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
            } else if (!ambiguous && ck == 6) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
                CHECK_NEAR(fc->b_value, 0.0, 1e-12);
            } else {
                CHECK(0);
            }
        }
    }

    /* Missing guard + primary-only local desaturation both sources. */
    {
        int s;
        for (s = 0; s < 2; ++s) {
            fill_base_scene(a, b, 0u);
            paint_checker_y(a, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
            paint_checker_y(b, 0u, P_X, P_Y, P_W, P_H, 40u, 200u);
            if (s == 0) {
                fill_uv_rect(a, 0u, cx0, cy0, cw, ch, 130u, 131u);
            } else {
                paint_uv_cell_checker(a, 0u, cx0, cy0, cw, ch, 20, 15);
            }
            copy_all(b, a, 0u);
            fill_uv_rect(b, 0u, cx0, cy0, cw, ch, 128u, 128u);
            cross_manifest_setup(&m, false);
            CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
            CHECK(all_primary_metrics_valid(&res));
            fc = find_metric(&res, "primary_false_color");
            CHECK(fc != NULL && fc->valid && fc->b_value == 0.0);
            {
                const isp_eval_metric_result *gd = find_metric(&res, "guard_color_detail");
                CHECK(gd != NULL && !gd->valid);
                CHECK(strcmp(gd->invalid_reason, "missing_roi:guard") == 0);
            }
            if (s == 0) {
                CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                CHECK(strcmp(res.verdict_reason, "scene_not_triggered:ambiguous_primary_chroma") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
            } else {
                CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
                CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
            }
        }
    }

    mem_free(a);
    mem_free(b);
    return 0;
}

int main(void)
{
    if (test_positive_improved_clean() != 0) {
        return 1;
    }
    if (test_no_change() != 0) {
        return 1;
    }
    if (test_reverse_worse() != 0) {
        return 1;
    }
    if (test_improved_with_cost() != 0) {
        return 1;
    }
    if (test_darkening_anti_misjudgment() != 0) {
        return 1;
    }
    if (test_blur_anti_fake_improvement() != 0) {
        return 1;
    }
    if (test_desaturation_without_target_change() != 0) {
        return 1;
    }
    if (test_luma_edge_correspondence() != 0) {
        return 1;
    }
    if (test_edge_positions_orientations_and_phases() != 0) {
        return 1;
    }
    if (test_chroma_intensity_and_phase() != 0) {
        return 1;
    }
    if (test_no_edges_and_subthreshold_edges() != 0) {
        return 1;
    }
    if (test_primary_luma_blur_counterexample() != 0) {
        return 1;
    }
    if (test_sample_geometry_roi_positions() != 0) {
        return 1;
    }
    if (test_odd_even_edge_phases() != 0) {
        return 1;
    }
    if (test_frame_edge_roi_memory_safety() != 0) {
        return 1;
    }
    if (test_evidence_insufficient() != 0) {
        return 1;
    }
    if (test_abnormal_boundaries() != 0) {
        return 1;
    }
    if (test_padded_stride_and_warmup() != 0) {
        return 1;
    }
    if (test_neutral_gray_baseline() != 0) {
        return 1;
    }
    if (test_low_saturation_true_color_and_phases() != 0) {
        return 1;
    }
    if (test_narrow_false_color_and_phases() != 0) {
        return 1;
    }
    if (test_colored_texture_and_noise_rejected() != 0) {
        return 1;
    }
    if (test_phase_counterexamples() != 0) {
        return 1;
    }
    if (test_source_ambiguity_cross_matrix() != 0) {
        return 1;
    }
    printf("false_color: %d checks passed\n", g_checks);
    return 0;
}
