/*
 * W5 ALSC evaluator tests (pure C11, in-memory NV12/RGB24 sources).
 *
 * Suites:
 *   positive      - improvement, degradation, identity, limited-range normalization
 *   guards        - over-compensation, center darkening, highlight clipping,
 *                   near-black/saturated regions, color cast/noise side effects
 *   chroma_stride - RGB24 path, padded strides, chroma-only regions, 1x1 ROI noise
 *   abnormal      - missing/mismatched/invalid inputs and unsupported sequences
 */
#include "isp_eval/isp_eval.h"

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

typedef struct tst_frame {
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
} tst_frame;

typedef struct tst_mem_source {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    const uint8_t *data;
    size_t frame_bytes;
    uint32_t next_index;
    isp_eval_source_ops ops;
} tst_mem_source;

static bool tst_frame_init_nv12(tst_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride_y,
                                uint32_t stride_uv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    size_t total;

    memset(f, 0, sizeof(*f));
    if (width < 2u || height < 2u || (width % 2u) != 0 || (height % 2u) != 0 || frames < 1u || stride_y < width ||
        stride_uv < width || (stride_uv % 2u) != 0) {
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
    /* Padding/garbage pattern; only valid width bytes per row may be read. */
    memset(f->data, 0xA5, total);
    return true;
}

static bool tst_frame_init_rgb24(tst_frame *f, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride)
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
    f->stride_uv = 0;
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

static void tst_frame_free(tst_frame *f)
{
    free(f->data);
    f->data = NULL;
}

static isp_eval_status tst_mem_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                    isp_eval_error *err)
{
    const tst_mem_source *ms = (const tst_mem_source *)source->impl;

    (void)err;
    out_info->format = ms->format;
    out_info->width = ms->width;
    out_info->height = ms->height;
    out_info->frame_count = ms->frame_count;
    out_info->range = ms->range;
    out_info->matrix = ms->matrix;
    return ISP_EVAL_OK;
}

static isp_eval_status tst_mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    tst_mem_source *ms = (tst_mem_source *)source->impl;

    (void)err;
    ms->next_index = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status tst_mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    tst_mem_source *ms = (tst_mem_source *)source->impl;
    const uint8_t *base;

    (void)err;
    if (ms->next_index >= ms->frame_count) {
        return ISP_EVAL_EOF;
    }
    base = ms->data + (size_t)ms->next_index * ms->frame_bytes;
    out_frame->format = ms->format;
    out_frame->width = ms->width;
    out_frame->height = ms->height;
    if (ms->format == ISP_EVAL_PIX_NV12) {
        out_frame->data[0] = base;
        out_frame->data[1] = base + (size_t)ms->stride_y * (size_t)ms->height;
        out_frame->stride[0] = ms->stride_y;
        out_frame->stride[1] = ms->stride_uv;
        out_frame->range = ms->range;
        out_frame->matrix = ms->matrix;
    } else {
        out_frame->data[0] = base;
        out_frame->data[1] = NULL;
        out_frame->stride[0] = ms->stride_y;
        out_frame->stride[1] = 0;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    }
    ++ms->next_index;
    return ISP_EVAL_OK;
}

static void tst_mem_close(isp_eval_source *source)
{
    tst_mem_source *ms = (tst_mem_source *)source->impl;

    free(ms);
    free(source);
}

static isp_eval_source *tst_wrap_source(tst_frame *f)
{
    tst_mem_source *ms = (tst_mem_source *)calloc(1, sizeof(*ms));
    isp_eval_source *source;

    if (ms == NULL) {
        return NULL;
    }
    ms->format = f->format;
    ms->width = f->width;
    ms->height = f->height;
    ms->frame_count = f->frame_count;
    ms->stride_y = f->stride_y;
    ms->stride_uv = f->stride_uv;
    ms->range = f->range;
    ms->matrix = f->matrix;
    ms->data = f->data;
    ms->frame_bytes = f->frame_bytes;
    ms->ops.info = tst_mem_info;
    ms->ops.reset = tst_mem_reset;
    ms->ops.next = tst_mem_next;
    ms->ops.close = tst_mem_close;

    source = (isp_eval_source *)calloc(1, sizeof(*source));
    if (source == NULL) {
        free(ms);
        return NULL;
    }
    source->ops = &ms->ops;
    source->impl = ms;
    return source;
}

/* ---------------------------------------------------------------------- */
/* Standard flat-field scene (64x48, five non-overlapping primary ROIs)    */
/* ---------------------------------------------------------------------- */

static const uint32_t k_center_rect[4] = { 24u, 16u, 16u, 16u };
static const uint32_t k_corner_rects[4][4] = {
    { 4u, 4u, 12u, 12u },   /* corner_tl */
    { 48u, 4u, 12u, 12u },  /* corner_tr */
    { 4u, 32u, 12u, 12u },  /* corner_bl */
    { 48u, 32u, 12u, 12u }  /* corner_br */
};

static void nv12_fill_all(tst_frame *f, uint32_t frame, uint8_t y_val, uint8_t u_val, uint8_t v_val)
{
    uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
    uint8_t *yp = base;
    uint8_t *uvp = base + (size_t)f->stride_y * (size_t)f->height;
    uint32_t x;
    uint32_t y;

    for (y = 0; y < f->height; ++y) {
        memset(yp + (size_t)y * (size_t)f->stride_y, y_val, f->width);
    }
    for (y = 0; y < f->height / 2u; ++y) {
        for (x = 0; x < f->width; x += 2u) {
            uvp[(size_t)y * (size_t)f->stride_uv + x] = u_val;
            uvp[(size_t)y * (size_t)f->stride_uv + x + 1u] = v_val;
        }
    }
}

static void nv12_fill_roi(tst_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                          uint8_t y_val, uint8_t u_val, uint8_t v_val)
{
    uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
    uint8_t *yp = base;
    uint8_t *uvp = base + (size_t)f->stride_y * (size_t)f->height;
    uint32_t x;
    uint32_t y;

    for (y = y0; y < y0 + h; ++y) {
        for (x = x0; x < x0 + w; ++x) {
            yp[(size_t)y * (size_t)f->stride_y + x] = y_val;
            uvp[(size_t)(y / 2u) * (size_t)f->stride_uv + (size_t)(x / 2u) * 2u] = u_val;
            uvp[(size_t)(y / 2u) * (size_t)f->stride_uv + (size_t)(x / 2u) * 2u + 1u] = v_val;
        }
    }
}

static void fill_std_scene_nv12(tst_frame *f, uint32_t frame, uint8_t bg_y, uint8_t center_y, uint8_t corner_y,
                                uint8_t corner_u, uint8_t corner_v)
{
    size_t i;

    nv12_fill_all(f, frame, bg_y, 128u, 128u);
    nv12_fill_roi(f, frame, k_center_rect[0], k_center_rect[1], k_center_rect[2], k_center_rect[3], center_y, 128u,
                  128u);
    for (i = 0; i < 4u; ++i) {
        nv12_fill_roi(f, frame, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                      k_corner_rects[i][3], corner_y, corner_u, corner_v);
    }
}

static void rgb_fill_all(tst_frame *f, uint32_t frame, uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
    uint32_t x;
    uint32_t y;

    for (y = 0; y < f->height; ++y) {
        uint8_t *row = base + (size_t)y * (size_t)f->stride_y;
        for (x = 0; x < f->width; ++x) {
            row[x * 3u] = r;
            row[x * 3u + 1u] = g;
            row[x * 3u + 2u] = b;
        }
    }
}

static void rgb_fill_roi(tst_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t r,
                         uint8_t g, uint8_t b)
{
    uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
    uint32_t x;
    uint32_t y;

    for (y = y0; y < y0 + h; ++y) {
        uint8_t *row = base + (size_t)y * (size_t)f->stride_y;
        for (x = x0; x < x0 + w; ++x) {
            row[(size_t)x * 3u] = r;
            row[(size_t)x * 3u + 1u] = g;
            row[(size_t)x * 3u + 2u] = b;
        }
    }
}

static void rgb_fill_roi_noise(tst_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                               uint8_t base_luma, int amp)
{
    uint32_t x;
    uint32_t y;

    for (y = y0; y < y0 + h; ++y) {
        uint8_t *row = f->data + (size_t)frame * f->frame_bytes + (size_t)y * (size_t)f->stride_y;
        for (x = x0; x < x0 + w; ++x) {
            int v = (int)base_luma + (((x + y) & 1u) != 0 ? -amp : amp);
            uint8_t pv = (uint8_t)v;
            row[(size_t)x * 3u] = pv;
            row[(size_t)x * 3u + 1u] = pv;
            row[(size_t)x * 3u + 2u] = pv;
        }
    }
}

static void rgb_fill_roi_tint_noise(tst_frame *f, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w,
                                    uint32_t h, uint8_t r, uint8_t g, uint8_t b, int amp)
{
    uint32_t x;
    uint32_t y;

    for (y = y0; y < y0 + h; ++y) {
        uint8_t *row = f->data + (size_t)frame * f->frame_bytes + (size_t)y * (size_t)f->stride_y;
        for (x = x0; x < x0 + w; ++x) {
            int off = ((x + y) & 1u) != 0 ? -amp : amp;
            row[(size_t)x * 3u] = (uint8_t)((int)r + off);
            row[(size_t)x * 3u + 1u] = (uint8_t)((int)g + off);
            row[(size_t)x * 3u + 2u] = (uint8_t)((int)b + off);
        }
    }
}

static void fill_std_scene_rgb(tst_frame *f, uint32_t frame, uint8_t bg, uint8_t center, uint8_t corner)
{
    size_t i;

    rgb_fill_all(f, frame, bg, bg, bg);
    rgb_fill_roi(f, frame, k_center_rect[0], k_center_rect[1], k_center_rect[2], k_center_rect[3], center, center,
                 center);
    for (i = 0; i < 4u; ++i) {
        rgb_fill_roi(f, frame, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                     k_corner_rects[i][3], corner, corner, corner);
    }
}

/* ---------------------------------------------------------------------- */
/* Manifest and result helpers                                             */
/* ---------------------------------------------------------------------- */

static isp_eval_manifest make_manifest(isp_eval_pixel_format fmt, uint32_t width, uint32_t height, uint32_t frames,
                                       uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                                       isp_eval_yuv_matrix matrix)
{
    isp_eval_manifest m;
    isp_eval_source_spec spec;

    memset(&m, 0, sizeof(m));
    m.schema_version = 1u;
    m.provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m.case_id, "alsc_mem_case");
    m.module = ISP_EVAL_MODULE_ALSC;
    strcpy(m.scene, "flat_field");
    strcpy(m.source_id, "mem-fixture");
    strcpy(m.source_frames, "frame 0");
    strcpy(m.exposure_group, "single");
    strcpy(m.arm_a_config, "alsc=off");
    strcpy(m.arm_b_config, "alsc=on");
    m.switch_confirmed = true;
    m.start_frame = 0;
    m.frame_count = 1;
    m.warmup_frames = 0;

    memset(&spec, 0, sizeof(spec));
    spec.format = fmt;
    spec.width = width;
    spec.height = height;
    spec.frames = frames;
    spec.stride_y = stride_y;
    spec.stride_uv = stride_uv;
    spec.range = range;
    spec.matrix = matrix;
    strcpy(spec.path, "mem_a");
    m.arm_a = spec;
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
    for (i = 0; i < 4u; ++i) {
        add_roi(m, names[i], k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2], k_corner_rects[i][3],
                ISP_EVAL_ROI_PRIMARY);
    }
}

static isp_eval_status eval_frames(isp_eval_manifest *m, tst_frame *fa, tst_frame *fb,
                                   isp_eval_module_result *out)
{
    isp_eval_source *sa;
    isp_eval_source *sb;
    isp_eval_eval_input in;
    isp_eval_error err;
    isp_eval_status status;

    sa = tst_wrap_source(fa);
    sb = tst_wrap_source(fb);
    if (sa == NULL || sb == NULL) {
        if (sa != NULL) {
            isp_eval_source_close(sa);
        }
        if (sb != NULL) {
            isp_eval_source_close(sb);
        }
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    memset(&in, 0, sizeof(in));
    in.manifest = m;
    in.arm_a = sa;
    in.arm_b = sb;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, out, &err);
    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    return status;
}

static isp_eval_status run_flat_nv12(uint8_t center_a, uint8_t corner_a, uint8_t center_b, uint8_t corner_b,
                                     isp_eval_module_result *out)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_status status;

    if (!tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709) ||
        !tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709)) {
        tst_frame_free(&fa);
        tst_frame_free(&fb);
        return ISP_EVAL_ERR_NO_MEMORY;
    }
    fill_std_scene_nv12(&fa, 0, 128u, center_a, corner_a, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, center_b, corner_b, 128u, 128u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, out);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
    return status;
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

static const char *const k_all_metric_ids[7] = {
    "alsc_worst_corner_dev_pct", "alsc_worst_dark_corner_pct", "alsc_worst_overcomp_pct",
    "alsc_corner_color_cast",    "alsc_corner_spatial_noise",   "alsc_center_luma",
    "alsc_highlight_clip_pct"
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

static void check_all_metrics_valid(const isp_eval_module_result *r)
{
    size_t i;

    CHECK(r->metric_count == 7u);
    for (i = 0; i < 7u; ++i) {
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
    for (i = 0; i < r->metric_count; ++i) {
        CHECK(!r->metrics[i].valid);
        CHECK(strstr(r->metrics[i].invalid_reason, reason_substr) != NULL);
    }
}

/* ---------------------------------------------------------------------- */
/* Suite: positive                                                         */
/* ---------------------------------------------------------------------- */

static void test_positive_improvement(void)
{
    isp_eval_module_result res;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *cast;
    const isp_eval_metric_result *noise;
    const isp_eval_metric_result *center;
    const isp_eval_metric_result *clip;
    isp_eval_status status;

    status = run_flat_nv12(200u, 160u, 200u, 192u, &res);
    CHECK(status == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_ALSC);
    check_all_metrics_valid(&res);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    CHECK(res.side_effect_note[0] != '\0');

    md = find_metric(&res, "alsc_worst_corner_dev_pct");
    CHECK(md != NULL);
    if (md != NULL) {
        CHECK(md->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(md->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK_STR_EQ(md->unit, "%");
        CHECK_NEAR(md->a_value, 20.0, 0.01);
        CHECK_NEAR(md->b_value, 4.0, 0.01);
        CHECK_NEAR(isp_eval_metric_delta(md), -16.0, 0.01);
    }
    CHECK_METRIC(&res, "alsc_worst_dark_corner_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_overcomp_pct", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_center_luma", 200.0, 200.0, 0.01);
    CHECK_METRIC(&res, "alsc_highlight_clip_pct", 0.0, 0.0, 0.01);

    cast = find_metric(&res, "alsc_corner_color_cast");
    noise = find_metric(&res, "alsc_corner_spatial_noise");
    center = find_metric(&res, "alsc_center_luma");
    clip = find_metric(&res, "alsc_highlight_clip_pct");
    CHECK(cast != NULL && cast->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(noise != NULL && noise->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(center != NULL && center->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT &&
          center->direction == ISP_EVAL_DIR_NONE);
    CHECK(clip != NULL && clip->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    if (cast != NULL) {
        CHECK_STR_EQ(cast->unit, "chroma code");
    }
    if (noise != NULL) {
        CHECK_STR_EQ(noise->unit, "luma code");
    }
    if (center != NULL) {
        CHECK_STR_EQ(center->unit, "luma code");
    }
    if (clip != NULL) {
        CHECK_STR_EQ(clip->unit, "% pixels");
    }
}

static void test_degraded(void)
{
    isp_eval_module_result res;
    isp_eval_status status = run_flat_nv12(200u, 180u, 200u, 150u, &res);

    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 10.0, 25.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
}

static void test_identical(void)
{
    isp_eval_module_result res;
    isp_eval_status status;
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    size_t i;

    /* Identical normal flat field (corner 20% dark in both arms). */
    status = run_flat_nv12(200u, 160u, 200u, 160u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 20.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_overcomp_pct", 0.0, 0.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");

    /* Identical input that already over-compensates 5%: relative cost check must not trip. */
    status = run_flat_nv12(200u, 210u, 200u, 210u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_overcomp_pct", 5.0, 5.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_dark_corner_pct", 0.0, 0.0, 0.01);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Identical RGB24 frames with nonzero corner color cast and noise: still no change, no cost. */
    CHECK(tst_frame_init_rgb24(&fa, 64u, 48u, 1u, 192u));
    CHECK(tst_frame_init_rgb24(&fb, 64u, 48u, 1u, 192u));
    fill_std_scene_rgb(&fa, 0, 128u, 180u, 180u);
    fill_std_scene_rgb(&fb, 0, 128u, 180u, 180u);
    for (i = 0; i < 4u; ++i) {
        rgb_fill_roi_tint_noise(&fa, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                                k_corner_rects[i][3], 190u, 177u, 180u, 2);
        rgb_fill_roi_tint_noise(&fb, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                                k_corner_rects[i][3], 190u, 177u, 180u, 2);
    }
    m = make_manifest(ISP_EVAL_PIX_RGB24, 64u, 48u, 1u, 192u, 0u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 6.256, 6.256, 0.2);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 2.828, 2.828, 0.05);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_limited_range_normalization(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;

    /* Limited-range Y=200 -> RGB 214; Y=160 -> 168; Y=180 -> 191 (neutral chroma). */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, 200u, 180u, 128u, 128u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_center_luma", 214.0, 214.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 46.0 / 214.0 * 100.0, 23.0 / 214.0 * 100.0, 0.02);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

/* ---------------------------------------------------------------------- */
/* Suite: guards                                                           */
/* ---------------------------------------------------------------------- */

static void test_overcompensation(void)
{
    isp_eval_module_result res;
    isp_eval_status status;
    const isp_eval_metric_result *m;

    /* Mild over-compensation: corners brighter than center by 4%. */
    status = run_flat_nv12(200u, 160u, 200u, 208u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_dark_corner_pct", 20.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_overcomp_pct", 0.0, 4.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(res.verdict_reason, "target_improved_with_side_effect_cost");
    CHECK(strstr(res.side_effect_note, "overcompensation") != NULL);

    /* Severe over-compensation: absolute error unchanged (20% -> 20% opposite sign). */
    status = run_flat_nv12(200u, 160u, 200u, 240u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 20.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_overcomp_pct", 0.0, 20.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_cost_without_target_improvement");
    m = find_metric(&res, "alsc_worst_overcomp_pct");
    CHECK(m != NULL && m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
}

static void test_center_darkening_rejected(void)
{
    isp_eval_module_result res;
    isp_eval_status status;

    /* Fake improvement: B darkens center from 200 to 170 to equalize corners. */
    status = run_flat_nv12(200u, 160u, 170u, 170u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_center_luma", 200.0, 170.0, 0.01);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 0.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strstr(res.side_effect_note, "center_darkened") != NULL);

    /* Within 5% center tolerance (-2%) a real uniformity improvement is accepted. */
    status = run_flat_nv12(200u, 160u, 196u, 188u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_center_luma", 200.0, 196.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
}

static void test_highlight_clipping_rejected(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;

    /* B keeps ROIs valid but clips the rest of the frame white (+72.9 pp clipped). */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 255u, 200u, 190u, 128u, 128u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 5.0, 0.01);
    CHECK_METRIC(&res, "alsc_highlight_clip_pct", 0.0, 2240.0 / 3072.0 * 100.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strstr(res.side_effect_note, "highlight_clipping") != NULL);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* B pushes the whole output to white: saturated ROIs must invalidate, not improve. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 255u, 255u, 255u, 128u, 128u);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "saturated_roi:center:arm_b");
    CHECK(res.verdict != ISP_EVAL_VERDICT_IMPROVED && res.verdict != ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_near_black_rejected(void)
{
    isp_eval_module_result res;
    isp_eval_status status;
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;

    /* Single near-black corner in arm B invalidates the analysis. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, 200u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0, k_corner_rects[1][0], k_corner_rects[1][1], k_corner_rects[1][2], k_corner_rects[1][3],
                  10u, 128u, 128u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "near_black_roi:corner_tr:arm_b");
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* Near-black arm A center likewise invalidates rather than dividing by ~0. */
    status = run_flat_nv12(10u, 8u, 200u, 192u, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "near_black_roi:center:arm_a");
}

static void test_noise_cost_and_reduction(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;
    size_t i;

    /* Arm B adds +/-3 checkerboard noise in the corners: spatial noise sigma = sqrt(18) = 4.2426. */
    CHECK(tst_frame_init_rgb24(&fa, 64u, 48u, 1u, 192u));
    CHECK(tst_frame_init_rgb24(&fb, 64u, 48u, 1u, 192u));
    fill_std_scene_rgb(&fa, 0, 128u, 200u, 180u);
    fill_std_scene_rgb(&fb, 0, 128u, 200u, 180u);
    for (i = 0; i < 4u; ++i) {
        rgb_fill_roi_noise(&fb, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                           k_corner_rects[i][3], 180u, 3);
    }
    m = make_manifest(ISP_EVAL_PIX_RGB24, 64u, 48u, 1u, 192u, 0u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 0.0, 4.2426, 0.05);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 10.0, 10.0, 0.01);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_cost_without_target_improvement");
    CHECK(strstr(res.side_effect_note, "corner_noise") != NULL);

    /* Reverse direction: noise removed -> side effect clean, no target change. */
    for (i = 0; i < 4u; ++i) {
        rgb_fill_roi(&fa, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2], k_corner_rects[i][3],
                     180u, 180u, 180u);
        rgb_fill_roi(&fb, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2], k_corner_rects[i][3],
                     180u, 180u, 180u);
        rgb_fill_roi_noise(&fa, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2],
                           k_corner_rects[i][3], 180u, 3);
    }
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 4.2426, 0.0, 0.05);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

/* ---------------------------------------------------------------------- */
/* Suite: chroma_stride                                                    */
/* ---------------------------------------------------------------------- */

static void test_rgb24_and_stride(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;

    /* RGB24 with padded stride 204 (64*3+12); padding is 0xA5 garbage. */
    CHECK(tst_frame_init_rgb24(&fa, 64u, 48u, 1u, 204u));
    CHECK(tst_frame_init_rgb24(&fb, 64u, 48u, 1u, 204u));
    fill_std_scene_rgb(&fa, 0, 128u, 200u, 160u);
    fill_std_scene_rgb(&fb, 0, 128u, 200u, 192u);
    m = make_manifest(ISP_EVAL_PIX_RGB24, 64u, 48u, 1u, 192u, 0u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_center_luma", 200.0, 200.0, 0.01);
    CHECK_METRIC(&res, "alsc_highlight_clip_pct", 0.0, 0.0, 0.01);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* NV12 with padded strides (stride_y=80, stride_uv=72); padding content must be ignored. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 80u, 72u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 80u, 72u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, 200u, 192u, 128u, 128u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 80u, 72u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_corner_spatial_noise", 0.0, 0.0, 0.01);
    CHECK_METRIC(&res, "alsc_highlight_clip_pct", 0.0, 0.0, 0.01);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_chroma_regions(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;
    size_t i;

    /* NV12 full-range BT.709: B adds corner V=+10 (Cr +10) with Y unchanged. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 180u, 180u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, 180u, 180u, 128u, 138u);
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 0.0, 10.09, 0.2);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 0.0, 0.097, 0.05);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_cost_without_target_improvement");
    CHECK(strstr(res.side_effect_note, "corner_color_cast") != NULL);

    /* Reverse: color cast removed -> clean side effect, no target change. */
    fill_std_scene_nv12(&fa, 0, 128u, 180u, 180u, 128u, 138u);
    fill_std_scene_nv12(&fb, 0, 128u, 180u, 180u, 128u, 128u);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 10.09, 0.0, 0.2);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    tst_frame_free(&fa);
    tst_frame_free(&fb);

    /* RGB24: B corners tinted (190,177,180) vs gray center/corners; luma almost unchanged. */
    CHECK(tst_frame_init_rgb24(&fa, 64u, 48u, 1u, 192u));
    CHECK(tst_frame_init_rgb24(&fb, 64u, 48u, 1u, 192u));
    fill_std_scene_rgb(&fa, 0, 128u, 180u, 180u);
    fill_std_scene_rgb(&fb, 0, 128u, 180u, 180u);
    for (i = 0; i < 4u; ++i) {
        rgb_fill_roi(&fb, 0, k_corner_rects[i][0], k_corner_rects[i][1], k_corner_rects[i][2], k_corner_rects[i][3],
                     190u, 177u, 180u);
    }
    m = make_manifest(ISP_EVAL_PIX_RGB24, 64u, 48u, 1u, 192u, 0u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    add_standard_rois(&m);
    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_valid(&res);
    CHECK_METRIC(&res, "alsc_corner_color_cast", 0.0, 6.256, 0.2);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

static void test_noise_unmeasurable_side_effect(void)
{
    tst_frame fa;
    tst_frame fb;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_status status;
    const isp_eval_metric_result *noise;

    /* 1x1 ROIs: brightness/color cast measurable, but spatial noise has no adjacent pair. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    nv12_fill_all(&fa, 0, 128u, 128u, 128u);
    nv12_fill_all(&fb, 0, 128u, 128u, 128u);
    nv12_fill_roi(&fa, 0, 32u, 24u, 1u, 1u, 200u, 128u, 128u);
    nv12_fill_roi(&fb, 0, 32u, 24u, 1u, 1u, 200u, 128u, 128u);
    nv12_fill_roi(&fa, 0, 4u, 4u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0, 59u, 4u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0, 4u, 43u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fa, 0, 59u, 43u, 1u, 1u, 160u, 128u, 128u);
    nv12_fill_roi(&fb, 0, 4u, 4u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0, 59u, 4u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0, 4u, 43u, 1u, 1u, 192u, 128u, 128u);
    nv12_fill_roi(&fb, 0, 59u, 43u, 1u, 1u, 192u, 128u, 128u);

    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_roi(&m, "center", 32u, 24u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_tl", 4u, 4u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_tr", 59u, 4u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_bl", 4u, 43u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&m, "corner_br", 59u, 43u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);

    status = eval_frames(&m, &fa, &fb, &res);
    CHECK(status == ISP_EVAL_OK);
    CHECK(res.metric_count == 7u);
    CHECK_METRIC(&res, "alsc_worst_corner_dev_pct", 20.0, 4.0, 0.01);
    noise = find_metric(&res, "alsc_corner_spatial_noise");
    CHECK(noise != NULL && !noise->valid);
    if (noise != NULL) {
        CHECK(strstr(noise->invalid_reason, "noise_unmeasurable:roi_too_small:corner_tl") != NULL);
    }
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(res.verdict_reason, "side_effect_not_measured");
    CHECK(res.side_effect_note[0] != '\0');
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

/* ---------------------------------------------------------------------- */
/* Suite: abnormal                                                         */
/* ---------------------------------------------------------------------- */

static void test_abnormal_inputs(void)
{
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_manifest m;
    isp_eval_eval_input in;
    tst_frame fa;
    tst_frame fb;
    isp_eval_source *sa;
    isp_eval_source *sb;
    isp_eval_status status;
    size_t i;

    /* API misuse: NULL out / NULL input -> INVALID_ARG. */
    m = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    add_standard_rois(&m);
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_alsc(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_alsc(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    /* Common valid in-memory frames/sources for manifest-driven subcases. */
    CHECK(tst_frame_init_nv12(&fa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&fb, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
    fill_std_scene_nv12(&fa, 0, 128u, 200u, 160u, 128u, 128u);
    fill_std_scene_nv12(&fb, 0, 128u, 200u, 192u, 128u, 128u);
    sa = tst_wrap_source(&fa);
    sb = tst_wrap_source(&fb);
    CHECK(sa != NULL && sb != NULL);
    if (sa == NULL || sb == NULL) {
        isp_eval_source_close(sa);
        isp_eval_source_close(sb);
        tst_frame_free(&fa);
        tst_frame_free(&fb);
        return;
    }
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = sa;
    in.arm_b = sb;

    /* Missing manifest / missing arm source -> UNVERIFIED with core reason. */
    in.manifest = NULL;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_manifest");
    in.manifest = &m;

    in.arm_b = NULL;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_source:arm_b");
    in.arm_b = sb;

    /* switch_confirmed = no -> UNVERIFIED switch_not_confirmed. */
    m.switch_confirmed = false;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "switch_not_confirmed");
    m.switch_confirmed = true;

    /* Missing required ROI corner_br. */
    m.roi_count = 4u; /* drops corner_br (index 4) */
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_roi:corner_br");
    add_roi(&m, "corner_br", k_corner_rects[3][0], k_corner_rects[3][1], k_corner_rects[3][2], k_corner_rects[3][3],
            ISP_EVAL_ROI_PRIMARY);

    /* Required ROI exists but is a guard ROI instead of primary. */
    m.rois[1].role = ISP_EVAL_ROI_GUARD;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "roi_role_invalid:corner_tl");
    m.rois[1].role = ISP_EVAL_ROI_PRIMARY;

    /* ROI out of frame bounds caught by pair reader. */
    m.rois[4].x = 60u;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "invalid_roi");
    m.rois[4].x = k_corner_rects[3][0];

    /* No primary ROI at all -> pair reader missing_primary_roi. */
    for (i = 0; i < m.roi_count; ++i) {
        m.rois[i].role = ISP_EVAL_ROI_GUARD;
    }
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "missing_primary_roi");
    for (i = 0; i < m.roi_count; ++i) {
        m.rois[i].role = ISP_EVAL_ROI_PRIMARY;
    }

    /* frame_count = 0 rejected by pair reader. */
    m.frame_count = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_eval_alsc(&in, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    check_all_metrics_invalid(&res, "sequence_invalid");
    m.frame_count = 1;

    /* Multi-frame sequence (implemented single-frame only) -> UNVERIFIED. */
    {
        tst_frame fa2;
        tst_frame fb2;
        isp_eval_manifest mf;

        CHECK(tst_frame_init_nv12(&fa2, 64u, 48u, 2u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&fb2, 64u, 48u, 2u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
        fill_std_scene_nv12(&fa2, 0, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene_nv12(&fb2, 0, 128u, 200u, 192u, 128u, 128u);
        mf = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 2u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        add_standard_rois(&mf);
        mf.frame_count = 2u;
        mf.start_frame = 0u;
        mf.warmup_frames = 0u;
        status = eval_frames(&mf, &fa2, &fb2, &res);
        CHECK(status == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence");

        /* warmup_frames != 0 likewise unsupported. */
        mf.frame_count = 1u;
        mf.start_frame = 1u;
        mf.warmup_frames = 1u;
        status = eval_frames(&mf, &fa2, &fb2, &res);
        CHECK(status == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "unsupported_sequence");

        tst_frame_free(&fa2);
        tst_frame_free(&fb2);
    }

    /* A/B dimension mismatch -> UNVERIFIED ab_mismatch. */
    {
        tst_frame mfa;
        tst_frame mfb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&mfa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&mfb, 62u, 48u, 1u, 62u, 62u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
        fill_std_scene_nv12(&mfa, 0, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene_nv12(&mfb, 0, 128u, 200u, 192u, 128u, 128u);
        mm = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        add_standard_rois(&mm);
        status = eval_frames(&mm, &mfa, &mfb, &res);
        CHECK(status == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&mfa);
        tst_frame_free(&mfb);
    }

    /* A/B format mismatch NV12 vs RGB24 -> UNVERIFIED ab_mismatch. */
    {
        tst_frame mfa;
        tst_frame mfb;
        isp_eval_manifest mm;

        CHECK(tst_frame_init_nv12(&mfa, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_rgb24(&mfb, 64u, 48u, 1u, 192u));
        fill_std_scene_nv12(&mfa, 0, 128u, 200u, 160u, 128u, 128u);
        fill_std_scene_rgb(&mfb, 0, 128u, 200u, 192u);
        mm = make_manifest(ISP_EVAL_PIX_NV12, 64u, 48u, 1u, 64u, 64u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
        add_standard_rois(&mm);
        status = eval_frames(&mm, &mfa, &mfb, &res);
        CHECK(status == ISP_EVAL_OK);
        check_all_metrics_invalid(&res, "ab_mismatch");
        tst_frame_free(&mfa);
        tst_frame_free(&mfb);
    }

    isp_eval_source_close(sa);
    isp_eval_source_close(sb);
    tst_frame_free(&fa);
    tst_frame_free(&fb);
}

/* ---------------------------------------------------------------------- */
/* Runner                                                                  */
/* ---------------------------------------------------------------------- */

typedef struct test_suite {
    const char *name;
    void (*fn)(void);
} test_suite;

static void suite_positive(void)
{
    test_positive_improvement();
    test_degraded();
    test_identical();
    test_limited_range_normalization();
}

static void suite_guards(void)
{
    test_overcompensation();
    test_center_darkening_rejected();
    test_highlight_clipping_rejected();
    test_near_black_rejected();
    test_noise_cost_and_reduction();
    test_noise_unmeasurable_side_effect();
}

static void suite_chroma_stride(void)
{
    test_rgb24_and_stride();
    test_chroma_regions();
}

static void suite_abnormal(void)
{
    test_abnormal_inputs();
}

static const test_suite k_suites[] = {
    { "positive", suite_positive },
    { "guards", suite_guards },
    { "chroma_stride", suite_chroma_stride },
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
        for (i = 0; i < sizeof(k_suites) / sizeof(k_suites[0]); ++i) {
            if (strcmp(argv[1], k_suites[i].name) == 0) {
                g_checks = 0;
                g_failures = 0;
                k_suites[i].fn();
                printf("alsc suite '%s': %d checks, %d failures\n", k_suites[i].name, g_checks, g_failures);
                return g_failures == 0 ? 0 : 1;
            }
        }
        fprintf(stderr, "unknown suite: %s\n", argv[1]);
        return 2;
    }

    for (i = 0; i < sizeof(k_suites) / sizeof(k_suites[0]); ++i) {
        int checks_before = g_checks;
        int failures_before = g_failures;
        int c;
        int f;

        k_suites[i].fn();
        c = g_checks - checks_before;
        f = g_failures - failures_before;
        printf("alsc suite '%s': %d checks, %d failures\n", k_suites[i].name, c, f);
    }
    printf("alsc test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
