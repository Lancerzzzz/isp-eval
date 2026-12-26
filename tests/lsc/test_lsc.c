/*
 * LSC evaluator tests (pure C11, in-memory NV12/RGB24 sources).
 *
 * LSC explicitly composes isp_eval_eval_alsc() and owns its LSC identity,
 * NV12-only validation, metric ids, and test entry. Suites:
 *   positive - improvement, no change, regression, limited/full range,
 *              identity (module, token, lsc_* metric ids, no alsc_* leakage)
 *   guards   - improvement with cost, over-compensation, center darkening,
 *              highlight clipping/overexposure, near-black rejection,
 *              unmeasured noise evidence
 *   stride   - padded/different strides with sentinel bytes
 *   abnormal - API misuse, missing inputs, PPM rejection, sequence limits,
 *              ROI/role/bounds, switch, A/B mismatch, malformed frame views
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
    uint32_t view_stride_y;
    uint32_t view_stride_uv;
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

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (ms->next_index >= ms->actual_frames) {
        return ISP_EVAL_EOF;
    }
    base = ms->data + (size_t)ms->next_index * ms->frame_bytes;
    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->format = ms->info.format;
    out_frame->width = ms->info.width;
    out_frame->height = ms->info.height;
    if (ms->info.format == ISP_EVAL_PIX_NV12) {
        out_frame->data[0] = base;
        out_frame->data[1] = base + (size_t)ms->stride_y * (size_t)ms->info.height;
        out_frame->stride[0] = ms->view_stride_y != 0u ? ms->view_stride_y : ms->stride_y;
        out_frame->stride[1] = ms->view_stride_uv != 0u ? ms->view_stride_uv : ms->stride_uv;
        out_frame->range = ms->info.range;
        out_frame->matrix = ms->info.matrix;
    } else {
        out_frame->data[0] = base;
        out_frame->data[1] = NULL;
        out_frame->stride[0] = ms->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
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

static isp_eval_source *tst_wrap_source_full(const t_frame *f, uint32_t actual_frames, uint32_t view_stride_y,
                                             uint32_t view_stride_uv)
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
    ms->actual_frames = actual_frames;
    ms->data = f->data;
    ms->frame_bytes = f->frame_bytes;
    ms->view_stride_y = view_stride_y;
    ms->view_stride_uv = view_stride_uv;
    source = (isp_eval_source *)calloc(1u, sizeof(*source));
    if (source == NULL) {
        free(ms);
        return NULL;
    }
    source->ops = &k_mem_ops;
    source->impl = ms;
    return source;
}

static isp_eval_source *tst_wrap_source(const t_frame *f)
{
    return tst_wrap_source_full(f, f->frame_count, 0u, 0u);
}

/* ---------------------------------------------------------------------- */
/* Flat-field scene, manifests and result helpers                          */
/* ---------------------------------------------------------------------- */

#define FRAME_W 64u
#define FRAME_H 48u

static const uint32_t k_center_rect[4] = { 24u, 16u, 16u, 16u };
static const uint32_t k_corner_rects[4][4] = {
    { 4u, 4u, 12u, 12u },
    { 48u, 4u, 12u, 12u },
    { 4u, 32u, 12u, 12u },
    { 48u, 32u, 12u, 12u }
};

static uint8_t *frame_y_ptr(const t_frame *f, uint32_t frame)
{
    return f->data + (size_t)frame * f->frame_bytes;
}

static uint8_t *frame_uv_ptr(const t_frame *f, uint32_t frame)
{
    return frame_y_ptr(f, frame) + (size_t)f->stride_y * (size_t)f->height;
}

static void nv12_fill_all(t_frame *f, uint32_t frame, uint8_t y, uint8_t u, uint8_t v)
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

static void nv12_fill_roi(t_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t y,
                          uint8_t u, uint8_t v)
{
    uint8_t *yp = frame_y_ptr(f, frame);
    uint8_t *uvp = frame_uv_ptr(f, frame);
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < h; ++dy) {
        memset(yp + (size_t)(y0 + dy) * (size_t)f->stride_y + (size_t)x0, y, (size_t)w);
    }
    for (dy = 0u; dy < h / 2u; ++dy) {
        for (dx = 0u; dx < w / 2u; ++dx) {
            size_t off = (size_t)(y0 / 2u + dy) * (size_t)f->stride_uv + (size_t)(x0 / 2u + dx) * 2u;
            uvp[off] = u;
            uvp[off + 1u] = v;
        }
    }
}

static void fill_std_scene(t_frame *f, uint8_t bg, uint8_t center, uint8_t corner, uint8_t corner_u,
                           uint8_t corner_v)
{
    size_t i;

    nv12_fill_all(f, 0u, bg, 128u, 128u);
    nv12_fill_roi(f, 0u, k_center_rect[0], k_center_rect[1], k_center_rect[2], k_center_rect[3], center, 128u, 128u);
    for (i = 0u; i < 4u; ++i) {
        nv12_fill_roi(f, 0u, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                      k_corner_rects[i][3], corner, corner_u, corner_v);
    }
}

static void fill_std_scene_rgb(t_frame *f, uint8_t bg, uint8_t center, uint8_t corner)
{
    uint32_t x;
    uint32_t y;
    uint8_t *base = frame_y_ptr(f, 0u);

    for (y = 0u; y < f->height; ++y) {
        uint8_t *row = base + (size_t)y * (size_t)f->stride_y;
        for (x = 0u; x < f->width; ++x) {
            row[x * 3u] = bg;
            row[x * 3u + 1u] = bg;
            row[x * 3u + 2u] = bg;
        }
    }
    {
        const uint32_t *rects[5];
        uint8_t vals[5];
        size_t r;
        rects[0] = k_center_rect;
        rects[1] = k_corner_rects[0];
        rects[2] = k_corner_rects[1];
        rects[3] = k_corner_rects[2];
        rects[4] = k_corner_rects[3];
        vals[0] = center;
        vals[1] = corner;
        vals[2] = corner;
        vals[3] = corner;
        vals[4] = corner;
        for (r = 0u; r < 5u; ++r) {
            for (y = rects[r][1]; y < rects[r][1] + rects[r][3]; ++y) {
                uint8_t *row = base + (size_t)y * (size_t)f->stride_y;
                for (x = rects[r][0]; x < rects[r][0] + rects[r][2]; ++x) {
                    row[x * 3u] = vals[r];
                    row[x * 3u + 1u] = vals[r];
                    row[x * 3u + 2u] = vals[r];
                }
            }
        }
    }
}

static isp_eval_manifest make_manifest(const t_frame *fa, const t_frame *fb)
{
    isp_eval_manifest m;
    isp_eval_source_spec spec;

    memset(&m, 0, sizeof(m));
    m.schema_version = 1u;
    m.provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m.case_id, "lsc_mem_case");
    m.module = ISP_EVAL_MODULE_LSC;
    strcpy(m.scene, "flat_field");
    strcpy(m.source_id, "mem-fixture");
    strcpy(m.source_frames, "frame 0");
    strcpy(m.exposure_group, "single");
    strcpy(m.arm_a_config, "lsc=off");
    strcpy(m.arm_b_config, "lsc=on");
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
    static const char *const names[4] = { "corner_tl", "corner_tr", "corner_bl", "corner_br" };
    size_t i;

    add_roi(m, "center", k_center_rect[0], k_center_rect[1], k_center_rect[2], k_center_rect[3],
            ISP_EVAL_ROI_PRIMARY);
    for (i = 0u; i < 4u; ++i) {
        add_roi(m, names[i], k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                k_corner_rects[i][3], ISP_EVAL_ROI_PRIMARY);
    }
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
    return isp_eval_eval_lsc(&in, out, &err);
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
    "lsc_worst_corner_dev_pct", "lsc_worst_dark_corner_pct", "lsc_worst_overcomp_pct",
    "lsc_corner_color_cast",    "lsc_corner_spatial_noise",   "lsc_center_luma",
    "lsc_highlight_clip_pct"
};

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

static void check_lsc_identity(const isp_eval_module_result *r)
{
    size_t i;

    CHECK(r->module == ISP_EVAL_MODULE_LSC);
    CHECK(r->module != ISP_EVAL_MODULE_ALSC);
    CHECK(r->metric_count == 7u);
    for (i = 0u; i < r->metric_count; ++i) {
        CHECK(strncmp(r->metrics[i].id, "lsc_", 4u) == 0);
        CHECK(strstr(r->metrics[i].id, "alsc") == NULL);
        CHECK(r->metrics[i].label[0] != '\0');
    }
}

static void check_metric_descriptors(const isp_eval_module_result *r)
{
    static const isp_eval_metric_role roles[7] = {
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT
    };
    static const isp_eval_metric_direction dirs[7] = {
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_NONE,
        ISP_EVAL_DIR_LOWER_IS_BETTER
    };
    static const char *const units[7] = {
        "%", "%", "%", "chroma code", "luma code", "luma code", "% pixels"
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

static void check_all_metrics_valid(const isp_eval_module_result *r)
{
    size_t i;

    check_lsc_identity(r);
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

    check_lsc_identity(r);
    CHECK(r->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(r->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(r->side_effect_note[0] != '\0');
    CHECK(strstr(r->verdict_reason, reason_substr) != NULL);
    CHECK(strstr(r->verdict_reason, "alsc") == NULL);
    CHECK(strstr(r->side_effect_note, "alsc") == NULL);
    for (i = 0u; i < r->metric_count; ++i) {
        CHECK(!r->metrics[i].valid);
        CHECK(strstr(r->metrics[i].invalid_reason, reason_substr) != NULL);
        CHECK(strstr(r->metrics[i].invalid_reason, "alsc") == NULL);
    }
}

static isp_eval_status run_flat_nv12(uint8_t center_a, uint8_t corner_a, uint8_t center_b, uint8_t corner_b,
                                     isp_eval_module_result *out)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_status status;

    memset(&fa, 0, sizeof(fa));
    memset(&fb, 0, sizeof(fb));
    if (!tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                             ISP_EVAL_MATRIX_BT709) ||
        !tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                             ISP_EVAL_MATRIX_BT709)) {
        tst_frame_free(&fa);
        tst_frame_free(&fb);
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    fill_std_scene(&fa, 128u, center_a, corner_a, 128u, 128u);
    fill_std_scene(&fb, 128u, center_b, corner_b, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, out);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
    return status;
}

/* ---------------------------------------------------------------------- */
/* Positive suite                                                          */
/* ---------------------------------------------------------------------- */

static void test_positive_improvement_and_identity(void)
{
    isp_eval_module_result res;
    isp_eval_metric_result *target;
    isp_eval_module parsed = ISP_EVAL_MODULE_UNKNOWN;
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;

    CHECK(isp_eval_module_from_name("lsc", &parsed));
    CHECK(parsed == ISP_EVAL_MODULE_LSC);
    CHECK(parsed != ISP_EVAL_MODULE_ALSC);
    CHECK(strcmp(isp_eval_module_name(ISP_EVAL_MODULE_LSC), "lsc") == 0);

    CHECK(run_flat_nv12(200u, 160u, 200u, 192u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    check_metric_descriptors(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "lsc_worst_dark_corner_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "lsc_worst_overcomp_pct", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "lsc_corner_color_cast", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "lsc_corner_spatial_noise", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "lsc_center_luma", 200.0, 200.0, 0.01);
    CHECK_METRIC(&res, "lsc_highlight_clip_pct", 0.0, 0.0, 0.01);
    target = (isp_eval_metric_result *)find_metric(&res, "lsc_worst_corner_dev_pct");
    CHECK(target != NULL && target->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(target != NULL && target->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(target != NULL && strcmp(target->unit, "%") == 0);
    CHECK(find_metric(&res, "alsc_worst_corner_dev_pct") == NULL);

    /* Manifest module mislabel must not change evaluator result identity. */
    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb, 128u, 200u, 192u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    m.module = ISP_EVAL_MODULE_ALSC;
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_lsc_identity(&res);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_no_change(void)
{
    isp_eval_module_result res;

    CHECK(run_flat_nv12(200u, 160u, 200u, 160u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 20.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");

    CHECK(run_flat_nv12(200u, 210u, 200u, 210u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_overcomp_pct", 5.0, 5.0, 0.01);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_regression(void)
{
    isp_eval_module_result res;

    CHECK(run_flat_nv12(200u, 180u, 200u, 150u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 10.0, 25.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
}

static void test_limited_range_static(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb, 128u, 200u, 180u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_center_luma", 214.0, 214.0, 0.01);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 46.0 / 214.0 * 100.0, 23.0 / 214.0 * 100.0, 0.02);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void suite_positive(void)
{
    test_positive_improvement_and_identity();
    test_no_change();
    test_regression();
    test_limited_range_static();
}

/* ---------------------------------------------------------------------- */
/* Guards suite                                                            */
/* ---------------------------------------------------------------------- */

static void test_overcompensation(void)
{
    isp_eval_module_result res;

    CHECK(run_flat_nv12(200u, 160u, 200u, 208u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "lsc_worst_overcomp_pct", 0.0, 4.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(res.verdict_reason, "target_improved_with_side_effect_cost");
    CHECK(strstr(res.side_effect_note, "overcompensation") != NULL);

    CHECK(run_flat_nv12(200u, 160u, 200u, 240u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 20.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_cost_without_target_improvement");
}

static void test_center_darkening_rejected(void)
{
    isp_eval_module_result res;

    CHECK(run_flat_nv12(200u, 160u, 170u, 170u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_center_luma", 200.0, 170.0, 0.01);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 0.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strstr(res.side_effect_note, "center_darkened") != NULL);

    /* Darkening center within 5% tolerance accepts a real improvement. */
    CHECK(run_flat_nv12(200u, 160u, 196u, 188u, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_center_luma", 200.0, 196.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
}

static void test_highlight_clipping_rejected(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb, 255u, 200u, 190u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 5.0, 0.01);
    CHECK_METRIC(&res, "lsc_highlight_clip_pct", 0.0, 2240.0 / 3072.0 * 100.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strstr(res.side_effect_note, "highlight_clipping") != NULL);

    /* Whole output white: saturated ROIs invalidate, never improve. */
    fill_std_scene(&fb, 255u, 255u, 255u, 128u, 128u);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "saturated_roi:center:arm_b");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_near_black_rejected(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb, 128u, 200u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, k_corner_rects[1][0], k_corner_rects[1][1], k_corner_rects[1][2],
                  k_corner_rects[1][3], 10u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "near_black_roi:corner_tr:arm_b");
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    CHECK(run_flat_nv12(10u, 8u, 200u, 192u, &res) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "near_black_roi:center:arm_a");
}

static void test_noise_unmeasurable_evidence(void)
{
    t_frame fa;
    t_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    const isp_eval_metric_result *noise;

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    nv12_fill_all(&fa, 0u, 128u, 128u, 128u);
    nv12_fill_all(&fb, 0u, 128u, 128u, 128u);
    nv12_fill_roi(&fa, 0u, 32u, 24u, 1u, 1u, 200u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, 32u, 24u, 1u, 1u, 200u, 128u, 128u);
    nv12_fill_roi(&fa, 0u, 4u, 4u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0u, 59u, 4u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0u, 4u, 43u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0u, 59u, 43u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, 4u, 4u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, 59u, 4u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, 4u, 43u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0u, 59u, 43u, 1u, 1u, 192u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_roi(&m, "center", 32u, 24u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_tl", 4u, 4u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_tr", 59u, 4u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_bl", 4u, 43u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_br", 59u, 43u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);

    CHECK(eval_frames(&m, &fa, &fb, &res) == ISP_EVAL_OK);
    check_lsc_identity(&res);
    CHECK_METRIC(&res, "lsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    noise = find_metric(&res, "lsc_corner_spatial_noise");
    CHECK(noise != NULL && !noise->valid);
    CHECK(noise != NULL && strstr(noise->invalid_reason, "noise_unmeasurable:roi_too_small:corner_tl") != NULL);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void suite_guards(void)
{
    test_overcompensation();
    test_center_darkening_rejected();
    test_highlight_clipping_rejected();
    test_near_black_rejected();
    test_noise_unmeasurable_evidence();
}

/* ---------------------------------------------------------------------- */
/* Stride suite                                                            */
/* ---------------------------------------------------------------------- */

static void test_padded_strides(void)
{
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

    CHECK(tst_frame_init_nv12(&fa_compact, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_compact, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fa_padded, FRAME_W, FRAME_H, 1u, 80u, 72u, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_padded, FRAME_W, FRAME_H, 1u, 80u, 72u, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb_diffpad, FRAME_W, FRAME_H, 1u, 76u, 96u, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa_compact, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb_compact, 128u, 200u, 192u, 128u, 128u);
    fill_std_scene(&fa_padded, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb_padded, 128u, 200u, 192u, 128u, 128u);
    fill_std_scene(&fb_diffpad, 128u, 200u, 192u, 128u, 128u);

    m = make_manifest(&fa_compact, &fb_compact);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa_compact, &fb_compact, &res_compact) == ISP_EVAL_OK);
    check_all_metrics_valid(&res_compact);
    CHECK(res_compact.verdict == ISP_EVAL_VERDICT_IMPROVED);

    m = make_manifest(&fa_padded, &fb_padded);
    add_standard_rois(&m);
    CHECK(eval_frames(&m, &fa_padded, &fb_padded, &res_padded) == ISP_EVAL_OK);
    check_all_metrics_valid(&res_padded);
    CHECK(res_padded.verdict == ISP_EVAL_VERDICT_IMPROVED);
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

    m = make_manifest(&fa_padded, &fb_diffpad);
    add_standard_rois(&m);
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
    test_padded_strides();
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
    size_t i;

    /* API misuse. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    CHECK(tst_frame_init_nv12(&fa, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                              ISP_EVAL_MATRIX_BT709));
    fill_std_scene(&fa, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene(&fb, 128u, 200u, 192u, 128u, 128u);
    m = make_manifest(&fa, &fb);
    add_standard_rois(&m);
    sa = tst_wrap_source(&fa);
    sb = tst_wrap_source(&fb);
    CHECK(sa != NULL && sb != NULL);
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = sa;
    in.arm_b = sb;

    /* Missing manifest / missing source. */
    in.manifest = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_manifest");
    in.manifest = &m;

    in.arm_b = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_source:arm_b");
    in.arm_b = sb;

    /* switch_confirmed = no. */
    m.switch_confirmed = false;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "switch_not_confirmed");
    m.switch_confirmed = true;

    /* Missing ROI / role / bounds / no primary. */
    m.roi_count = 4u; /* drops corner_br */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_roi:corner_br");
    add_roi(&m, "corner_br", k_corner_rects[3][0], k_corner_rects[3][1], k_corner_rects[3][2],
            k_corner_rects[3][3], ISP_EVAL_ROI_PRIMARY);

    m.rois[1].role = ISP_EVAL_ROI_GUARD;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "roi_role_invalid:corner_tl");
    m.rois[1].role = ISP_EVAL_ROI_PRIMARY;

    m.rois[4].x = 60u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "invalid_roi");
    m.rois[4].x = k_corner_rects[3][0];

    for (i = 0u; i < m.roi_count; ++i) {
        m.rois[i].role = ISP_EVAL_ROI_GUARD;
    }
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_primary_roi");
    for (i = 0u; i < m.roi_count; ++i) {
        m.rois[i].role = ISP_EVAL_ROI_PRIMARY;
    }

    /* frame_count = 0 rejected by core pair reader. */
    m.frame_count = 0u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "sequence_invalid");
    m.frame_count = 1u;

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* LSC rejects PPM even though the reused ALSC evaluator accepts it. */
    {
        t_frame ra;
        t_frame rb;
        isp_eval_manifest rm;

        CHECK(tst_frame_init_rgb24(&ra, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        CHECK(tst_frame_init_rgb24(&rb, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        fill_std_scene_rgb(&ra, 128u, 200u, 160u);
        fill_std_scene_rgb(&rb, 128u, 200u, 192u);
        rm = make_manifest(&ra, &rb);
        add_standard_rois(&rm);
        CHECK(eval_frames(&rm, &ra, &rb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_format:expected_nv12:got=ppm");
        tst_frame_free(&ra);
        tst_frame_free(&rb);
    }

    /* Multi-frame and warmup sequences: LSC identity mapped from ALSC. */
    {
        t_frame fa2;
        t_frame fb2;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&fa2, FRAME_W, FRAME_H, 2u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&fb2, FRAME_W, FRAME_H, 2u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        fill_std_scene(&fa2, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene(&fb2, 128u, 200u, 192u, 128u, 128u);
        mm = make_manifest(&fa2, &fb2);
        add_standard_rois(&mm);
        mm.frame_count = 2u;
        CHECK(eval_frames(&mm, &fa2, &fb2, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence:");
        CHECK(strstr(res.verdict_reason, "lsc_evaluates_single_scoring_frame") != NULL);

        mm.frame_count = 1u;
        mm.start_frame = 1u;
        mm.warmup_frames = 1u;
        CHECK(eval_frames(&mm, &fa2, &fb2, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence:");
        CHECK(strstr(res.verdict_reason, "lsc_evaluates_single_scoring_frame") != NULL);
        tst_frame_free(&fa2);
        tst_frame_free(&fb2);
    }

    /* A/B dimension mismatch. */
    {
        t_frame ma;
        t_frame mb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&ma, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&mb, 62u, FRAME_H, 1u, 62u, 62u, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        fill_std_scene(&ma, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene(&mb, 128u, 200u, 192u, 128u, 128u);
        mm = make_manifest(&ma, &mb);
        add_standard_rois(&mm);
        CHECK(eval_frames(&mm, &ma, &mb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&ma);
        tst_frame_free(&mb);
    }

    /* A/B format mismatch NV12 vs PPM -> LSC rejects as ab_mismatch. */
    {
        t_frame na;
        t_frame nb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&na, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_rgb24(&nb, FRAME_W, FRAME_H, 1u, FRAME_W * 3u));
        fill_std_scene(&na, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene_rgb(&nb, 128u, 200u, 192u);
        mm = make_manifest(&na, &nb);
        add_standard_rois(&mm);
        CHECK(eval_frames(&mm, &na, &nb, &res) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&na);
        tst_frame_free(&nb);
    }

    /* Impossible frame view stride -> invalid_frame_view from pair reader. */
    {
        t_frame va;
        t_frame vb;
        isp_eval_manifest mm;
        isp_eval_source *vsa;
        isp_eval_source *vsb;

        CHECK(tst_frame_init_nv12(&va, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&vb, FRAME_W, FRAME_H, 1u, FRAME_W, FRAME_W, ISP_EVAL_RANGE_FULL,
                                  ISP_EVAL_MATRIX_BT709));
        fill_std_scene(&va, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene(&vb, 128u, 200u, 192u, 128u, 128u);
        mm = make_manifest(&va, &vb);
        add_standard_rois(&mm);
        vsa = tst_wrap_source_full(&va, 1u, 62u, 62u);
        vsb = tst_wrap_source(&vb);
        CHECK(vsa != NULL && vsb != NULL);
        memset(&in, 0, sizeof(in));
        in.manifest = &mm;
        in.arm_a = vsa;
        in.arm_b = vsb;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_eval_lsc(&in, &res, &err) == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "invalid_frame_view");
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
                printf("lsc suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks, g_failures);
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
        printf("lsc suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks - c0, g_failures - f0);
    }
    printf("lsc test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
