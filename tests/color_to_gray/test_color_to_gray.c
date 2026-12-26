#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/isp_eval.h"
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
/* Minimal in-memory NV12/RGB24 sources (no dependency on src/io).           */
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
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_color_to_gray_test");
    m->module = module;
    (void)snprintf(m->scene, sizeof(m->scene), "color_bars_to_gray_steps");
    (void)snprintf(m->source_id, sizeof(m->source_id), "unit-fixture");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frame %lu", (unsigned long)start_frame);
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "color_to_gray=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "color_to_gray=on");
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
    manifest_add_roi(m, "gray_steps", gd_x, gd_y, gd_w, gd_h, ISP_EVAL_ROI_GUARD);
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
    CHECK(result->metric_count == 11u);
    for (i = 0u; i < result->metric_count; ++i) {
        CHECK(!result->metrics[i].valid);
        CHECK(result->metrics[i].invalid_reason[0] != '\0');
    }
}

static void build_gray_bars_image(uint8_t *rgb, uint32_t width, uint32_t height, uint32_t pr_x, uint32_t pr_y,
                                  uint32_t pr_w, uint32_t pr_h, uint32_t gd_x, uint32_t gd_y, uint32_t gd_w,
                                  uint32_t gd_h)
{
    static const uint8_t primary_levels[4] = {60u, 110u, 170u, 220u};
    static const uint8_t guard_levels[4] = {32u, 96u, 160u, 224u};
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            uint8_t level = 128u;

            if (x >= pr_x && x < pr_x + pr_w && y >= pr_y && y < pr_y + pr_h) {
                uint32_t band = ((x - pr_x) * 4u) / pr_w;
                if (band > 3u) {
                    band = 3u;
                }
                level = primary_levels[band];
            } else if (x >= gd_x && x < gd_x + gd_w && y >= gd_y && y < gd_y + gd_h) {
                uint32_t band = ((x - gd_x) * 4u) / gd_w;
                if (band > 3u) {
                    band = 3u;
                }
                level = guard_levels[band];
            }
            set_rgb(rgb, width, x, y, level, level, level);
        }
    }
}

static void build_colored_bars_image(uint8_t *rgb, uint32_t width, uint32_t height, uint32_t pr_x, uint32_t pr_y,
                                     uint32_t pr_w, uint32_t pr_h, uint32_t gd_x, uint32_t gd_y, uint32_t gd_w,
                                     uint32_t gd_h)
{
    static const uint8_t colors[4][3] = {{200u, 50u, 50u},
                                         {50u, 180u, 50u},
                                         {50u, 50u, 200u},
                                         {200u, 190u, 50u}};
    uint32_t x;
    uint32_t y;

    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            uint32_t band = 0u;

            if (x >= pr_x && x < pr_x + pr_w && y >= pr_y && y < pr_y + pr_h) {
                band = ((x - pr_x) * 4u) / pr_w;
            } else if (x >= gd_x && x < gd_x + gd_w && y >= gd_y && y < gd_y + gd_h) {
                band = ((x - gd_x) * 4u) / gd_w;
            }
            if (band > 3u) {
                band = 3u;
            }
            set_rgb(rgb, width, x, y, colors[band][0], colors[band][1], colors[band][2]);
        }
    }
}

static void build_target_from_ref_frame(const mem_source *ideal_b, uint32_t frame, uint8_t *target_rgb)
{
    (void)mem_frame_to_rgb(ideal_b, frame, target_rgb);
}

/* Standard fixture: 32x16 limited BT.709, primary color_bars 16x16, guard
 * gray_steps 16x16. ideal_b is neutral gray target; arm A is colored bars. */
typedef struct standard_fixture {
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    mem_source *arm_a;
    mem_source *arm_b;
    mem_source *ref;
    mem_source *ideal_b;
    uint8_t *target_rgb;
} standard_fixture;

static bool standard_fixture_init(standard_fixture *fx, bool arm_b_colored)
{
    uint8_t *rgb_a;
    uint8_t *rgb_ideal;

    memset(fx, 0, sizeof(*fx));
    manifest_init(&fx->manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                  ISP_EVAL_MATRIX_BT709);
    manifest_default_rois(&fx->manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    fx->arm_a = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
    fx->arm_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
    fx->ideal_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
    fx->ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
    fx->target_rgb = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_a = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    if (fx->arm_a == NULL || fx->arm_b == NULL || fx->ideal_b == NULL || fx->ref == NULL ||
        fx->target_rgb == NULL || rgb_a == NULL || rgb_ideal == NULL) {
        free(rgb_a);
        free(rgb_ideal);
        return false;
    }
    build_gray_bars_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    mem_encode_rgb_image(fx->ideal_b, 0u, rgb_ideal);
    build_target_from_ref_frame(fx->ideal_b, 0u, fx->target_rgb);
    memcpy(fx->ref->plane0[0], fx->target_rgb, (size_t)W * (size_t)H * 3u);
    if (arm_b_colored) {
        build_colored_bars_image(rgb_a, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        mem_encode_rgb_image(fx->arm_a, 0u, rgb_a);
        mem_encode_rgb_image(fx->arm_b, 0u, rgb_a);
    } else {
        build_colored_bars_image(rgb_a, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        mem_encode_rgb_image(fx->arm_a, 0u, rgb_a);
        mem_copy_frame(fx->arm_b, 0u, fx->ideal_b, 0u);
    }
    input_init(&fx->input, &fx->manifest, fx->arm_a, fx->arm_b, fx->ref);
    free(rgb_a);
    free(rgb_ideal);
    return true;
}

static void standard_fixture_free(standard_fixture *fx)
{
    free(fx->target_rgb);
    mem_free(fx->arm_a);
    mem_free(fx->arm_b);
    mem_free(fx->ref);
    mem_free(fx->ideal_b);
}

static isp_eval_status eval_c2g(const standard_fixture *fx, isp_eval_module_result *result, isp_eval_error *err)
{
    isp_eval_error_clear(err);
    return isp_eval_eval_color_to_gray(&fx->input, result, err);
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

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_MODULE_COLOR_TO_GRAY);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_HAS(result.verdict_reason, "target_improved");
    CHECK_HAS(result.side_effect_note, "gray_steps_preserved:");
    CHECK(result.metric_count == 11u);

    check_metric_spec(&result, "target_gray_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "primary_chroma_residual", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "primary_luma_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "primary_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "code8");
    check_metric_spec(&result, "primary_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "% pixels");
    check_metric_spec(&result, "guard_target_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_luma_error", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "code8");
    check_metric_spec(&result, "guard_step_detail", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER,
                      "code8/px");
    check_metric_spec(&result, "guard_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                      "% pixels");
    check_metric_spec(&result, "guard_chroma_residual", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    check_metric_spec(&result, "guard_mean_luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "code8");
    {
        size_t i;
        for (i = 0u; i < result.metric_count; ++i) {
            CHECK(result.metrics[i].valid);
            CHECK(result.metrics[i].invalid_reason[0] == '\0');
        }
    }
    metric = find_metric(&result, "target_gray_error");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->a_value > 40.0);
        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
        CHECK(isp_eval_metric_delta(metric) < 0.0);
    }
    metric = find_metric(&result, "primary_chroma_residual");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->a_value > 20.0);
        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
    }
    metric = find_metric(&result, "guard_target_error");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->a_value > metric->b_value);
        CHECK_NEAR(metric->b_value, 0.0, 1e-9);
    }
    metric = find_metric(&result, "guard_step_detail");
    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->a_value > 0.0);
        CHECK(metric->b_value > 0.0);
    }
    standard_fixture_free(&fx);
}

static void test_no_change_and_reverse(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;
    size_t i;

    /* A == B (identical colored arms) -> no significant change, clean side effect. */
    if (!standard_fixture_init(&fx, true)) {
        CHECK(0);
        return;
    }
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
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

    /* Original reverse fixture (A pixel-identical to target) is now an
     * explicit self-referential-reference negative: unverified. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        uint8_t *rgb_colored = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        mem_source *colored = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                              0x33u);
        CHECK(rgb_colored != NULL && colored != NULL);
        if (rgb_colored != NULL && colored != NULL) {
            build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            mem_encode_rgb_image(colored, 0u, rgb_colored);
            mem_copy_frame(fx.arm_a, 0u, fx.ideal_b, 0u);
            mem_copy_frame(fx.arm_b, 0u, colored, 0u);
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "reference_equals_input:full_color:frame=0");
        }
        free(rgb_colored);
        mem_free(colored);
    }
    standard_fixture_free(&fx);

    /* Rebuilt reverse with an independent target: A is a reasonable neutral
     * scene shifted +12 code8 from target (not equal, valid target/guard),
     * B is the far colored bars; B is truly worse and all metrics are valid. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        size_t rgb_bytes = (size_t)W * (size_t)H * 3u;
        uint8_t *rgb_near = (uint8_t *)malloc(rgb_bytes);
        uint8_t *rgb_colored = (uint8_t *)malloc(rgb_bytes);
        mem_source *colored = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                              0x33u);
        CHECK(rgb_near != NULL && rgb_colored != NULL && colored != NULL);
        if (rgb_near != NULL && rgb_colored != NULL && colored != NULL) {
            size_t i;
            for (i = 0u; i < rgb_bytes; ++i) {
                int v = (int)fx.target_rgb[i] + 12;
                rgb_near[i] = (uint8_t)(v > 255 ? 255 : v);
            }
            mem_encode_rgb_image(fx.arm_a, 0u, rgb_near);
            build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            mem_encode_rgb_image(colored, 0u, rgb_colored);
            mem_copy_frame(fx.arm_b, 0u, colored, 0u);
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
            CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
            CHECK_HAS(result.verdict_reason, "target_outcome_worse");
            {
                const isp_eval_metric_result *metric = find_metric(&result, "target_gray_error");
                CHECK(metric != NULL);
                if (metric != NULL) {
                    CHECK(metric->valid);
                    CHECK(metric->b_value > metric->a_value);
                    CHECK(metric->a_value > 0.0);
                }
            }
        }
        free(rgb_near);
        free(rgb_colored);
        mem_free(colored);
    }
    standard_fixture_free(&fx);
}

static void test_cost_clipping_and_step_loss(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    /* Primary improves to target, but guard is crushed to black -> clipping cost. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    mem_copy_frame(fx.arm_a, 0u, fx.ideal_b, 0u);
    mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
    /* A primary wrong (colored), A guard ideal; B primary ideal, B guard crushed. */
    {
        uint8_t *rgb_colored = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        mem_source *colored = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                              0x44u);
        CHECK(rgb_colored != NULL && colored != NULL);
        if (rgb_colored != NULL && colored != NULL) {
            mem_copy_frame(colored, 0u, fx.ideal_b, 0u);
            build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            /* Encode colored image only in primary area by copying guard back from ideal. */
            {
                uint8_t *rgb_tmp = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
                CHECK(rgb_tmp != NULL);
                if (rgb_tmp != NULL) {
                    uint32_t y;
                    memcpy(rgb_tmp, rgb_colored, (size_t)W * (size_t)H * 3u);
                    for (y = 0u; y < H; ++y) {
                        memcpy(rgb_tmp + ((size_t)y * W + PR_X) * 3u,
                               fx.target_rgb + ((size_t)y * W + PR_X) * 3u, (size_t)PR_W * 3u);
                    }
                    mem_encode_rgb_image(colored, 0u, rgb_tmp);
                    free(rgb_tmp);
                }
            }
            /* That produced colored guard + neutral primary; flip: colored primary, neutral guard. */
            {
                uint8_t *rgb_fix = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
                CHECK(rgb_fix != NULL);
                if (rgb_fix != NULL) {
                    uint32_t y;
                    memcpy(rgb_fix, rgb_colored, (size_t)W * (size_t)H * 3u);
                    for (y = 0u; y < H; ++y) {
                        memcpy(rgb_fix + ((size_t)y * W + GD_X) * 3u,
                               fx.target_rgb + ((size_t)y * W + GD_X) * 3u, (size_t)GD_W * 3u);
                    }
                    mem_encode_rgb_image(colored, 0u, rgb_fix);
                    free(rgb_fix);
                }
            }
            mem_copy_frame(fx.arm_a, 0u, colored, 0u);
            mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
            mem_fill_region(fx.arm_b, 0u, GD_X, GD_Y, GD_W, GD_H, 16u, 128u, 128u);
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
            CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
            CHECK_HAS(result.side_effect_note, "side_effect_cost:");
            CHECK_HAS(result.side_effect_note, "guard_clip_increase_pp");
            {
                const isp_eval_metric_result *clip = find_metric(&result, "guard_clip_pct");
                CHECK(clip != NULL);
                if (clip != NULL) {
                    CHECK(clip->a_value < 1.0);
                    CHECK(clip->b_value > 90.0);
                }
            }
        }
        free(rgb_colored);
        mem_free(colored);
    }
    standard_fixture_free(&fx);

    /* Guard flattened to mid-gray (no clipping) -> step hierarchy / level cost. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        uint8_t *rgb_colored = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        mem_source *colored = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709,
                                              0x45u);
        CHECK(rgb_colored != NULL && colored != NULL);
        if (rgb_colored != NULL && colored != NULL) {
            uint32_t y;
            build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            /* Neutral guard for A, colored primary. */
            for (y = 0u; y < H; ++y) {
                memcpy(rgb_colored + ((size_t)y * W + GD_X) * 3u,
                       fx.target_rgb + ((size_t)y * W + GD_X) * 3u, (size_t)GD_W * 3u);
            }
            mem_encode_rgb_image(colored, 0u, rgb_colored);
            mem_copy_frame(fx.arm_a, 0u, colored, 0u);
            mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
            mem_fill_region(fx.arm_b, 0u, GD_X, GD_Y, GD_W, GD_H, 124u, 128u, 128u);
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
            CHECK_HAS(result.side_effect_note, "guard_step_detail_loss");
            {
                const isp_eval_metric_result *detail = find_metric(&result, "guard_step_detail");
                CHECK(detail != NULL);
                if (detail != NULL) {
                    CHECK(detail->a_value > 1.0);
                    CHECK(detail->b_value < 0.1);
                }
            }
        }
        free(rgb_colored);
        mem_free(colored);
    }
    standard_fixture_free(&fx);
}

static void test_blind_desaturation_and_brighten(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    /* Blind uniform desaturation: primary error appears to drop, but guard
     * gray steps are destroyed -> cost, never clean improved. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        uint8_t *rgb_a = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        CHECK(rgb_a != NULL);
        if (rgb_a != NULL) {
            uint32_t y;
            build_colored_bars_image(rgb_a, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            /* A guard matches target; A primary remains colored. */
            for (y = 0u; y < H; ++y) {
                memcpy(rgb_a + ((size_t)y * W + GD_X) * 3u,
                       fx.target_rgb + ((size_t)y * W + GD_X) * 3u, (size_t)GD_W * 3u);
            }
            mem_encode_rgb_image(fx.arm_a, 0u, rgb_a);
            /* B is uniform mid-gray everywhere (blind desaturation). */
            mem_copy_frame(fx.arm_b, 0u, fx.ideal_b, 0u);
            mem_fill_region(fx.arm_b, 0u, 0u, 0u, W, H, 146u, 128u, 128u);
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
            CHECK_HAS(result.verdict_reason, "anti_misjudgment:luma_error_regression");
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
            CHECK_HAS(result.side_effect_note, "guard_target_error_increase");
        }
        free(rgb_a);
    }
    standard_fixture_free(&fx);

    /* Blind brighten of colored bars (same chroma, higher Y): target error
     * drops due to brightness shift only while chroma remains saturated ->
     * anti_misjudgment -> unverified, never improved. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        uint8_t *rgb_ideal;
        uint8_t *rgb_target;
        uint32_t y;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        arm_a = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
        arm_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
        ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
        ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
        rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        rgb_target = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
              rgb_target != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_ideal != NULL &&
            rgb_target != NULL) {
            build_gray_bars_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_frame_to_rgb(ideal, 0u, rgb_target);
            /* Target primary neutral 150; guard = neutral gray steps. */
            for (y = 0u; y < H; ++y) {
                uint32_t x;
                for (x = 0u; x < PR_W; ++x) {
                    set_rgb(rgb_target, W, PR_X + x, y, 150u, 150u, 150u);
                }
            }
            memcpy(ref->plane0[0], rgb_target, (size_t)W * (size_t)H * 3u);
            /* Guard: neutral ideal steps in both arms. */
            mem_encode_rgb_image(arm_a, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            /* Primary: same chroma, A dark Y=40, B bright Y=200 (blind brighten). */
            mem_fill_region(arm_a, 0u, PR_X, PR_Y, PR_W, PR_H, 40u, 180u, 100u);
            mem_fill_region(arm_b, 0u, PR_X, PR_Y, PR_W, PR_H, 200u, 180u, 100u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
            CHECK(result.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
            CHECK_HAS(result.verdict_reason, "anti_misjudgment:chroma_not_neutralized");
            {
                const isp_eval_metric_result *metric = find_metric(&result, "target_gray_error");
                CHECK(metric != NULL);
                if (metric != NULL) {
                    CHECK(metric->b_value < metric->a_value);
                }
            }
        }
        free(rgb_ideal);
        free(rgb_target);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }
}

static void test_blind_darken_luma_regression(void)
{
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    mem_source *arm_a;
    mem_source *arm_b;
    mem_source *ideal;
    mem_source *ref;
    isp_eval_module_result result;
    isp_eval_error err;
    uint8_t *rgb_a;
    uint8_t *rgb_b;
    uint8_t *rgb_ideal;
    uint32_t x;
    uint32_t y;

    manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                  ISP_EVAL_MATRIX_BT709);
    manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    arm_a = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
    arm_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
    ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
    ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
    rgb_a = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_b = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_a != NULL && rgb_b != NULL &&
          rgb_ideal != NULL);
    if (arm_a == NULL || arm_b == NULL || ideal == NULL || ref == NULL || rgb_a == NULL || rgb_b == NULL ||
        rgb_ideal == NULL) {
        free(rgb_a);
        free(rgb_b);
        free(rgb_ideal);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
        return;
    }
    build_gray_bars_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    mem_encode_rgb_image(ideal, 0u, rgb_ideal);
    mem_frame_to_rgb(ideal, 0u, rgb_a);
    for (y = 0u; y < H; ++y) {
        for (x = 0u; x < PR_W; ++x) {
            uint32_t px = PR_X + x;
            /* A primary: saturated warm color with luma near 150; B neutral dark 100. */
            set_rgb(rgb_a, W, px, y, 255u, 150u, 45u);
        }
    }
    memcpy(rgb_b, rgb_a, (size_t)W * (size_t)H * 3u);
    for (y = 0u; y < H; ++y) {
        for (x = 0u; x < PR_W; ++x) {
            set_rgb(rgb_b, W, PR_X + x, y, 100u, 100u, 100u);
        }
    }
    mem_encode_rgb_image(arm_a, 0u, rgb_a);
    mem_encode_rgb_image(arm_b, 0u, rgb_b);
    /* Target primary 150, guard = ideal converted steps. */
    memcpy(rgb_ideal, rgb_a, (size_t)W * (size_t)H * 3u);
    for (y = 0u; y < H; ++y) {
        for (x = 0u; x < PR_W; ++x) {
            set_rgb(rgb_ideal, W, PR_X + x, y, 150u, 150u, 150u);
        }
    }
    memcpy(ref->plane0[0], rgb_ideal, (size_t)W * (size_t)H * 3u);
    input_init(&input, &manifest, arm_a, arm_b, ref);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_HAS(result.verdict_reason, "anti_misjudgment:luma_error_regression");
    {
        const isp_eval_metric_result *metric = find_metric(&result, "target_gray_error");
        CHECK(metric != NULL);
        if (metric != NULL) {
            CHECK(metric->b_value < metric->a_value);
        }
    }
    free(rgb_a);
    free(rgb_b);
    free(rgb_ideal);
    mem_free(arm_a);
    mem_free(arm_b);
    mem_free(ideal);
    mem_free(ref);
}

static void test_target_evidence_and_reference_failures(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;
    uint32_t x;
    uint32_t y;

    /* Missing reference: present=false -> shared missing_reference reason. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = false;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_reference:full_color");
    standard_fixture_free(&fx);

    /* valid=no with reason -> invalid_reference:full_color:<reason>. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    (void)snprintf(fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason,
                   sizeof(fx.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason), "bad target capture");
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_reference:full_color:bad target capture");
    standard_fixture_free(&fx);

    /* valid=yes declared but source pointer not opened (NULL). */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_not_opened:full_color");
    standard_fixture_free(&fx);

    /* Reference wrong format (NV12 instead of PPM/RGB24). */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad_ref = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(bad_ref != NULL);
        if (bad_ref != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad_ref->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_reference:full_color");
        }
        mem_free(bad_ref);
    }
    standard_fixture_free(&fx);

    /* Reference with 2 frames -> unsupported_reference. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad_ref = mem_create_rgb24(W, H, 2u, 2u, W * 3u, 0u);
        CHECK(bad_ref != NULL);
        if (bad_ref != NULL) {
            for (x = 0u; x < 2u; ++x) {
                memcpy(bad_ref->plane0[x], fx.target_rgb, (size_t)W * (size_t)H * 3u);
            }
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad_ref->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_reference:full_color");
        }
        mem_free(bad_ref);
    }
    standard_fixture_free(&fx);

    /* Reference dimensions mismatch. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad_ref = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        CHECK(bad_ref != NULL);
        if (bad_ref != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad_ref->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch:reference_dimensions");
        }
        mem_free(bad_ref);
    }
    standard_fixture_free(&fx);

    /* Reference read failure (declared 1 frame, 0 available). */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *bad_ref = mem_create_rgb24(W, H, 0u, 1u, W * 3u, 0u);
        CHECK(bad_ref != NULL);
        if (bad_ref != NULL) {
            fx.input.refs[ISP_EVAL_REF_FULL_COLOR] = &bad_ref->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "reference_read_failed");
        }
        mem_free(bad_ref);
    }
    standard_fixture_free(&fx);

    /* Reference view invalid (stride too small) and frame dims mismatch. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.ref->view_stride_y = W * 3u - 3u;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_reference_frame");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.ref->view_width = 16u;
    fx.ref->view_height = 16u;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "ab_mismatch:reference_frame");
    standard_fixture_free(&fx);

    /* Flat constant target -> reference_degenerate flat_target. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    memset(fx.target_rgb, 128, (size_t)W * (size_t)H * 3u);
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "reference_degenerate:full_color:flat_target");
    standard_fixture_free(&fx);

    /* Non-neutral target (colored) -> invalid_reference target_not_neutral. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    build_colored_bars_image(fx.target_rgb, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_reference:full_color:target_not_neutral");
    standard_fixture_free(&fx);

    /* Guard target flat while full target varies -> guard evidence missing. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    for (y = 0u; y < H; ++y) {
        for (x = 0u; x < W; ++x) {
            if (x >= GD_X && x < GD_X + GD_W && y < GD_Y + GD_H) {
                set_rgb(fx.target_rgb, W, x, y, 128u, 128u, 128u);
            }
        }
    }
    memcpy(fx.ref->plane0[0], fx.target_rgb, (size_t)W * (size_t)H * 3u);
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "guard_evidence_missing:gray_steps:flat_target");
    standard_fixture_free(&fx);

    /* Guard target smooth shallow ramp -> insufficient step detail. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ref;
        uint8_t *rgb;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, 192u, 64u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 0u, 0u, 64u, 64u, 64u, 0u, 128u, 64u);
        arm_a = mem_create_nv12(192u, 64u, 1u, 1u, 192u, 192u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(192u, 64u, 1u, 1u, 192u, 192u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(192u, 64u, 1u, 1u, 192u * 3u, 0u);
        rgb = (uint8_t *)calloc((size_t)192u * 64u * 3u, 1u);
        CHECK(arm_a != NULL && arm_b != NULL && ref != NULL && rgb != NULL);
        if (arm_a != NULL && arm_b != NULL && ref != NULL && rgb != NULL) {
            for (y = 0u; y < 64u; ++y) {
                for (x = 0u; x < 192u; ++x) {
                    uint8_t value = 128u;
                    if (x < 64u) {
                        value = (uint8_t)(20u + x * 2u);
                    } else {
                        value = (uint8_t)(100u + ((x - 64u) * 8u) / 127u);
                    }
                    set_rgb(rgb, 192u, x, y, value, value, value);
                }
            }
            memcpy(ref->plane0[0], rgb, (size_t)192u * 64u * 3u);
            mem_encode_rgb_image(arm_a, 0u, rgb);
            mem_encode_rgb_image(arm_b, 0u, rgb);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "guard_evidence_missing:gray_steps:insufficient_target_step_detail");
        }
        free(rgb);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ref);
    }
}

static void test_misalignment_and_roi_failures(void)
{
    standard_fixture fx;
    isp_eval_module_result result;
    isp_eval_error err;

    /* switch_confirmed=no -> pair reader UNVERIFIED. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.switch_confirmed = false;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "switch_not_confirmed");
    standard_fixture_free(&fx);

    /* A/B metadata mismatches. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *full_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(full_b != NULL);
        if (full_b != NULL) {
            mem_copy_frame(full_b, 0u, fx.ideal_b, 0u);
            fx.input.arm_b = &full_b->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: range");
        }
        mem_free(full_b);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *m601_b = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT601, 0u);
        CHECK(m601_b != NULL);
        if (m601_b != NULL) {
            mem_copy_frame(m601_b, 0u, fx.ideal_b, 0u);
            fx.input.arm_b = &m601_b->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: matrix");
        }
        mem_free(m601_b);
    }
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    {
        mem_source *dim_b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED,
                                            ISP_EVAL_MATRIX_BT709, 0u);
        CHECK(dim_b != NULL);
        if (dim_b != NULL) {
            fx.input.arm_b = &dim_b->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "ab_mismatch: dimensions");
        }
        mem_free(dim_b);
    }
    standard_fixture_free(&fx);

    /* Multi-frame input -> unsupported_frame_count. */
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
            mem_copy_frame(a2, 1u, fx.ideal_b, 0u);
            mem_copy_frame(b2, 0u, fx.ideal_b, 0u);
            mem_copy_frame(b2, 1u, fx.ideal_b, 0u);
            fx.input.arm_a = &a2->base;
            fx.input.arm_b = &b2->base;
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "unsupported_frame_count:expected_1:got=2");
        }
        mem_free(a2);
        mem_free(b2);
    }
    standard_fixture_free(&fx);

    /* Non-NV12 arms -> unsupported_format. */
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
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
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
    fx.manifest.roi_count = 1u; /* only color_bars primary, missing guard */
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:gray_steps");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[0].role = ISP_EVAL_ROI_GUARD; /* color_bars wrong role */
    manifest_add_roi(&fx.manifest, "extra_primary", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY);
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "roi_role_invalid:color_bars:expected_primary");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    (void)snprintf(fx.manifest.rois[0].name, sizeof(fx.manifest.rois[0].name), "other_bars");
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:color_bars");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    (void)snprintf(fx.manifest.rois[1].name, sizeof(fx.manifest.rois[1].name), "other_steps");
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_roi:gray_steps");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "roi_role_invalid:gray_steps:expected_guard");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[0].width = 1u;
    fx.manifest.rois[0].height = 2u;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "roi_too_small:color_bars");
    standard_fixture_free(&fx);

    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.manifest.rois[1].x = W - 4u;
    fx.manifest.rois[1].y = H - 4u;
    fx.manifest.rois[1].width = 8u; /* out of bounds */
    fx.manifest.rois[1].height = 8u;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "invalid_roi:");
    standard_fixture_free(&fx);

    /* Frame view metadata mismatch vs source info. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.arm_a->view_range = ISP_EVAL_RANGE_FULL;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "frame_metadata_mismatch");
    standard_fixture_free(&fx);

    /* Frame view dims mismatch. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.arm_a->view_width = 30u;
    fx.arm_a->view_height = 16u;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "frame_view_mismatch");
    standard_fixture_free(&fx);

    /* Source ends before expected frame. */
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
            CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
            check_all_invalid_unverified(&result, "source_eof_before_expected_frame");
        }
        mem_free(empty_a);
    }
    standard_fixture_free(&fx);

    /* Missing arm source and API null arguments. */
    if (!standard_fixture_init(&fx, false)) {
        CHECK(0);
        return;
    }
    fx.input.arm_a = NULL;
    CHECK(eval_c2g(&fx, &result, &err) == ISP_EVAL_OK);
    check_all_invalid_unverified(&result, "missing_source:arm_a");
    standard_fixture_free(&fx);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_color_to_gray(NULL, &result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    err.message[0] = '\0';
    CHECK(isp_eval_eval_color_to_gray(&fx.input, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

static void test_boundary_and_stride(void)
{
    /* Compact vs padded stride with sentinel padding must give identical metrics. */
    standard_fixture compact;
    isp_eval_module_result res_compact;
    isp_eval_error err;
    uint32_t x;
    uint32_t y;

    if (!standard_fixture_init(&compact, false)) {
        CHECK(0);
        return;
    }
    CHECK(eval_c2g(&compact, &res_compact, &err) == ISP_EVAL_OK);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ref;
        uint8_t *rgb_colored;
        uint8_t *rgb_ideal;
        isp_eval_module_result res_padded;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, W, H, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        arm_a = mem_create_nv12(W, H, 1u, 1u, 44u, 40u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xFFu);
        arm_b = mem_create_nv12(W, H, 1u, 1u, 40u, 36u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x00u);
        ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x11u);
        rgb_colored = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ref != NULL && rgb_colored != NULL && rgb_ideal != NULL);
        if (arm_a != NULL && arm_b != NULL && ref != NULL && rgb_colored != NULL && rgb_ideal != NULL) {
            build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            build_gray_bars_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
            mem_encode_rgb_image(arm_a, 0u, rgb_colored);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            /* Rebuild target from compact ideal conversion (same RGB values). */
            memcpy(ref->plane0[0], compact.target_rgb, (size_t)W * (size_t)H * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &res_padded, &err) == ISP_EVAL_OK);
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
        free(rgb_colored);
        free(rgb_ideal);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ref);
    }
    standard_fixture_free(&compact);

    /* Bottom-right edge ROI and odd origin/size ROI. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t *rgb_colored;
        uint8_t *rgb_ideal;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, 16u, 16u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 8u, 8u, 8u, 8u, 0u, 0u, 8u, 8u);
        arm_a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ideal = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        rgb_colored = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        rgb_ideal = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
              rgb_ideal != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
            rgb_ideal != NULL) {
            for (y = 0u; y < 16u; ++y) {
                for (x = 0u; x < 16u; ++x) {
                    uint8_t level = 128u;
                    if (x >= 8u && y >= 8u) {
                        level = (uint8_t)(60u + ((x - 8u) * 4u) * 8u);
                    } else if (x < 8u && y < 8u) {
                        level = (uint8_t)(32u + ((x * 4u) / 8u) * 64u);
                    }
                    set_rgb(rgb_ideal, 16u, x, y, level, level, level);
                    set_rgb(rgb_colored, 16u, x, y, 200u, 50u, 50u);
                }
            }
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_a, 0u, rgb_colored);
            mem_frame_to_rgb(ideal, 0u, rgb_ideal);
            memcpy(ref->plane0[0], rgb_ideal, (size_t)16u * 16u * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_colored);
        free(rgb_ideal);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }

    /* Minimal 4-pixel ROIs (2x2) with odd origin/size ROI check on 16x16. */
    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ideal;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t *rgb_colored;
        uint8_t *rgb_ideal;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, 16u, 16u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 5u, 5u, 7u, 5u, 0u, 9u, 9u, 7u);
        arm_a = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ideal = mem_create_nv12(16u, 16u, 1u, 1u, 16u, 16u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(16u, 16u, 1u, 1u, 16u * 3u, 0u);
        rgb_colored = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        rgb_ideal = (uint8_t *)malloc((size_t)16u * 16u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
              rgb_ideal != NULL);
        if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
            rgb_ideal != NULL) {
            for (y = 0u; y < 16u; ++y) {
                for (x = 0u; x < 16u; ++x) {
                    uint8_t level = (uint8_t)(100u + ((y % 4u) * 30u));
                    set_rgb(rgb_ideal, 16u, x, y, level, level, level);
                    set_rgb(rgb_colored, 16u, x, y, 220u, 40u, 40u);
                }
            }
            mem_encode_rgb_image(ideal, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_b, 0u, rgb_ideal);
            mem_encode_rgb_image(arm_a, 0u, rgb_colored);
            mem_frame_to_rgb(ideal, 0u, rgb_ideal);
            memcpy(ref->plane0[0], rgb_ideal, (size_t)16u * 16u * 3u);
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_colored);
        free(rgb_ideal);
        mem_free(arm_a);
        mem_free(arm_b);
        mem_free(ideal);
        mem_free(ref);
    }

    {
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        mem_source *arm_a;
        mem_source *arm_b;
        mem_source *ref;
        isp_eval_module_result result;
        uint8_t target[4u * 4u * 3u];
        uint8_t *rgb_a;
        uint8_t *rgb_b;

        manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, 4u, 4u, 1u, 0u, 0u, ISP_EVAL_RANGE_LIMITED,
                      ISP_EVAL_MATRIX_BT709);
        manifest_default_rois(&manifest, 0u, 0u, 2u, 2u, 2u, 2u, 2u, 2u);
        arm_a = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        arm_b = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0u);
        ref = mem_create_rgb24(4u, 4u, 1u, 1u, 4u * 3u, 0u);
        rgb_a = (uint8_t *)malloc((size_t)4u * 4u * 3u);
        rgb_b = (uint8_t *)malloc((size_t)4u * 4u * 3u);
        CHECK(arm_a != NULL && arm_b != NULL && ref != NULL && rgb_a != NULL && rgb_b != NULL);
        if (arm_a != NULL && arm_b != NULL && ref != NULL && rgb_a != NULL && rgb_b != NULL) {
            for (y = 0u; y < 4u; ++y) {
                for (x = 0u; x < 4u; ++x) {
                    uint8_t level = (x >= 2u) ? (uint8_t)(((y % 2u) == 0u ? 40u : 200u)) : 120u;
                    set_rgb(rgb_b, 4u, x, y, level, level, level);
                    set_rgb(rgb_a, 4u, x, y, 220u, 30u, 30u);
                    set_rgb(target, 4u, x, y, level, level, level);
                }
            }
            mem_encode_rgb_image(arm_a, 0u, rgb_a);
            mem_encode_rgb_image(arm_b, 0u, rgb_b);
            /* Rebuild target from ideal B converted output. */
            {
                mem_source *ideal = mem_create_nv12(4u, 4u, 1u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED,
                                                    ISP_EVAL_MATRIX_BT709, 0u);
                CHECK(ideal != NULL);
                if (ideal != NULL) {
                    mem_encode_rgb_image(ideal, 0u, rgb_b);
                    mem_frame_to_rgb(ideal, 0u, target);
                    memcpy(ref->plane0[0], target, sizeof(target));
                }
                mem_free(ideal);
            }
            input_init(&input, &manifest, arm_a, arm_b, ref);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
            CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
            CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        }
        free(rgb_a);
        free(rgb_b);
        mem_free(arm_a);
        mem_free(arm_b);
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
    uint8_t *rgb_colored;
    uint8_t *rgb_ideal;
    uint8_t *target;

    manifest_init(&manifest, ISP_EVAL_MODULE_COLOR_TO_GRAY, W, H, 1u, 1u, 1u, ISP_EVAL_RANGE_LIMITED,
                  ISP_EVAL_MATRIX_BT709);
    manifest.arm_a.frames = 2u;
    manifest.arm_b.frames = 2u;
    manifest_default_rois(&manifest, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
    arm_a = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0xAAu);
    arm_b = mem_create_nv12(W, H, 2u, 2u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x55u);
    ideal = mem_create_nv12(W, H, 1u, 1u, W, W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, 0x11u);
    ref = mem_create_rgb24(W, H, 1u, 1u, W * 3u, 0x22u);
    rgb_colored = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    rgb_ideal = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    target = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    CHECK(arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
          rgb_ideal != NULL && target != NULL);
    if (arm_a != NULL && arm_b != NULL && ideal != NULL && ref != NULL && rgb_colored != NULL &&
        rgb_ideal != NULL && target != NULL) {
        build_colored_bars_image(rgb_colored, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        build_gray_bars_image(rgb_ideal, W, H, PR_X, PR_Y, PR_W, PR_H, GD_X, GD_Y, GD_W, GD_H);
        mem_encode_rgb_image(ideal, 0u, rgb_ideal);
        mem_frame_to_rgb(ideal, 0u, target);
        memcpy(ref->plane0[0], target, (size_t)W * (size_t)H * 3u);
        /* Warmup frame 0 is garbage; scoring frame 1 is positive fixture. */
        mem_fill_region(arm_a, 0u, 0u, 0u, W, H, 235u, 16u, 240u);
        mem_fill_region(arm_b, 0u, 0u, 0u, W, H, 16u, 240u, 16u);
        mem_encode_rgb_image(arm_a, 1u, rgb_colored);
        mem_encode_rgb_image(arm_b, 1u, rgb_ideal);
        input_init(&input, &manifest, arm_a, arm_b, ref);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_eval_color_to_gray(&input, &result, &err) == ISP_EVAL_OK);
        CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        {
            const isp_eval_metric_result *metric = find_metric(&result, "target_gray_error");
            CHECK(metric != NULL);
            if (metric != NULL) {
                CHECK_NEAR(metric->b_value, 0.0, 1e-9);
            }
        }
    }
    free(rgb_colored);
    free(rgb_ideal);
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
    test_cost_clipping_and_step_loss();
    test_blind_desaturation_and_brighten();
    test_blind_darken_luma_regression();
    test_target_evidence_and_reference_failures();
    test_misalignment_and_roi_failures();
    test_boundary_and_stride();
    test_warmup_skip();

    if (g_failures != 0) {
        printf("color_to_gray test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("color_to_gray test: %d checks passed\n", g_checks);
    return 0;
}
