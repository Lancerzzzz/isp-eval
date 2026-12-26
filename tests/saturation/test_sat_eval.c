/*
 * Saturation evaluator tests (pure C11, in-memory NV12/RGB24 sources).
 *
 * Covers:
 *  - improvement / clean, no change (A == B), reverse/worse, blind
 *    saturation increase rejected, small sub-threshold change
 *  - cross-zero circular hue drift, low-chroma hue gating, target-chroma
 *    error and signed bias
 *  - cost side effects: non-target hue drift, value shift, worst patch,
 *    neutral guard cast/bleed/value/clipping, primary gamut clipping
 *  - malformed grid, missing/invalid/unopened/degenerate reference
 *  - missing/wrong ROIs, unsupported sequence/format, A/B mismatch,
 *    switch unconfirmed, API misuse, source EOF, malformed frame views
 *  - grid boundaries/inset, odd ROI geometry/offset, non-divisible cells
 *  - padded Y/UV/RGB strides with poisoned padding
 *  - start_frame skipping with warmup_frames = 0
 */
#include "isp_eval/isp_eval.h"
#include "sat_color.h"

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
            fprintf(stderr, "FAIL %s:%d: %s = %.12f, expected %.12f +/- %.12f\n", __FILE__, __LINE__, \
                    #actual, a_, e_, t_);                                                           \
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
    bool override_view;
    isp_eval_pixel_format view_format;
    uint32_t view_width;
    uint32_t view_height;
    uint32_t view_stride_y;
    uint32_t view_stride_uv;
    isp_eval_yuv_range view_range;
    isp_eval_yuv_matrix view_matrix;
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

static void tst_frame_view_at(const t_frame *f, uint32_t frame_index, isp_eval_frame_view *v)
{
    const uint8_t *base;

    memset(v, 0, sizeof(*v));
    if (frame_index >= f->frame_count) {
        frame_index = 0;
    }
    base = f->data + (size_t)frame_index * f->frame_bytes;
    v->format = f->format;
    v->width = f->width;
    v->height = f->height;
    v->range = f->range;
    v->matrix = f->matrix;
    v->data[0] = base;
    v->stride[0] = f->stride_y;
    if (f->format == ISP_EVAL_PIX_NV12) {
        v->data[1] = base + (size_t)f->stride_y * (size_t)f->height;
        v->stride[1] = f->stride_uv;
    } else {
        v->data[1] = NULL;
        v->stride[1] = 0u;
    }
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
    uint32_t sy;
    uint32_t suv;
    isp_eval_pixel_format fmt;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;

    if (out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_frame is null");
    }
    if (ms->next_index >= ms->actual_frames) {
        return ISP_EVAL_EOF;
    }
    base = ms->data + (size_t)ms->next_index * ms->frame_bytes;
    fmt = ms->override_view ? ms->view_format : ms->info.format;
    w = ms->override_view && ms->view_width != 0u ? ms->view_width : ms->info.width;
    h = ms->override_view && ms->view_height != 0u ? ms->view_height : ms->info.height;
    sy = ms->override_view && ms->view_stride_y != 0u ? ms->view_stride_y : ms->stride_y;
    suv = ms->override_view && ms->view_stride_uv != 0u ? ms->view_stride_uv : ms->stride_uv;
    range = ms->override_view ? ms->view_range : ms->info.range;
    matrix = ms->override_view ? ms->view_matrix : ms->info.matrix;
    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->format = fmt;
    out_frame->width = w;
    out_frame->height = h;
    out_frame->range = range;
    out_frame->matrix = matrix;
    out_frame->data[0] = base;
    out_frame->stride[0] = sy;
    if (fmt == ISP_EVAL_PIX_NV12) {
        out_frame->data[1] = base + (size_t)sy * (size_t)h;
        out_frame->stride[1] = suv;
    } else {
        out_frame->data[1] = NULL;
        out_frame->stride[1] = 0u;
    }
    ++ms->next_index;
    return ISP_EVAL_OK;
}

static const isp_eval_source_ops TST_OPS = {tst_mem_info, tst_mem_reset, tst_mem_next, NULL};

static void tst_source_bind(t_mem_source *src, const t_frame *f)
{
    memset(src, 0, sizeof(*src));
    src->base.ops = &TST_OPS;
    src->base.impl = src;
    src->info.format = f->format;
    src->info.width = f->width;
    src->info.height = f->height;
    src->info.frame_count = f->frame_count;
    src->info.range = f->range;
    src->info.matrix = f->matrix;
    src->stride_y = f->stride_y;
    src->stride_uv = f->stride_uv;
    src->actual_frames = f->frame_count;
    src->next_index = 0u;
    src->data = f->data;
    src->frame_bytes = f->frame_bytes;
    src->view_range = f->range;
    src->view_matrix = f->matrix;
}

/* ---------------------------------------------------------------------- */
/* Pixel writing and decoding helpers                                      */
/* ---------------------------------------------------------------------- */

static void nv12_fill_rect(t_frame *f, uint32_t frame_idx, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                           uint8_t yv, uint8_t uv, uint8_t vv)
{
    uint8_t *base = f->data + (size_t)frame_idx * f->frame_bytes;
    uint8_t *yplane = base;
    uint8_t *uvplane = base + (size_t)f->stride_y * (size_t)f->height;
    uint32_t px;
    uint32_t py;
    uint32_t cx;
    uint32_t cy;
    uint32_t cx0;
    uint32_t cx1;
    uint32_t cy0;
    uint32_t cy1;

    if (f->format != ISP_EVAL_PIX_NV12 || frame_idx >= f->frame_count || w == 0u || h == 0u) {
        return;
    }
    for (py = y0; py < y0 + h; ++py) {
        if (py >= f->height) {
            break;
        }
        for (px = x0; px < x0 + w; ++px) {
            if (px >= f->width) {
                break;
            }
            yplane[(size_t)py * f->stride_y + px] = yv;
        }
    }
    cx0 = x0 / 2u;
    cx1 = (x0 + w + 1u) / 2u;
    cy0 = y0 / 2u;
    cy1 = (y0 + h + 1u) / 2u;
    if (cx1 > f->width / 2u) {
        cx1 = f->width / 2u;
    }
    if (cy1 > f->height / 2u) {
        cy1 = f->height / 2u;
    }
    for (cy = cy0; cy < cy1; ++cy) {
        for (cx = cx0; cx < cx1; ++cx) {
            uint8_t *uvp = uvplane + (size_t)cy * f->stride_uv + (size_t)cx * 2u;
            uvp[0] = uv;
            uvp[1] = vv;
        }
    }
}

static void rgb24_fill_rect(t_frame *f, uint32_t frame_idx, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                            uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t *base = f->data + (size_t)frame_idx * f->frame_bytes;
    uint32_t px;
    uint32_t py;

    if (f->format != ISP_EVAL_PIX_RGB24 || frame_idx >= f->frame_count || w == 0u || h == 0u) {
        return;
    }
    for (py = y0; py < y0 + h && py < f->height; ++py) {
        for (px = x0; px < x0 + w && px < f->width; ++px) {
            uint8_t *p = base + (size_t)py * f->stride_y + (size_t)px * 3u;
            p[0] = r;
            p[1] = g;
            p[2] = b;
        }
    }
}

static void decode_yuv(isp_eval_yuv_range range, isp_eval_yuv_matrix matrix, uint8_t yv, uint8_t uv, uint8_t vv,
                       uint8_t rgb[3])
{
    uint8_t yplane[4] = {yv, yv, yv, yv};
    uint8_t uvplane[2] = {uv, vv};
    isp_eval_frame_view fv;
    isp_eval_error err;

    memset(&fv, 0, sizeof(fv));
    fv.format = ISP_EVAL_PIX_NV12;
    fv.width = 2u;
    fv.height = 2u;
    fv.data[0] = yplane;
    fv.data[1] = uvplane;
    fv.stride[0] = 2u;
    fv.stride[1] = 2u;
    fv.range = range;
    fv.matrix = matrix;
    rgb[0] = 0u;
    rgb[1] = 0u;
    rgb[2] = 0u;
    isp_eval_error_clear(&err);
    if (isp_eval_frame_get_rgb8(&fv, 0u, 0u, rgb, &err) != ISP_EVAL_OK) {
        rgb[0] = 0u;
        rgb[1] = 0u;
        rgb[2] = 0u;
    }
}

static int test_round_int(double v)
{
    return (int)(v >= 0.0 ? v + 0.5 : v - 0.5);
}

static void test_yuv_from_rgb(int r, int g, int b, uint8_t yuv[3])
{
    double rd = (double)r;
    double gd = (double)g;
    double bd = (double)b;
    double kr = 0.2126;
    double kb = 0.0722;
    double kg = 1.0 - kr - kb;
    double yp = kr * rd + kg * gd + kb * bd;
    double cb = (bd - yp) / (2.0 * (1.0 - kb));
    double cr = (rd - yp) / (2.0 * (1.0 - kr));
    int ycode = test_round_int(yp * (219.0 / 255.0) + 16.0);
    int ucode = test_round_int(cb * (224.0 / 255.0) + 128.0);
    int vcode = test_round_int(cr * (224.0 / 255.0) + 128.0);

    if (ycode < 16) {
        ycode = 16;
    }
    if (ycode > 235) {
        ycode = 235;
    }
    if (ucode < 16) {
        ucode = 16;
    }
    if (ucode > 240) {
        ucode = 240;
    }
    if (vcode < 16) {
        vcode = 16;
    }
    if (vcode > 240) {
        vcode = 240;
    }
    yuv[0] = (uint8_t)ycode;
    yuv[1] = (uint8_t)ucode;
    yuv[2] = (uint8_t)vcode;
}

/* ---------------------------------------------------------------------- */
/* Base chart geometry and palettes                                        */
/* ---------------------------------------------------------------------- */

#define CHART_COLS 3u
#define CHART_ROWS 2u
#define ARM_W 32u
#define ARM_H 24u
#define PRIMARY_X 0u
#define PRIMARY_Y 0u
#define PRIMARY_W 24u
#define PRIMARY_H 12u
#define GUARD_X 0u
#define GUARD_Y 12u
#define GUARD_W 24u
#define GUARD_H 12u
#define REF_W 24u
#define REF_H 12u
#define CHART_INSET 1u
#define CELL_W 8u
#define CELL_H 6u
#define PATCH_COUNT 6u
#define HUE_CHROMA_MIN 0.08

static uint8_t BASE_YUV[PATCH_COUNT][3] = {
    {90u, 95u, 205u},   /* red-orange */
    {130u, 90u, 110u},  /* green */
    {90u, 195u, 110u},  /* blue */
    {150u, 95u, 165u},  /* orange-yellow */
    {128u, 128u, 128u}, /* neutral gray */
    {120u, 128u, 131u}  /* low chroma near neutral */
};

static uint8_t clamp_code(int v)
{
    if (v < 16) {
        return 16u;
    }
    if (v > 240) {
        return 240u;
    }
    return (uint8_t)v;
}

static void scale_chart_yuv(uint8_t in[PATCH_COUNT][3], double k, uint8_t out[PATCH_COUNT][3])
{
    uint32_t i;

    for (i = 0; i < PATCH_COUNT; ++i) {
        out[i][0] = in[i][0];
        out[i][1] = clamp_code(128 + test_round_int((double)((int)in[i][1] - 128) * k));
        out[i][2] = clamp_code(128 + test_round_int((double)((int)in[i][2] - 128) * k));
    }
}

static void shift_y_chart(uint8_t in[PATCH_COUNT][3], int dy, uint8_t out[PATCH_COUNT][3])
{
    uint32_t i;

    for (i = 0; i < PATCH_COUNT; ++i) {
        int y = (int)in[i][0] + dy;
        if (y < 0) {
            y = 0;
        }
        if (y > 255) {
            y = 255;
        }
        out[i][0] = (uint8_t)y;
        out[i][1] = in[i][1];
        out[i][2] = in[i][2];
    }
}

static void fill_chart_cells(t_frame *arm, uint32_t frame_idx, uint8_t yuv[PATCH_COUNT][3])
{
    uint32_t row;
    uint32_t col;

    for (row = 0; row < CHART_ROWS; ++row) {
        for (col = 0; col < CHART_COLS; ++col) {
            uint32_t idx = row * CHART_COLS + col;
            nv12_fill_rect(arm, frame_idx, PRIMARY_X + col * CELL_W, PRIMARY_Y + row * CELL_H, CELL_W, CELL_H, yuv[idx][0],
                           yuv[idx][1], yuv[idx][2]);
        }
    }
}

static void build_arm_chart(t_frame *arm, uint8_t yuv[PATCH_COUNT][3])
{
    if (!tst_frame_init_nv12(arm, ARM_W, ARM_H, 1u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709)) {
        CHECK(false);
        return;
    }
    fill_chart_cells(arm, 0u, yuv);
    nv12_fill_rect(arm, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
}

static void build_ref_chart(t_frame *ref, uint8_t yuv[PATCH_COUNT][3])
{
    uint32_t row;
    uint32_t col;

    if (!tst_frame_init_rgb24(ref, REF_W, REF_H, 1u, REF_W * 3u)) {
        CHECK(false);
        return;
    }
    for (row = 0; row < CHART_ROWS; ++row) {
        for (col = 0; col < CHART_COLS; ++col) {
            uint32_t idx = row * CHART_COLS + col;
            uint8_t rgb[3];
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, yuv[idx][0], yuv[idx][1], yuv[idx][2], rgb);
            rgb24_fill_rect(ref, 0u, col * CELL_W, row * CELL_H, CELL_W, CELL_H, rgb[0], rgb[1], rgb[2]);
        }
    }
}

static void build_ref_from_rgb_cells(t_frame *ref, uint8_t rgb_cells[PATCH_COUNT][3])
{
    uint32_t row;
    uint32_t col;

    if (!tst_frame_init_rgb24(ref, REF_W, REF_H, 1u, REF_W * 3u)) {
        CHECK(false);
        return;
    }
    for (row = 0; row < CHART_ROWS; ++row) {
        for (col = 0; col < CHART_COLS; ++col) {
            uint32_t idx = row * CHART_COLS + col;
            rgb24_fill_rect(ref, 0u, col * CELL_W, row * CELL_H, CELL_W, CELL_H, rgb_cells[idx][0], rgb_cells[idx][1],
                            rgb_cells[idx][2]);
        }
    }
}

static void copy_frame(t_frame *dst, const t_frame *src)
{
    size_t total = src->frame_bytes * (size_t)src->frame_count;

    *dst = *src;
    dst->data = (uint8_t *)malloc(total);
    if (dst->data == NULL) {
        CHECK(false);
        dst->data = NULL;
        return;
    }
    memcpy(dst->data, src->data, total);
}

/* ---------------------------------------------------------------------- */
/* Manifest / source invocation helpers                                    */
/* ---------------------------------------------------------------------- */

static void manifest_init(isp_eval_manifest *m)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "test_saturation");
    m->module = ISP_EVAL_MODULE_SATURATION;
    m->switch_confirmed = true;
    m->start_frame = 0u;
    m->frame_count = 1u;
    m->warmup_frames = 0u;
    m->refs[ISP_EVAL_REF_COLOR_CHART].present = true;
    m->refs[ISP_EVAL_REF_COLOR_CHART].valid = true;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.format = ISP_EVAL_PIX_RGB24;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.width = REF_W;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.height = REF_H;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.frames = 1u;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.stride_y = REF_W * 3u;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.range = ISP_EVAL_RANGE_FULL;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.matrix = ISP_EVAL_MATRIX_RGB;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_cols = CHART_COLS;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_rows = CHART_ROWS;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = CHART_INSET;
    m->roi_count = 2u;
    (void)snprintf(m->rois[0].name, sizeof(m->rois[0].name), "color_patches");
    m->rois[0].x = PRIMARY_X;
    m->rois[0].y = PRIMARY_Y;
    m->rois[0].width = PRIMARY_W;
    m->rois[0].height = PRIMARY_H;
    m->rois[0].role = ISP_EVAL_ROI_PRIMARY;
    (void)snprintf(m->rois[1].name, sizeof(m->rois[1].name), "neutral_guard");
    m->rois[1].x = GUARD_X;
    m->rois[1].y = GUARD_Y;
    m->rois[1].width = GUARD_W;
    m->rois[1].height = GUARD_H;
    m->rois[1].role = ISP_EVAL_ROI_GUARD;
}

static isp_eval_status invoke_sources(isp_eval_eval_input *in, isp_eval_module_result *res, isp_eval_error *err)
{
    memset(res, 0, sizeof(*res));
    isp_eval_error_clear(err);
    return isp_eval_eval_saturation(in, res, err);
}

static isp_eval_status invoke_frames(const isp_eval_manifest *m, const t_frame *a, const t_frame *b,
                                     const t_frame *ref, isp_eval_module_result *res, isp_eval_error *err)
{
    t_mem_source sa;
    t_mem_source sb;
    t_mem_source sr;
    isp_eval_eval_input in;

    memset(&sa, 0, sizeof(sa));
    memset(&sb, 0, sizeof(sb));
    memset(&sr, 0, sizeof(sr));
    memset(&in, 0, sizeof(in));
    in.manifest = m;
    if (a != NULL) {
        tst_source_bind(&sa, a);
        in.arm_a = &sa.base;
    }
    if (b != NULL) {
        tst_source_bind(&sb, b);
        in.arm_b = &sb.base;
    }
    if (ref != NULL) {
        tst_source_bind(&sr, ref);
        in.refs[ISP_EVAL_REF_COLOR_CHART] = &sr.base;
    }
    return invoke_sources(&in, res, err);
}

/* ---------------------------------------------------------------------- */
/* Test-side expected metric calculation                                   */
/* ---------------------------------------------------------------------- */

typedef struct test_hsv_sample {
    double h;
    double s;
    double v;
    double c;
} test_hsv_sample;

typedef struct exp_sat_metrics {
    double err_mean_a;
    double err_mean_b;
    double err_max_a;
    double err_max_b;
    double bias_a;
    double bias_b;
    bool hue_valid;
    double hue_a;
    double hue_b;
    double val_err_a;
    double val_err_b;
    double guard_chroma_a;
    double guard_chroma_b;
    double guard_colored_a;
    double guard_colored_b;
    double guard_value_a;
    double guard_value_b;
    double guard_clip_a;
    double guard_clip_b;
    double primary_clip_a;
    double primary_clip_b;
} exp_sat_metrics;

static void test_rgb_hsv(double r8, double g8, double b8, test_hsv_sample *out)
{
    double r = r8 / 255.0;
    double g = g8 / 255.0;
    double b = b8 / 255.0;
    double mx = r > g ? r : g;
    double mn = r < g ? r : g;

    if (b > mx) {
        mx = b;
    }
    if (b < mn) {
        mn = b;
    }
    out->v = mx;
    out->c = mx - mn;
    out->s = mx > 0.0 ? out->c / mx : 0.0;
    out->h = 0.0;
    if (out->c > 0.0) {
        double h;
        if (mx == r) {
            h = 60.0 * ((g - b) / out->c);
            if (h < 0.0) {
                h += 360.0;
            }
        } else if (mx == g) {
            h = 60.0 * (((b - r) / out->c) + 2.0);
        } else {
            h = 60.0 * (((r - g) / out->c) + 4.0);
        }
        if (h >= 360.0) {
            h -= 360.0;
        }
        if (h < 0.0) {
            h += 360.0;
        }
        out->h = h;
    }
}

static double test_hue_dist(double a, double b)
{
    double d = a - b;

    while (d > 180.0) {
        d -= 360.0;
    }
    while (d < -180.0) {
        d += 360.0;
    }
    return d < 0.0 ? -d : d;
}

static bool test_patch_box(uint32_t extent, uint32_t count, uint32_t index, uint32_t inset, uint32_t *start_out,
                           uint32_t *size_out)
{
    uint64_t x0 = ((uint64_t)index * (uint64_t)extent) / (uint64_t)count;
    uint64_t x1 = (((uint64_t)index + 1u) * (uint64_t)extent) / (uint64_t)count;
    uint64_t s0 = x0 + (uint64_t)inset;
    uint64_t s1 = x1 - (uint64_t)inset;

    if (x1 <= x0 || x1 - x0 <= 2u * (uint64_t)inset || s1 <= s0 || s0 > 0xFFFFFFFFu || s1 > 0xFFFFFFFFu) {
        return false;
    }
    *start_out = (uint32_t)s0;
    *size_out = (uint32_t)(s1 - s0);
    return true;
}

static bool test_patch_mean(const isp_eval_frame_view *fv, uint32_t fx, uint32_t fy, uint32_t gw, uint32_t gh,
                            uint32_t cols, uint32_t rows, uint32_t inset, uint32_t col, uint32_t row,
                            double mean[3], uint64_t *clipped_out, uint64_t *sampled_out)
{
    uint32_t sx;
    uint32_t sy;
    uint32_t sw;
    uint32_t sh;
    uint32_t y;
    uint32_t x;
    double sum[3] = {0.0, 0.0, 0.0};
    uint64_t clipped = 0;
    uint64_t sampled = 0;

    if (!test_patch_box(gw, cols, col, inset, &sx, &sw) || !test_patch_box(gh, rows, row, inset, &sy, &sh)) {
        return false;
    }
    for (y = 0; y < sh; ++y) {
        for (x = 0; x < sw; ++x) {
            uint8_t rgb[3];
            isp_eval_error err;

            isp_eval_error_clear(&err);
            if (isp_eval_frame_get_rgb8(fv, fx + sx + x, fy + sy + y, rgb, &err) != ISP_EVAL_OK) {
                return false;
            }
            sum[0] += (double)rgb[0];
            sum[1] += (double)rgb[1];
            sum[2] += (double)rgb[2];
            if (rgb[0] == 0u || rgb[0] == 255u || rgb[1] == 0u || rgb[1] == 255u || rgb[2] == 0u || rgb[2] == 255u) {
                ++clipped;
            }
            ++sampled;
        }
    }
    if (sampled == 0u) {
        return false;
    }
    mean[0] = sum[0] / (double)sampled;
    mean[1] = sum[1] / (double)sampled;
    mean[2] = sum[2] / (double)sampled;
    if (clipped_out != NULL) {
        *clipped_out = clipped;
    }
    if (sampled_out != NULL) {
        *sampled_out = sampled;
    }
    return true;
}

static bool test_guard_stats(const isp_eval_frame_view *fv, uint32_t gx, uint32_t gy, uint32_t gw, uint32_t gh,
                             double *chroma_mean, double *colored_frac, double *value_mean, double *clip_frac)
{
    uint32_t y;
    uint32_t x;
    double chroma_sum = 0.0;
    double value_sum = 0.0;
    uint64_t colored = 0;
    uint64_t clipped = 0;
    uint64_t sampled = 0;

    for (y = 0; y < gh; ++y) {
        for (x = 0; x < gw; ++x) {
            uint8_t rgb[3];
            uint8_t mx;
            uint8_t mn;
            double chroma;
            isp_eval_error err;

            isp_eval_error_clear(&err);
            if (isp_eval_frame_get_rgb8(fv, gx + x, gy + y, rgb, &err) != ISP_EVAL_OK) {
                return false;
            }
            mx = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
            mn = rgb[0] < rgb[1] ? rgb[0] : rgb[1];
            if (rgb[2] > mx) {
                mx = rgb[2];
            }
            if (rgb[2] < mn) {
                mn = rgb[2];
            }
            chroma = (double)(mx - mn) / 255.0;
            chroma_sum += chroma;
            value_sum += (double)mx / 255.0;
            if (chroma > 0.06) {
                ++colored;
            }
            if (rgb[0] == 0u || rgb[0] == 255u || rgb[1] == 0u || rgb[1] == 255u || rgb[2] == 0u || rgb[2] == 255u) {
                ++clipped;
            }
            ++sampled;
        }
    }
    if (sampled == 0u) {
        return false;
    }
    *chroma_mean = chroma_sum / (double)sampled;
    *colored_frac = (double)colored / (double)sampled;
    *value_mean = value_sum / (double)sampled;
    *clip_frac = (double)clipped / (double)sampled;
    return true;
}

static bool compute_expected(const isp_eval_manifest *m, const t_frame *ref, const t_frame *a, const t_frame *b,
                             exp_sat_metrics *e)
{
    isp_eval_frame_view ref_v;
    isp_eval_frame_view a_v;
    isp_eval_frame_view b_v;
    const isp_eval_roi *chart;
    const isp_eval_roi *guard;
    uint32_t cols = m->refs[ISP_EVAL_REF_COLOR_CHART].chart_cols;
    uint32_t rows = m->refs[ISP_EVAL_REF_COLOR_CHART].chart_rows;
    uint32_t inset = m->refs[ISP_EVAL_REF_COLOR_CHART].chart_inset;
    uint32_t col;
    uint32_t row;
    uint64_t patches = 0;
    double sum_err_a = 0.0;
    double sum_err_b = 0.0;
    double sum_bias_a = 0.0;
    double sum_bias_b = 0.0;
    double max_err_a = 0.0;
    double max_err_b = 0.0;
    double sum_val_a = 0.0;
    double sum_val_b = 0.0;
    double sum_hue_a = 0.0;
    double sum_hue_b = 0.0;
    uint64_t hue_pairs = 0;
    uint64_t clip_a = 0;
    uint64_t clip_b = 0;
    uint64_t samp_a = 0;
    uint64_t samp_b = 0;

    memset(e, 0, sizeof(*e));
    chart = isp_eval_manifest_find_roi(m, "color_patches");
    guard = isp_eval_manifest_find_roi(m, "neutral_guard");
    if (chart == NULL || guard == NULL) {
        return false;
    }
    tst_frame_view_at(ref, 0u, &ref_v);
    tst_frame_view_at(a, m->start_frame, &a_v);
    tst_frame_view_at(b, m->start_frame, &b_v);

    for (row = 0; row < rows; ++row) {
        for (col = 0; col < cols; ++col) {
            double ref_mean[3];
            double a_mean[3];
            double b_mean[3];
            test_hsv_sample ref_hsv;
            test_hsv_sample a_hsv;
            test_hsv_sample b_hsv;
            double err_a;
            double err_b;
            uint64_t patch_clip_a = 0;
            uint64_t patch_clip_b = 0;
            uint64_t patch_samp_a = 0;
            uint64_t patch_samp_b = 0;

            if (!test_patch_mean(&ref_v, 0u, 0u, ref_v.width, ref_v.height, cols, rows, inset, col, row, ref_mean, NULL,
                                 NULL) ||
                !test_patch_mean(&a_v, chart->x, chart->y, chart->width, chart->height, cols, rows, inset, col, row,
                                 a_mean, &patch_clip_a, &patch_samp_a) ||
                !test_patch_mean(&b_v, chart->x, chart->y, chart->width, chart->height, cols, rows, inset, col, row,
                                 b_mean, &patch_clip_b, &patch_samp_b)) {
                return false;
            }
            clip_a += patch_clip_a;
            clip_b += patch_clip_b;
            samp_a += patch_samp_a;
            samp_b += patch_samp_b;
            test_rgb_hsv(ref_mean[0], ref_mean[1], ref_mean[2], &ref_hsv);
            test_rgb_hsv(a_mean[0], a_mean[1], a_mean[2], &a_hsv);
            test_rgb_hsv(b_mean[0], b_mean[1], b_mean[2], &b_hsv);
            err_a = t_abs(a_hsv.c - ref_hsv.c);
            err_b = t_abs(b_hsv.c - ref_hsv.c);
            sum_err_a += err_a;
            sum_err_b += err_b;
            sum_bias_a += a_hsv.c - ref_hsv.c;
            sum_bias_b += b_hsv.c - ref_hsv.c;
            if (patches == 0u || err_a > max_err_a) {
                max_err_a = err_a;
            }
            if (patches == 0u || err_b > max_err_b) {
                max_err_b = err_b;
            }
            sum_val_a += t_abs(a_hsv.v - ref_hsv.v);
            sum_val_b += t_abs(b_hsv.v - ref_hsv.v);
            if (ref_hsv.c >= HUE_CHROMA_MIN && a_hsv.c >= HUE_CHROMA_MIN && b_hsv.c >= HUE_CHROMA_MIN) {
                sum_hue_a += test_hue_dist(a_hsv.h, ref_hsv.h);
                sum_hue_b += test_hue_dist(b_hsv.h, ref_hsv.h);
                ++hue_pairs;
            }
            ++patches;
        }
    }
    if (patches == 0u || samp_a == 0u || samp_b == 0u) {
        return false;
    }
    e->err_mean_a = sum_err_a / (double)patches;
    e->err_mean_b = sum_err_b / (double)patches;
    e->err_max_a = max_err_a;
    e->err_max_b = max_err_b;
    e->bias_a = sum_bias_a / (double)patches;
    e->bias_b = sum_bias_b / (double)patches;
    e->val_err_a = sum_val_a / (double)patches;
    e->val_err_b = sum_val_b / (double)patches;
    e->primary_clip_a = (double)clip_a / (double)samp_a;
    e->primary_clip_b = (double)clip_b / (double)samp_b;
    e->hue_valid = hue_pairs > 0u;
    if (e->hue_valid) {
        e->hue_a = sum_hue_a / (double)hue_pairs;
        e->hue_b = sum_hue_b / (double)hue_pairs;
    }
    if (!test_guard_stats(&a_v, guard->x, guard->y, guard->width, guard->height, &e->guard_chroma_a,
                          &e->guard_colored_a, &e->guard_value_a, &e->guard_clip_a) ||
        !test_guard_stats(&b_v, guard->x, guard->y, guard->width, guard->height, &e->guard_chroma_b,
                          &e->guard_colored_b, &e->guard_value_b, &e->guard_clip_b)) {
        return false;
    }
    return true;
}

static void check_metric_specs(const isp_eval_module_result *res)
{
    static const char *const ids[10] = {
        "sat_chroma_error_mean",          "sat_chroma_error_max",           "sat_chroma_bias_mean",
        "sat_hue_drift_deg",              "sat_value_error_mean",           "sat_neutral_guard_chroma",
        "sat_neutral_guard_colored_fraction", "sat_neutral_guard_value",    "sat_neutral_guard_clip_fraction",
        "sat_primary_clip_fraction"};
    static const isp_eval_metric_role roles[10] = {
        ISP_EVAL_METRIC_ROLE_TARGET,      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT};
    static const isp_eval_metric_direction dirs[10] = {
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_NONE,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER, ISP_EVAL_DIR_NONE,           ISP_EVAL_DIR_LOWER_IS_BETTER,
        ISP_EVAL_DIR_LOWER_IS_BETTER};
    static const char *const units[10] = {"fraction", "fraction", "fraction", "deg", "fraction",
                                          "fraction", "fraction", "fraction", "fraction", "fraction"};
    size_t i;
    size_t targets = 0;

    CHECK(res->module == ISP_EVAL_MODULE_SATURATION);
    CHECK(res->metric_count == 10u);
    CHECK(res->side_effect_note[0] != '\0');
    if (res->metric_count != 10u) {
        return;
    }
    for (i = 0; i < 10u; ++i) {
        const isp_eval_metric_result *mr = &res->metrics[i];
        CHECK_STR_EQ(mr->id, ids[i]);
        CHECK(mr->role == roles[i]);
        CHECK(mr->direction == dirs[i]);
        CHECK_STR_EQ(mr->unit, units[i]);
        CHECK(mr->label[0] != '\0');
        if (mr->valid) {
            CHECK(mr->invalid_reason[0] == '\0');
        } else {
            CHECK(mr->invalid_reason[0] != '\0');
        }
        if (mr->role == ISP_EVAL_METRIC_ROLE_TARGET) {
            ++targets;
        }
    }
    CHECK(targets == 1u);
}

static void check_metrics_match(const exp_sat_metrics *e, const isp_eval_module_result *res)
{
    CHECK(res->metric_count == 10u);
    if (res->metric_count != 10u) {
        return;
    }
    CHECK_NEAR(res->metrics[0].a_value, e->err_mean_a, 1e-9);
    CHECK_NEAR(res->metrics[0].b_value, e->err_mean_b, 1e-9);
    CHECK_NEAR(res->metrics[1].a_value, e->err_max_a, 1e-9);
    CHECK_NEAR(res->metrics[1].b_value, e->err_max_b, 1e-9);
    CHECK_NEAR(res->metrics[2].a_value, e->bias_a, 1e-9);
    CHECK_NEAR(res->metrics[2].b_value, e->bias_b, 1e-9);
    if (e->hue_valid) {
        CHECK(res->metrics[3].valid);
        CHECK_NEAR(res->metrics[3].a_value, e->hue_a, 1e-9);
        CHECK_NEAR(res->metrics[3].b_value, e->hue_b, 1e-9);
    } else {
        CHECK(!res->metrics[3].valid);
        CHECK_STR_EQ(res->metrics[3].invalid_reason, "no_chromatic_pair");
    }
    CHECK_NEAR(res->metrics[4].a_value, e->val_err_a, 1e-9);
    CHECK_NEAR(res->metrics[4].b_value, e->val_err_b, 1e-9);
    CHECK_NEAR(res->metrics[5].a_value, e->guard_chroma_a, 1e-9);
    CHECK_NEAR(res->metrics[5].b_value, e->guard_chroma_b, 1e-9);
    CHECK_NEAR(res->metrics[6].a_value, e->guard_colored_a, 1e-9);
    CHECK_NEAR(res->metrics[6].b_value, e->guard_colored_b, 1e-9);
    CHECK_NEAR(res->metrics[7].a_value, e->guard_value_a, 1e-9);
    CHECK_NEAR(res->metrics[7].b_value, e->guard_value_b, 1e-9);
    CHECK_NEAR(res->metrics[8].a_value, e->guard_clip_a, 1e-9);
    CHECK_NEAR(res->metrics[8].b_value, e->guard_clip_b, 1e-9);
    CHECK_NEAR(res->metrics[9].a_value, e->primary_clip_a, 1e-9);
    CHECK_NEAR(res->metrics[9].b_value, e->primary_clip_b, 1e-9);
}

static void check_unverified(const isp_eval_module_result *res, const char *expected_reason)
{
    size_t i;

    CHECK(res->module == ISP_EVAL_MODULE_SATURATION);
    CHECK(res->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(res->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(res->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_STR_EQ(res->verdict_reason, expected_reason);
    CHECK(res->metric_count == 10u);
    for (i = 0; i < res->metric_count && i < 10u; ++i) {
        CHECK(!res->metrics[i].valid);
        CHECK_STR_EQ(res->metrics[i].invalid_reason, expected_reason);
    }
}

/* ---------------------------------------------------------------------- */
/* Test scenarios                                                          */
/* ---------------------------------------------------------------------- */

static void test_improvement_and_no_change(void)
{
    t_frame ref;
    t_frame a;
    t_frame b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    exp_sat_metrics exp;
    uint8_t degraded_yuv[PATCH_COUNT][3];
    uint8_t under_yuv[PATCH_COUNT][3];
    uint32_t i;

    manifest_init(&m);
    build_ref_chart(&ref, BASE_YUV);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    build_arm_chart(&a, degraded_yuv);
    build_arm_chart(&b, BASE_YUV);

    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_metric_specs(&res);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_EQ(res.verdict_reason, "target_improved");
    CHECK(res.side_effect_note[0] != '\0');
    CHECK(strstr(res.side_effect_note, "clean:") == res.side_effect_note);
    CHECK(compute_expected(&m, &ref, &a, &b, &exp));
    check_metrics_match(&exp, &res);
    CHECK(exp.err_mean_b < exp.err_mean_a);
    CHECK_NEAR(exp.err_mean_b, 0.0, 1e-12);
    for (i = 0; i < 10u; ++i) {
        CHECK(res.metrics[i].valid);
    }
    CHECK_NEAR(isp_eval_metric_delta(&res.metrics[0]), exp.err_mean_b - exp.err_mean_a, 1e-9);

    /* Original A == B == target is an explicit self-reference negative. */
    CHECK(invoke_frames(&m, &b, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "reference_equals_input:color_chart:grid:frame=0");
    /* Rebuilt no-change with independent target: A == B at 0.8 saturation
     * (valid non-target scene) gives no_change/clean with valid metrics. */
    scale_chart_yuv(BASE_YUV, 0.8, under_yuv);
    {
        t_frame under;
        build_arm_chart(&under, under_yuv);
        CHECK(invoke_frames(&m, &under, &under, &ref, &res, &err) == ISP_EVAL_OK);
        check_metric_specs(&res);
        CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK_STR_EQ(res.verdict_reason, "target_no_significant_change");
        CHECK(compute_expected(&m, &ref, &under, &under, &exp));
        check_metrics_match(&exp, &res);
        CHECK(exp.err_mean_a > 0.0);
        for (i = 0; i < 10u; ++i) {
            CHECK(res.metrics[i].valid);
            CHECK_NEAR(res.metrics[i].a_value, res.metrics[i].b_value, 1e-12);
        }
        tst_frame_free(&under);
    }
    /* Degraded A == degraded B: still no change (not falsely improved). */
    build_arm_chart(&a, degraded_yuv);
    CHECK(invoke_frames(&m, &a, &a, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(compute_expected(&m, &ref, &a, &a, &exp));
    check_metrics_match(&exp, &res);
    CHECK(exp.err_mean_a > 0.01);
    for (i = 0; i < 10u; ++i) {
        CHECK_NEAR(res.metrics[i].a_value, res.metrics[i].b_value, 1e-12);
    }

    tst_frame_free(&ref);
    tst_frame_free(&a);
    tst_frame_free(&b);
}

static void test_reverse_and_blind_saturation(void)
{
    t_frame ref;
    t_frame good;
    t_frame bad;
    t_frame over;
    t_frame under;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    exp_sat_metrics exp;
    uint8_t degraded_yuv[PATCH_COUNT][3];
    uint8_t over_yuv[PATCH_COUNT][3];
    uint8_t under_yuv[PATCH_COUNT][3];
    uint8_t small_yuv[PATCH_COUNT][3];

    manifest_init(&m);
    build_ref_chart(&ref, BASE_YUV);
    build_arm_chart(&good, BASE_YUV);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    scale_chart_yuv(BASE_YUV, 1.4, over_yuv);
    scale_chart_yuv(BASE_YUV, 0.8, under_yuv);
    shift_y_chart(BASE_YUV, 1, small_yuv);
    build_arm_chart(&bad, degraded_yuv);
    build_arm_chart(&over, over_yuv);
    build_arm_chart(&under, under_yuv);

    /* Original reverse A == target is an explicit self-reference negative. */
    CHECK(invoke_frames(&m, &good, &bad, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "reference_equals_input:color_chart:grid:frame=0");
    /* Rebuilt reverse with independent target: A=0.8 saturation, B=0.4
     * degraded -> B truly worse with valid metrics. */
    CHECK(invoke_frames(&m, &under, &bad, &ref, &res, &err) == ISP_EVAL_OK);
    check_metric_specs(&res);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK_STR_EQ(res.verdict_reason, "target_outcome_worse");
    CHECK(compute_expected(&m, &ref, &under, &bad, &exp));
    check_metrics_match(&exp, &res);
    CHECK(exp.err_mean_b > exp.err_mean_a);

    /* Original blind-boost A == target is an explicit self-reference negative. */
    CHECK(invoke_frames(&m, &good, &over, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "reference_equals_input:color_chart:grid:frame=0");

    /* Mildly under-saturated A vs overshot B: the saturation boost moves
     * farther from target and is judged worse (not rewarded). */
    {
        CHECK(invoke_frames(&m, &under, &over, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
        CHECK(compute_expected(&m, &ref, &under, &over, &exp));
        check_metrics_match(&exp, &res);
        CHECK(exp.err_mean_b > exp.err_mean_a);
        tst_frame_free(&under);
    }

    /* Sub-threshold +1 luma code shift: no significant change. */
    {
        t_frame small;
        build_arm_chart(&small, small_yuv);
        /* Original A == target (good) vs small is a self-reference negative. */
        CHECK(invoke_frames(&m, &good, &small, &ref, &res, &err) == ISP_EVAL_OK);
        check_unverified(&res, "reference_equals_input:color_chart:grid:frame=0");
        /* Rebuilt no-change with independent target: A == B == +1 luma shifted
         * chart (valid non-target scene) is no_change/clean with valid metrics. */
        CHECK(invoke_frames(&m, &small, &small, &ref, &res, &err) == ISP_EVAL_OK);
        check_metric_specs(&res);
        CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(compute_expected(&m, &ref, &small, &small, &exp));
        check_metrics_match(&exp, &res);
        CHECK_NEAR(exp.err_mean_a, exp.err_mean_b, 1e-12);
        CHECK(exp.err_mean_a > 0.0);
        tst_frame_free(&small);
    }

    tst_frame_free(&ref);
    tst_frame_free(&good);
    tst_frame_free(&bad);
    tst_frame_free(&over);
    tst_frame_free(&under);
}

static void test_costs(void)
{
    t_frame ref;
    t_frame degraded;
    t_frame improved;
    t_frame cost;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    exp_sat_metrics exp;
    uint8_t degraded_yuv[PATCH_COUNT][3];
    uint8_t palette[PATCH_COUNT][3];
    uint32_t i;

    manifest_init(&m);
    build_ref_chart(&ref, BASE_YUV);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    build_arm_chart(&degraded, degraded_yuv);
    build_arm_chart(&improved, BASE_YUV);

    /* Cost 1: neutral guard tinted (gray cast / spill) while target improves. */
    copy_frame(&cost, &improved);
    nv12_fill_rect(&cost, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 140u, 120u);
    CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
    check_metric_specs(&res);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(res.verdict_reason, "target_improved_with_side_effect_cost");
    CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
    check_metrics_match(&exp, &res);
    CHECK(res.side_effect_note[0] != '\0');
    CHECK(strstr(res.side_effect_note, "COST[") != NULL);
    CHECK(strstr(res.side_effect_note, "neutral_guard_chroma") != NULL ||
          strstr(res.side_effect_note, "neutral_guard_color_bleed") != NULL);
    tst_frame_free(&cost);

    /* Cost 2: localized color bleed into half the neutral guard. */
    copy_frame(&cost, &improved);
    nv12_fill_rect(&cost, 0u, GUARD_X, GUARD_Y, GUARD_W / 2u, GUARD_H, 128u, 150u, 110u);
    CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
    check_metrics_match(&exp, &res);
    CHECK(strstr(res.side_effect_note, "neutral_guard_color_bleed") != NULL ||
          strstr(res.side_effect_note, "neutral_guard_chroma") != NULL);
    tst_frame_free(&cost);

    /* Cost 3: guard clipped to white (gray clipping + value shift). */
    copy_frame(&cost, &improved);
    nv12_fill_rect(&cost, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 235u, 128u, 128u);
    CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
    check_metrics_match(&exp, &res);
    CHECK(strstr(res.side_effect_note, "clipping") != NULL);
    tst_frame_free(&cost);

    /* Cost 4: primary gamut clipping on one patch while target improves. */
    copy_frame(&cost, &improved);
    nv12_fill_rect(&cost, 0u, PRIMARY_X, PRIMARY_Y, CELL_W, CELL_H, 235u, 240u, 240u);
    CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
    CHECK(exp.primary_clip_b > exp.primary_clip_a);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    check_metrics_match(&exp, &res);
    CHECK(strstr(res.side_effect_note, "primary_clipping") != NULL);
    tst_frame_free(&cost);

    /* Cost 5: worst patch regression while mean still improves. */
    for (i = 0; i < PATCH_COUNT; ++i) {
        palette[i][0] = BASE_YUV[i][0];
        palette[i][1] = BASE_YUV[i][1];
        palette[i][2] = BASE_YUV[i][2];
    }
    /* Replace patch 0 with neutral gray (chroma error = target chroma), other
     * 5 patches match target; mean still improves but worst patch regresses. */
    palette[0][0] = 128u;
    palette[0][1] = 128u;
    palette[0][2] = 128u;
    {
        copy_frame(&cost, &improved);
        fill_chart_cells(&cost, 0u, palette);
        CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
        CHECK(exp.err_mean_b < exp.err_mean_a);
        CHECK(exp.err_max_b > exp.err_max_a + 0.01);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        check_metrics_match(&exp, &res);
        CHECK(strstr(res.side_effect_note, "worst_patch") != NULL);
        tst_frame_free(&cost);
    }

    /* Cost 6: non-target hue cast. A is under-saturated; B has target chroma
     * magnitude but channel-permuted hue -> target improves, hue drift cost. */
    {
        uint8_t target_rgb[PATCH_COUNT][3];
        int perm_rgb[PATCH_COUNT][3];
        uint8_t perm_yuv[PATCH_COUNT][3];
        for (i = 0; i < PATCH_COUNT; ++i) {
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, BASE_YUV[i][0], BASE_YUV[i][1],
                       BASE_YUV[i][2], target_rgb[i]);
            perm_rgb[i][0] = target_rgb[i][1];
            perm_rgb[i][1] = target_rgb[i][2];
            perm_rgb[i][2] = target_rgb[i][0];
            test_yuv_from_rgb(perm_rgb[i][0], perm_rgb[i][1], perm_rgb[i][2], perm_yuv[i]);
        }
        build_arm_chart(&cost, perm_yuv);
        CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
        CHECK(exp.err_mean_b < exp.err_mean_a);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        check_metrics_match(&exp, &res);
        CHECK(strstr(res.side_effect_note, "hue_drift") != NULL);
        tst_frame_free(&cost);
    }

    /* Cost 7: value shift. A keeps target value while lowering chroma; B
     * restores target chroma but lifts all channels by 20 codes. */
    {
        int a_rgb[PATCH_COUNT][3];
        int b_rgb[PATCH_COUNT][3];
        uint8_t a_yuv[PATCH_COUNT][3];
        uint8_t b_yuv[PATCH_COUNT][3];
        t_frame a_low;

        for (i = 0; i < PATCH_COUNT; ++i) {
            int mx;
            int c;
            uint8_t raw[3];
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, BASE_YUV[i][0], BASE_YUV[i][1],
                       BASE_YUV[i][2], raw);
            mx = raw[0] > raw[1] ? raw[0] : raw[1];
            if (raw[2] > mx) {
                mx = raw[2];
            }
            for (c = 0; c < 3; ++c) {
                int reduced = mx - test_round_int((double)(mx - (int)raw[c]) * 0.5);
                int lifted = (int)raw[c] + 20;
                a_rgb[i][c] = reduced;
                b_rgb[i][c] = lifted > 255 ? 255 : lifted;
            }
            test_yuv_from_rgb(a_rgb[i][0], a_rgb[i][1], a_rgb[i][2], a_yuv[i]);
            test_yuv_from_rgb(b_rgb[i][0], b_rgb[i][1], b_rgb[i][2], b_yuv[i]);
        }
        build_arm_chart(&a_low, a_yuv);
        build_arm_chart(&cost, b_yuv);
        CHECK(invoke_frames(&m, &a_low, &cost, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(compute_expected(&m, &ref, &a_low, &cost, &exp));
        CHECK(exp.err_mean_b < exp.err_mean_a);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
        check_metrics_match(&exp, &res);
        CHECK(strstr(res.side_effect_note, "value_shift") != NULL);
        tst_frame_free(&cost);
        tst_frame_free(&a_low);
    }

    tst_frame_free(&ref);
    tst_frame_free(&degraded);
    tst_frame_free(&improved);
}

static void test_cross_zero_hue_and_low_chroma(void)
{
    t_frame ref;
    t_frame a;
    t_frame b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    exp_sat_metrics exp;

    manifest_init(&m);
    {
        /* Target hue sits just below 360; B crosses the seam to low positive
         * hue with a smaller circular drift than A. All three arms keep the
         * same max/min per patch so the target chroma error is near zero. */
        static const int max_min[PATCH_COUNT][2] = {
            {220, 30}, {210, 40}, {230, 25}, {200, 45}, {240, 35}, {225, 30}};
        int target_rgb[PATCH_COUNT][3];
        int a_rgb[PATCH_COUNT][3];
        int b_rgb[PATCH_COUNT][3];
        uint8_t target_yuv[PATCH_COUNT][3];
        uint8_t a_yuv[PATCH_COUNT][3];
        uint8_t b_yuv[PATCH_COUNT][3];
        uint32_t i;
        uint8_t rgb[3];

        for (i = 0; i < PATCH_COUNT; ++i) {
            int mx = max_min[i][0];
            int mn = max_min[i][1];
            int delta = mx - mn;
            target_rgb[i][0] = mx;
            target_rgb[i][1] = mn;
            target_rgb[i][2] = mn + test_round_int((double)delta * 0.15);
            a_rgb[i][0] = mx;
            a_rgb[i][1] = mn;
            a_rgb[i][2] = mn + test_round_int((double)delta * 0.5);
            b_rgb[i][0] = mx;
            b_rgb[i][1] = mn + test_round_int((double)delta / 12.0);
            b_rgb[i][2] = mn;
            test_yuv_from_rgb(target_rgb[i][0], target_rgb[i][1], target_rgb[i][2], target_yuv[i]);
            test_yuv_from_rgb(a_rgb[i][0], a_rgb[i][1], a_rgb[i][2], a_yuv[i]);
            test_yuv_from_rgb(b_rgb[i][0], b_rgb[i][1], b_rgb[i][2], b_yuv[i]);
        }
        build_ref_chart(&ref, target_yuv);
        build_arm_chart(&a, a_yuv);
        build_arm_chart(&b, b_yuv);

        /* Verify the constructed geometry actually crosses the seam. */
        decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, target_yuv[0][0], target_yuv[0][1], target_yuv[0][2],
                   rgb);
        {
            test_hsv_sample th;
            test_hsv_sample bh;
            uint8_t brgb[3];
            test_rgb_hsv(rgb[0], rgb[1], rgb[2], &th);
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, b_yuv[0][0], b_yuv[0][1], b_yuv[0][2], brgb);
            test_rgb_hsv(brgb[0], brgb[1], brgb[2], &bh);
            CHECK(th.h > 330.0 && th.h < 360.0);
            CHECK(bh.h < 30.0);
            CHECK(test_hue_dist(th.h, bh.h) < 30.0);
        }

        CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
        check_metric_specs(&res);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(compute_expected(&m, &ref, &a, &b, &exp));
        check_metrics_match(&exp, &res);
        CHECK(exp.hue_valid);
        CHECK(res.metrics[3].valid);
        CHECK(exp.hue_b < exp.hue_a);
        CHECK(exp.hue_b < 30.0);
        CHECK(exp.hue_a > 10.0);
    }
    tst_frame_free(&ref);
    tst_frame_free(&a);
    tst_frame_free(&b);

    /* Low-chroma gating: A matches target, B rotates hue by 180 degrees in a
     * low-chroma patch with identical S/V; hue must not be forced there. */
    {
        static const int c_rgb[PATCH_COUNT][3] = {
            {224, 52, 16},  {100, 150, 52}, {54, 81, 228},
            {222, 143, 86}, {129, 112, 121}, {129, 112, 121}};
        static const int low_a_rgb[PATCH_COUNT][3] = {
            {224, 52, 16},  {100, 150, 52}, {54, 81, 228},
            {222, 143, 86}, {129, 112, 121}, {129, 112, 121}};
        static const int low_b_rgb[PATCH_COUNT][3] = {
            {224, 52, 16},  {100, 150, 52}, {54, 81, 228},
            {222, 143, 86}, {112, 129, 120}, {112, 129, 120}};
        uint8_t c_yuv[PATCH_COUNT][3];
        uint8_t la_yuv[PATCH_COUNT][3];
        uint8_t lb_yuv[PATCH_COUNT][3];
        uint32_t i;

        for (i = 0; i < PATCH_COUNT; ++i) {
            test_yuv_from_rgb(c_rgb[i][0], c_rgb[i][1], c_rgb[i][2], c_yuv[i]);
            test_yuv_from_rgb(low_a_rgb[i][0], low_a_rgb[i][1], low_a_rgb[i][2], la_yuv[i]);
            test_yuv_from_rgb(low_b_rgb[i][0], low_b_rgb[i][1], low_b_rgb[i][2], lb_yuv[i]);
        }
        build_ref_chart(&ref, c_yuv);
        build_arm_chart(&a, la_yuv);
        build_arm_chart(&b, lb_yuv);

        /* Original A == target is an explicit self-reference negative. */
        CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
        check_unverified(&res, "reference_equals_input:color_chart:grid:frame=0");
        /* Rebuild with independent target: high-chroma cells still match A/B
         * (hue gating check preserved), while the low-chroma target cells use
         * a distinct low-chroma palette (+6 neutral shift), so target is not
         * pixel-identical to A and chroma-only comparison stays equal. */
        {
            uint8_t target_cells[PATCH_COUNT][3];
            for (i = 0; i < PATCH_COUNT; ++i) {
                target_cells[i][0] = (uint8_t)c_rgb[i][0];
                target_cells[i][1] = (uint8_t)c_rgb[i][1];
                target_cells[i][2] = (uint8_t)c_rgb[i][2];
            }
            target_cells[4][0] = 135u;
            target_cells[4][1] = 118u;
            target_cells[4][2] = 127u;
            target_cells[5][0] = 135u;
            target_cells[5][1] = 118u;
            target_cells[5][2] = 127u;
            tst_frame_free(&ref);
            build_ref_from_rgb_cells(&ref, target_cells);
        }
        CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
        CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
        CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(compute_expected(&m, &ref, &a, &b, &exp));
        check_metrics_match(&exp, &res);
        CHECK(exp.hue_valid);
        CHECK_NEAR(exp.hue_a, 0.0, 1e-12);
        CHECK_NEAR(exp.hue_b, 0.0, 1e-12);
        /* Low-chroma patches were skipped by hue; their target chroma error
         * stays zero even though hue differs by ~180 degrees. */
        CHECK_NEAR(exp.err_mean_b, exp.err_mean_a, 1e-12);
    }
    tst_frame_free(&ref);
    tst_frame_free(&a);
    tst_frame_free(&b);
}

static void test_unverified_paths(void)
{
    t_frame ref;
    t_frame a;
    t_frame b;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    t_mem_source sa;
    t_mem_source sb;
    t_mem_source sr;
    isp_eval_eval_input in;
    uint8_t rgb_cells[PATCH_COUNT][3];
    uint32_t i;

    build_ref_chart(&ref, BASE_YUV);
    build_arm_chart(&a, BASE_YUV);
    build_arm_chart(&b, BASE_YUV);

    /* Missing reference section. */
    manifest_init(&m);
    m.refs[ISP_EVAL_REF_COLOR_CHART].present = false;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_reference:color_chart");

    /* Declared invalid reference with reason. */
    manifest_init(&m);
    m.refs[ISP_EVAL_REF_COLOR_CHART].valid = false;
    (void)snprintf(m.refs[ISP_EVAL_REF_COLOR_CHART].invalid_reason,
                   sizeof(m.refs[ISP_EVAL_REF_COLOR_CHART].invalid_reason), "no_chart_captured");
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:no_chart_captured");

    /* Declared valid but not opened. */
    manifest_init(&m);
    CHECK(invoke_frames(&m, &a, &b, NULL, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "reference_not_opened:color_chart");

    /* Zero grid dimension. */
    manifest_init(&m);
    m.refs[ISP_EVAL_REF_COLOR_CHART].chart_cols = 0u;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_chart_grid:zero_grid_dimension");

    /* Primary ROI too small for the grid/inset. */
    manifest_init(&m);
    m.rois[0].width = 6u;
    m.rois[0].height = 12u;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_chart_grid:color_patches");

    /* Reference grid invalid (reference smaller than its grid/inset). */
    {
        t_frame small_ref;
        CHECK(tst_frame_init_rgb24(&small_ref, 12u, 12u, 1u, 12u * 3u));
        rgb24_fill_rect(&small_ref, 0u, 0u, 0u, 12u, 12u, 200u, 60u, 40u);
        manifest_init(&m);
    m.refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = 2u;
        CHECK(invoke_frames(&m, &a, &b, &small_ref, &res, &err) == ISP_EVAL_OK);
        check_unverified(&res, "invalid_chart_grid:color_chart_reference");
        tst_frame_free(&small_ref);
    }

    /* Runtime reference format wrong (NV12 instead of PPM RGB24). */
    manifest_init(&m);
    tst_source_bind(&sa, &a);
    tst_source_bind(&sb, &b);
    tst_source_bind(&sr, &a);
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = &sa.base;
    in.arm_b = &sb.base;
    in.refs[ISP_EVAL_REF_COLOR_CHART] = &sr.base;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:unsupported_format_expected_ppm");

    /* Reference multi-frame. */
    tst_source_bind(&sa, &a);
    tst_source_bind(&sb, &b);
    tst_source_bind(&sr, &ref);
    sr.info.frame_count = 2u;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:not_single_frame");

    /* Reference range/matrix not full/rgb. */
    tst_source_bind(&sr, &ref);
    sr.info.range = ISP_EVAL_RANGE_LIMITED;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:not_rgb_full_range");

    /* Reference source EOF with no frame. */
    tst_source_bind(&sr, &ref);
    sr.actual_frames = 0u;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:no_frame");

    /* Reference frame view mismatch vs source info. */
    tst_source_bind(&sr, &ref);
    sr.override_view = true;
    sr.view_format = ISP_EVAL_PIX_RGB24;
    sr.view_width = 23u;
    sr.view_height = REF_H;
    sr.view_stride_y = ref.stride_y;
    sr.view_stride_uv = 0u;
    sr.view_range = ISP_EVAL_RANGE_FULL;
    sr.view_matrix = ISP_EVAL_MATRIX_RGB;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_reference:color_chart:frame_info_mismatch");

    /* Degenerate reference: all patches identical. */
    for (i = 0; i < PATCH_COUNT; ++i) {
        rgb_cells[i][0] = 200u;
        rgb_cells[i][1] = 50u;
        rgb_cells[i][2] = 40u;
    }
    build_ref_from_rgb_cells(&ref, rgb_cells);
    manifest_init(&m);
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "degenerate_reference:color_chart:constant_patches");

    /* Degenerate reference: distinct steps but no chromatic patch. */
    for (i = 0; i < PATCH_COUNT; ++i) {
        uint8_t gray = (uint8_t)(40u + 30u * i);
        rgb_cells[i][0] = gray;
        rgb_cells[i][1] = gray;
        rgb_cells[i][2] = gray;
    }
    build_ref_from_rgb_cells(&ref, rgb_cells);
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "degenerate_reference:color_chart:no_chromatic_patch");

    /* Restore valid reference for ROI/sequence/format checks. */
    tst_frame_free(&ref);
    build_ref_chart(&ref, BASE_YUV);

    /* Missing named primary but another primary exists (pair reader passes). */
    manifest_init(&m);
    (void)snprintf(m.rois[0].name, sizeof(m.rois[0].name), "other_primary");
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_roi:color_patches");

    /* No primary ROI at all -> pair reader rejects first. */
    manifest_init(&m);
    m.roi_count = 1u;
    m.rois[0].role = ISP_EVAL_ROI_GUARD;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_primary_roi");

    /* color_chart wrong role (guard) with another primary present. */
    manifest_init(&m);
    m.rois[0].role = ISP_EVAL_ROI_GUARD;
    m.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    (void)snprintf(m.rois[1].name, sizeof(m.rois[1].name), "other_primary");
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_roi:color_patches_not_primary");

    /* Missing neutral_guard. */
    manifest_init(&m);
    m.roi_count = 1u;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_roi:neutral_guard");

    /* neutral_guard wrong role (primary). */
    manifest_init(&m);
    m.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "invalid_roi:neutral_guard_not_guard");

    /* switch_confirmed = no. */
    manifest_init(&m);
    m.switch_confirmed = false;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "switch_not_confirmed");

    /* A/B matrix mismatch. */
    {
        t_frame b601;
        build_arm_chart(&b601, BASE_YUV);
        tst_frame_free(&b601);
        CHECK(tst_frame_init_nv12(&b601, ARM_W, ARM_H, 1u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT601));
        fill_chart_cells(&b601, 0u, BASE_YUV);
        nv12_fill_rect(&b601, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
        manifest_init(&m);
        CHECK(invoke_frames(&m, &a, &b601, &ref, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strncmp(res.verdict_reason, "ab_mismatch:", 12u) == 0);
        tst_frame_free(&b601);
    }

    /* Multi-frame input rejected by this single-frame module. */
    {
        t_frame a2;
        t_frame b2;
        t_frame r2;
        CHECK(tst_frame_init_nv12(&a2, ARM_W, ARM_H, 2u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_chart_cells(&a2, 0u, BASE_YUV);
        fill_chart_cells(&a2, 1u, BASE_YUV);
        nv12_fill_rect(&a2, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
        nv12_fill_rect(&a2, 1u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
        CHECK(tst_frame_init_nv12(&b2, ARM_W, ARM_H, 2u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        fill_chart_cells(&b2, 0u, BASE_YUV);
        fill_chart_cells(&b2, 1u, BASE_YUV);
        nv12_fill_rect(&b2, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
        nv12_fill_rect(&b2, 1u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
        build_ref_chart(&r2, BASE_YUV);
        manifest_init(&m);
        m.frame_count = 2u;
        CHECK(invoke_frames(&m, &a2, &b2, &r2, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strncmp(res.verdict_reason, "unsupported_sequence:", 21u) == 0);

        /* warmup_frames != 0 also rejected for this module. */
        manifest_init(&m);
        m.start_frame = 1u;
        m.frame_count = 1u;
        m.warmup_frames = 1u;
        CHECK(invoke_frames(&m, &a2, &b2, &r2, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strncmp(res.verdict_reason, "unsupported_sequence:", 21u) == 0);

        /* start_frame out of range. */
        manifest_init(&m);
        m.start_frame = 2u;
        m.frame_count = 1u;
        m.warmup_frames = 0u;
        CHECK(invoke_frames(&m, &a2, &b2, &r2, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strncmp(res.verdict_reason, "sequence_out_of_range:", 22u) == 0);
        tst_frame_free(&a2);
        tst_frame_free(&b2);
        tst_frame_free(&r2);
    }

    /* Non-NV12 arms (PPM RGB24) rejected as unsupported format. */
    {
        t_frame pa;
        t_frame pb;
        CHECK(tst_frame_init_rgb24(&pa, ARM_W, ARM_H, 1u, ARM_W * 3u));
        CHECK(tst_frame_init_rgb24(&pb, ARM_W, ARM_H, 1u, ARM_W * 3u));
        manifest_init(&m);
        CHECK(invoke_frames(&m, &pa, &pb, &ref, &res, &err) == ISP_EVAL_OK);
        check_unverified(&res, "unsupported_format:expected_nv12");
        tst_frame_free(&pa);
        tst_frame_free(&pb);
    }

    /* ROI out of bounds. */
    manifest_init(&m);
    m.rois[0].width = 400u;
    CHECK(invoke_frames(&m, &a, &b, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strncmp(res.verdict_reason, "invalid_roi:", 11u) == 0);

    /* Missing arm sources / missing manifest. */
    manifest_init(&m);
    CHECK(invoke_frames(&m, NULL, &b, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_source:arm_a");
    CHECK(invoke_frames(&m, &a, NULL, &ref, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "missing_source:arm_b");
    {
        isp_eval_eval_input null_in;
        memset(&null_in, 0, sizeof(null_in));
        CHECK(invoke_sources(&null_in, &res, &err) == ISP_EVAL_OK);
        check_unverified(&res, "missing_manifest");
    }

    /* Arm source EOF before expected frame. */
    manifest_init(&m);
    tst_source_bind(&sa, &a);
    tst_source_bind(&sb, &b);
    tst_source_bind(&sr, &ref);
    sa.actual_frames = 0u;
    memset(&in, 0, sizeof(in));
    in.manifest = &m;
    in.arm_a = &sa.base;
    in.arm_b = &sb.base;
    in.refs[ISP_EVAL_REF_COLOR_CHART] = &sr.base;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strncmp(res.verdict_reason, "source_eof_before_expected_frame:", 32u) == 0);

    /* Malformed arm frame view (bad stride). */
    tst_source_bind(&sa, &a);
    tst_source_bind(&sb, &b);
    tst_source_bind(&sr, &ref);
    sa.override_view = true;
    sa.view_format = ISP_EVAL_PIX_NV12;
    sa.view_width = ARM_W;
    sa.view_height = ARM_H;
    sa.view_stride_y = 1u;
    sa.view_stride_uv = ARM_W;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strncmp(res.verdict_reason, "invalid_frame_view:", 19u) == 0);

    /* Malformed arm frame: view reports RGB24 while source info is NV12. */
    tst_source_bind(&sa, &a);
    tst_source_bind(&sb, &b);
    tst_source_bind(&sr, &ref);
    sa.override_view = true;
    sa.view_format = ISP_EVAL_PIX_RGB24;
    sa.view_range = ISP_EVAL_RANGE_FULL;
    sa.view_matrix = ISP_EVAL_MATRIX_RGB;
    sa.view_width = ARM_W;
    sa.view_height = ARM_H;
    sa.view_stride_y = ARM_W * 3u;
    sa.view_stride_uv = 0u;
    CHECK(invoke_sources(&in, &res, &err) == ISP_EVAL_OK);
    check_unverified(&res, "unsupported_format:expected_nv12");

    /* API misuse. */
    manifest_init(&m);
    CHECK(isp_eval_eval_saturation(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_saturation(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);

    tst_frame_free(&ref);
    tst_frame_free(&a);
    tst_frame_free(&b);
}

static void poison_padding(t_frame *f)
{
    uint32_t frame;
    uint32_t row;

    for (frame = 0; frame < f->frame_count; ++frame) {
        uint8_t *base = f->data + (size_t)frame * f->frame_bytes;
        if (f->format == ISP_EVAL_PIX_NV12) {
            for (row = 0; row < f->height; ++row) {
                uint8_t *yrow = base + (size_t)row * f->stride_y;
                uint32_t x;
                for (x = f->width; x < f->stride_y; ++x) {
                    yrow[x] = ((row + x) % 2u) == 0u ? 0xFFu : 0x00u;
                }
            }
            {
                uint8_t *uvbase = base + (size_t)f->stride_y * (size_t)f->height;
                for (row = 0; row < f->height / 2u; ++row) {
                    uint8_t *uvrow = uvbase + (size_t)row * f->stride_uv;
                    uint32_t x;
                    for (x = f->width; x < f->stride_uv; ++x) {
                        uvrow[x] = ((row + x) % 2u) == 0u ? 0x00u : 0xFFu;
                    }
                }
            }
        } else {
            for (row = 0; row < f->height; ++row) {
                uint8_t *rrow = base + (size_t)row * f->stride_y;
                uint32_t x;
                for (x = f->width * 3u; x < f->stride_y; ++x) {
                    rrow[x] = ((row + x) % 2u) == 0u ? 0xFFu : 0x00u;
                }
            }
        }
    }
}

static void test_stride_and_boundary(void)
{
    isp_eval_manifest m;
    isp_eval_module_result res_tight;
    isp_eval_module_result res_pad;
    isp_eval_error err;
    exp_sat_metrics exp;
    t_frame ref_tight;
    t_frame a_tight;
    t_frame b_tight;
    t_frame ref_pad;
    t_frame a_pad;
    t_frame b_pad;
    uint8_t degraded_yuv[PATCH_COUNT][3];
    uint32_t i;

    manifest_init(&m);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    build_ref_chart(&ref_tight, BASE_YUV);
    build_arm_chart(&a_tight, degraded_yuv);
    build_arm_chart(&b_tight, BASE_YUV);
    CHECK(invoke_frames(&m, &a_tight, &b_tight, &ref_tight, &res_tight, &err) == ISP_EVAL_OK);

    /* Same chart with padded strides and poisoned padding bytes. */
    CHECK(tst_frame_init_rgb24(&ref_pad, REF_W, REF_H, 1u, REF_W * 3u + 5u));
    rgb24_fill_rect(&ref_pad, 0u, 0u, 0u, REF_W, REF_H, 0u, 0u, 0u);
    {
        uint32_t row;
        uint32_t col;
        for (row = 0; row < CHART_ROWS; ++row) {
            for (col = 0; col < CHART_COLS; ++col) {
                uint32_t idx = row * CHART_COLS + col;
                uint8_t rgb[3];
                decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, BASE_YUV[idx][0], BASE_YUV[idx][1],
                           BASE_YUV[idx][2], rgb);
                rgb24_fill_rect(&ref_pad, 0u, col * CELL_W, row * CELL_H, CELL_W, CELL_H, rgb[0], rgb[1], rgb[2]);
            }
        }
    }
    poison_padding(&ref_pad);
    CHECK(tst_frame_init_nv12(&a_pad, ARM_W, ARM_H, 1u, ARM_W + 8u, ARM_W + 6u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_chart_cells(&a_pad, 0u, degraded_yuv);
    nv12_fill_rect(&a_pad, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
    poison_padding(&a_pad);
    CHECK(tst_frame_init_nv12(&b_pad, ARM_W, ARM_H, 1u, ARM_W + 8u, ARM_W + 6u, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    fill_chart_cells(&b_pad, 0u, BASE_YUV);
    nv12_fill_rect(&b_pad, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
    poison_padding(&b_pad);

    CHECK(invoke_frames(&m, &a_pad, &b_pad, &ref_pad, &res_pad, &err) == ISP_EVAL_OK);
    CHECK(res_pad.verdict == res_tight.verdict);
    CHECK(res_pad.metric_count == res_tight.metric_count);
    CHECK(compute_expected(&m, &ref_pad, &a_pad, &b_pad, &exp));
    check_metrics_match(&exp, &res_pad);
    for (i = 0; i < 10u; ++i) {
        CHECK_NEAR(res_pad.metrics[i].a_value, res_tight.metrics[i].a_value, 1e-9);
        CHECK_NEAR(res_pad.metrics[i].b_value, res_tight.metrics[i].b_value, 1e-9);
    }
    tst_frame_free(&ref_tight);
    tst_frame_free(&a_tight);
    tst_frame_free(&b_tight);
    tst_frame_free(&ref_pad);
    tst_frame_free(&a_pad);
    tst_frame_free(&b_pad);

    /* Boundary/inset + independent ref/ROI geometry: ref 10x3, arm ROI at
     * (2,2) 20x6, cols=3 rows=1 inset=1; sample boxes avoid poisoned inner
     * cell borders. Coordinates must follow floor boundaries. */
    {
        t_frame bref;
        t_frame ba;
        t_frame bb;
        uint8_t row_yuv[3][3] = {{90u, 95u, 205u}, {130u, 90u, 110u}, {90u, 195u, 110u}};
        uint32_t c;

        manifest_init(&m);
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_cols = 3u;
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_rows = 1u;
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = 1u;
        m.rois[0].x = 2u;
        m.rois[0].y = 2u;
        m.rois[0].width = 20u;
        m.rois[0].height = 6u;
        m.rois[1].x = 0u;
        m.rois[1].y = 12u;
        m.rois[1].width = 24u;
        m.rois[1].height = 12u;

        CHECK(tst_frame_init_rgb24(&bref, 10u, 3u, 1u, 10u * 3u));
        rgb24_fill_rect(&bref, 0u, 0u, 0u, 10u, 3u, 255u, 0u, 0u);
        for (c = 0; c < 3u; ++c) {
            uint8_t rgb[3];
            uint32_t sx;
            uint32_t sw;
            uint32_t x;
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, row_yuv[c][0], row_yuv[c][1], row_yuv[c][2],
                       rgb);
            if (!test_patch_box(10u, 3u, c, 1u, &sx, &sw)) {
                CHECK(false);
                continue;
            }
            for (x = 0; x < sw; ++x) {
                rgb24_fill_rect(&bref, 0u, sx + x, 1u, 1u, 1u, rgb[0], rgb[1], rgb[2]);
            }
        }
        /* Reference boundary sentinel: pure green outside all sample boxes. */
        for (c = 0; c < 3u; ++c) {
            uint32_t sx;
            uint32_t sw;
            uint32_t x;
            if (!test_patch_box(10u, 3u, c, 1u, &sx, &sw)) {
                continue;
            }
            for (x = 0; x < 10u; ++x) {
                if (x < sx || x >= sx + sw) {
                    rgb24_fill_rect(&bref, 0u, x, 0u, 1u, 1u, 0u, 255u, 0u);
                    rgb24_fill_rect(&bref, 0u, x, 2u, 1u, 1u, 0u, 255u, 0u);
                }
            }
        }

        CHECK(tst_frame_init_nv12(&ba, ARM_W, ARM_H, 1u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&bb, ARM_W, ARM_H, 1u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                                  ISP_EVAL_MATRIX_BT709));
        /* Extreme Y outside sample boxes; chroma only set on blocks used by
         * the sample boxes (shared 4:2:0 blocks stay consistent). */
        {
            uint32_t ry;
            uint32_t rx;
            for (ry = 2u; ry < 8u; ++ry) {
                for (rx = 2u; rx < 22u; ++rx) {
                    nv12_fill_rect(&ba, 0u, rx, ry, 1u, 1u, 235u, 128u, 128u);
                    nv12_fill_rect(&bb, 0u, rx, ry, 1u, 1u, 235u, 128u, 128u);
                }
            }
            nv12_fill_rect(&ba, 0u, 0u, 12u, 24u, 12u, 128u, 128u, 128u);
            nv12_fill_rect(&bb, 0u, 0u, 12u, 24u, 12u, 128u, 128u, 128u);
        }
        for (c = 0; c < 3u; ++c) {
            uint32_t sx;
            uint32_t sw;
            uint32_t sy;
            uint32_t sh;
            uint32_t x;
            uint32_t y;
            if (!test_patch_box(20u, 3u, c, 1u, &sx, &sw) || !test_patch_box(6u, 1u, 0u, 1u, &sy, &sh)) {
                CHECK(false);
                continue;
            }
            for (y = 0; y < sh; ++y) {
                for (x = 0; x < sw; ++x) {
                    uint32_t ax = m.rois[0].x + sx + x;
                    uint32_t ay = m.rois[0].y + sy + y;
                    nv12_fill_rect(&ba, 0u, ax, ay, 1u, 1u, row_yuv[c][0], row_yuv[c][1], row_yuv[c][2]);
                    nv12_fill_rect(&bb, 0u, ax, ay, 1u, 1u, row_yuv[c][0], row_yuv[c][1], row_yuv[c][2]);
                }
            }
        }
        /* Poison chroma blocks that do not touch any sample pixel. */
        {
            uint32_t bx;
            uint32_t by;
            uint32_t frame_i;
            t_frame *frames[2] = {&ba, &bb};
            for (frame_i = 0; frame_i < 2u; ++frame_i) {
                t_frame *fr = frames[frame_i];
                uint8_t *base = fr->data;
                uint8_t *uvplane = base + (size_t)fr->stride_y * (size_t)fr->height;
                for (by = 0; by < fr->height / 2u; ++by) {
                    for (bx = 0; bx < fr->width / 2u; ++bx) {
                        uint8_t *uv = uvplane + (size_t)by * fr->stride_uv + (size_t)bx * 2u;
                        uv[0] = 10u;
                        uv[1] = 250u;
                    }
                }
            }
            for (c = 0; c < 3u; ++c) {
                uint32_t sx;
                uint32_t sw;
                uint32_t sy;
                uint32_t sh;
                uint32_t x;
                uint32_t y;
                if (!test_patch_box(20u, 3u, c, 1u, &sx, &sw) || !test_patch_box(6u, 1u, 0u, 1u, &sy, &sh)) {
                    continue;
                }
                for (frame_i = 0; frame_i < 2u; ++frame_i) {
                    t_frame *fr = frames[frame_i];
                    uint8_t *base = fr->data;
                    uint8_t *uvplane = base + (size_t)fr->stride_y * (size_t)fr->height;
                    for (y = 0; y < sh; ++y) {
                        for (x = 0; x < sw; ++x) {
                            uint32_t ax = m.rois[0].x + sx + x;
                            uint32_t ay = m.rois[0].y + sy + y;
                            uint8_t *uv = uvplane + (size_t)(ay / 2u) * fr->stride_uv + (size_t)(ax / 2u) * 2u;
                            uv[0] = row_yuv[c][1];
                            uv[1] = row_yuv[c][2];
                        }
                    }
                }
            }
        }

        /* Original target cells identical to A/B grid are self-reference. */
        CHECK(invoke_frames(&m, &ba, &bb, &bref, &res_tight, &err) == ISP_EVAL_OK);
        check_unverified(&res_tight, "reference_equals_input:color_chart:grid:frame=0");
        /* Rebuild with independent target cells: A == B remain row_yuv; target
         * uses a distinct palette; A == B no-change with valid metrics. */
        {
            static const uint8_t target_yuv[3][3] = {{120u, 160u, 90u},
                                                     {130u, 80u, 180u},
                                                     {160u, 100u, 80u}};
            for (c = 0u; c < 3u; ++c) {
                uint8_t rgb[3];
                uint32_t sx;
                uint32_t sw;
                uint32_t x;
                if (!test_patch_box(10u, 3u, c, 1u, &sx, &sw)) {
                    CHECK(false);
                    continue;
                }
                decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, target_yuv[c][0], target_yuv[c][1],
                           target_yuv[c][2], rgb);
                for (x = 0u; x < sw; ++x) {
                    rgb24_fill_rect(&bref, 0u, sx + x, 1u, 1u, 1u, rgb[0], rgb[1], rgb[2]);
                }
            }
        }
        CHECK(invoke_frames(&m, &ba, &bb, &bref, &res_tight, &err) == ISP_EVAL_OK);
        CHECK(res_tight.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
        CHECK(res_tight.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(compute_expected(&m, &bref, &ba, &bb, &exp));
        check_metrics_match(&exp, &res_tight);
        CHECK(exp.err_mean_a > 0.0);
        CHECK_NEAR(exp.err_mean_b, exp.err_mean_a, 1e-12);
        tst_frame_free(&bref);
        tst_frame_free(&ba);
        tst_frame_free(&bb);
    }

    /* Exactly non-empty 1-pixel sample boxes (minimum valid grid span). */
    {
        t_frame sref;
        t_frame sa;
        t_frame sb;
        static const uint8_t tiny_yuv[2][3] = {{90u, 95u, 205u}, {130u, 90u, 110u}};
        uint32_t c;

        manifest_init(&m);
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_cols = 2u;
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_rows = 1u;
        m.refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = 1u;
        m.rois[0].x = 0u;
        m.rois[0].y = 0u;
        m.rois[0].width = 6u;
        m.rois[0].height = 3u;
        CHECK(tst_frame_init_rgb24(&sref, 6u, 3u, 1u, 18u));
        CHECK(tst_frame_init_nv12(&sa, 8u, 6u, 1u, 8u, 8u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709));
        CHECK(tst_frame_init_nv12(&sb, 8u, 6u, 1u, 8u, 8u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709));
        for (c = 0; c < 2u; ++c) {
            uint8_t rgb[3];
            uint32_t sx;
            uint32_t sw;
            uint32_t sy;
            uint32_t sh;
            decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, tiny_yuv[c][0], tiny_yuv[c][1], tiny_yuv[c][2],
                       rgb);
            rgb24_fill_rect(&sref, 0u, c * 3u, 0u, 3u, 3u, rgb[0], rgb[1], rgb[2]);
            if (!test_patch_box(6u, 2u, c, 1u, &sx, &sw) || !test_patch_box(3u, 1u, 0u, 1u, &sy, &sh)) {
                CHECK(false);
                continue;
            }
            CHECK(sw == 1u && sh == 1u);
            nv12_fill_rect(&sa, 0u, c * 3u, 0u, 3u, 3u, 0u, 128u, 128u);
            nv12_fill_rect(&sb, 0u, c * 3u, 0u, 3u, 3u, 0u, 128u, 128u);
            nv12_fill_rect(&sa, 0u, sx, sy, sw, sh, tiny_yuv[c][0], tiny_yuv[c][1], tiny_yuv[c][2]);
            nv12_fill_rect(&sb, 0u, sx, sy, sw, sh, tiny_yuv[c][0], tiny_yuv[c][1], tiny_yuv[c][2]);
        }
        nv12_fill_rect(&sa, 0u, 0u, 4u, 8u, 2u, 128u, 128u, 128u);
        nv12_fill_rect(&sb, 0u, 0u, 4u, 8u, 2u, 128u, 128u, 128u);
        m.rois[1].x = 0u;
        m.rois[1].y = 4u;
        m.rois[1].width = 8u;
        m.rois[1].height = 2u;
        /* Original target == A/B sample pixels is a self-reference negative. */
        CHECK(invoke_frames(&m, &sa, &sb, &sref, &res_tight, &err) == ISP_EVAL_OK);
        check_unverified(&res_tight, "reference_equals_input:color_chart:grid:frame=0");
        /* Rebuild minimum-span target with a distinct reasonable palette;
         * A == B remain tiny_yuv (valid non-target) -> no_change/clean. */
        {
            static const uint8_t target_tiny_yuv[2][3] = {{140u, 100u, 170u},
                                                          {100u, 150u, 100u}};
            for (c = 0u; c < 2u; ++c) {
                uint8_t rgb[3];
                decode_yuv(ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, target_tiny_yuv[c][0],
                           target_tiny_yuv[c][1], target_tiny_yuv[c][2], rgb);
                rgb24_fill_rect(&sref, 0u, c * 3u, 0u, 3u, 3u, rgb[0], rgb[1], rgb[2]);
            }
        }
        CHECK(invoke_frames(&m, &sa, &sb, &sref, &res_tight, &err) == ISP_EVAL_OK);
        CHECK(res_tight.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
        CHECK(compute_expected(&m, &sref, &sa, &sb, &exp));
        check_metrics_match(&exp, &res_tight);
        CHECK(exp.err_mean_a > 0.0);
        CHECK_NEAR(exp.err_mean_b, exp.err_mean_a, 1e-12);
        tst_frame_free(&sref);
        tst_frame_free(&sa);
        tst_frame_free(&sb);
    }
}

static void test_start_frame_skip(void)
{
    t_frame ref;
    t_frame single_a;
    t_frame single_b;
    t_frame multi_a;
    t_frame multi_b;
    isp_eval_manifest m;
    isp_eval_module_result res_single;
    isp_eval_module_result res_multi;
    isp_eval_error err;
    exp_sat_metrics exp;
    uint8_t degraded_yuv[PATCH_COUNT][3];
    uint32_t i;

    manifest_init(&m);
    build_ref_chart(&ref, BASE_YUV);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    build_arm_chart(&single_a, degraded_yuv);
    build_arm_chart(&single_b, BASE_YUV);
    CHECK(invoke_frames(&m, &single_a, &single_b, &ref, &res_single, &err) == ISP_EVAL_OK);

    CHECK(tst_frame_init_nv12(&multi_a, ARM_W, ARM_H, 2u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    CHECK(tst_frame_init_nv12(&multi_b, ARM_W, ARM_H, 2u, ARM_W, ARM_W, ISP_EVAL_RANGE_LIMITED,
                              ISP_EVAL_MATRIX_BT709));
    /* Frame 0 is garbage; frame 1 matches single-frame content. */
    nv12_fill_rect(&multi_a, 0u, 0u, 0u, ARM_W, ARM_H, 235u, 240u, 240u);
    nv12_fill_rect(&multi_b, 0u, 0u, 0u, ARM_W, ARM_H, 235u, 240u, 240u);
    fill_chart_cells(&multi_a, 1u, degraded_yuv);
    fill_chart_cells(&multi_b, 1u, BASE_YUV);
    nv12_fill_rect(&multi_a, 1u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);
    nv12_fill_rect(&multi_b, 1u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 128u, 128u, 128u);

    manifest_init(&m);
    m.start_frame = 1u;
    m.frame_count = 1u;
    m.warmup_frames = 0u;
    CHECK(invoke_frames(&m, &multi_a, &multi_b, &ref, &res_multi, &err) == ISP_EVAL_OK);
    CHECK(res_multi.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res_multi.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_specs(&res_multi);
    CHECK(compute_expected(&m, &ref, &multi_a, &multi_b, &exp));
    check_metrics_match(&exp, &res_multi);
    for (i = 0; i < 10u; ++i) {
        CHECK_NEAR(res_multi.metrics[i].a_value, res_single.metrics[i].a_value, 1e-9);
        CHECK_NEAR(res_multi.metrics[i].b_value, res_single.metrics[i].b_value, 1e-9);
    }

    tst_frame_free(&ref);
    tst_frame_free(&single_a);
    tst_frame_free(&single_b);
    tst_frame_free(&multi_a);
    tst_frame_free(&multi_b);
}

static void test_guard_brightness_cost(void)
{
    t_frame ref;
    t_frame degraded;
    t_frame improved;
    t_frame cost;
    isp_eval_manifest m;
    isp_eval_module_result res;
    isp_eval_error err;
    exp_sat_metrics exp;
    uint8_t degraded_yuv[PATCH_COUNT][3];

    manifest_init(&m);
    build_ref_chart(&ref, BASE_YUV);
    scale_chart_yuv(BASE_YUV, 0.4, degraded_yuv);
    build_arm_chart(&degraded, degraded_yuv);
    build_arm_chart(&improved, BASE_YUV);
    copy_frame(&cost, &improved);
    /* Neutral gray guard brightened strongly: value shift cost, gray stays neutral. */
    nv12_fill_rect(&cost, 0u, GUARD_X, GUARD_Y, GUARD_W, GUARD_H, 210u, 128u, 128u);
    CHECK(invoke_frames(&m, &degraded, &cost, &ref, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(compute_expected(&m, &ref, &degraded, &cost, &exp));
    check_metrics_match(&exp, &res);
    CHECK(strstr(res.side_effect_note, "neutral_guard_value") != NULL);
    tst_frame_free(&cost);
    tst_frame_free(&ref);
    tst_frame_free(&degraded);
    tst_frame_free(&improved);
}

int main(void)
{
    test_improvement_and_no_change();
    test_reverse_and_blind_saturation();
    test_costs();
    test_cross_zero_hue_and_low_chroma();
    test_unverified_paths();
    test_stride_and_boundary();
    test_start_frame_skip();
    test_guard_brightness_cost();

    if (g_failures != 0) {
        fprintf(stderr, "saturation evaluation test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("saturation evaluation test: %d checks passed\n", g_checks);
    return 0;
}
