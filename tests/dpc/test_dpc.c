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

typedef struct test_frame {
    uint8_t *y;
    uint8_t *uv;
} test_frame;

typedef struct test_source {
    isp_eval_source base;
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t next_index;
    test_frame *frames;
} test_source;

static isp_eval_status test_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const test_source *s = (const test_source *)source->impl;

    (void)err;
    *out_info = s->info;
    return ISP_EVAL_OK;
}

static isp_eval_status test_reset(isp_eval_source *source, isp_eval_error *err)
{
    test_source *s = (test_source *)source->impl;

    (void)err;
    s->next_index = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status test_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    test_source *s = (test_source *)source->impl;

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

static void test_close(isp_eval_source *source)
{
    test_source *s = (test_source *)source->impl;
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

static const isp_eval_source_ops TEST_OPS = {test_info, test_reset, test_next, test_close};

static test_source *mem_create(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                               uint32_t stride_y, uint32_t stride_uv, isp_eval_pixel_format format,
                               isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    test_source *s;
    uint32_t i;

    s = (test_source *)calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->base.ops = &TEST_OPS;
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
    s->frames = (test_frame *)calloc(actual_frames > 0 ? actual_frames : 1u, sizeof(*s->frames));
    if (s->frames == NULL) {
        free(s);
        return NULL;
    }
    for (i = 0; i < actual_frames; ++i) {
        uint64_t y_size = (uint64_t)s->stride_y * (uint64_t)height;
        if (y_size == 0 || y_size > (uint64_t)((size_t)-1)) {
            test_close(&s->base);
            return NULL;
        }
        s->frames[i].y = (uint8_t *)malloc((size_t)y_size);
        if (s->frames[i].y == NULL) {
            test_close(&s->base);
            return NULL;
        }
        memset(s->frames[i].y, 128, (size_t)y_size);
        if (format == ISP_EVAL_PIX_NV12) {
            uint64_t uv_size = (uint64_t)s->stride_uv * (uint64_t)(height / 2u);
            if (uv_size == 0 || uv_size > (uint64_t)((size_t)-1)) {
                test_close(&s->base);
                return NULL;
            }
            s->frames[i].uv = (uint8_t *)malloc((size_t)uv_size);
            if (s->frames[i].uv == NULL) {
                test_close(&s->base);
                return NULL;
            }
            memset(s->frames[i].uv, 128, (size_t)uv_size);
        }
    }
    return s;
}

static test_source *mem_create_nv12(uint32_t width, uint32_t height, uint32_t actual_frames, uint32_t declared_frames,
                                    uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                                    isp_eval_yuv_matrix matrix)
{
    return mem_create(width, height, actual_frames, declared_frames, stride_y, stride_uv, ISP_EVAL_PIX_NV12, range,
                      matrix);
}

static void mem_free(test_source *s)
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

#define TW 64u
#define TH 48u
#define PRIMARY_BG 100u
#define GUARD_BG 80u

static uint8_t clamp_u8(int v)
{
    if (v < 0) {
        return 0;
    }
    if (255 < v) {
        return 255;
    }
    return (uint8_t)v;
}

static void manifest_setup(isp_eval_manifest *m, uint32_t width, uint32_t height, uint32_t source_frames,
                           uint32_t start_frame, uint32_t frame_count, uint32_t warmup_frames)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "synthetic_dpc_test");
    m->module = ISP_EVAL_MODULE_DPC;
    (void)snprintf(m->scene, sizeof(m->scene), "uniform_target_with_detail_guard");
    (void)snprintf(m->source_id, sizeof(m->source_id), "memory/test");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames 0-%lu",
                   (unsigned long)(source_frames - 1u));
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "dpc=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "dpc=on");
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

static void set_pixel(test_source *s, uint32_t frame, uint32_t x, uint32_t y, uint8_t value)
{
    s->frames[frame].y[(size_t)y * (size_t)s->stride_y + (size_t)x] = value;
}

static void fill_rect(test_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height,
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

static void fill_frame(test_source *s, uint32_t frame, uint8_t value)
{
    fill_rect(s, frame, 0u, 0u, s->info.width, s->info.height, value);
}

static void copy_valid_y(test_source *dst, const test_source *src, uint32_t frame)
{
    uint32_t y;

    for (y = 0; y < src->info.height; ++y) {
        const uint8_t *src_row = src->frames[frame].y + (size_t)y * (size_t)src->stride_y;
        uint8_t *dst_row = dst->frames[frame].y + (size_t)y * (size_t)dst->stride_y;
        memcpy(dst_row, src_row, (size_t)src->info.width);
    }
}

static void paint_primary_defects(test_source *s, uint32_t frame, const isp_eval_roi *roi, int amp_percent)
{
    int bright[3];
    int dark[2];
    int cluster;
    uint32_t i;

    fill_rect(s, frame, roi->x, roi->y, roi->width, roi->height, PRIMARY_BG);
    if (amp_percent <= 0) {
        return;
    }
    bright[0] = 80;
    bright[1] = 100;
    bright[2] = 60;
    dark[0] = 80;
    dark[1] = 60;
    cluster = 90;
    for (i = 0; i < 3u; ++i) {
        static const uint32_t bx[3] = {2u, 6u, 10u};
        static const uint32_t by[3] = {2u, 3u, 5u};
        int v = (int)PRIMARY_BG + bright[i] * amp_percent / 100;
        set_pixel(s, frame, roi->x + bx[i], roi->y + by[i], clamp_u8(v));
    }
    {
        static const uint32_t dx[2] = {3u, 8u};
        static const uint32_t dy[2] = {9u, 11u};
        for (i = 0; i < 2u; ++i) {
            int v = (int)PRIMARY_BG - dark[i] * amp_percent / 100;
            set_pixel(s, frame, roi->x + dx[i], roi->y + dy[i], clamp_u8(v));
        }
    }
    {
        int v = (int)PRIMARY_BG + cluster * amp_percent / 100;
        uint8_t cv = clamp_u8(v);
        set_pixel(s, frame, roi->x + 12u, roi->y + 12u, cv);
        set_pixel(s, frame, roi->x + 13u, roi->y + 12u, cv);
        set_pixel(s, frame, roi->x + 12u, roi->y + 13u, cv);
        set_pixel(s, frame, roi->x + 13u, roi->y + 13u, cv);
    }
}

static void paint_guard_pattern(test_source *s, uint32_t frame, const isp_eval_roi *roi, bool with_spots, uint8_t line,
                                uint8_t spot)
{
    fill_rect(s, frame, roi->x, roi->y, roi->width, roi->height, GUARD_BG);
    fill_rect(s, frame, roi->x + 4u, roi->y, 1u, roi->height, line);
    fill_rect(s, frame, roi->x, roi->y + 6u, roi->width, 1u, line);
    if (with_spots) {
        fill_rect(s, frame, roi->x + 14u, roi->y + 14u, 3u, 3u, spot);
        fill_rect(s, frame, roi->x + 18u, roi->y + 18u, 3u, 3u, spot);
    }
}

static void remove_guard_spots(test_source *s, uint32_t frame, const isp_eval_roi *roi)
{
    fill_rect(s, frame, roi->x + 14u, roi->y + 14u, 3u, 3u, GUARD_BG);
    fill_rect(s, frame, roi->x + 18u, roi->y + 18u, 3u, 3u, GUARD_BG);
}

static void shift_frame_y(test_source *s, uint32_t frame, int offset)
{
    uint32_t y;
    uint32_t x;

    for (y = 0; y < s->info.height; ++y) {
        uint8_t *row = s->frames[frame].y + (size_t)y * (size_t)s->stride_y;
        for (x = 0; x < s->info.width; ++x) {
            row[x] = clamp_u8((int)row[x] + offset);
        }
    }
}

static void blur_rect_y(test_source *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t width, uint32_t height)
{
    uint8_t *orig;
    uint32_t dy;
    uint32_t dx;

    orig = (uint8_t *)malloc((size_t)width * (size_t)height);
    if (orig == NULL) {
        return;
    }
    for (dy = 0; dy < height; ++dy) {
        const uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        memcpy(orig + (size_t)dy * (size_t)width, row, (size_t)width);
    }
    for (dy = 0; dy < height; ++dy) {
        uint8_t *row = s->frames[frame].y + (size_t)(y0 + dy) * (size_t)s->stride_y + (size_t)x0;
        for (dx = 0; dx < width; ++dx) {
            int sy0 = (int)dy > 0 ? (int)dy - 1 : 0;
            int sy1 = dy + 1u < height ? (int)dy + 1 : (int)height - 1;
            int sx0 = (int)dx > 0 ? (int)dx - 1 : 0;
            int sx1 = dx + 1u < width ? (int)dx + 1 : (int)width - 1;
            int sum = 0;
            int count = 0;
            int yy;
            int xx;
            for (yy = sy0; yy <= sy1; ++yy) {
                for (xx = sx0; xx <= sx1; ++xx) {
                    sum += (int)orig[(size_t)yy * (size_t)width + (size_t)xx];
                    ++count;
                }
            }
            row[dx] = (uint8_t)((sum + count / 2) / count);
        }
    }
    free(orig);
}

static isp_eval_status run_scene(const isp_eval_manifest *m, test_source *a, test_source *b,
                                 isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_eval_input input;

    memset(&input, 0, sizeof(input));
    input.manifest = m;
    input.arm_a = &a->base;
    input.arm_b = &b->base;
    isp_eval_error_clear(err);
    return isp_eval_eval_dpc(&input, out, err);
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

static int build_standard(isp_eval_manifest *m, test_source **out_a, test_source **out_b, bool include_guard,
                          bool corrected)
{
    test_source *a;
    test_source *b;

    manifest_setup(m, TW, TH, 1u, 0u, 1u, 0u);
    if (add_roi(m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) == (size_t)-1) {
        return 0;
    }
    if (include_guard && add_roi(m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) == (size_t)-1) {
        return 0;
    }
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    if (a == NULL || b == NULL) {
        mem_free(a);
        mem_free(b);
        return 0;
    }
    paint_primary_defects(a, 0u, &m->rois[0], 100);
    if (include_guard) {
        paint_guard_pattern(a, 0u, &m->rois[1], true, 180u, 230u);
    }
    copy_valid_y(b, a, 0u);
    if (corrected) {
        paint_primary_defects(b, 0u, &m->rois[0], 0);
    }
    *out_a = a;
    *out_b = b;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Individual tests.                                                         */
/* ------------------------------------------------------------------------- */

static int test_improved_clean(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *mc;
    const isp_eval_metric_result *mp;
    const isp_eval_metric_result *mgd;
    const isp_eval_metric_result *mgb;
    const isp_eval_metric_result *mgg;

    CHECK(build_standard(&m, &a, &b, true, true));
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_DPC);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(res.verdict_reason, "target_improved") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(note_contains(&res, "output_symptom_only"));
    CHECK(res.metric_count == 7u);

    mb = metric_of(&res, "bright_point_residual");
    md = metric_of(&res, "dark_point_residual");
    mc = metric_of(&res, "cluster_residual");
    mp = metric_of(&res, "primary_background_luma");
    mgd = metric_of(&res, "guard_detail_gradient");
    mgb = metric_of(&res, "guard_bright_peak_contrast");
    mgg = metric_of(&res, "guard_background_luma");
    CHECK(mb != NULL && md != NULL && mc != NULL && mp != NULL && mgd != NULL && mgb != NULL && mgg != NULL);
    CHECK(mb->role == ISP_EVAL_METRIC_ROLE_TARGET && mb->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(strcmp(mb->unit, "Y code") == 0);
    CHECK(md->role == ISP_EVAL_METRIC_ROLE_TARGET && mc->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(mp->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT && mp->direction == ISP_EVAL_DIR_NONE);
    CHECK(mgd->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT && mgd->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
    CHECK(mgb->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT && mgb->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
    CHECK(mgg->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT && mgg->direction == ISP_EVAL_DIR_NONE);
    CHECK(mb->valid && fabs(mb->a_value - 80.0) < 1.0e-9 && fabs(mb->b_value) < 1.0e-9);
    CHECK(md->valid && fabs(md->a_value - 70.0) < 1.0e-9 && fabs(md->b_value) < 1.0e-9);
    CHECK(mc->valid && fabs(mc->a_value - 90.0) < 1.0e-9 && fabs(mc->b_value) < 1.0e-9);
    CHECK(mp->valid && fabs(mp->a_value - 100.0) < 1.0e-9 && fabs(mp->b_value - 100.0) < 1.0e-9);
    CHECK(mgd->valid && fabs(mgd->a_value - mgd->b_value) < 1.0e-9 && mgd->a_value >= 2.0);
    CHECK(mgb->valid && fabs(mgb->a_value - mgb->b_value) < 1.0e-9 && mgb->a_value >= 12.0);
    CHECK(mgg->valid && fabs(mgg->a_value - 80.0) < 1.0e-9 && fabs(mgg->b_value - 80.0) < 1.0e-9);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_change_identical(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    const isp_eval_metric_result *mc;

    CHECK(build_standard(&m, &a, &b, true, false));
    /* B is an identical copy of A (including the anomalies). */
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(res.verdict_reason, "target_no_significant_change") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mb = metric_of(&res, "bright_point_residual");
    mc = metric_of(&res, "cluster_residual");
    CHECK(mb != NULL && mb->valid && fabs(mb->a_value - mb->b_value) < 1.0e-12);
    CHECK(mc != NULL && mc->valid && fabs(mc->a_value - mc->b_value) < 1.0e-12);
    CHECK(mb->a_value > 70.0 && mc->a_value > 80.0);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_regression_worse(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *mc;

    CHECK(build_standard(&m, &a, &b, true, false));
    paint_primary_defects(b, 0u, &m.rois[0], 150);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(res.verdict_reason, "target_outcome_worse") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mb = metric_of(&res, "bright_point_residual");
    md = metric_of(&res, "dark_point_residual");
    mc = metric_of(&res, "cluster_residual");
    CHECK(mb != NULL && mb->valid && mb->b_value > mb->a_value);
    CHECK(md != NULL && md->valid && md->b_value > md->a_value);
    CHECK(mc != NULL && mc->valid && mc->b_value > mc->a_value);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_overrepair_full_blur_cost(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    const isp_eval_metric_result *mgd;

    CHECK(build_standard(&m, &a, &b, true, false));
    /* B is a strong 3x3 blur of the whole frame: defects smear, guard blurs. */
    blur_rect_y(b, 0u, 0u, 0u, TW, TH);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(note_contains(&res, "guard_detail_loss"));
    mb = metric_of(&res, "bright_point_residual");
    mgd = metric_of(&res, "guard_detail_gradient");
    CHECK(mb != NULL && mb->valid && mb->b_value < mb->a_value);
    CHECK(mgd != NULL && mgd->valid && mgd->a_value > mgd->b_value);
    CHECK((mgd->a_value - mgd->b_value) / mgd->a_value >= 0.20);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_overrepair_bright_point_kill_cost(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mgb;

    CHECK(build_standard(&m, &a, &b, true, true));
    remove_guard_spots(b, 0u, &m.rois[1]);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(res.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(note_contains(&res, "guard_bright_loss"));
    mgb = metric_of(&res, "guard_bright_peak_contrast");
    CHECK(mgb != NULL && mgb->valid && mgb->a_value > mgb->b_value);
    CHECK((mgb->a_value - mgb->b_value) / mgb->a_value >= 0.20);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_darkening_anti_misjudgment(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mp;
    const isp_eval_metric_result *mg;

    CHECK(build_standard(&m, &a, &b, true, true));
    shift_frame_y(b, 0u, -30);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(strstr(res.verdict_reason, "anti_misjudgment:luma_level_shift") != NULL);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(note_contains(&res, "luma_level_shift"));
    mp = metric_of(&res, "primary_background_luma");
    mg = metric_of(&res, "guard_background_luma");
    CHECK(mp != NULL && mp->valid && fabs(mp->a_value - 100.0) < 1.0e-9);
    CHECK(fabs(mp->b_value - 70.0) < 1.0e-9);
    CHECK(mg != NULL && mg->valid && fabs(mg->a_value - 80.0) < 1.0e-9);
    CHECK(fabs(mg->b_value - 50.0) < 1.0e-9);

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_no_defect_trigger(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    size_t i;

    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, PRIMARY_BG);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    /* B adds an outlier, but A has no defect trigger -> must not judge. */
    set_pixel(b, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 220u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "no_defect_trigger") == 0);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.metric_count == 7u);
    for (i = 0; i < res.metric_count; ++i) {
        CHECK(!res.metrics[i].valid);
        CHECK(strcmp(res.metrics[i].invalid_reason, "no_defect_trigger") == 0);
    }
    CHECK(note_contains(&res, "no_defect_trigger"));

    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_anomaly_threshold_boundaries(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mt;

    /* Bright below trigger (11) -> no trigger. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 111u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "no_defect_trigger") == 0);
    CHECK(!metric_of(&res, "bright_point_residual")->valid);
    mem_free(a);
    mem_free(b);

    /* Bright exactly at trigger (12) -> valid and improved when corrected. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 112u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mt = metric_of(&res, "bright_point_residual");
    CHECK(mt != NULL && mt->valid && fabs(mt->a_value - 12.0) < 1.0e-9 && fabs(mt->b_value) < 1.0e-9);
    CHECK(metric_of(&res, "dark_point_residual")->valid);
    CHECK(fabs(metric_of(&res, "dark_point_residual")->a_value) < 1.0e-12);
    CHECK(metric_of(&res, "cluster_residual")->valid);
    CHECK(fabs(metric_of(&res, "cluster_residual")->a_value) < 1.0e-12);
    mem_free(a);
    mem_free(b);

    /* Dark below trigger (-11) -> no trigger. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 89u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "no_defect_trigger") == 0);
    mem_free(a);
    mem_free(b);

    /* Dark exactly at trigger (-12) -> valid and improved when corrected. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, m.rois[0].width, m.rois[0].height, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 88u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 5u, m.rois[0].y + 5u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    mt = metric_of(&res, "dark_point_residual");
    CHECK(mt != NULL && mt->valid && fabs(mt->a_value - 12.0) < 1.0e-9 && fabs(mt->b_value) < 1.0e-9);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_cluster_boundary(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mc;

    /* 9x9 (81 px) component exceeds the small-cluster gate -> ignored. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, 16u, 16u, PRIMARY_BG);
    fill_rect(a, 0u, m.rois[0].x + 2u, m.rois[0].y + 2u, 9u, 9u, 200u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    fill_rect(b, 0u, m.rois[0].x + 2u, m.rois[0].y + 2u, 9u, 9u, PRIMARY_BG);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "no_defect_trigger") == 0);
    mem_free(a);
    mem_free(b);

    /* 8x8 (64 px) component is a small cluster -> valid target. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, 16u, 16u, PRIMARY_BG);
    fill_rect(a, 0u, m.rois[0].x + 2u, m.rois[0].y + 2u, 8u, 8u, 200u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    fill_rect(b, 0u, m.rois[0].x + 2u, m.rois[0].y + 2u, 8u, 8u, PRIMARY_BG);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mc = metric_of(&res, "cluster_residual");
    CHECK(mc != NULL && mc->valid && fabs(mc->a_value - 100.0) < 1.0e-9 && fabs(mc->b_value) < 1.0e-9);
    CHECK(metric_of(&res, "bright_point_residual")->valid);
    CHECK(fabs(metric_of(&res, "bright_point_residual")->a_value) < 1.0e-12);
    CHECK(metric_of(&res, "dark_point_residual")->valid);
    CHECK(fabs(metric_of(&res, "dark_point_residual")->a_value) < 1.0e-12);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_absent_subclass_and_multi_roi(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    const isp_eval_metric_result *md;
    const isp_eval_metric_result *mc;

    /* Only a dark point: bright/cluster subclasses are 0/0 but valid. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, 16u, 16u, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 4u, m.rois[0].y + 4u, 20u);
    paint_guard_pattern(a, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 4u, m.rois[0].y + 4u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    mb = metric_of(&res, "bright_point_residual");
    md = metric_of(&res, "dark_point_residual");
    mc = metric_of(&res, "cluster_residual");
    CHECK(mb != NULL && mb->valid && fabs(mb->a_value) < 1.0e-12 && fabs(mb->b_value) < 1.0e-12);
    CHECK(md != NULL && md->valid && fabs(md->a_value - 80.0) < 1.0e-9 && fabs(md->b_value) < 1.0e-9);
    CHECK(mc != NULL && mc->valid && fabs(mc->a_value) < 1.0e-12 && fabs(mc->b_value) < 1.0e-12);
    mem_free(a);
    mem_free(b);

    /* Multiple primary ROIs pooled per pixel: two bright points (60,100). */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target_a", 4u, 4u, 12u, 12u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "target_b", 20u, 4u, 12u, 12u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 36u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    fill_rect(a, 0u, m.rois[0].x, m.rois[0].y, 12u, 12u, PRIMARY_BG);
    fill_rect(a, 0u, m.rois[1].x, m.rois[1].y, 12u, 12u, PRIMARY_BG);
    set_pixel(a, 0u, m.rois[0].x + 3u, m.rois[0].y + 3u, 160u);
    set_pixel(a, 0u, m.rois[1].x + 5u, m.rois[1].y + 5u, 200u);
    paint_guard_pattern(a, 0u, &m.rois[2], true, 180u, 230u);
    copy_valid_y(b, a, 0u);
    set_pixel(b, 0u, m.rois[0].x + 3u, m.rois[0].y + 3u, 100u);
    set_pixel(b, 0u, m.rois[1].x + 5u, m.rois[1].y + 5u, 100u);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    mb = metric_of(&res, "bright_point_residual");
    CHECK(mb != NULL && mb->valid && fabs(mb->a_value - 80.0) < 1.0e-9);
    CHECK(fabs(mb->b_value) < 1.0e-9);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_missing_and_invalid_guard(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;

    /* Missing guard ROI: target improves but side effect is unmeasured. */
    CHECK(build_standard(&m, &a, &b, false, true));
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(metric_of(&res, "bright_point_residual")->valid);
    CHECK(!metric_of(&res, "guard_detail_gradient")->valid);
    CHECK(strcmp(metric_of(&res, "guard_detail_gradient")->invalid_reason, "missing_roi:guard") == 0);
    CHECK(note_contains(&res, "missing_roi:guard"));
    mem_free(a);
    mem_free(b);

    /* Flat guard: no measurable real detail -> unmeasured, never improved. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    paint_primary_defects(a, 0u, &m.rois[0], 100);
    fill_rect(a, 0u, m.rois[1].x, m.rois[1].y, 24u, 24u, GUARD_BG);
    copy_valid_y(b, a, 0u);
    paint_primary_defects(b, 0u, &m.rois[0], 0);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(!metric_of(&res, "guard_detail_gradient")->valid);
    CHECK(strcmp(metric_of(&res, "guard_detail_gradient")->invalid_reason, "no_valid_guard_detail") == 0);
    CHECK(!metric_of(&res, "guard_bright_peak_contrast")->valid);
    CHECK(strcmp(metric_of(&res, "guard_bright_peak_contrast")->invalid_reason,
                 "no_valid_guard_bright_points") == 0);
    CHECK(note_contains(&res, "no_valid_guard_detail"));
    mem_free(a);
    mem_free(b);

    /* Fine subtle line (11 Y code, detail valid) but no bright point (>=12). */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    paint_primary_defects(a, 0u, &m.rois[0], 100);
    paint_guard_pattern(a, 0u, &m.rois[1], false, 91u, 0u);
    copy_valid_y(b, a, 0u);
    paint_primary_defects(b, 0u, &m.rois[0], 0);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(res.verdict_reason, "side_effect_not_measured") == 0);
    CHECK(metric_of(&res, "guard_detail_gradient")->valid);
    CHECK(!metric_of(&res, "guard_bright_peak_contrast")->valid);
    CHECK(strcmp(metric_of(&res, "guard_bright_peak_contrast")->invalid_reason,
                 "no_valid_guard_bright_points") == 0);
    CHECK(note_contains(&res, "no_valid_guard_bright_points"));
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_metadata_incomplete(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;

    /* (a) switch_confirmed = false -> unverified with reader message. */
    CHECK(build_standard(&m, &a, &b, true, true));
    m.switch_confirmed = false;
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "switch_not_confirmed") != NULL);
    CHECK(!metric_of(&res, "bright_point_residual")->valid);
    mem_free(a);
    mem_free(b);

    /* (b) missing primary ROI. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "missing_primary_roi") != NULL);
    mem_free(a);
    mem_free(b);

    /* (c) A/B mismatch (dimensions). */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW - 16u, TH, 1u, 1u, TW - 16u, TW - 16u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "ab_mismatch") != NULL);
    mem_free(a);
    mem_free(b);

    /* (d) invalid ROI bounds. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 60u, 4u, 8u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "invalid_roi") != NULL);
    mem_free(a);
    mem_free(b);

    /* (e) sequence_out_of_range. */
    manifest_setup(&m, TW, TH, 1u, 1u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "sequence_out_of_range") != NULL);
    mem_free(a);
    mem_free(b);

    /* (f) truncated source (mid-stream EOF). */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 0u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 1u, 1u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "source_eof_before_expected_frame") != NULL);
    mem_free(a);
    mem_free(b);

    /* (g) multi-frame input rejected for single-frame module. */
    manifest_setup(&m, TW, TH, 2u, 0u, 2u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 2u, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 2u, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "unsupported_sequence:dpc requires frame_count=1") != NULL);
    mem_free(a);
    mem_free(b);

    /* (h) warmup_frames != 0 rejected for single-frame module. */
    manifest_setup(&m, TW, TH, 2u, 1u, 1u, 1u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 2u, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 2u, 2u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "unsupported_sequence:dpc requires warmup_frames=0") != NULL);
    mem_free(a);
    mem_free(b);

    /* (i) non-NV12 (RGB24/PPM) arms -> unsupported_format. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    m.arm_a.format = ISP_EVAL_PIX_RGB24;
    m.arm_b.format = ISP_EVAL_PIX_RGB24;
    m.arm_a.stride_y = TW * 3u;
    m.arm_a.stride_uv = 0u;
    m.arm_b.stride_y = TW * 3u;
    m.arm_b.stride_uv = 0u;
    m.arm_a.range = ISP_EVAL_RANGE_FULL;
    m.arm_b.range = ISP_EVAL_RANGE_FULL;
    m.arm_a.matrix = ISP_EVAL_MATRIX_RGB;
    m.arm_b.matrix = ISP_EVAL_MATRIX_RGB;
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    a = mem_create(TW, TH, 1u, 1u, TW * 3u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    b = mem_create(TW, TH, 1u, 1u, TW * 3u, 0u, ISP_EVAL_PIX_RGB24, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
    CHECK(a != NULL && b != NULL);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strstr(res.verdict_reason, "unsupported_format:expected_nv12:got=ppm") != NULL);
    mem_free(a);
    mem_free(b);

    /* (j) missing arm source. */
    CHECK(build_standard(&m, &a, &b, true, true));
    {
        isp_eval_eval_input input;
        memset(&input, 0, sizeof(input));
        input.manifest = &m;
        input.arm_a = NULL;
        input.arm_b = &b->base;
        isp_eval_error_clear(&err);
        st = isp_eval_eval_dpc(&input, &res, &err);
        CHECK(st == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(res.verdict_reason, "missing_source:arm_a") != NULL);
    }
    mem_free(a);
    mem_free(b);

    /* (k) API misuse: null out / null input. */
    CHECK(isp_eval_eval_dpc(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    {
        isp_eval_eval_input input;
        memset(&input, 0, sizeof(input));
        CHECK(isp_eval_eval_dpc(&input, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(isp_eval_eval_dpc(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    }
    return 0;
}

static int test_start_frame_offset(void)
{
    isp_eval_manifest m;
    test_source *a;
    test_source *b;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const isp_eval_metric_result *mb;
    uint32_t t;

    manifest_setup(&m, TW, TH, 4u, 2u, 1u, 0u);
    CHECK(add_roi(&m, "target", 4u, 4u, 16u, 16u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "guard", 32u, 4u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a = mem_create_nv12(TW, TH, 4u, 4u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b = mem_create_nv12(TW, TH, 4u, 4u, TW, TW, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a != NULL && b != NULL);
    for (t = 0; t < 4u; ++t) {
        fill_frame(a, t, 20u);
        fill_frame(b, t, 230u);
    }
    paint_primary_defects(a, 2u, &m.rois[0], 100);
    paint_guard_pattern(a, 2u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b, a, 2u);
    paint_primary_defects(b, 2u, &m.rois[0], 0);
    st = run_scene(&m, a, b, &res, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    mb = metric_of(&res, "bright_point_residual");
    CHECK(mb != NULL && mb->valid && fabs(mb->a_value - 80.0) < 1.0e-9 && fabs(mb->b_value) < 1.0e-9);
    mem_free(a);
    mem_free(b);
    return 0;
}

static int test_dual_stride_and_boundary(void)
{
    isp_eval_manifest m;
    test_source *a_packed;
    test_source *b_packed;
    test_source *a_wide;
    test_source *b_wide;
    isp_eval_module_result packed;
    isp_eval_module_result wide;
    isp_eval_error err;
    isp_eval_status st;
    size_t i;

    /* Packed reference scene. */
    CHECK(build_standard(&m, &a_packed, &b_packed, true, true));
    st = run_scene(&m, a_packed, b_packed, &packed, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(packed.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* Dual different strides (A stride_y=76/uv=72, B stride_y=72/uv=68),
     * padding and UV filled with sentinel garbage, outside-ROI luma extreme. */
    a_wide = mem_create_nv12(TW, TH, 1u, 1u, 76u, 72u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b_wide = mem_create_nv12(TW, TH, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a_wide != NULL && b_wide != NULL);
    memset(a_wide->frames[0].y, 0xA7, (size_t)76u * TH);
    memset(b_wide->frames[0].y, 0x5E, (size_t)72u * TH);
    memset(a_wide->frames[0].uv, 0x11, (size_t)72u * (TH / 2u));
    memset(b_wide->frames[0].uv, 0xEE, (size_t)68u * (TH / 2u));
    fill_frame(a_wide, 0u, 200u);
    fill_frame(b_wide, 0u, 20u);
    paint_primary_defects(a_wide, 0u, &m.rois[0], 100);
    paint_guard_pattern(a_wide, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b_wide, a_wide, 0u);
    paint_primary_defects(b_wide, 0u, &m.rois[0], 0);
    memset(a_wide->frames[0].y + (size_t)0u * 76u + TW, 0x33, 76u - TW);
    memset(b_wide->frames[0].y + (size_t)1u * 72u + TW, 0xCC, 72u - TW);
    st = run_scene(&m, a_wide, b_wide, &wide, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(wide.verdict == packed.verdict);
    CHECK(wide.target_outcome == packed.target_outcome);
    CHECK(wide.side_effect_status == packed.side_effect_status);
    CHECK(wide.metric_count == packed.metric_count);
    for (i = 0; i < packed.metric_count; ++i) {
        CHECK(strcmp(wide.metrics[i].id, packed.metrics[i].id) == 0);
        CHECK(wide.metrics[i].valid == packed.metrics[i].valid);
        CHECK(fabs(wide.metrics[i].a_value - packed.metrics[i].a_value) < 1.0e-12);
        CHECK(fabs(wide.metrics[i].b_value - packed.metrics[i].b_value) < 1.0e-12);
    }
    mem_free(a_packed);
    mem_free(b_packed);
    mem_free(a_wide);
    mem_free(b_wide);

    /* Right/bottom boundary ROI with wide dual strides. */
    manifest_setup(&m, TW, TH, 1u, 0u, 1u, 0u);
    CHECK(add_roi(&m, "corner_target", 56u, 40u, 8u, 8u, ISP_EVAL_ROI_PRIMARY) != (size_t)-1);
    CHECK(add_roi(&m, "edge_guard", 40u, 0u, 24u, 24u, ISP_EVAL_ROI_GUARD) != (size_t)-1);
    a_wide = mem_create_nv12(TW, TH, 1u, 1u, 76u, 72u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    b_wide = mem_create_nv12(TW, TH, 1u, 1u, 72u, 68u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709);
    CHECK(a_wide != NULL && b_wide != NULL);
    memset(a_wide->frames[0].y, 0xAA, (size_t)76u * TH);
    memset(b_wide->frames[0].y, 0x55, (size_t)72u * TH);
    fill_rect(a_wide, 0u, 56u, 40u, 8u, 8u, PRIMARY_BG);
    set_pixel(a_wide, 0u, 56u, 40u, 20u);
    set_pixel(a_wide, 0u, 63u, 47u, 200u);
    paint_guard_pattern(a_wide, 0u, &m.rois[1], true, 180u, 230u);
    copy_valid_y(b_wide, a_wide, 0u);
    fill_rect(b_wide, 0u, 56u, 40u, 8u, 8u, PRIMARY_BG);
    st = run_scene(&m, a_wide, b_wide, &wide, &err);
    CHECK(st == ISP_EVAL_OK);
    CHECK(wide.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(wide.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(metric_of(&wide, "bright_point_residual")->valid);
    CHECK(fabs(metric_of(&wide, "bright_point_residual")->a_value - 100.0) < 1.0e-9);
    CHECK(fabs(metric_of(&wide, "bright_point_residual")->b_value) < 1.0e-9);
    CHECK(fabs(metric_of(&wide, "dark_point_residual")->a_value - 80.0) < 1.0e-9);
    CHECK(fabs(metric_of(&wide, "dark_point_residual")->b_value) < 1.0e-9);
    mem_free(a_wide);
    mem_free(b_wide);
    return 0;
}

int main(void)
{
    int failed = 0;

    failed |= test_improved_clean();
    failed |= test_no_change_identical();
    failed |= test_regression_worse();
    failed |= test_overrepair_full_blur_cost();
    failed |= test_overrepair_bright_point_kill_cost();
    failed |= test_darkening_anti_misjudgment();
    failed |= test_no_defect_trigger();
    failed |= test_anomaly_threshold_boundaries();
    failed |= test_cluster_boundary();
    failed |= test_absent_subclass_and_multi_roi();
    failed |= test_missing_and_invalid_guard();
    failed |= test_metadata_incomplete();
    failed |= test_start_frame_offset();
    failed |= test_dual_stride_and_boundary();

    if (failed) {
        printf("dpc test: FAILED (%d checks before failure)\n", g_checks);
        return 1;
    }
    printf("dpc test: %d checks passed\n", g_checks);
    return 0;
}
