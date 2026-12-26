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
    /* Optional view overrides to exercise malformed frame views. */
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
/* Checks, manifest helpers and pixel fixtures.                              */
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
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_luma_nr_test");
    m->module = ISP_EVAL_MODULE_LUMA_NR;
    (void)snprintf(m->scene, sizeof(m->scene), "flat_and_texture");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/luma_nr");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu", (unsigned long)(frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "luma_nr=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "luma_nr=on");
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
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < s->info.height / 2u; ++dy) {
        uint8_t *row = s->frames[frame].uv + (size_t)dy * (size_t)s->stride_uv;
        for (dx = 0u; dx < s->info.width / 2u; ++dx) {
            row[dx * 2u] = u;
            row[dx * 2u + 1u] = v;
        }
    }
}

static void paint_y_rect(mem_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
                         uint8_t value)
{
    uint32_t dy;

    for (dy = 0u; dy < height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        memset(row, value, (size_t)width);
    }
}

static void paint_y_noise(mem_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
                          uint8_t base, int amp, uint32_t seed)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        for (dx = 0u; dx < width; ++dx) {
            row[dx] = clamp_u8((int)base + test_noise(seed, x0 + dx, y0 + dy, amp));
        }
    }
}

static void copy_y_rect(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t x0, uint32_t y0,
                        uint32_t width, uint32_t height)
{
    uint32_t dy;

    for (dy = 0u; dy < height; ++dy) {
        const uint8_t *srow = src->frames[frame].y + (size_t)(y0 + dy) * (size_t)src->stride_y + (size_t)x0;
        uint8_t *drow = dst->frames[frame].y + (size_t)(y0 + dy) * (size_t)dst->stride_y + (size_t)x0;
        memcpy(drow, srow, (size_t)width);
    }
}

static void copy_y_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    copy_y_rect(dst, src, frame, 0u, 0u, src->info.width, src->info.height);
}

static void copy_uv_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    uint32_t dy;

    for (dy = 0u; dy < src->info.height / 2u; ++dy) {
        const uint8_t *srow = src->frames[frame].uv + (size_t)dy * (size_t)src->stride_uv;
        uint8_t *drow = dst->frames[frame].uv + (size_t)dy * (size_t)dst->stride_uv;
        memcpy(drow, srow, (size_t)src->info.width);
    }
}

static void copy_frame_all(mem_source *dst, const mem_source *src, uint32_t frame)
{
    copy_y_all(dst, src, frame);
    copy_uv_all(dst, src, frame);
}

static void blur_y_box(mem_source *dst, const mem_source *src, uint32_t frame, uint32_t x0, uint32_t y0,
                       uint32_t width, uint32_t height)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < height; ++dy) {
        int yy0 = dy > 0u ? (int)dy - 1 : 0;
        int yy1 = dy + 1u < height ? (int)dy + 1 : (int)height - 1;
        uint8_t *drow = dst->frames[frame].y + (size_t)(y0 + dy) * (size_t)dst->stride_y + (size_t)x0;
        for (dx = 0u; dx < width; ++dx) {
            int xx0 = dx > 0u ? (int)dx - 1 : 0;
            int xx1 = dx + 1u < width ? (int)dx + 1 : (int)width - 1;
            int sum = 0;
            int count = 0;
            int yy;
            int xx;

            for (yy = yy0; yy <= yy1; ++yy) {
                const uint8_t *srow =
                    src->frames[frame].y + (size_t)(y0 + (uint32_t)yy) * (size_t)src->stride_y + (size_t)x0;
                for (xx = xx0; xx <= xx1; ++xx) {
                    sum += (int)srow[xx];
                    ++count;
                }
            }
            drow[dx] = (uint8_t)((sum + count / 2) / count);
        }
    }
}

static void scale_y_all(mem_source *dst, const mem_source *src, uint32_t frame, double factor)
{
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < src->info.height; ++dy) {
        const uint8_t *srow = src->frames[frame].y + (size_t)dy * (size_t)src->stride_y;
        uint8_t *drow = dst->frames[frame].y + (size_t)dy * (size_t)dst->stride_y;
        for (dx = 0u; dx < src->info.width; ++dx) {
            drow[dx] = clamp_u8((int)((double)srow[dx] * factor + 0.5));
        }
    }
}

static void build_luma_pair(uint32_t width, uint32_t height, uint32_t stride_y, uint32_t stride_uv, uint8_t padding,
                            uint32_t frame, mem_source *a, mem_source *b)
{
    uint32_t y;
    uint32_t x;

    fill_y_all(a, frame, 100u);
    fill_y_all(b, frame, 100u);
    fill_uv_all(a, frame, 128u, 128u);
    fill_uv_all(b, frame, 128u, 128u);
    (void)width;
    (void)height;
    (void)stride_y;
    (void)stride_uv;
    (void)padding;

    paint_y_noise(a, frame, 0u, 0u, 16u, 16u, 100u, 5, 11u);
    paint_y_noise(b, frame, 0u, 0u, 16u, 16u, 100u, 1, 11u);
    /* Guard texture: high-contrast pattern, mild noise on both arms. */
    for (y = 0u; y < 24u; ++y) {
        for (x = 0u; x < 16u; ++x) {
            uint32_t gx = 16u + x;
            uint32_t gy = y;
            int base = (((gx / 3u) + (gy / 2u)) & 1u) != 0u ? 190 : 60;
            a->frames[frame].y[(size_t)gy * (size_t)a->stride_y + gx] =
                clamp_u8(base + test_noise(21u, gx, gy, 3));
            b->frames[frame].y[(size_t)gy * (size_t)b->stride_y + gx] =
                clamp_u8(base + test_noise(21u, gx, gy, 1));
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
    return isp_eval_eval_luma_nr(&in, res, err);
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

/* ------------------------------------------------------------------------- */
/* Tests.                                                                    */
/* ------------------------------------------------------------------------- */

static int test_positive_improved_clean(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *gd;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(reason_starts_with(res.side_effect_note, "texture_present:"));
    CHECK(metric_meta_ok(&res, "primary_detrended_noise", ISP_EVAL_METRIC_ROLE_TARGET,
                         ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code"));
    CHECK(metric_meta_ok(&res, "primary_spatial_texture", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "Y code"));
    CHECK(metric_meta_ok(&res, "primary_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "Y code"));
    CHECK(metric_meta_ok(&res, "primary_clipped_fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
                         "fraction"));
    CHECK(metric_meta_ok(&res, "guard_detail_gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                         ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code"));
    tn = find_metric(&res, "primary_detrended_noise");
    gd = find_metric(&res, "guard_detail_gradient");
    CHECK(tn != NULL && tn->valid && gd != NULL && gd->valid);
    CHECK(tn->a_value > 1.5 && tn->b_value < 1.0);
    CHECK(tn->b_value < tn->a_value);
    CHECK(gd->a_value > 20.0 && gd->b_value > 0.9 * gd->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_change(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    copy_frame_all(b, a, 0u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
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
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    paint_y_noise(a, 0u, 0u, 0u, 16u, 16u, 100u, 1, 11u);
    paint_y_noise(b, 0u, 0u, 0u, 16u, 16u, 100u, 6, 11u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    tn = find_metric(&res, "primary_detrended_noise");
    CHECK(tn != NULL && tn->valid && tn->b_value > tn->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_improved_with_cost_blur(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *gd;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    copy_frame_all(b, a, 0u);
    blur_y_box(b, a, 0u, 0u, 0u, 16u, 16u);
    blur_y_box(b, a, 0u, 16u, 0u, 16u, 16u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "guard_detail_loss=") != NULL);
    tn = find_metric(&res, "primary_detrended_noise");
    gd = find_metric(&res, "guard_detail_gradient");
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    CHECK(gd != NULL && gd->valid && gd->a_value > 1.0 && gd->b_value < 0.8 * gd->a_value);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_darkening_anti_misjudgment(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *tn;
    const isp_eval_metric_result *mean;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    scale_y_all(b, a, 0u, 0.85);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "anti_misjudgment:primary_mean_shift") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(res.side_effect_note, "primary_mean_shift=") != NULL);
    CHECK(strstr(res.side_effect_note, "darkened") != NULL);
    tn = find_metric(&res, "primary_detrended_noise");
    mean = find_metric(&res, "primary_mean_luma");
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    CHECK(mean != NULL && mean->valid && mean->a_value - mean->b_value > 2.0);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_missing_guard_evidence(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *gd;
    const isp_eval_metric_result *tn;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "missing_roi:guard") != NULL);
    gd = find_metric(&res, "guard_detail_gradient");
    tn = find_metric(&res, "primary_detrended_noise");
    CHECK(gd != NULL && !gd->valid && strcmp(gd->invalid_reason, "missing_roi:guard") == 0);
    CHECK(tn != NULL && tn->valid && tn->b_value < tn->a_value);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_guard_no_texture_evidence(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *gd;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    paint_y_rect(a, 0u, 16u, 0u, 16u, 16u, 100u);
    paint_y_rect(b, 0u, 16u, 0u, 16u, 16u, 100u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "flat_guard", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(res.side_effect_note, "no_texture_evidence") != NULL);
    gd = find_metric(&res, "guard_detail_gradient");
    CHECK(gd != NULL && !gd->valid && strcmp(gd->invalid_reason, "no_texture_evidence") == 0);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_primary_flat_anomaly(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t dy;
    uint32_t dx;
    size_t i;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    /* Non-flat primary: strong synthetic structure. */
    for (dy = 0u; dy < 16u; ++dy) {
        for (dx = 0u; dx < 16u; ++dx) {
            uint8_t v = (((dx / 2u) + (dy / 2u)) & 1u) != 0u ? 180u : 60u;
            a->frames[0].y[(size_t)dy * (size_t)a->stride_y + dx] = v;
            b->frames[0].y[(size_t)dy * (size_t)b->stride_y + dx] = v;
        }
    }
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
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

    /* Clipped primary in full range (all 255). */
    a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    paint_y_rect(a, 0u, 0u, 0u, 16u, 16u, 255u);
    paint_y_rect(b, 0u, 0u, 0u, 16u, 16u, 255u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_clipped:"));
    mem_free(a);
    mem_free(b);

    /* Clipped primary in limited range (all 16). */
    a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_LIMITED, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    paint_y_rect(a, 0u, 0u, 0u, 16u, 16u, 16u);
    paint_y_rect(b, 0u, 0u, 0u, 16u, 16u, 16u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_LIMITED);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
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
    a = mem_create_nv12(32u, 24u, 2u, 2u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(32u, 24u, 2u, 2u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 1u, a, b);
    manifest_setup(&m, 32u, 24u, 2u, 0u, 2u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "unsupported_frame_count:expected_1:got=2") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    mem_free(a);
    mem_free(b);

    /* switch_confirmed = false. */
    a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    m.switch_confirmed = false;
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "switch_not_confirmed") == 0);
    mem_free(a);
    mem_free(b);

    /* Truncated source (declared 1 frame, actually empty). */
    a = mem_create_nv12(32u, 24u, 0u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, b, b);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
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
    CHECK(add_roi(&m, "flat", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "unsupported_format:expected_nv12:got="));
    mem_free(a);
    mem_free(b);

    /* API misuse: NULL out / NULL input. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_luma_nr(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_luma_nr(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    return 0;
}

static int test_zero_baseline(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    paint_y_rect(a, 0u, 0u, 0u, 16u, 16u, 100u);
    paint_y_rect(b, 0u, 0u, 0u, 16u, 16u, 100u);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Zero baseline on A, B introduces fluctuation -> worse, never improved. */
    paint_y_noise(b, 0u, 0u, 0u, 16u, 16u, 100u, 3, 33u);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_warmup_skip(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 2u, 2u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 2u, 2u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *a1 = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b1 = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module_result res1;
    isp_eval_error err;
    const isp_eval_metric_result *t0;
    const isp_eval_metric_result *t1;

    CHECK(a != NULL && b != NULL && a1 != NULL && b1 != NULL);
    /* Warmup frame 0: extreme garbage that must be ignored. */
    fill_y_all(a, 0u, 255u);
    fill_y_all(b, 0u, 0u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_y_noise(a, 0u, 0u, 0u, 32u, 24u, 128u, 60, 77u);
    paint_y_noise(b, 0u, 0u, 0u, 32u, 24u, 128u, 60, 78u);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 1u, a, b);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a1, b1);

    manifest_setup(&m, 32u, 24u, 2u, 1u, 1u, 1u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);

    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a1, b1, &m, &res1, &err) == ISP_EVAL_OK);
    CHECK(res1.verdict == ISP_EVAL_VERDICT_IMPROVED);
    t0 = find_metric(&res, "primary_detrended_noise");
    t1 = find_metric(&res1, "primary_detrended_noise");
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
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0x11u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0x22u);
    mem_source *ap = mem_create_nv12(32u, 24u, 1u, 1u, 48u, 44u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *bp = mem_create_nv12(32u, 24u, 1u, 1u, 51u, 60u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *ap2 = mem_create_nv12(32u, 24u, 1u, 1u, 48u, 44u, ISP_EVAL_RANGE_FULL, 0x00u);
    mem_source *bp2 = mem_create_nv12(32u, 24u, 1u, 1u, 48u, 44u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *mix_b = mem_create_nv12(32u, 24u, 1u, 1u, 51u, 60u, ISP_EVAL_RANGE_FULL, 0xFFu);
    isp_eval_manifest m;
    isp_eval_module_result res_compact;
    isp_eval_module_result res_padded;
    isp_eval_module_result res_mix;
    isp_eval_module_result res;
    isp_eval_error err;
    size_t i;

    CHECK(a != NULL && b != NULL && ap != NULL && bp != NULL && ap2 != NULL && bp2 != NULL && mix_b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0x11u, 0u, a, b);
    build_luma_pair(32u, 24u, 48u, 44u, 0xA5u, 0u, ap, bp);
    build_luma_pair(32u, 24u, 48u, 44u, 0x00u, 0u, ap2, bp2);
    build_luma_pair(32u, 24u, 51u, 60u, 0xFFu, 0u, a, mix_b);
    /* Guard ROI touches right/bottom frame boundary. */
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "corner_texture", 16u, 8u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);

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
    mem_set_view(ap, 0u, 0u, 30u, 0u, ISP_EVAL_PIX_UNKNOWN);
    CHECK(run_eval(ap, bp, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "invalid_frame_view") != NULL);
    /* Restore and test frame-view dimension mismatch against source info. */
    ap->view_width = 0u;
    ap->view_height = 0u;
    ap->view_stride_y = 0u;
    ap->view_stride_uv = 0u;
    ap->view_format = ISP_EVAL_PIX_UNKNOWN;
    mem_set_view(ap, 30u, 24u, 48u, 44u, ISP_EVAL_PIX_UNKNOWN);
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

    /* Multi-primary pooling equals the combined 8x8 block grid. */
    a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat_l", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "flat_r", 8u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &single, &err) == ISP_EVAL_OK);
    t_multi = find_metric(&res, "primary_detrended_noise");
    t_single = find_metric(&single, "primary_detrended_noise");
    CHECK(t_multi != NULL && t_single != NULL && t_multi->valid && t_single->valid);
    CHECK_NEAR(t_multi->a_value, t_single->a_value, 1e-12);
    CHECK_NEAR(t_multi->b_value, t_single->b_value, 1e-12);
    mem_free(a);
    mem_free(b);

    /* Primary ROI smaller than 3x3 luma pixels. */
    a = mem_create_nv12(8u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(8u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    manifest_setup(&m, 8u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "tiny", 0u, 0u, 2u, 2u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 4u, 0u, 4u, 4u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "primary_too_small:"));
    mem_free(a);
    mem_free(b);

    /* 1x1 guard ROI: no edges -> no_texture_evidence, not clean. */
    a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    fill_y_all(a, 0u, 100u);
    fill_y_all(b, 0u, 100u);
    fill_uv_all(a, 0u, 128u, 128u);
    fill_uv_all(b, 0u, 128u, 128u);
    paint_y_noise(a, 0u, 0u, 0u, 8u, 8u, 100u, 5, 51u);
    paint_y_noise(b, 0u, 0u, 0u, 8u, 8u, 100u, 1, 51u);
    manifest_setup(&m, 16u, 16u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "one_px", 8u, 8u, 1u, 1u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(strstr(res.side_effect_note, "no_texture_evidence") != NULL);
    mem_free(a);
    mem_free(b);

    /* Odd NV12 width rejected by pair reader as invalid source info. */
    a = mem_create_nv12(7u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    b = mem_create_nv12(7u, 8u, 1u, 1u, 8u, 8u, ISP_EVAL_RANGE_FULL, 0xA5u);
    CHECK(a != NULL && b != NULL);
    manifest_setup(&m, 7u, 8u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    m.arm_a.width = 7u;
    m.arm_b.width = 7u;
    CHECK(add_roi(&m, "flat", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(reason_starts_with(res.verdict_reason, "source_info_invalid:"));
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_module_identity_and_no_confusion(void)
{
    mem_source *a = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    mem_source *b = mem_create_nv12(32u, 24u, 1u, 1u, 32u, 32u, ISP_EVAL_RANGE_FULL, 0xA5u);
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_module parsed_luma = ISP_EVAL_MODULE_UNKNOWN;
    isp_eval_module parsed_chroma = ISP_EVAL_MODULE_UNKNOWN;

    CHECK(a != NULL && b != NULL);
    build_luma_pair(32u, 24u, 32u, 32u, 0xA5u, 0u, a, b);

    /* Public manifest tokens and frozen enum ids are distinct and correct. */
    CHECK(isp_eval_module_from_name("luma_nr", &parsed_luma));
    CHECK(isp_eval_module_from_name("chroma_nr", &parsed_chroma));
    CHECK(parsed_luma == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(parsed_chroma == ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(parsed_luma != parsed_chroma);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_LUMA_NR), "luma_nr") == 0);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_CHROMA_NR), "chroma_nr") == 0);

    manifest_setup(&m, 32u, 24u, 1u, 0u, 1u, 0u, ISP_EVAL_RANGE_FULL);
    CHECK(add_roi(&m, "flat", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "texture", 16u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    CHECK(m.module == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(res.module != ISP_EVAL_MODULE_CHROMA_NR);
    CHECK(res.module != ISP_EVAL_MODULE_3DNR);
    CHECK(strcmp(isp_eval_module_name(res.module), "luma_nr") == 0);
    CHECK(res.metric_count == 5u);
    CHECK(find_metric(&res, "primary_detrended_noise") != NULL);
    CHECK(find_metric(&res, "primary_chroma_noise") == NULL);
    CHECK(find_metric(&res, "guard_chroma_edge_gradient") == NULL);
    CHECK(find_metric(&res, "guard_chroma_saturation") == NULL);

    /* Result identity comes from the luma_nr evaluator itself, not a
     * mislabelled manifest module field. */
    m.module = ISP_EVAL_MODULE_CHROMA_NR;
    CHECK(run_eval(a, b, &m, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_LUMA_NR);
    CHECK(strcmp(isp_eval_module_name(res.module), "luma_nr") == 0);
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
    failures += test_improved_with_cost_blur();
    failures += test_darkening_anti_misjudgment();
    failures += test_missing_guard_evidence();
    failures += test_guard_no_texture_evidence();
    failures += test_primary_flat_anomaly();
    failures += test_insufficient_inputs();
    failures += test_zero_baseline();
    failures += test_warmup_skip();
    failures += test_stride_padding_and_boundaries();
    failures += test_abnormal_sizes_and_multi_roi();
    failures += test_module_identity_and_no_confusion();
    if (failures != 0) {
        printf("luma_nr tests failed: %d group(s)\n", failures);
        return 1;
    }
    printf("luma_nr: %d checks passed\n", g_checks);
    return 0;
}
