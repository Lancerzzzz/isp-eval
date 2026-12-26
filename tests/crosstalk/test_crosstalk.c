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
/* Checks, manifest helpers and crosstalk fixtures.                          */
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
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_crosstalk_test");
    m->module = ISP_EVAL_MODULE_CROSSTALK;
    (void)snprintf(m->scene, sizeof(m->scene), "flat_maze_and_texture");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/crosstalk");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu", (unsigned long)(frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "crosstalk=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "crosstalk=on");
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
    (void)add_roi(m, "maze", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY);
    (void)add_roi(m, "texture", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD);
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

static void paint_maze(mem_source *s, uint32_t frame, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                       uint8_t base, int amp)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y + dy) * (size_t)s->stride_y + (size_t)x;
        for (dx = 0u; dx < w; ++dx) {
            int sign = (((dx + dy) & 1u) != 0u) ? 1 : -1;
            row[dx] = clamp_u8((int)base + sign * amp);
        }
    }
}

static void paint_texture(mem_source *s, uint32_t frame, uint8_t base_y, int amp)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < G_H; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(G_Y + dy) * (size_t)s->stride_y + (size_t)G_X;
        for (dx = 0u; dx < G_W; ++dx) {
            int sign = (((dx + dy) & 1u) != 0u) ? 1 : -1;
            row[dx] = clamp_u8((int)base_y + sign * amp);
        }
    }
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

static void build_pair(uint32_t frame, mem_source *a, mem_source *b, int maze_amp_a, int maze_amp_b)
{
    fill_y_all(a, frame, 100u);
    fill_uv_all(a, frame, 128u, 128u);
    fill_y_all(b, frame, 100u);
    fill_uv_all(b, frame, 128u, 128u);
    paint_maze(a, frame, 8u, 8u, 16u, 16u, 100u, maze_amp_a);
    paint_maze(b, frame, 8u, 8u, 16u, 16u, 100u, maze_amp_b);
    paint_texture(a, frame, 90u, 35);
    paint_texture(b, frame, 90u, 35);
}

static void build_standard_pair(uint32_t frame, mem_source *a, mem_source *b)
{
    build_pair(frame, a, b, 20, 0);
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
    return isp_eval_eval_crosstalk(&in, res, err);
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
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;
    const isp_eval_metric_result *primary_mean;
    const isp_eval_metric_result *guard_mean;
    isp_eval_module mod = ISP_EVAL_MODULE_UNKNOWN;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(m.roi_count == 2u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_CROSSTALK);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_CROSSTALK), "crosstalk") == 0);
    CHECK(isp_eval_module_from_name("crosstalk", &mod) && mod == ISP_EVAL_MODULE_CROSSTALK);
    CHECK(res.metric_count == 8u);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(reason_starts_with(res.side_effect_note, "texture_present:"));
    CHECK(metric_meta_ok(&res, "primary_maze_alternation", ISP_EVAL_METRIC_ROLE_TARGET,
                         ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code"));
    CHECK(metric_meta_ok(&res, "primary_luma_texture", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "Y code"));
    CHECK(metric_meta_ok(&res, "primary_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code"));
    CHECK(metric_meta_ok(&res, "primary_clipped_fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "fraction"));
    CHECK(metric_meta_ok(&res, "guard_texture_detail", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code"));
    CHECK(metric_meta_ok(&res, "guard_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code"));
    CHECK(metric_meta_ok(&res, "guard_chroma_saturation_floor", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "C code"));
    maze = find_metric(&res, "primary_maze_alternation");
    detail = find_metric(&res, "guard_texture_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    primary_mean = find_metric(&res, "primary_mean_luma");
    guard_mean = find_metric(&res, "guard_mean_luma");
    CHECK(maze != NULL && maze->valid);
    CHECK_NEAR(maze->a_value, 10.0, 1e-9);
    CHECK_NEAR(maze->b_value, 0.0, 1e-9);
    CHECK(detail != NULL && detail->valid);
    CHECK(detail->a_value > 50.0);
    CHECK_NEAR(detail->a_value, detail->b_value, 1e-12);
    CHECK(sat != NULL && sat->valid && sat->a_value > 40.0);
    CHECK_NEAR(sat->a_value, sat->b_value, 1e-12);
    CHECK(primary_mean != NULL && primary_mean->valid);
    CHECK_NEAR(primary_mean->a_value, 100.0, 1e-12);
    CHECK_NEAR(primary_mean->b_value, 100.0, 1e-12);
    CHECK(guard_mean != NULL && guard_mean->valid);
    CHECK_NEAR(guard_mean->a_value, 90.0, 1e-12);
    CHECK_NEAR(guard_mean->b_value, 90.0, 1e-12);
    CHECK_NEAR(isp_eval_metric_delta(maze), -10.0, 1e-9);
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
    const isp_eval_metric_result *maze;

    CHECK(a != NULL && b != NULL);
    build_pair(0u, a, b, 10, 35);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    maze = find_metric(&res, "primary_maze_alternation");
    CHECK(maze != NULL && maze->valid);
    CHECK_NEAR(maze->a_value, 5.0, 1e-9);
    CHECK_NEAR(maze->b_value, 17.5, 1e-9);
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
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;

    /* Cost 1: guard texture blur (luma only) while maze is removed. */
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    fill_y_rect(b, 0u, 8u, 8u, 16u, 16u, 100u);
    blur_y_rect(b, a, 0u, G_X, G_Y, G_W, G_H);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_texture_loss=") != NULL);
    maze = find_metric(&res, "primary_maze_alternation");
    detail = find_metric(&res, "guard_texture_detail");
    CHECK(maze != NULL && maze->valid && maze->b_value < maze->a_value);
    CHECK(detail != NULL && detail->valid && detail->b_value < 0.88 * detail->a_value);
    mem_free(a);
    mem_free(b);

    /* Cost 2: whole-frame desaturation while maze is removed. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    fill_y_rect(b, 0u, 8u, 8u, 16u, 16u, 100u);
    scale_uv_all(b, a, 0u, 0.70);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(sat != NULL && sat->valid && sat->b_value < 0.85 * sat->a_value);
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
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *primary_mean;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    fill_y_rect(b, 0u, 8u, 8u, 16u, 16u, 100u);
    offset_y_all(b, b, 0u, -25);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:luma_level_shift") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "luma_level_shift=") != NULL);
    maze = find_metric(&res, "primary_maze_alternation");
    primary_mean = find_metric(&res, "primary_mean_luma");
    CHECK(maze != NULL && maze->valid && maze->b_value < maze->a_value);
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
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *primary_mean;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    blur_y_rect(b, a, 0u, 0u, 0u, STD_W, STD_H);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict != ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    maze = find_metric(&res, "primary_maze_alternation");
    detail = find_metric(&res, "guard_texture_detail");
    primary_mean = find_metric(&res, "primary_mean_luma");
    CHECK(maze != NULL && maze->valid && maze->b_value < maze->a_value);
    CHECK(detail != NULL && detail->valid && detail->b_value < 0.88 * detail->a_value);
    CHECK(primary_mean != NULL && primary_mean->valid);
    CHECK(primary_mean->a_value - primary_mean->b_value < 2.0);
    CHECK(primary_mean->b_value - primary_mean->a_value < 2.0);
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
    const isp_eval_metric_result *maze;

    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    copy_all(b, a, 0u);
    scale_uv_all(b, a, 0u, 0.70);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_chroma_saturation_loss=") != NULL);
    maze = find_metric(&res, "primary_maze_alternation");
    CHECK(maze != NULL && maze->valid);
    CHECK_NEAR(maze->a_value, maze->b_value, 1e-12);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_evidence_insufficient(void)
{
    mem_source *a;
    mem_source *b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *sat;

    /* Missing guard: target valid but side effect unmeasured -> unverified. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
    maze = find_metric(&res, "primary_maze_alternation");
    detail = find_metric(&res, "guard_texture_detail");
    sat = find_metric(&res, "guard_chroma_saturation");
    CHECK(maze != NULL && maze->valid && maze->b_value < maze->a_value);
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "missing_roi:guard") == 0);
    CHECK(sat != NULL && !sat->valid && strcmp(sat->invalid_reason, "missing_roi:guard") == 0);
    mem_free(a);
    mem_free(b);

    /* Guard present but flat: no texture evidence -> unmeasured, not clean. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    fill_y_rect(a, 0u, G_X, G_Y, G_W, G_H, 100u);
    fill_y_rect(b, 0u, G_X, G_Y, G_W, G_H, 100u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    detail = find_metric(&res, "guard_texture_detail");
    maze = find_metric(&res, "primary_maze_alternation");
    CHECK(maze != NULL && maze->valid && maze->b_value < maze->a_value);
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "no_texture_evidence") == 0);
    mem_free(a);
    mem_free(b);

    /* Primary has no maze pattern (A only): scene not triggered -> all invalid. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_texture(a, 0u, 90u, 35);
    paint_texture(b, 0u, 90u, 35);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:no_maze_pattern") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(all_metrics_invalid_with(&res, "scene_not_triggered:no_maze_pattern"));
    mem_free(a);
    mem_free(b);

    /* Maze amplitude below evidence threshold (RMS 0.5 < 1.0). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_pair(0u, a, b, 1, 0);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "scene_not_triggered:no_maze_pattern") == 0);
    mem_free(a);
    mem_free(b);

    /* 1x1 guard has no luma edges: no texture evidence -> unmeasured. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 63u, 47u, 1u, 1u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    detail = find_metric(&res, "guard_texture_detail");
    CHECK(detail != NULL && !detail->valid && strcmp(detail->invalid_reason, "no_texture_evidence") == 0);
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
    const isp_eval_metric_result *maze;
    const isp_eval_metric_result *detail;

    /* Primary too small (3x3 luma). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", 0u, 0u, 3u, 3u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_too_small:roi=maze"));
    CHECK(all_metrics_invalid_with(&res, res.verdict_reason));
    mem_free(a);
    mem_free(b);

    /* Primary clipped fraction > 0.50 (limited range Y=255). */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    fill_y_rect(a, 0u, P_X, P_Y, P_W, P_H, 255u);
    fill_y_rect(b, 0u, P_X, P_Y, P_W, P_H, 255u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_LIMITED);
    add_standard_rois(&m);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_clipped:"));
    mem_free(a);
    mem_free(b);

    /* ROI out of bounds is rejected by pair reader. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_standard_pair(0u, a, b);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", P_X, P_Y, P_W, P_H, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 60u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "invalid_roi:"));
    mem_free(a);
    mem_free(b);

    /* Odd ROI origin/size touching frame top/left plus right/bottom guard. */
    a = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(STD_W, STD_H, 1u, 1u, STD_W, STD_W, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_maze(a, 0u, 9u, 9u, 16u, 16u, 100u, 20);
    paint_texture(a, 0u, 90u, 35);
    copy_all(b, a, 0u);
    fill_y_rect(b, 0u, 9u, 9u, 16u, 16u, 100u);
    manifest_setup(&m, STD_W, STD_H, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", 1u, 1u, 30u, 30u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", G_X, G_Y, G_W, G_H, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    maze = find_metric(&res, "primary_maze_alternation");
    CHECK(maze != NULL && maze->valid && maze->a_value > 1.0 && maze->b_value < maze->a_value);
    mem_free(a);
    mem_free(b);

    /* Multi-frame rejected by single-frame evaluator. */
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

    /* Truncated source (declared 1 frame, actually empty). */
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

    /* Non-NV12 (RGB24/PPM) rejected. */
    a = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    b = mem_create(8u, 8u, 1u, 1u, 0u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, 0x80u);
    CHECK(a != NULL && b != NULL);
    manifest_setup(&m, 8u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "maze", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "unsupported_format:expected_nv12:got="));
    mem_free(a);
    mem_free(b);

    /* Missing arm_a source. */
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
    detail = find_metric(&res, "guard_texture_detail");
    maze = find_metric(&res, "primary_maze_alternation");
    CHECK(detail != NULL && !detail->valid);
    CHECK(maze != NULL && !maze->valid);
    mem_free(a);
    mem_free(b);

    /* API misuse: NULL out / NULL input. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_crosstalk(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_crosstalk(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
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
    if (test_evidence_insufficient() != 0) {
        return 1;
    }
    if (test_abnormal_boundaries() != 0) {
        return 1;
    }
    if (test_padded_stride_and_warmup() != 0) {
        return 1;
    }
    printf("crosstalk: %d checks passed\n", g_checks);
    return 0;
}
