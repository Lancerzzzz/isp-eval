#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/isp_eval.h"
#include "isp_eval/metric.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Minimal in-memory NV12/RGB24 sources.                                     */
/* ------------------------------------------------------------------------- */

typedef struct mem_source {
    isp_eval_source base;
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    uint8_t **plane0;
    uint8_t **plane1;
    uint32_t view_width;
    uint32_t view_height;
    uint32_t view_stride_y;
    uint32_t view_stride_uv;
    isp_eval_pixel_format view_format;
    isp_eval_yuv_range view_range;
    isp_eval_yuv_matrix view_matrix;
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
    isp_eval_pixel_format format;
    uint32_t w;
    uint32_t h;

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
    out_frame->data[0] = s->plane0[s->next_index];
    if (format == ISP_EVAL_PIX_RGB24) {
        out_frame->data[1] = NULL;
        out_frame->stride[0] = s->view_stride_y != 0u ? s->view_stride_y : s->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        out_frame->data[1] = s->plane1[s->next_index];
        out_frame->stride[0] = s->view_stride_y != 0u ? s->view_stride_y : s->stride_y;
        out_frame->stride[1] = s->view_stride_uv != 0u ? s->view_stride_uv : s->stride_uv;
        out_frame->range = s->view_range != ISP_EVAL_RANGE_UNKNOWN ? s->view_range : s->info.range;
        out_frame->matrix = s->view_matrix != ISP_EVAL_MATRIX_UNKNOWN ? s->view_matrix : s->info.matrix;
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
        free(s->plane0[i]);
        if (s->plane1 != NULL) {
            free(s->plane1[i]);
        }
    }
    free(s->plane0);
    free(s->plane1);
    free(s);
}

static const isp_eval_source_ops MEM_OPS = {mem_info, mem_reset, mem_next, mem_close};

static mem_source *mem_create(isp_eval_pixel_format format, uint32_t width, uint32_t height, uint32_t actual_frames,
                              uint32_t declared_frames, uint32_t stride_y, uint32_t stride_uv,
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
    s->actual_frames = actual_frames;
    if (format == ISP_EVAL_PIX_RGB24) {
        s->stride_y = stride_y != 0u ? stride_y : width * 3u;
        s->stride_uv = 0u;
        s->info.range = ISP_EVAL_RANGE_FULL;
        s->info.matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        s->stride_y = stride_y;
        s->stride_uv = stride_uv;
        s->info.range = range;
        s->info.matrix = matrix;
    }
    s->view_format = ISP_EVAL_PIX_UNKNOWN;
    s->view_range = ISP_EVAL_RANGE_UNKNOWN;
    s->view_matrix = ISP_EVAL_MATRIX_UNKNOWN;
    s->plane0 = (uint8_t **)calloc(actual_frames > 0u ? actual_frames : 1u, sizeof(*s->plane0));
    if (s->plane0 == NULL) {
        free(s);
        return NULL;
    }
    if (format == ISP_EVAL_PIX_NV12) {
        s->plane1 = (uint8_t **)calloc(actual_frames > 0u ? actual_frames : 1u, sizeof(*s->plane1));
        if (s->plane1 == NULL) {
            free(s->plane0);
            free(s);
            return NULL;
        }
    }
    for (i = 0u; i < actual_frames; ++i) {
        uint64_t p0_size = (uint64_t)s->stride_y * (uint64_t)height;

        if (p0_size == 0u || p0_size > (uint64_t)((size_t)-1)) {
            mem_close(&s->base);
            return NULL;
        }
        s->plane0[i] = (uint8_t *)malloc((size_t)p0_size);
        if (s->plane0[i] == NULL) {
            mem_close(&s->base);
            return NULL;
        }
        memset(s->plane0[i], padding, (size_t)p0_size);
        if (format == ISP_EVAL_PIX_NV12) {
            uint64_t p1_size = (uint64_t)s->stride_uv * (uint64_t)(height / 2u);

            if (p1_size == 0u || p1_size > (uint64_t)((size_t)-1)) {
                mem_close(&s->base);
                return NULL;
            }
            s->plane1[i] = (uint8_t *)malloc((size_t)p1_size);
            if (s->plane1[i] == NULL) {
                mem_close(&s->base);
                return NULL;
            }
            memset(s->plane1[i], padding, (size_t)p1_size);
        }
    }
    return s;
}

static mem_source *mem_create_nv12(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                                   uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                                   isp_eval_yuv_matrix matrix, uint8_t padding)
{
    return mem_create(ISP_EVAL_PIX_NV12, width, height, actual_frames, declared_frames, stride_y, stride_uv, range,
                      matrix, padding);
}

static mem_source *mem_create_rgb24(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                                    uint32_t stride_y, uint8_t padding)
{
    return mem_create(ISP_EVAL_PIX_RGB24, width, height, actual_frames, declared_frames, stride_y, 0u,
                      ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, padding);
}

static void mem_free(mem_source *s)
{
    if (s != NULL) {
        isp_eval_source_close(&s->base);
    }
}

static uint8_t clamp_round_u8(double value)
{
    if (value <= 0.0) {
        return 0u;
    }
    if (value >= 255.0) {
        return 255u;
    }
    return (uint8_t)(value + 0.5);
}

static void rgb_to_yuv_code(double r, double g, double b, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix,
                            uint8_t *y_out, uint8_t *u_out, uint8_t *v_out)
{
    double kr;
    double kb;
    double kg;
    double yf;
    double cbf;
    double crf;
    double yv;
    double uv;
    double vv;

    if (matrix == ISP_EVAL_MATRIX_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    kg = 1.0 - kr - kb;
    yf = kr * r + kg * g + kb * b;
    cbf = (b - yf) / (2.0 * (1.0 - kb));
    crf = (r - yf) / (2.0 * (1.0 - kr));
    if (range == ISP_EVAL_RANGE_LIMITED) {
        yv = 16.0 + yf * (219.0 / 255.0);
        uv = 128.0 + cbf * (224.0 / 255.0);
        vv = 128.0 + crf * (224.0 / 255.0);
    } else {
        yv = yf;
        uv = 128.0 + cbf;
        vv = 128.0 + crf;
    }
    *y_out = clamp_round_u8(yv);
    *u_out = clamp_round_u8(uv);
    *v_out = clamp_round_u8(vv);
}

static void set_rgb(uint8_t *rgb, uint32_t width, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *p = rgb + ((size_t)y * (size_t)width + (size_t)x) * 3u;
    p[0] = r;
    p[1] = g;
    p[2] = b;
}

static void mem_encode_rgb_image(mem_source *s, uint32_t frame, const uint8_t *rgb)
{
    uint32_t w = s->info.width;
    uint32_t h = s->info.height;
    uint32_t x;
    uint32_t y;
    uint8_t *yp = s->plane0[frame];
    uint8_t *uvp = s->plane1[frame];

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            const uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            uint8_t yc;
            uint8_t uc;
            uint8_t vc;

            rgb_to_yuv_code((double)p[0], (double)p[1], (double)p[2], s->info.range, s->info.matrix, &yc, &uc, &vc);
            yp[(size_t)y * (size_t)s->stride_y + (size_t)x] = yc;
        }
    }
    for (y = 0u; y < h / 2u; ++y) {
        for (x = 0u; x < w / 2u; ++x) {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            uint8_t yc;
            uint8_t uc;
            uint8_t vc;
            const uint8_t *p;

            p = rgb + ((size_t)(2u * y) * (size_t)w + (size_t)(2u * x)) * 3u;
            r += (double)p[0];
            g += (double)p[1];
            b += (double)p[2];
            p = rgb + ((size_t)(2u * y) * (size_t)w + (size_t)(2u * x + 1u)) * 3u;
            r += (double)p[0];
            g += (double)p[1];
            b += (double)p[2];
            p = rgb + ((size_t)(2u * y + 1u) * (size_t)w + (size_t)(2u * x)) * 3u;
            r += (double)p[0];
            g += (double)p[1];
            b += (double)p[2];
            p = rgb + ((size_t)(2u * y + 1u) * (size_t)w + (size_t)(2u * x + 1u)) * 3u;
            r += (double)p[0];
            g += (double)p[1];
            b += (double)p[2];
            rgb_to_yuv_code(r / 4.0, g / 4.0, b / 4.0, s->info.range, s->info.matrix, &yc, &uc, &vc);
            uvp[(size_t)y * (size_t)s->stride_uv + (size_t)(2u * x)] = uc;
            uvp[(size_t)y * (size_t)s->stride_uv + (size_t)(2u * x + 1u)] = vc;
        }
    }
}

static void mem_copy_frame(mem_source *dst, uint32_t dst_frame, const mem_source *src, uint32_t src_frame)
{
    uint32_t y;
    uint32_t w = src->info.width;

    for (y = 0u; y < src->info.height; ++y) {
        memcpy(dst->plane0[dst_frame] + (size_t)y * (size_t)dst->stride_y,
               src->plane0[src_frame] + (size_t)y * (size_t)src->stride_y, (size_t)w);
    }
    if (dst->plane1 != NULL && src->plane1 != NULL) {
        for (y = 0u; y < src->info.height / 2u; ++y) {
            memcpy(dst->plane1[dst_frame] + (size_t)y * (size_t)dst->stride_uv,
                   src->plane1[src_frame] + (size_t)y * (size_t)src->stride_uv, (size_t)w);
        }
    }
}

static void mem_shift_y_luma(mem_source *s, uint32_t frame, int delta, isp_eval_yuv_range range)
{
    uint32_t x;
    uint32_t y;
    int lo = range == ISP_EVAL_RANGE_LIMITED ? 16 : 0;
    int hi = range == ISP_EVAL_RANGE_LIMITED ? 235 : 255;
    uint8_t *yp = s->plane0[frame];

    for (y = 0u; y < s->info.height; ++y) {
        for (x = 0u; x < s->info.width; ++x) {
            int v = (int)yp[(size_t)y * (size_t)s->stride_y + (size_t)x] + delta;
            if (v < lo) {
                v = lo;
            }
            if (v > hi) {
                v = hi;
            }
            yp[(size_t)y * (size_t)s->stride_y + (size_t)x] = (uint8_t)v;
        }
    }
}

static void mem_swap_uv_order(mem_source *s, uint32_t frame)
{
    uint32_t cx;
    uint32_t cy;
    uint8_t *uvp = s->plane1[frame];

    for (cy = 0u; cy < s->info.height / 2u; ++cy) {
        for (cx = 0u; cx < s->info.width / 2u; ++cx) {
            size_t idx = (size_t)cy * (size_t)s->stride_uv + (size_t)(2u * cx);
            uint8_t tmp = uvp[idx];
            uvp[idx] = uvp[idx + 1u];
            uvp[idx + 1u] = tmp;
        }
    }
}

static void mem_fill_region(mem_source *s, uint32_t frame, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            uint8_t y_code, uint8_t u_code, uint8_t v_code)
{
    uint32_t dy;
    uint32_t dx;
    uint8_t *yp = s->plane0[frame];
    uint8_t *uvp = s->plane1[frame];

    for (dy = 0u; dy < h; ++dy) {
        for (dx = 0u; dx < w; ++dx) {
            yp[(size_t)(y + dy) * (size_t)s->stride_y + (size_t)(x + dx)] = y_code;
        }
    }
    for (dy = 0u; dy < h / 2u; ++dy) {
        for (dx = 0u; dx < w / 2u; ++dx) {
            uvp[(size_t)(y / 2u + dy) * (size_t)s->stride_uv + (size_t)(2u * (x / 2u + dx))] = u_code;
            uvp[(size_t)(y / 2u + dy) * (size_t)s->stride_uv + (size_t)(2u * (x / 2u + dx) + 1u)] = v_code;
        }
    }
}

static bool mem_frame_to_rgb(const mem_source *s, uint32_t frame, uint8_t *rgb_out)
{
    isp_eval_frame_view view;
    isp_eval_error err;

    memset(&view, 0, sizeof(view));
    view.format = ISP_EVAL_PIX_NV12;
    view.width = s->info.width;
    view.height = s->info.height;
    view.data[0] = s->plane0[frame];
    view.data[1] = s->plane1[frame];
    view.stride[0] = s->stride_y;
    view.stride[1] = s->stride_uv;
    view.range = s->info.range;
    view.matrix = s->info.matrix;
    isp_eval_error_clear(&err);
    return isp_eval_frame_to_rgb8(&view, 0u, 0u, view.width, view.height, rgb_out, view.width * 3u, &err) ==
           ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Manifest fixtures and checks.                                             */
/* ------------------------------------------------------------------------- */

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++g_checks;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            ++g_failures;                                                                                              \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                     \
        }                                                                                                              \
    } while (0)

#define CHECK_NEAR(actual, expected, eps)                                                                              \
    do {                                                                                                               \
        double a_ = (double)(actual);                                                                                  \
        double e_ = (double)(expected);                                                                                \
        double d_ = a_ - e_;                                                                                           \
        ++g_checks;                                                                                                    \
        if (d_ < 0.0) {                                                                                                \
            d_ = -d_;                                                                                                  \
        }                                                                                                              \
        if (!(d_ <= (double)(eps))) {                                                                                  \
            ++g_failures;                                                                                              \
            printf("FAIL %s:%d: %s ~= %s (actual=%.12g expected=%.12g)\n", __FILE__, __LINE__, #actual, #expected, a_, \
                   e_);                                                                                                \
        }                                                                                                              \
    } while (0)

#define CHECK_HAS(text, needle)                                                                                        \
    do {                                                                                                               \
        ++g_checks;                                                                                                    \
        if (strstr((text), (needle)) == NULL) {                                                                        \
            ++g_failures;                                                                                              \
            printf("FAIL %s:%d: '%s' does not contain '%s'\n", __FILE__, __LINE__, (text), (needle));                  \
        }                                                                                                              \
    } while (0)

#define W 32u
#define H 16u
#define PR_X 0u
#define PR_Y 0u
#define PR_W 16u
#define PR_H 16u
#define GD_X 16u
#define GD_Y 0u
#define GD_W 16u
#define GD_H 16u

static void manifest_init(isp_eval_manifest *m, isp_eval_module module, uint32_t width, uint32_t height,
                          uint32_t frame_count, uint32_t start_frame, uint32_t warmup_frames,
                          isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_color_transform_test");
    m->module = module;
    (void)snprintf(m->scene, sizeof(m->scene), "color_bars_transform_range_guard");
    (void)snprintf(m->source_id, sizeof(m->source_id), "unit-fixture");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frame %lu", (unsigned long)start_frame);
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "color_transform=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "color_transform=on");
    m->switch_confirmed = true;
    m->start_frame = start_frame;
    m->frame_count = frame_count;
    m->warmup_frames = warmup_frames;

    m->arm_a.format = ISP_EVAL_PIX_NV12;
    m->arm_a.width = width;
    m->arm_a.height = height;
    m->arm_a.frames = start_frame + frame_count;
    m->arm_a.stride_y = width;
    m->arm_a.stride_uv = width;
    m->arm_a.range = range;
    m->arm_a.matrix = matrix;
    m->arm_b = m->arm_a;

    m->refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    m->refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.format = ISP_EVAL_PIX_RGB24;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.width = width;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.height = height;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.frames = 1u;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.stride_y = width * 3u;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.stride_uv = 0u;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.range = ISP_EVAL_RANGE_FULL;
    m->refs[ISP_EVAL_REF_FULL_COLOR].source.matrix = ISP_EVAL_MATRIX_RGB;
}

static void manifest_add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t width,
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

static void manifest_default_rois(isp_eval_manifest *m, uint32_t pr_x, uint32_t pr_y, uint32_t pr_w,
                                  uint32_t pr_h, uint32_t gd_x, uint32_t gd_y, uint32_t gd_w, uint32_t gd_h)
{
    manifest_add_roi(m, "color_bars", pr_x, pr_y, pr_w, pr_h, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(m, "range_guard", gd_x, gd_y, gd_w, gd_h, ISP_EVAL_ROI_GUARD);
}

static void input_init(isp_eval_eval_input *input, const isp_eval_manifest *m, mem_source *arm_a,
                       mem_source *arm_b, mem_source *ref)
{
    memset(input, 0, sizeof(*input));
    input->manifest = m;
    input->arm_a = arm_a != NULL ? &arm_a->base : NULL;
    input->arm_b = arm_b != NULL ? &arm_b->base : NULL;
    input->refs[ISP_EVAL_REF_FULL_COLOR] = ref != NULL ? &ref->base : NULL;
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *result, const char *id)
{
    size_t i;

    for (i = 0u; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static void check_metric_spec(const isp_eval_module_result *result, const char *id, isp_eval_metric_role role,
                              isp_eval_metric_direction direction, const char *unit)
{
    const isp_eval_metric_result *metric = find_metric(result, id);

    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->role == role);
        CHECK(metric->direction == direction);
        CHECK(strcmp(metric->unit, unit) == 0);
    }
}

static void check_all_invalid_unverified(const isp_eval_module_result *result, const char *reason_part)
{
    size_t i;

    CHECK(result->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(result->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(result->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_HAS(result->verdict_reason, reason_part);
    CHECK_HAS(result->side_effect_note, "not_measured:");
    CHECK(result->metric_count == 13u);
    for (i = 0u; i < result->metric_count; ++i) {
        CHECK(!result->metrics[i].valid);
        CHECK(result->metrics[i].invalid_reason[0] != '\0');
    }
}

static void build_ct_ideal_image(uint8_t *rgb, uint32_t width, uint32_t height, uint32_t pr_x, uint32_t pr_y,
                                 uint32_t pr_w, uint32_t pr_h, uint32_t gd_x, uint32_t gd_y, uint32_t gd_w,
                                 uint32_t gd_h)
{
    static const uint8_t colors[4][3] = {{200u, 40u, 40u},
                                         {40u, 180u, 40u},
                                         {40u, 40u, 200u},
                                         {200u, 190u, 40u}};
    static const uint8_t guard_levels[4] = {0u, 64u, 192u, 255u};
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            if (x >= pr_x && x < pr_x + pr_w && y >= pr_y && y < pr_y + pr_h) {
                uint32_t band = ((x - pr_x) * 4u) / pr_w;
                if (band > 3u) {
                    band = 3u;
                }
                set_rgb(rgb, width, x, y, colors[band][0], colors[band][1], colors[band][2]);
            } else if (x >= gd_x && x < gd_x + gd_w && y >= gd_y && y < gd_y + gd_h) {
                uint32_t band = ((x - gd_x) * 4u) / gd_w;
                uint8_t level;
                if (band > 3u) {
                    band = 3u;
                }
                level = guard_levels[band];
                set_rgb(rgb, width, x, y, level, level, level);
            } else {
                set_rgb(rgb, width, x, y, 128u, 128u, 128u);
            }
        }
    }
}

static void build_ct_wrong_image(uint8_t *rgb, uint32_t width, uint32_t height, uint32_t pr_x, uint32_t pr_y,
                                 uint32_t pr_w, uint32_t pr_h, uint32_t gd_x, uint32_t gd_y, uint32_t gd_w,
                                 uint32_t gd_h)
{
    uint32_t x;
    uint32_t y;

    build_ct_ideal_image(rgb, width, height, pr_x, pr_y, pr_w, pr_h, gd_x, gd_y, gd_w, gd_h);
    /* Primary: complementary colors (large, constant RGB deviation). Guard unchanged. */
    for (y = pr_y; y < pr_y + pr_h; ++y) {
        for (x = pr_x; x < pr_x + pr_w; ++x) {
            uint8_t *p = rgb + ((size_t)y * (size_t)width + (size_t)x) * 3u;
            p[0] = (uint8_t)(255u - p[0]);
            p[1] = (uint8_t)(255u - p[1]);
            p[2] = (uint8_t)(255u - p[2]);
        }
    }
}

typedef struct standard_fixture {
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    mem_source *arm_a;
    mem_source *arm_b;
    mem_source *ideal_b;
    mem_source *ref;
    uint8_t *target_rgb;
} standard_fixture;

static bool standard_fixture_init(standard_fixture *fx, bool arm_b_wrong)
{
    uint8_t *rgb_ideal;
    uint8_t *rgb_wrong;

    memset(fx, 0, sizeof(*fx));
    manifest_init(&fx->manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                  ISP_EVAL_MATRIX_BT709);
    manifest_default_rois(&fx->manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    fx->arm_a = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
    fx->arm_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
    fx->ideal_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
    fx->ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
    fx->target_rgb = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_wrong = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    if (fx->arm_a == NULL || fx->arm_b == NULL || fx->ideal_b == NULL || fx->ref == NULL ||
        fx->target_rgb == NULL || rgb_ideal == NULL || rgb_wrong == NULL) {
        free(rgb_ideal);
        free(rgb_wrong);
        return false;
    }
    build_ct_ideal_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    build_ct_wrong_image(rgb_wrong, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    mem_encode_rgb_image(fx->ideal_b, 0u, rgb_ideal);
    mem_frame_to_rgb(fx->ideal_b, 0u, fx->target_rgb);
    memcpy(fx->ref->plane0[0], fx->target_rgb, (size_t)W * (size_t)H * 3u);
    if (arm_b_wrong) {
        mem_encode_rgb_image(fx->arm_a, 0u, rgb_ideal);
        mem_encode_rgb_image(fx->arm_b, 0u, rgb_wrong);
    } else {
        mem_encode_rgb_image(fx->arm_a, 0u, rgb_wrong);
        mem_copy_frame(fx->arm_b, 0u, fx->ideal_b, 0u);
    }
    input_init(&fx->input, &fx->manifest, fx->arm_a, fx->arm_b, fx->ref);
    free(rgb_ideal);
    free(rgb_wrong);
    return true;
}

static void standard_fixture_free(standard_fixture *fx)
{
    free(fx->target_rgb);
    mem_free(fx->arm_a);
    mem_free(fx->arm_b);
    mem_free(fx->ideal_b);
    mem_free(fx->ref);
}

static isp_eval_status eval_ct(const standard_fixture *fx, isp_eval_module_result *result, isp_eval_error *err)
{
    isp_eval_error_clear(err);
    return isp_eval_eval_color_transform(&fx->input, result, err);
}

/* ------------------------------------------------------------------------- */
/* Test groups.                                                              */
/* ------------------------------------------------------------------------- */

static void test_improvement_clean(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;
    const isp_eval_metric_result *metric;
    size_t i;

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_MODULE_COLOR_TRANSFORM);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_HAS(result.verdict_reason, "target_improved");
    CHECK_HAS(result.side_effect_note, "range_guard_measured:");
    CHECK(result.metric_count == 13u);
    check_metric_spec(&result, "target_rgb_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "primary_rgb_max_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "primary_channel_bias_max", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "primary_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "% pixels");
    check_metric_spec(&result, "uv_order_margin", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_gray_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_luma_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_dark_endpoint_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "guard_bright_endpoint_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "guard_black_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "% pixels");
    check_metric_spec(&result, "guard_white_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "% pixels");
    check_metric_spec(&result, "guard_neutral_cast", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "code8");
    for (i = 0u; i < result.metric_count; ++i) {
        CHECK(result.metrics[i].valid);
        CHECK(result.metrics[i].invalid_reason[0] == '\0');
    }
    metric = find_metric(&result, "target_rgb_error");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->a_value > 40.0);
        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
        CHECK(isp_eval_metric_delta(metric) < 0.0);
    }
    metric = find_metric(&result, "uv_order_margin");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->b_value > 50.0);
        CHECK(metric->b_value > metric->a_value);
    }
    metric = find_metric(&result, "guard_gray_error");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK_NEAR(metric->a_value, 0.0, 1e-9);
        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
    }
    standard_fixture_free(&fx);
}

static void test_no_change_and_reverse(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;
    size_t i;

    /* A == B (identical wrong-transform arms) -> no change, clean. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_b, 0u, fx.arm_a, 0u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_HAS(result.verdict_reason, "target_no_significant_change");
    for (i = 0u; i < result.metric_count; ++i) {
        CHECK(result.metrics[i].valid);
        CHECK_NEAR(result.metrics[i].a_value, result.metrics[i].b_value, 1e-12);
        CHECK_NEAR(isp_eval_metric_delta(&result.metrics[i]), 0.0, 1e-12);
    }
    standard_fixture_free(&fx);

    /* Original reverse fixture (A pixel-identical to target) is an explicit
     * self-referential-reference negative: unverified. */
    if (!standard_fixture_init(&fx, true)) {
        CHECK(0);
        return;
    }
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_equals_input:full_color:frame=0");
    /* Rebuilt reverse with independent target: A is ideal shifted +12 luma
     * (valid, not target-identical), B is the far wrong complement -> worse. */
    mem_shift_y_luma(fx.arm_a, 0u, 12, ISP_EVAL_RANGE_LIMITED);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK_HAS(result.verdict_reason, "target_outcome_worse");
    {
        const isp_eval_metric_result *metric = find_metric(&result, "target_rgb_error");
        CHECK(metric != NULL);
        if (metric != NULL) {
            CHECK(metric->valid);
            CHECK(metric->a_value > 0.0);
            CHECK(metric->b_value > metric->a_value + 20.0);
            CHECK(metric->b_value > 40.0);
        }
    }
    standard_fixture_free(&fx);
}

static void test_guard_cost_clip_endpoint_cast(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    /* Black clipping in range_guard while primary improves. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_fill_region(fx.arm_b, 0u, GD_X, GD_Y, GD_W, GD_H, 16u, 128u, 128u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_HAS(result.side_effect_note, "side_effect_cost:");
    CHECK_HAS(result.side_effect_note, "guard_black_clip_increase_pp");
    {
        const isp_eval_metric_result *clip = find_metric(&result, "guard_black_clip_pct");
        CHECK(clip != NULL);
        if (clip != NULL) {
            CHECK(clip->a_value < 1.0);
            CHECK(clip->b_value > 60.0);
        }
    }
    standard_fixture_free(&fx);

    /* White clipping in range_guard. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_fill_region(fx.arm_b, 0u, GD_X, GD_Y, GD_W, GD_H, 235u, 128u, 128u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_HAS(result.side_effect_note, "guard_white_clip_increase_pp");
    {
        const isp_eval_metric_result *clip = find_metric(&result, "guard_white_clip_pct");
        CHECK(clip != NULL);
        if (clip != NULL) {
            CHECK(clip->a_value < 1.0);
            CHECK(clip->b_value > 60.0);
        }
    }
    standard_fixture_free(&fx);

    /* Endpoint shift without clipping: brightness/endpoint error cost. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    {
        uint32_t y;
        uint32_t x;
        uint8_t *yp = fx.arm_b->plane0[0];
        for (y = 0u; y < GD_H; ++y) {
            for (x = 0u; x < GD_W; ++x) {
                size_t idx = (size_t)(GD_Y + y) * (size_t)fx.arm_b->stride_y + (size_t)(GD_X + x);
                int v = (int)yp[idx] + 20;
                if (v > 235) {
                    v = 235;
                }
                yp[idx] = (uint8_t)v;
            }
        }
    }
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_HAS(result.side_effect_note, "guard_dark_endpoint_error_increase");
    standard_fixture_free(&fx);

    /* Neutral cast added in range_guard. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    {
        uint32_t cy;
        uint32_t cx;
        uint8_t *uvp = fx.arm_b->plane1[0];
        for (cy = 0u; cy < GD_H / 2u; ++cy) {
            for (cx = 0u; cx < GD_W / 2u; ++cx) {
                size_t idx = (size_t)(GD_Y / 2u + cy) * (size_t)fx.arm_b->stride_uv +
                             (size_t)(2u * (GD_X / 2u + cx));
                uvp[idx] = (uint8_t)(uvp[idx] + 30u);
                uvp[idx + 1u] = (uint8_t)(uvp[idx + 1u] - 30u);
            }
        }
    }
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_HAS(result.side_effect_note, "guard_neutral_cast_increase");
    standard_fixture_free(&fx);
}

static void test_uv_swap_and_brighten_guardrails(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    /* Original A pixel-identical to target with UV-swapped B is an explicit
     * self-reference negative: unverified. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_a, 0u, fx.ideal_b, 0u);
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    mem_swap_uv_order(fx.arm_b, 0u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_equals_input:full_color:frame=0");
    /* Rebuilt with independent target: A is ideal shifted +12 luma (UV order
     * still correct), B is UV-swapped -> worse with uv_order_margin drop cost. */
    mem_shift_y_luma(fx.arm_a, 0u, 12, ISP_EVAL_RANGE_LIMITED);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_HAS(result.side_effect_note, "uv_order_margin_drop");
    {
        const isp_eval_metric_result *margin = find_metric(&result, "uv_order_margin");
        CHECK(margin != NULL);
        if (margin != NULL) {
            CHECK(margin->a_value > 0.0);
            CHECK(margin->b_value < -10.0);
        }
    }
    standard_fixture_free(&fx);

    /* Far-wrong A (complement colors) vs UV-swapped B: mean RGB error may
     * drop, but output UV order is still swapped -> anti-misjudgment UNVERIFIED. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    mem_swap_uv_order(fx.arm_b, 0u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_HAS(result.verdict_reason, "anti_misjudgment:uv_order_swapped");
    {
        const isp_eval_metric_result *target = find_metric(&result, "target_rgb_error");
        const isp_eval_metric_result *margin = find_metric(&result, "uv_order_margin");
        CHECK(target != NULL && margin != NULL);
        if (target != NULL && margin != NULL) {
            CHECK(target->b_value < target->a_value);
            CHECK(margin->b_value < -10.0);
        }
    }
    standard_fixture_free(&fx);

    /* Simple brightening away from target: B overshoots, not improved. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_a, 0u, fx.ideal_b, 0u);
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    mem_shift_y_luma(fx.arm_a, 0u, -30, ISP_EVAL_RANGE_LIMITED);
    mem_shift_y_luma(fx.arm_b, 0u, 80, ISP_EVAL_RANGE_LIMITED);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    standard_fixture_free(&fx);
}

static void test_declared_range_and_matrix_conversion(void)
{
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    mem_source *ideal;
    mem_source *wrong;
    mem_source *arm_a;
    mem_source *arm_b;
    mem_source *ref;
    isp_eval_module_result result;
    isp_eval_error err;
    uint8_t *rgb_ideal;
    uint8_t *rgb_wrong;
    uint8_t *target;
    isp_eval_yuv_range ranges[2] = {ISP_EVAL_RANGE_LIMITED, ISP_EVAL_RANGE_FULL};
    isp_eval_yuv_matrix matrices[2] = {ISP_EVAL_MATRIX_BT709, ISP_EVAL_MATRIX_BT601};
    size_t r;
    size_t m;

    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_wrong = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    target = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    CHECK(rgb_ideal != NULL && rgb_wrong != NULL && target != NULL);
    if (rgb_ideal == NULL || rgb_wrong == NULL || target == NULL) {
        free(rgb_ideal);
        free(rgb_wrong);
        free(target);
        return;
    }
    build_ct_ideal_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    build_ct_wrong_image(rgb_wrong, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);

    /* For every declared range/matrix combination, B must match target with
     * zero error only when conversion uses the declared metadata. */
    for (r = 0u; r < 2u; ++r) {
        for (m = 0u; m < 2u; ++m) {
            manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, W, H, 1u, 0u, 0u, ranges[r], matrices[m]);
            manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ranges[r], matrices[m], 0u);
            wrong = mem_create_nv12(W, H, 1u, 1u, W, W, ranges[r], matrices[m], 0u);
            arm_a = mem_create_nv12(W, H, 1u, 1u, W, W, ranges[r], matrices[m], 0u);
            arm_b = mem_create_nv12(W, H, 1u, 1u, W, W, ranges[r], matrices[m], 0u);
            ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0u);
            CHECK(ideal != NULL && wrong != NULL && arm_a != NULL && arm_b != NULL && ref != NULL);
            if (ideal != NULL && wrong != NULL && arm_a != NULL && arm_b != NULL && ref != NULL) {
                mem_encode_rgb_image(ideal, 0u, rgb_ideal);
                mem_encode_rgb_image(wrong, 0u, rgb_wrong);
                mem_frame_to_rgb(ideal, 0u, target);
                memcpy(ref->plane0[0], target, (size_t)W * (size_t)H * 3u);
                mem_copy_frame(arm_a, 0u, wrong, 0u);
                mem_copy_frame(arm_b, 0u, ideal, 0u);
                input_init(&input, &manifest, arm_a, arm_b, ref);
                isp_eval_error_clear(&err);
                CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
                CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
                {
                    const isp_eval_metric_result *metric = find_metric(&result, "target_rgb_error");
                    CHECK(metric != NULL);
                    if (metric != NULL) {
                        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
                    }
                }
            }
            mem_free(ideal);
            mem_free(wrong);
            mem_free(arm_a);
            mem_free(arm_b);
            mem_free(ref);
        }
    }

    /* Same B bytes decoded with a different declared range/matrix must NOT
     * be freely re-normalized to match the full/BT.601 target. */
    {
        mem_source *full_ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601, 0u);
        mem_source *full_wrong = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601, 0u);
        mem_source *conf_ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED,
                                                 ISP_EVAL_MATRIX_BT709, 0u);
        mem_source *conf_wrong = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED,
                                                 ISP_EVAL_MATRIX_BT709, 0u);
        mem_source *ref_full = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0u);
        mem_source *arm_a2;
        mem_source *arm_b2;
        CHECK(full_ideal != NULL && full_wrong != NULL && conf_ideal != NULL && conf_wrong != NULL &&
              ref_full != NULL);
        if (full_ideal != NULL && full_wrong != NULL && conf_ideal != NULL && conf_wrong != NULL &&
            ref_full != NULL) {
            mem_encode_rgb_image(full_ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(full_wrong, 0u, rgb_wrong);
            mem_frame_to_rgb(full_ideal, 0u, target);
            memcpy(ref_full->plane0[0], target, (size_t)W * (size_t)H * 3u);
            /* Copy the same valid pixel bytes into sources declared limited BT.709. */
            mem_copy_frame(conf_ideal, 0u, full_ideal, 0u);
            mem_copy_frame(conf_wrong, 0u, full_wrong, 0u);
            arm_a2 = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
            arm_b2 = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
            CHECK(arm_a2 != NULL && arm_b2 != NULL);
            if (arm_a2 != NULL && arm_b2 != NULL) {
                manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, W, H, 1u, 0u, 0u,
                              ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
                manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
                mem_copy_frame(arm_a2, 0u, conf_wrong, 0u);
                mem_copy_frame(arm_b2, 0u, conf_ideal, 0u);
                input_init(&input, &manifest, arm_a2, arm_b2, ref_full);
                isp_eval_error_clear(&err);
                CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
                {
                    const isp_eval_metric_result *metric = find_metric(&result, "target_rgb_error");
                    CHECK(metric != NULL);
                    if (metric != NULL) {
                        /* Declared limited BT.709 decode differs from full BT.601 target. */
                        CHECK(metric->b_value > 5.0);
                    }
                }
            }
            mem_free(arm_a2);
            mem_free(arm_b2);
        }
        mem_free(full_ideal);
        mem_free(full_wrong);
        mem_free(conf_ideal);
        mem_free(conf_wrong);
        mem_free(ref_full);
    }

    free(rgb_ideal);
    free(rgb_wrong);
    free(target);
}

static void test_target_and_reference_failures(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;
    uint32_t x;
    uint32_t y;

    /* Missing / invalid / not opened reference. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = false;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_reference:full_color");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    (void)snprintf(fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason,
                   sizeof(fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason), "target mismatch capture");
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_reference:full_color:target mismatch capture");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_not_opened:full_color");
    standard_fixture_free(&fx);

    /* Wrong reference format/frames/dims/read failure/invalid view. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(bad != NULL);
        if (bad != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_reference:full_color");
        }
        mem_free(bad);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad = mem_create_rgb24(W, H, 2u, 2u, W * 3u, 0u);
        CHECK(bad != NULL);
        if (bad != NULL) {
            for (x = 0u; x < 2u; ++x) {
                memcpy(bad->plane0[x], fx.target_rgb, (size_t)W * (size_t)H * 3u);
            }
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_reference:full_color");
        }
        mem_free(bad);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        CHECK(bad != NULL);
        if (bad != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch:reference_dimensions");
        }
        mem_free(bad);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad = mem_create_rgb24(W, H, 0u, 1u, W * 3u, 0u);
        CHECK(bad != NULL);
        if (bad != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "reference_read_failed");
        }
        mem_free(bad);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.ref->view_stride_y = W * 3u - 3u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_reference_frame");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.ref->view_width = 16u;
    fx.ref->view_height = 16u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "ab_mismatch:reference_frame");
    standard_fixture_free(&fx);

    /* Degenerate flat target. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    memset(fx.target_rgb, 128, (size_t)W * (size_t)H * 3u);
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_degenerate:full_color:flat_target");
    standard_fixture_free(&fx);

    /* Target primary has no chroma evidence (neutral primary). */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    for (y = 0u; y < H; ++y) {
        for (x = 0u; x < PR_W; ++x) {
            set_rgb(fx.target_rgb, W, PR_X + x, y, 128u, 128u, 128u);
        }
    }
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_degenerate:full_color:no_target_chroma_evidence");
    standard_fixture_free(&fx);

    /* Guard lacks dark endpoint. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    for (y = GD_Y; y < GD_Y + GD_H; ++y) {
        for (x = GD_X; x < GD_X + GD_W; ++x) {
            set_rgb(fx.target_rgb, W, x, y, 120u, 120u, 120u);
        }
    }
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "guard_evidence_missing:range_guard:no_dark_endpoint");
    standard_fixture_free(&fx);

    /* Guard lacks bright endpoint. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    for (y = GD_Y; y < GD_Y + GD_H; ++y) {
        for (x = GD_X; x < GD_X + GD_W; ++x) {
            uint8_t level = (x < GD_X + GD_W / 2u) ? 0u : 120u;
            set_rgb(fx.target_rgb, W, x, y, level, level, level);
        }
    }
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "guard_evidence_missing:range_guard:no_bright_endpoint");
    standard_fixture_free(&fx);

    /* Guard lacks neutral pixels (all chromatic dark/bright pixels). */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    for (y = GD_Y; y < GD_Y + GD_H; ++y) {
        for (x = GD_X; x < GD_X + GD_W; ++x) {
            if (((x - GD_X) / (GD_W / 2u)) == 0u) {
                set_rgb(fx.target_rgb, W, x, y, 40u, 0u, 0u);
            } else {
                set_rgb(fx.target_rgb, W, x, y, 255u, 255u, 180u);
            }
        }
    }
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "guard_evidence_missing:range_guard:no_neutral_pixels");
    standard_fixture_free(&fx);
}

static void test_misalignment_and_roi_failures(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.switch_confirmed = false;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "switch_not_confirmed");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *other = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(other != NULL);
        if (other != NULL) {
            mem_copy_frame(other, 0u, fx.ideal_b, 0u);
            fx.input.arm_b = &other->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: range");
        }
        mem_free(other);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *other = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT601, 0u);
        CHECK(other != NULL);
        if (other != NULL) {
            mem_copy_frame(other, 0u, fx.ideal_b, 0u);
            fx.input.arm_b = &other->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: matrix");
        }
        mem_free(other);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *other = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED,
                                            ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(other != NULL);
        if (other != NULL) {
            fx.input.arm_b = &other->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: dimensions");
        }
        mem_free(other);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.frame_count = 2u;
    fx.manifest.arm_a.frames = 2u;
    fx.manifest.arm_b.frames = 2u;
    {
        mem_source *a2 = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        mem_source *b2 = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(a2 != NULL && b2 != NULL);
        if (a2 != NULL && b2 != NULL) {
            mem_copy_frame(a2, 0u, fx.ideal_b, 0u);
            mem_copy_frame(b2, 0u, fx.ideal_b, 0u);
            fx.input.arm_a = &a2->base;
            fx.input.arm_b = &b2->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_frame_count:expected_1:got=2");
        }
        mem_free(a2);
        mem_free(b2);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *rgb_a = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0u);
        mem_source *rgb_b = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0u);
        CHECK(rgb_a != NULL && rgb_b != NULL);
        if (rgb_a != NULL && rgb_b != NULL) {
            fx.input.arm_a = &rgb_a->base;
            fx.input.arm_b = &rgb_b->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_format:expected_nv12");
        }
        mem_free(rgb_a);
        mem_free(rgb_b);
    }
    standard_fixture_free(&fx);

    /* Missing / wrong-role / too-small ROIs. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.roi_count = 1u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:range_guard");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    (void)snprintf(fx.manifest.rois[0].name, sizeof(fx.manifest.rois[0].name), "other_bars");
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:color_bars");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    (void)snprintf(fx.manifest.rois[1].name, sizeof(fx.manifest.rois[1].name), "other_guard");
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:range_guard");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[0].role = ISP_EVAL_ROI_GUARD;
    fx.manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "roi_role_invalid:color_bars:expected_primary");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[1].width = 1u;
    fx.manifest.rois[1].height = 1u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "roi_too_small:range_guard");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[0].x = W;
    fx.manifest.rois[0].y = 0u;
    fx.manifest.rois[0].width = 4u;
    fx.manifest.rois[0].height = 4u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_roi:");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.arm_a->view_range = ISP_EVAL_RANGE_FULL;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "frame_metadata_mismatch");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.arm_a->view_width = 30u;
    fx.arm_a->view_height = 16u;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "frame_view_mismatch");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *empty_a = mem_create_nv12(W, H, 0u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                              0u);
        CHECK(empty_a != NULL);
        if (empty_a != NULL) {
            fx.input.arm_a = &empty_a->base;
            CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "source_eof_before_expected_frame");
        }
        mem_free(empty_a);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.input.arm_a = NULL;
    CHECK(eval_ct(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_source:arm_a");
    standard_fixture_free(&fx);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_color_transform(NULL, &result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    err.message[0] = '\0';
    CHECK(isp_eval_eval_color_transform(&fx.input, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

static void test_boundary_and_stride(void)
{
    standard_fixture compact;
    isp_eval_module_result res_compact;
    isp_eval_error err;
    uint32_t x;
    uint32_t y;

    if (!standard_fixture_init(&compact, false)) {
        CHECK(0);
        return;
    }
    CHECK(eval_ct(&compact, &res_compact, &err) == ISP_EVAL_OK);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* Padded strides with different sentinel padding must give identical metrics. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ref;
        uint8_t *rgb_wrong;
        uint8_t *rgb_ideal;
        isp_eval_module_result res_padded;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        arm_a = mem_create_nv12(W, H, 1u, 1u, 44u, 40u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xFFu);
        arm_b = mem_create_nv12(W, H, 1u, 1u, 40u, 36u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x00u);
        ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x11u);
        rgb_wrong = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ref != NULL && rgb_wrong != NULL && rgb_ideal != NULL);
        if (arm_a != NULL && arm_b != NULL && ref != NULL && rgb_wrong != NULL && rgb_ideal != NULL) {
            build_ct_wrong_image(rgb_wrong, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            build_ct_ideal_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            mem_encode_rgb_image(arm_a, 0u, rgb_wrong);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            memcpy(ref->plane0[0], compact.target_rgb, (size_t)W * (size_t)H * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_transform(&input, &res_padded, &err) == ISP_EVAL_OK);
            CHECK(res_padded.verdict == res_compact.verdict);
            CHECK(res_padded.side_effect_status == res_compact.side_effect_status);
            CHECK(res_padded.metric_count == res_compact.metric_count);
            {
                size_t i;
                for (i = 0u; i < res_compact.metric_count; ++i) {
                    CHECK_NEAR(res_padded.metrics[i].a_value, res_compact.metrics[i].a_value, 1e-12);
                    CHECK_NEAR(res_padded.metrics[i].b_value, res_compact.metrics[i].b_value, 1e-12);
                }
            }
        }
        free(rgb_wrong);
        free(rgb_ideal);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ref);
    }
    standard_fixture_free(&compact);

    /* Bottom-right edge ROI + odd origin/size ROI on 16x16. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t *rgb_ideal;
        uint8_t *rgb_wrong;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, 16u, 16u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 8u, 8u, 8u, 8u, 0u, 0u, 8u, 8u);
        arm_a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ideal = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        rgb_ideal = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        rgb_wrong = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
              rgb_wrong != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
            rgb_wrong != NULL) {
            for (y = 0u; y < 16u; ++y) {
                for (x = 0u; x < 16u; ++x) {
                    if (x >= 8u && y >= 8u) {
                        static const uint8_t colors[4][3] = {{200u, 40u, 40u},
                                                             {40u, 180u, 40u},
                                                             {40u, 40u, 200u},
                                                             {200u, 190u, 40u}};
                        uint32_t band = ((x - 8u) * 4u) / 8u;
                        if (band > 3u) {
                            band = 3u;
                        }
                        set_rgb(rgb_ideal, 16u, x, y, colors[band][0], colors[band][1], colors[band][2]);
                        set_rgb(rgb_wrong, 16u, x, y, (uint8_t)(255u - colors[band][0]),
                                (uint8_t)(255u - colors[band][1]), (uint8_t)(255u - colors[band][2]));
                    } else if (x < 8u && y < 8u) {
                        static const uint8_t steps[4] = {0u, 64u, 192u, 255u};
                        uint32_t band = (x * 4u) / 8u;
                        uint8_t level = steps[band > 3u ? 3u : band];
                        set_rgb(rgb_ideal, 16u, x, y, level, level, level);
                        set_rgb(rgb_wrong, 16u, x, y, level, level, level);
                    } else {
                        set_rgb(rgb_ideal, 16u, x, y, 128u, 128u, 128u);
                        set_rgb(rgb_wrong, 16u, x, y, 128u, 128u, 128u);
                    }
                }
            }
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_a, 0u, rgb_wrong);
            mem_frame_to_rgb(ideal, 0u, rgb_ideal);
            memcpy(ref->plane0[0], rgb_ideal, (size_t)16u * 16u * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_ideal);
        free(rgb_wrong);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }

    /* Odd-origin/size ROI. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t *rgb_ideal;
        uint8_t *rgb_wrong;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, 16u, 16u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 5u, 5u, 7u, 5u, 0u, 9u, 9u, 7u);
        arm_a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ideal = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        rgb_ideal = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        rgb_wrong = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
              rgb_wrong != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
            rgb_wrong != NULL) {
            for (y = 0u; y < 16u; ++y) {
                for (x = 0u; x < 16u; ++x) {
                    if (x >= 5u && x < 12u && y >= 5u && y < 10u) {
                        set_rgb(rgb_ideal, 16u, x, y, 200u, 40u, 40u);
                        set_rgb(rgb_wrong, 16u, x, y, 40u, 40u, 200u);
                    } else if (x < 9u && y >= 9u && y < 16u) {
                        uint8_t level = (x < 3u) ? 0u : ((x < 6u) ? 128u : 255u);
                        set_rgb(rgb_ideal, 16u, x, y, level, level, level);
                        set_rgb(rgb_wrong, 16u, x, y, level, level, level);
                    } else {
                        set_rgb(rgb_ideal, 16u, x, y, 128u, 128u, 128u);
                        set_rgb(rgb_wrong, 16u, x, y, 128u, 128u, 128u);
                    }
                }
            }
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_a, 0u, rgb_wrong);
            mem_frame_to_rgb(ideal, 0u, rgb_ideal);
            memcpy(ref->plane0[0], rgb_ideal, (size_t)16u * 16u * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_ideal);
        free(rgb_wrong);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }

    /* Minimal 4-pixel ROIs (2x2) on 4x4 frame. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t *rgb_ideal;
        uint8_t *rgb_wrong;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, 4u, 4u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 0u, 0u, 2u, 2u, 2u, 2u, 2u, 2u);
        arm_a = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ideal = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(4u, 4u, 1u, 1u, 4u * 3u, 0u);
        rgb_ideal = (uint8_t *)malloc((size_t)4u * 4u * 3u);
        rgb_wrong = (uint8_t *)malloc((size_t)4u * 4u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
              rgb_wrong != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
            rgb_wrong != NULL) {
            static const uint8_t pc[4][3] = {{200u, 40u, 40u},
                                             {40u, 180u, 40u},
                                             {40u, 40u, 200u},
                                             {200u, 190u, 40u}};
            uint32_t k = 0u;
            for (y = 0u; y < 4u; ++y) {
                for (x = 0u; x < 4u; ++x) {
                    if (x < 2u && y < 2u) {
                        set_rgb(rgb_ideal, 4u, x, y, pc[k][0], pc[k][1], pc[k][2]);
                        set_rgb(rgb_wrong, 4u, 2u * 0u + x, y, (uint8_t)(255u - pc[k][0]),
                                (uint8_t)(255u - pc[k][1]), (uint8_t)(255u - pc[k][2]));
                        ++k;
                    } else if (x >= 2u && y >= 2u) {
                        uint32_t q = (y - 2u) * 2u + (x - 2u);
                        uint8_t level = q == 0u ? 0u : (q == 1u ? 255u : 128u);
                        set_rgb(rgb_ideal, 4u, x, y, level, level, level);
                        set_rgb(rgb_wrong, 4u, x, y, level, level, level);
                    } else {
                        set_rgb(rgb_ideal, 4u, x, y, 128u, 128u, 128u);
                        set_rgb(rgb_wrong, 4u, x, y, 128u, 128u, 128u);
                    }
                }
            }
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_a, 0u, rgb_wrong);
            mem_frame_to_rgb(ideal, 0u, rgb_ideal);
            memcpy(ref->plane0[0], rgb_ideal, (size_t)4u * 4u * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_ideal);
        free(rgb_wrong);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }
}

static void test_warmup_skip(void)
{
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    mem_source *arm_a;
    mem_source *arm_b;
    mem_source *ideal;
    mem_source *ref;
    isp_eval_module_result result;
    isp_eval_error err;
    uint8_t *rgb_ideal;
    uint8_t *rgb_wrong;
    uint8_t *target;

    manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TRANSFORM, W, H, 1u, 1u, 1u, ISP_EVAL_RANGE_LIMITED,
                  ISP_EVAL_MATRIX_BT709);
    manifest.arm_a.frames = 2u;
    manifest.arm_b.frames = 2u;
    manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    arm_a = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
    arm_b = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
    ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
    ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_wrong = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    target = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
          rgb_wrong != NULL && target != NULL);
    if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
        rgb_wrong != NULL && target != NULL) {
        build_ct_ideal_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        build_ct_wrong_image(rgb_wrong, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        mem_encode_rgb_image(ideal, 0u, rgb_ideal);
        mem_frame_to_rgb(ideal, 0u, target);
        memcpy(ref->plane0[0], target, (size_t)W * (size_t)H * 3u);
        mem_fill_region(arm_a, 0u, 0u, 0u, W, H, 235u, 16u, 240u);
        mem_fill_region(arm_b, 0u, 0u, 0u, W, H, 16u, 240u, 16u);
        mem_encode_rgb_image(arm_a, 1u, rgb_wrong);
        mem_encode_rgb_image(arm_b, 1u, rgb_ideal);
        input_init(&input, &manifest, arm_a, arm_b, ref);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_eval_color_transform(&input, &result, &err) == ISP_EVAL_OK);
        CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        {
            const isp_eval_metric_result *metric = find_metric(&result, "target_rgb_error");
            CHECK(metric != NULL);
            if (metric != NULL) {
                CHECK_NEAR(metric->b_value, 0.0, 1e-9);
            }
        }
    }
    free(rgb_ideal);
    free(rgb_wrong);
    free(target);
    mem_free(arm_a);
    mem_free(arm_b);
    mem_free(ideal);
    mem_free(ref);
}

int main(void)
{
    test_improvement_clean();
    test_no_change_and_reverse();
    test_guard_cost_clip_endpoint_cast();
    test_uv_swap_and_brighten_guardrails();
    test_declared_range_and_matrix_conversion();
    test_target_and_reference_failures();
    test_misalignment_and_roi_failures();
    test_boundary_and_stride();
    test_warmup_skip();

    if (g_failures != 0) {
        printf("color_transform test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("color_transform test: %d checks passed\n", g_checks);
    return 0;
}
