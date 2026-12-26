/*
 * OBC evaluator tests (pure C11, in-memory NV12/RGB24 sources).
 *
 * Suites:
 *   positive - improvement, no change, regression, full/limited range,
 *              zero-baseline behavior, module identity
 *   guards   - improvement with cost, anti-misjudgment (undershoot, shadow
 *              clipping, whole-image darkening), color cast cost, evidence
 *              gaps and unusable shadow guard
 *   stride   - padded/different strides, sentinel padding, boundary ROIs
 *   abnormal - missing/invalid inputs, unsupported format/sequence, A/B
 *              mismatch, ROI checks, malformed frame views, source EOF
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

/* ---------------------------------------------------------------------- */
/* In-memory frame buffers and sources                                     */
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

static bool tst_frame_init_rgb24(t_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride)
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

static void tst_frame_free(t_frame *f)
{
    free(f->data);
    f->data = NULL;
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

    (void)err;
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

/* ---------------------------------------------------------------------- */
/* Scene helpers and manifests                                             */
/* ---------------------------------------------------------------------- */

#define FRAME_W 64u
#define FRAME_H 48u

static const uint32_t k_black_rect[4] = { 4u, 4u, 24u, 16u };
static const uint32_t k_shadows_rect[4] = { 32u, 4u, 32u, 24u };

static uint8_t *frame_y_ptr(const t_frame *f, uint32_t frame)
{
    return f->data + (size_t)frame * f->frame_bytes;
}

static uint8_t *frame_uv_ptr(const t_frame *f, uint32_t frame)
{
    return frame_y_ptr(f, frame) + (size_t)f->stride_y * (size_t)f->height;
}

static void fill_nv12_all(t_frame *f, uint32_t frame, uint8_t y, uint8_t u, uint8_t v)
{
    uint8_t *yp = frame_y_ptr(f, frame);
    uint8_t *uvp = frame_uv_ptr(f, frame);
    uint32_t x;
    uint32_t y2;

    for (y2 = 0u; y2 < f->height; ++y2) {
        memset(yp + (size_t)y2 * (size_t)f->stride_y, y, (size_t)f->width);
    }
    for (y2 = 0u; y2 < f->height / 2u; ++y2) {
        for (x = 0u; x < f->width / 2u; ++x) {
            uvp[(size_t)y2 * (size_t)f->stride_uv + (size_t)x * 2u] = u;
            uvp[(size_t)y2 * (size_t)f->stride_uv + (size_t)x * 2u + 1u] = v;
        }
    }
}

static void fill_y_rect(t_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t val)
{
    uint8_t *yp = frame_y_ptr(f, frame);
    uint32_t dy;

    for (dy = 0u; dy < h; ++dy) {
        memset(yp + (size_t)(y0 + dy) * (size_t)f->stride_y + (size_t)x0, val, (size_t)w);
    }
}

static void fill_uv_rect(t_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t u,
                         uint8_t v)
{
    uint8_t *uvp = frame_uv_ptr(f, frame);
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h / 2u; ++dy) {
        for (dx = 0u; dx < w / 2u; ++dx) {
            size_t off = (size_t)(y0 / 2u + dy) * (size_t)f->stride_uv + (size_t)(x0 / 2u + dx) * 2u;
            uvp[off] = u;
            uvp[off + 1u] = v;
        }
    }
}

static void fill_rect_scene(t_frame *f, const uint32_t *black_rect, const uint32_t *shadow_rect, uint8_t bg_y,
                            uint32_t black_y, uint8_t bu, uint8_t bv, const uint8_t steps[4])
{
    uint32_t strip = shadow_rect[2] / 4u;
    uint32_t i;

    fill_nv12_all(f, 0u, bg_y, 128u, 128u);
    fill_y_rect(f, 0u, black_rect[0], black_rect[1], black_rect[2], black_rect[3], black_y);
    fill_uv_rect(f, 0u, black_rect[0], black_rect[1], black_rect[2], black_rect[3], bu, bv);
    for (i = 0u; i < 4u; ++i) {
        fill_y_rect(f, 0u, shadow_rect[0] + i * strip, shadow_rect[1], strip, shadow_rect[3], steps[i]);
    }
}

static isp_eval_manifest make_manifest(const t_frame *fa, const t_frame *fb)
{
    isp_eval_manifest m;
    isp_eval_source_spec spec;

    memset(&m, 0, sizeof(m));
    m.schema_version = 1u;
    m.provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m.case_id, "obc_mem_case");
    m.module = ISP_EVAL_MODULE_OBC;
    strcpy(m.scene, "dark_field_and_shadows");
    strcpy(m.source_id, "mem-fixture");
    strcpy(m.source_frames, "frame 0");
    strcpy(m.exposure_group, "single");
    strcpy(m.arm_a_config, "obc=off");
    strcpy(m.arm_b_config, "obc=on");
    m.switch_confirmed = true;
    m.start_frame = 0u;
    m.frame_count = 1u;
    m.warmup_frames = 0u;

    memset(&spec, 0, sizeof(spec));
    spec.format = fa->format;
    spec.width = fa->width;
    spec.height = fa->height;
    spec.frames = fa->frame_count;
    spec.stride_y = fa->stride_y;
    spec.stride_uv = fa->stride_uv;
    spec.range = fa->range;
    spec.matrix = fa->matrix;
    strcpy(spec.path, "mem_a");
    m.arm_a = spec;
    spec.format = fb->format;
    spec.width = fb->width;
    spec.height = fb->height;
    spec.frames = fb->frame_count;
    spec.stride_y = fb->stride_y;
    spec.stride_uv = fb->stride_uv;
    spec.range = fb->range;
    spec.matrix = fb->matrix;
    strcpy(spec.path, "mem_b");
    m.arm_b = spec;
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
    add_roi(m, "black", k_black_rect[0], k_black_rect[1], k_black_rect[2], k_black_rect[3], ISP_EVAL_ROI_PRIMARY);
    add_roi(m, "shadows", k_shadows_rect[0], k_shadows_rect[1], k_shadows_rect[2], k_shadows_rect[3],
            ISP_EVAL_ROI_GUARD);
}

static isp_eval_status eval_sources(isp_eval_manifest *m, isp_eval_source *sa, isp_eval_source *sb,
                                    isp_eval_module_result *out)
{
    isp_eval_eval_input in;
    isp_eval_error err;

    memset(&in, 0, sizeof(in));
    in.manifest = m;
    in.arm_a = sa;
    in.arm_b = sb;
    isp_eval_error_clear(&err);
    return isp_eval_eval_obc(&in, out, &err);
}

static isp_eval_status eval_frames(isp_eval_manifest *m, const t_frame *fa, const t_frame *fb,
                                   isp_eval_module_result *out)
{
    isp_eval_source *sa = tst_wrap_source(fa);
    isp_eval_source *sb = tst_wrap_source(fb);
    isp_eval_status status;

    if (sa == NULL || sb == NULL) {
        if (sa != NULL) {
            isp_eval_source_close(sa);
        }
        if (sb != NULL) {
            isp_eval_source_close(sb);
        }
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    status = eval_sources(m, sa, sb, out);
    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    return status;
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

static const char *const k_all_metric_ids[7] = {
    "obc_black_bias_code",      "obc_black_mean_luma",   "obc_black_undershoot", "obc_black_color_cast",
    "obc_shadow_clip_pct",      "obc_shadow_detail_gradient", "obc_shadow_mean_luma"
};

static void check_metric_descriptors(const isp_eval_module_result *r)
{
    static const isp_eval_metric_role roles[7] = {
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT
    };
    static const isp_eval_metric_direction dirs[7] = {
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_NONE, ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_HIGHER_IS_BETTER,
        ISP_EVAL_DIR_NONE
    };
    static const char *const units[7] = {
        "Y code", "Y code", "Y code", "chroma code", "% pixels", "Y code", "Y code"
    };
    size_t i;

    for (i = 0u; i < 7u; ++i) {
        const isp_eval_metric_result *m = find_metric(r, k_all_metric_ids[i]);
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->role == roles[i]);
            CHECK(m->direction == dirs[i]);
            CHECK_STR_EQ(m->unit, units[i]);
        }
    }
}

#define CHECK_METRIC(res_ptr, id_str, exp_a, exp_b, tol)                                             \
    do {                                                                                             \
        const isp_eval_metric_result *m_ = find_metric((res_ptr), (id_str));                         \
        ++g_checks;                                                                                  \
        if (m_ == NULL) {                                                                            \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: metric %s missing\n", __FILE__, __LINE__, (id_str));        \
        } else if (!m_->valid || t_abs(m_->a_value - (exp_a)) > (tol) ||                             \
                   t_abs(m_->b_value - (exp_b)) > (tol)) {                                           \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: metric %s valid=%d a=%.4f b=%.4f expected %.4f/%.4f\n",     \
                    __FILE__, __LINE__, (id_str), (int)m_->valid, m_->a_value, m_->b_value,          \
                    (double)(exp_a), (double)(exp_b));                                               \
        }                                                                                            \
    } while (0)

static void check_all_metrics_valid(const isp_eval_module_result *r)
{
    size_t i;

    CHECK(r->metric_count == 7u);
    for (i = 0u; i < 7u; ++i) {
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

    CHECK(r->metric_count == 7u);
    CHECK(r->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(r->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(r->side_effect_note[0] != '\0');
    CHECK(strstr(r->verdict_reason, reason_substr) != NULL);
    for (i = 0u; i < r->metric_count; ++i) {
        CHECK(!r->metrics[i].valid);
        CHECK(strstr(r->metrics[i].invalid_reason, reason_substr) != NULL);
    }
}

/* ---------------------------------------------------------------------- */
/* Positive suite                                                          */
/* ---------------------------------------------------------------------- */

static const uint8_t k_steps_a[4] = { 34u, 42u, 50u, 58u };
static const uint8_t k_steps_b_clean[4] = { 24u, 32u, 40u, 48u };

static void test_improved_clean_limited(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *bias;
    const isp_eval_metric_result *detail;
    const isp_eval_metric_result *cast;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_OBC);
    CHECK(res.metric_count == 7u);
    check_all_metrics_valid(&res);
    check_metric_descriptors(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    CHECK(strstr(res.side_effect_note, "clean:") != NULL);

    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 0.0, 0.001);
    CHECK_METRIC(&res, "obc_black_mean_luma", 26.0, 16.0, 0.001);
    CHECK_METRIC(&res, "obc_black_undershoot", 0.0, 0.0, 0.001);
    CHECK_METRIC(&res, "obc_black_color_cast", 0.0, 0.0, 0.001);
    CHECK_METRIC(&res, "obc_shadow_clip_pct", 0.0, 0.0, 0.001);
    CHECK_METRIC(&res, "obc_shadow_detail_gradient", 1.7645, 1.7645, 0.002);
    CHECK_METRIC(&res, "obc_shadow_mean_luma", 46.0, 36.0, 0.001);

    bias = find_metric(&res, "obc_black_bias_code");
    detail = find_metric(&res, "obc_shadow_detail_gradient");
    cast = find_metric(&res, "obc_black_color_cast");
    CHECK(bias != NULL && bias->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(bias != NULL && bias->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(bias != NULL && strcmp(bias->unit, "Y code") == 0);
    CHECK(detail != NULL && detail->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(detail != NULL && detail->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
    CHECK(detail != NULL && strcmp(detail->unit, "Y code") == 0);
    CHECK(cast != NULL && cast->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(cast != NULL && cast->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(cast != NULL && strcmp(cast->unit, "chroma code") == 0);
    CHECK(bias != NULL && t_abs(isp_eval_metric_delta(bias) + 10.0) < 0.001);

    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_improved_clean_full(void)
{
    static const uint8_t steps_a[4] = { 24u, 32u, 40u, 48u };
    static const uint8_t steps_b[4] = { 16u, 24u, 32u, 40u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 8u, 128u, 128u, steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 1u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 8.0, 1.0, 0.001);
    CHECK_METRIC(&res, "obc_shadow_clip_pct", 0.0, 0.0, 0.001);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_no_change_and_zero_baseline(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    /* Identical elevated dark field: no change, no cost. */
    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 10.0, 0.001);
    CHECK_METRIC(&res, "obc_shadow_detail_gradient", 1.7645, 1.7645, 0.002);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* Zero baseline A (ideal limited black) and B slightly elevated -> worse. */
    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 18u, 128u, 128u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 0.0, 2.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_regression(void)
{
    static const uint8_t steps_a[4] = { 28u, 36u, 44u, 52u };
    static const uint8_t steps_b[4] = { 36u, 44u, 52u, 60u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 20u, 128u, 128u, steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 28u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 4.0, 12.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_module_identity(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_module parsed = ISP_EVAL_MODULE_UNKNOWN;

    CHECK(isp_eval_module_from_name("obc", &parsed));
    CHECK(parsed == ISP_EVAL_MODULE_OBC);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_OBC), "obc") == 0);
    CHECK(parsed != ISP_EVAL_MODULE_ALSC);
    CHECK(parsed != ISP_EVAL_MODULE_LSC);

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    m.module = ISP_EVAL_MODULE_ALSC; /* evaluator must still report OBC identity */
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_OBC);
    CHECK(res.module != ISP_EVAL_MODULE_ALSC);
    CHECK(strcmp(isp_eval_module_name(res.module), "obc") == 0);
    CHECK(find_metric(&res, "obc_black_bias_code") != NULL);
    CHECK(find_metric(&res, "alsc_worst_corner_dev_pct") == NULL);
    CHECK(find_metric(&res, "lsc_worst_corner_dev_pct") == NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void suite_positive(void)
{
    test_improved_clean_limited();
    test_improved_clean_full();
    test_no_change_and_zero_baseline();
    test_regression();
    test_module_identity();
}

/* ---------------------------------------------------------------------- */
/* Guards / side effects / evidence suite                                  */
/* ---------------------------------------------------------------------- */

static void test_improved_with_cost_color_cast(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 134u, 126u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 0.0, 0.001);
    CHECK_METRIC(&res, "obc_black_color_cast", 0.0, 6.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(res.verdict_reason, "target_improved_with_side_effect_cost");
    CHECK(strstr(res.side_effect_note, "black_color_cast") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_improved_with_cost_shadow_detail(void)
{
    static const uint8_t steps_b[4] = { 25u, 32u, 39u, 46u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 0.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strstr(res.side_effect_note, "shadow_detail_loss") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_black_undershoot_rejected(void)
{
    static const uint8_t steps_b[4] = { 18u, 26u, 34u, 42u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 12u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 4.0, 0.001);
    CHECK_METRIC(&res, "obc_black_undershoot", 0.0, 4.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    CHECK(strstr(res.side_effect_note, "black_undershoot") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_shadow_clipping_rejected(void)
{
    static const uint8_t steps_b[4] = { 16u, 32u, 40u, 48u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_shadow_clip_pct", 0.0, 25.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strstr(res.side_effect_note, "shadow_clip") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_whole_image_darkening_rejected(void)
{
    static const uint8_t steps_b[4] = { 20u, 25u, 30u, 35u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    /* Global gain ~0.6: looks like black bias reduction on primary, but it
     * darkens shadows more than black and shrinks step contrast. */
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 48u, 16u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 0.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    CHECK(strstr(res.side_effect_note, "shadow_detail_loss") != NULL);
    CHECK(strstr(res.side_effect_note, "excess_shadow_darkening") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_mild_global_darkening_is_not_clean_improvement(void)
{
    static const uint8_t steps_b[4] = { 31u, 38u, 45u, 52u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    /* Mild global gain ~0.90: bias improves, but shadow contrast shrinks
     * and shadow darkens more than black -> cost, never clean improved. */
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 72u, 23u, 128u, 128u, steps_b);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strstr(res.side_effect_note, "shadow_detail_loss") != NULL);
    CHECK(strstr(res.side_effect_note, "excess_shadow_darkening") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_color_cast_cost_without_improvement(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 26u, 132u, 126u, k_steps_a);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "obc_black_bias_code", 10.0, 10.0, 0.001);
    CHECK_METRIC(&res, "obc_black_color_cast", 0.0, 4.0, 0.001);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_cost_without_target_improvement");
    CHECK(strstr(res.side_effect_note, "black_color_cast") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_missing_or_unusable_shadows(void)
{
    static const uint8_t flat_steps[4] = { 32u, 32u, 32u, 32u };
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *bias;
    const isp_eval_metric_result *detail;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);

    /* Missing shadow guard: target stays valid, side effect unmeasured ->
     * target improvement cannot become improved (finalize -> unverified). */
    m = make_manifest(&fa, &fb);
    add_roi(&m, "black", k_black_rect[0], k_black_rect[1], k_black_rect[2], k_black_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_OBC);
    CHECK(res.metric_count == 7u);
    bias = find_metric(&res, "obc_black_bias_code");
    detail = find_metric(&res, "obc_shadow_detail_gradient");
    CHECK(bias != NULL && bias->valid);
    CHECK(detail != NULL && !detail->valid);
    CHECK(detail != NULL && strstr(detail->invalid_reason, "missing_roi:shadows") != NULL);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "missing_roi:shadows") != NULL);

    /* Flat shadow ROI (no resolvable steps) -> no shadow evidence. */
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, flat_steps);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, flat_steps);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    bias = find_metric(&res, "obc_black_bias_code");
    detail = find_metric(&res, "obc_shadow_detail_gradient");
    CHECK(bias != NULL && bias->valid);
    CHECK(detail != NULL && !detail->valid);
    CHECK(detail != NULL && strstr(detail->invalid_reason, "no_shadow_evidence") != NULL);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "no_shadow_evidence") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* 1x1 shadow ROI has no adjacent edges -> guard_too_small. */
    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_roi(&m, "black", k_black_rect[0], k_black_rect[1], k_black_rect[2], k_black_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", 32u, 4u, 1u, 1u, ISP_EVAL_ROI_GUARD);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "no_shadow_evidence:guard_too_small") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void suite_guards(void)
{
    test_improved_with_cost_color_cast();
    test_improved_with_cost_shadow_detail();
    test_black_undershoot_rejected();
    test_shadow_clipping_rejected();
    test_whole_image_darkening_rejected();
    test_mild_global_darkening_is_not_clean_improvement();
    test_color_cast_cost_without_improvement();
    test_missing_or_unusable_shadows();
}

/* ---------------------------------------------------------------------- */
/* Stride / memory boundaries suite                                        */
/* ---------------------------------------------------------------------- */

static void test_padded_strides_and_boundaries(void)
{
    static const uint32_t boundary_black[4] = { 40u, 32u, 24u, 16u };
    static const uint32_t boundary_shadows[4] = { 32u, 0u, 32u, 24u };
    t_frame fa_compact;
    t_frame fb_compact;
    t_frame fa_padded;
    t_frame fb_padded;
    t_frame fb_diffpad;
    isp_eval_manifest m;
    isp_eval_module_result res_compact;
    isp_eval_module_result res_padded;
    isp_eval_module_result res_mixed;
    const isp_eval_metric_result *mc;
    const isp_eval_metric_result *mp;
    size_t i;

    CHECK(tst_frame_init_nv12(&fa_compact, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_compact, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fa_padded, FRAME_W, FRAME_H, 1u, 80u, 88u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_padded, FRAME_W, FRAME_H, 1u, 80u, 88u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_diffpad, FRAME_W, FRAME_H, 1u, 72u, 96u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa_compact, boundary_black, boundary_shadows, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb_compact, boundary_black, boundary_shadows, 80u, 16u, 128u, 128u, k_steps_b_clean);
    fill_rect_scene(&fa_padded, boundary_black, boundary_shadows, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb_padded, boundary_black, boundary_shadows, 80u, 16u, 128u, 128u, k_steps_b_clean);
    fill_rect_scene(&fb_diffpad, boundary_black, boundary_shadows, 80u, 16u, 128u, 128u, k_steps_b_clean);

    /* Compact baseline, ROI touching right/bottom edges. */
    m = make_manifest(&fa_compact, &fb_compact);
    add_roi(&m, "black", boundary_black[0], boundary_black[1], boundary_black[2], boundary_black[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", boundary_shadows[0], boundary_shadows[1], boundary_shadows[2],
            boundary_shadows[3], ISP_EVAL_ROI_GUARD);
    CHECK(eval_frames(&m, &fa_compact, &fb_compact, &res_compact) == ISP_EVAL_OK);
    check_all_metrics_valid(&res_compact);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* Padded stride both arms; padding bytes are 0xA5 sentinels. */
    m = make_manifest(&fa_padded, &fb_padded);
    add_roi(&m, "black", boundary_black[0], boundary_black[1], boundary_black[2], boundary_black[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", boundary_shadows[0], boundary_shadows[1], boundary_shadows[2],
            boundary_shadows[3], ISP_EVAL_ROI_GUARD);
    CHECK(eval_frames(&m, &fa_padded, &fb_padded, &res_padded) == ISP_EVAL_OK);
    check_all_metrics_valid(&res_padded);
    CHECK(res_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_compact.metric_count == res_padded.metric_count);
    for (i = 0u; i < res_compact.metric_count; ++i) {
        mc = &res_compact.metrics[i];
        mp = find_metric(&res_padded, mc->id);
        CHECK(mp != NULL);
        if (mp != NULL) {
            CHECK(mp->valid == mc->valid);
            CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
            CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
        }
    }

    /* A and B with different padded strides must also match. */
    m = make_manifest(&fa_padded, &fb_diffpad);
    add_roi(&m, "black", boundary_black[0], boundary_black[1], boundary_black[2], boundary_black[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", boundary_shadows[0], boundary_shadows[1], boundary_shadows[2],
            boundary_shadows[3], ISP_EVAL_ROI_GUARD);
    CHECK(eval_frames(&m, &fa_padded, &fb_diffpad, &res_mixed) == ISP_EVAL_OK);
    check_all_metrics_valid(&res_mixed);
    CHECK(res_mixed.verdict == ISP_EVAL_VERDICT_IMPROVED);
    for (i = 0u; i < res_compact.metric_count; ++i) {
        mc = &res_compact.metrics[i];
        mp = find_metric(&res_mixed, mc->id);
        CHECK(mp != NULL);
        if (mp != NULL) {
            CHECK_NEAR(mp->a_value, mc->a_value, 1e-12);
            CHECK_NEAR(mp->b_value, mc->b_value, 1e-12);
        }
    }

    tst_frame_free(&fa_compact);
    tst_frame_free(&fb_compact);
    tst_frame_free(&fa_padded);
    tst_frame_free(&fb_padded);
    tst_frame_free(&fb_diffpad);
}

static void suite_stride(void)
{
    test_padded_strides_and_boundaries();
}

/* ---------------------------------------------------------------------- */
/* Abnormal input suite                                                    */
/* ---------------------------------------------------------------------- */

static void test_abnormal_inputs(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_eval_input in;
    isp_eval_error err;
    isp_eval_source *sa;
    isp_eval_source *sb;

    /* API misuse. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_rect_scene(&fa, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
    fill_rect_scene(&fb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);

    sa = tst_wrap_source(&fa);
    sb = tst_wrap_source(&fb);
    CHECK(sa != NULL && sb != NULL);
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = sa;
    in.arm_b = sb;

    /* NULL input pointer and missing manifest/source. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_OBC);

    in.manifest = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_manifest");
    in.manifest = &m;

    in.arm_b = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_source:arm_b");
    in.arm_b = sb;

    /* switch_confirmed = no. */
    m.switch_confirmed = false;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "switch_not_confirmed");
    m.switch_confirmed = true;

    /* Missing/incorrect named ROIs. */
    m.roi_count = 0u;
    add_roi(&m, "dummy", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", k_shadows_rect[0], k_shadows_rect[1], k_shadows_rect[2], k_shadows_rect[3],
            ISP_EVAL_ROI_GUARD);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_roi:black");

    m.roi_count = 0u;
    add_roi(&m, "black", k_black_rect[0], k_black_rect[1], k_black_rect[2], k_black_rect[3],
            ISP_EVAL_ROI_GUARD);
    add_roi(&m, "shadows", k_shadows_rect[0], k_shadows_rect[1], k_shadows_rect[2], k_shadows_rect[3],
            ISP_EVAL_ROI_GUARD);
    add_roi(&m, "dummy", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "roi_role_invalid:black:expected_primary");

    /* shadows as primary: target still measured, side effect unmeasured. */
    m.roi_count = 0u;
    add_roi(&m, "black", k_black_rect[0], k_black_rect[1], k_black_rect[2], k_black_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "shadows", k_shadows_rect[0], k_shadows_rect[1], k_shadows_rect[2], k_shadows_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(strstr(res.side_effect_note, "roi_role_invalid:shadows:expected_guard") != NULL);
    CHECK(find_metric(&res, "obc_black_bias_code") != NULL &&
          find_metric(&res, "obc_black_bias_code")->valid);

    /* ROI out of bounds -> pair reader invalid_roi. */
    m.roi_count = 0u;
    add_standard_rois(&m);
    m.rois[1].x = 60u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "invalid_roi");
    m.roi_count = 0u;
    add_standard_rois(&m);

    /* No primary ROI -> missing_primary_roi. */
    m.rois[0].role = ISP_EVAL_ROI_GUARD;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_primary_roi");
    m.rois[0].role = ISP_EVAL_ROI_PRIMARY;

    /* Black ROI not a dark field -> UNVERIFIED. */
    {
        t_frame bright;
        CHECK(tst_frame_init_nv12(&bright, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&bright, k_black_rect, k_shadows_rect, 80u, 100u, 128u, 128u, k_steps_a);
        in.arm_a = sa;
        in.arm_b = tst_wrap_source(&bright);
        CHECK(in.arm_b != NULL);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "black_roi_not_dark:arm_b");
        isp_eval_source_close(in.arm_b);
        in.arm_b = sb;
        tst_frame_free(&bright);
    }

    /* frame_count=0 rejected by core pair reader. */
    m.frame_count = 0u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_obc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "sequence_invalid");
    m.frame_count = 1u;

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* Unsupported format: PPM/RGB24. */
    {
        t_frame ra;
        t_frame rb;
        isp_eval_manifest rm;

        CHECK(tst_frame_init_rgb24(&ra, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        CHECK(tst_frame_init_rgb24(&rb, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        memset(ra.data, 64, ra.frame_bytes);
        memset(rb.data, 64, rb.frame_bytes);
        rm = make_manifest(&ra, &rb);
        add_standard_rois(&rm);
        isp_eval_error_clear(&err);
        CHECK(eval_frames(&rm, &ra, &rb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_format:expected_nv12:got=ppm");
        tst_frame_free(&ra);
        tst_frame_free(&rb);
    }

    /* Multi-frame and warmup sequences are unsupported. */
    {
        t_frame fa2;
        t_frame fb2;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&fa2, FRAME_W, FRAME_H, 2u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&fb2, FRAME_W, FRAME_H, 2u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&fa2, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        fill_rect_scene(&fb2, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
        mm = make_manifest(&fa2, &fb2);
        add_standard_rois(&mm);
        mm.frame_count = 2u;
        CHECK(eval_frames(&mm, &fa2, &fb2, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence:");
        CHECK(strstr(res.verdict_reason, "obc_evaluates_single_scoring_frame") != NULL);

        mm.frame_count = 1u;
        mm.start_frame = 1u;
        mm.warmup_frames = 1u;
        CHECK(eval_frames(&mm, &fa2, &fb2, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence:");
        tst_frame_free(&fa2);
        tst_frame_free(&fb2);
    }

    /* A/B dimension and format mismatch. */
    {
        t_frame ma;
        t_frame mb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&ma, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&mb, 62u, FRAME_H, 1u, 62u, 62u, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&ma, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        memset(mb.data, 80, mb.frame_bytes);
        mm = make_manifest(&ma, &mb);
        add_standard_rois(&mm);
        CHECK(eval_frames(&mm, &ma, &mb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&ma);
        tst_frame_free(&mb);
    }

    /* A/B format mismatch NV12 vs RGB24 -> pair reader ab_mismatch. */
    {
        t_frame na;
        t_frame nb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&na, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_rgb24(&nb, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        fill_rect_scene(&na, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        memset(nb.data, 64, nb.frame_bytes);
        mm = make_manifest(&na, &nb);
        add_standard_rois(&mm);
        CHECK(eval_frames(&mm, &na, &nb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&na);
        tst_frame_free(&nb);
    }

    /* Truncated source (declared 1 frame, supplies 0). */
    {
        t_frame ea;
        t_frame eb;
        isp_eval_manifest mm;
        isp_eval_source *esa;
        isp_eval_source *esb;

        CHECK(tst_frame_init_nv12(&ea, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&eb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&ea, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        fill_rect_scene(&eb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
        mm = make_manifest(&ea, &eb);
        add_standard_rois(&mm);
        esa = tst_wrap_source_full(&ea, 0u, 0u, 0u, 0u, 0u, ISP_EVAL_PIX_UNKNOWN);
        esb = tst_wrap_source(&eb);
        CHECK(esa != NULL && esb != NULL);
        CHECK(eval_sources(&mm, esa, esb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "source_eof_before_expected_frame");
        isp_eval_source_close(esa);
        isp_eval_source_close(esb);
        tst_frame_free(&ea);
        tst_frame_free(&eb);
    }

    /* Invalid frame view stride -> pair reader invalid_frame_view. */
    {
        t_frame va;
        t_frame vb;
        isp_eval_manifest mm;
        isp_eval_source *vsa;
        isp_eval_source *vsb;

        CHECK(tst_frame_init_nv12(&va, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&vb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&va, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        fill_rect_scene(&vb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
        mm = make_manifest(&va, &vb);
        add_standard_rois(&mm);
        vsa = tst_wrap_source_full(&va, 1u, 0u, 0u, 62u, 62u, ISP_EVAL_PIX_UNKNOWN);
        vsb = tst_wrap_source(&vb);
        CHECK(vsa != NULL && vsb != NULL);
        CHECK(eval_sources(&mm, vsa, vsb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "invalid_frame_view");
        isp_eval_source_close(vsa);
        isp_eval_source_close(vsb);
        tst_frame_free(&va);
        tst_frame_free(&vb);
    }

    /* Frame view dimensions != source info -> frame_view_mismatch. */
    {
        t_frame va;
        t_frame vb;
        isp_eval_manifest mm;
        isp_eval_source *vsa;
        isp_eval_source *vsb;

        CHECK(tst_frame_init_nv12(&va, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&vb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_rect_scene(&va, k_black_rect, k_shadows_rect, 80u, 26u, 128u, 128u, k_steps_a);
        fill_rect_scene(&vb, k_black_rect, k_shadows_rect, 80u, 16u, 128u, 128u, k_steps_b_clean);
        mm = make_manifest(&va, &vb);
        add_standard_rois(&mm);
        vsa = tst_wrap_source_full(&va, 1u, 60u, FRAME_H, FRAME_W, FRAME_W, ISP_EVAL_PIX_UNKNOWN);
        vsb = tst_wrap_source(&vb);
        CHECK(vsa != NULL && vsb != NULL);
        CHECK(eval_sources(&mm, vsa, vsb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "frame_view_mismatch");
        isp_eval_source_close(vsa);
        isp_eval_source_close(vsb);
        tst_frame_free(&va);
        tst_frame_free(&vb);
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
    { "positive", suite_positive },
    { "guards", suite_guards },
    { "stride", suite_stride },
    { "abnormal", suite_abnormal }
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
                printf("obc suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks, g_failures);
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
        printf("obc suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks - c0, g_failures - f0);
    }
    printf("obc test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
