/*
 * W6 CCM evaluator tests.
 *
 * Uses in-memory RGB24/NV12 frame sources and synthetic, self-generated
 * chart patches only (no downloaded or restricted data). Covers:
 * improvement, reversal, unchanged self-comparison, neutral gray
 * degradation, clipping, sub-threshold change, missing neutral patches,
 * grid boundaries/insets/ROI offset, NV12 limited/full conversion paths,
 * warmup handling and invalid/missing reference/ROI/input failures.
 */
#include "isp_eval/isp_eval.h"
#include "ccm_color.h"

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

#define FIX_W 32u
#define FIX_H 24u
#define FIX_COLS 4u
#define FIX_ROWS 3u
#define FIX_INSET 1u
#define FIX_PATCHES 12u
#define MAX_FRAMES 4u

static double abs_d(double v)
{
    return v < 0.0 ? -v : v;
}

static int near_d(double actual, double expected, double tol)
{
    return abs_d(actual - expected) <= tol;
}

static int starts_with(const char *text, const char *prefix)
{
    size_t n = strlen(prefix);
    return strncmp(text, prefix, n) == 0;
}

static int contains_text(const char *text, const char *needle)
{
    return strstr(text, needle) != NULL;
}

/* ---------------------------------------------------------------------- */
/* In-memory source                                                       */
/* ---------------------------------------------------------------------- */

typedef struct mem_source {
    isp_eval_source source;
    isp_eval_source_ops ops;
    isp_eval_source_info info;
    isp_eval_frame_view views[MAX_FRAMES];
    uint32_t next_index;
} mem_source;

static isp_eval_status mem_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const mem_source *ms = (const mem_source *)source->impl;

    (void)err;
    *out_info = ms->info;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;

    (void)err;
    ms->next_index = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;

    (void)err;
    if (ms->next_index >= ms->info.frame_count) {
        return ISP_EVAL_EOF;
    }
    *out_frame = ms->views[ms->next_index];
    ++ms->next_index;
    return ISP_EVAL_OK;
}

static void mem_close(isp_eval_source *source)
{
    (void)source;
}

static void mem_init(mem_source *ms)
{
    memset(ms, 0, sizeof(*ms));
    ms->ops.info = mem_info;
    ms->ops.reset = mem_reset;
    ms->ops.next = mem_next;
    ms->ops.close = mem_close;
    ms->source.ops = &ms->ops;
    ms->source.impl = ms;
}

static void mem_set_rgb_frame(mem_source *ms, uint32_t index, uint32_t width, uint32_t height, const uint8_t *rgb,
                              uint32_t stride)
{
    isp_eval_frame_view *view = &ms->views[index];

    memset(view, 0, sizeof(*view));
    view->format = ISP_EVAL_PIX_RGB24;
    view->width = width;
    view->height = height;
    view->data[0] = rgb;
    view->data[1] = NULL;
    view->stride[0] = stride;
    view->stride[1] = 0;
    view->range = ISP_EVAL_RANGE_FULL;
    view->matrix = ISP_EVAL_MATRIX_RGB;
}

static void mem_set_nv12_frame(mem_source *ms, uint32_t index, uint32_t width, uint32_t height, const uint8_t *y,
                               const uint8_t *uv, uint32_t stride_y, uint32_t stride_uv, isp_eval_yuv_range range,
                               isp_eval_yuv_matrix matrix)
{
    isp_eval_frame_view *view = &ms->views[index];

    memset(view, 0, sizeof(*view));
    view->format = ISP_EVAL_PIX_NV12;
    view->width = width;
    view->height = height;
    view->data[0] = y;
    view->data[1] = uv;
    view->stride[0] = stride_y;
    view->stride[1] = stride_uv;
    view->range = range;
    view->matrix = matrix;
}

static void mem_set_info(mem_source *ms, isp_eval_pixel_format format, uint32_t width, uint32_t height,
                         uint32_t frame_count, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    memset(&ms->info, 0, sizeof(ms->info));
    ms->info.format = format;
    ms->info.width = width;
    ms->info.height = height;
    ms->info.frame_count = frame_count;
    ms->info.range = range;
    ms->info.matrix = matrix;
}

static void mem_set_info_rgb(mem_source *ms, uint32_t width, uint32_t height, uint32_t frame_count)
{
    mem_set_info(ms, ISP_EVAL_PIX_RGB24, width, height, frame_count, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB);
}

static void mem_set_info_nv12(mem_source *ms, uint32_t width, uint32_t height, uint32_t frame_count,
                              isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    mem_set_info(ms, ISP_EVAL_PIX_NV12, width, height, frame_count, range, matrix);
}

/* ---------------------------------------------------------------------- */
/* Manifest and chart helpers                                             */
/* ---------------------------------------------------------------------- */

static void manifest_setup(isp_eval_manifest *m, uint32_t cols, uint32_t rows, uint32_t inset, uint32_t roi_x,
                           uint32_t roi_y, uint32_t roi_w, uint32_t roi_h, uint32_t ref_w, uint32_t ref_h)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    strcpy(m->case_id, "ccm_test_case");
    m->module = ISP_EVAL_MODULE_CCM;
    strcpy(m->scene, "color_chart");
    strcpy(m->source_id, "self-generated/math-chart");
    strcpy(m->source_frames, "frame 0");
    strcpy(m->exposure_group, "single");
    strcpy(m->arm_a_config, "ccm=baseline");
    strcpy(m->arm_b_config, "ccm=candidate");
    m->switch_confirmed = true;
    m->start_frame = 0u;
    m->frame_count = 1u;
    m->warmup_frames = 0u;
    m->refs[ISP_EVAL_REF_COLOR_CHART].present = true;
    m->refs[ISP_EVAL_REF_COLOR_CHART].valid = true;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.format = ISP_EVAL_PIX_RGB24;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.width = ref_w;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.height = ref_h;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.frames = 1u;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.range = ISP_EVAL_RANGE_FULL;
    m->refs[ISP_EVAL_REF_COLOR_CHART].source.matrix = ISP_EVAL_MATRIX_RGB;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_cols = cols;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_rows = rows;
    m->refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = inset;
    strcpy(m->rois[0].name, "chart");
    m->rois[0].x = roi_x;
    m->rois[0].y = roi_y;
    m->rois[0].width = roi_w;
    m->rois[0].height = roi_h;
    m->rois[0].role = ISP_EVAL_ROI_PRIMARY;
    m->roi_count = 1u;
}

static void fill_chart_grid(uint8_t *buf, uint32_t buf_w, uint32_t buf_h, uint32_t stride, uint32_t roi_x,
                            uint32_t roi_y, uint32_t roi_w, uint32_t roi_h, uint32_t cols, uint32_t rows,
                            uint32_t inset, uint8_t colors[][3], uint32_t color_count)
{
    size_t i;
    size_t pixel_count = (size_t)buf_w * (size_t)buf_h;
    uint32_t row;
    uint32_t col;
    const uint8_t sentinel[3] = {255u, 0u, 255u};

    for (i = 0; i < pixel_count; ++i) {
        size_t offset = i * 3u;
        buf[offset] = sentinel[0];
        buf[offset + 1u] = sentinel[1];
        buf[offset + 2u] = sentinel[2];
    }
    for (row = 0; row < rows; ++row) {
        uint32_t y0 = (uint32_t)(((uint64_t)row * (uint64_t)roi_h) / (uint64_t)rows);
        uint32_t y1 = (uint32_t)((((uint64_t)row + 1u) * (uint64_t)roi_h) / (uint64_t)rows);
        uint32_t sy0 = y0 + inset;
        uint32_t sy1 = y1 - inset;
        for (col = 0; col < cols; ++col) {
            uint32_t x0 = (uint32_t)(((uint64_t)col * (uint64_t)roi_w) / (uint64_t)cols);
            uint32_t x1 = (uint32_t)((((uint64_t)col + 1u) * (uint64_t)roi_w) / (uint64_t)cols);
            uint32_t sx0 = x0 + inset;
            uint32_t sx1 = x1 - inset;
            uint32_t patch = row * cols + col;
            uint32_t px;
            uint32_t py;
            uint32_t c;

            if (patch >= color_count) {
                patch = color_count - 1u;
            }
            for (py = sy0; py < sy1; ++py) {
                for (px = sx0; px < sx1; ++px) {
                    size_t offset = ((size_t)(roi_y + py) * (size_t)stride) + (size_t)(roi_x + px) * 3u;
                    for (c = 0; c < 3u; ++c) {
                        buf[offset + c] = colors[patch][c];
                    }
                }
            }
        }
    }
}

typedef struct fixture {
    uint8_t ref_buf[FIX_W * FIX_H * 3u];
    uint8_t a_buf[FIX_W * FIX_H * 3u];
    uint8_t b_buf[FIX_W * FIX_H * 3u];
    mem_source ref_src;
    mem_source a_src;
    mem_source b_src;
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
} fixture;

static fixture g_fx;

static uint8_t REF_COLORS[FIX_PATCHES][3] = {
    {32u, 32u, 32u},   {96u, 96u, 96u},   {160u, 160u, 160u}, {224u, 224u, 224u},
    {200u, 40u, 40u},  {40u, 180u, 60u},  {40u, 80u, 200u},   {210u, 190u, 50u},
    {30u, 160u, 180u}, {190u, 70u, 170u}, {120u, 90u, 50u},   {60u, 140u, 120u}};

static uint8_t NONNEUTRAL_COLORS[FIX_PATCHES][3] = {
    {200u, 40u, 40u},  {40u, 180u, 60u},  {40u, 80u, 200u},   {210u, 190u, 50u},
    {30u, 160u, 180u}, {190u, 70u, 170u}, {120u, 90u, 50u},   {60u, 140u, 120u},
    {150u, 60u, 90u},  {80u, 130u, 170u}, {170u, 120u, 40u},  {90u, 150u, 80u}};

static void fixture_init(fixture *fx, uint8_t ref_colors[][3], uint8_t a_colors[][3], uint8_t b_colors[][3])
{
    memset(fx, 0, sizeof(*fx));
    fill_chart_grid(fx->ref_buf, FIX_W, FIX_H, FIX_W * 3u, 0u, 0u, FIX_W, FIX_H, FIX_COLS, FIX_ROWS, FIX_INSET,
                    ref_colors, FIX_PATCHES);
    fill_chart_grid(fx->a_buf, FIX_W, FIX_H, FIX_W * 3u, 0u, 0u, FIX_W, FIX_H, FIX_COLS, FIX_ROWS, FIX_INSET,
                    a_colors, FIX_PATCHES);
    fill_chart_grid(fx->b_buf, FIX_W, FIX_H, FIX_W * 3u, 0u, 0u, FIX_W, FIX_H, FIX_COLS, FIX_ROWS, FIX_INSET,
                    b_colors, FIX_PATCHES);

    mem_init(&fx->ref_src);
    mem_set_rgb_frame(&fx->ref_src, 0u, FIX_W, FIX_H, fx->ref_buf, FIX_W * 3u);
    mem_set_info_rgb(&fx->ref_src, FIX_W, FIX_H, 1u);

    mem_init(&fx->a_src);
    mem_set_rgb_frame(&fx->a_src, 0u, FIX_W, FIX_H, fx->a_buf, FIX_W * 3u);
    mem_set_info_rgb(&fx->a_src, FIX_W, FIX_H, 1u);

    mem_init(&fx->b_src);
    mem_set_rgb_frame(&fx->b_src, 0u, FIX_W, FIX_H, fx->b_buf, FIX_W * 3u);
    mem_set_info_rgb(&fx->b_src, FIX_W, FIX_H, 1u);

    manifest_setup(&fx->manifest, FIX_COLS, FIX_ROWS, FIX_INSET, 0u, 0u, FIX_W, FIX_H, FIX_W, FIX_H);
    fx->input.manifest = &fx->manifest;
    fx->input.arm_a = &fx->a_src.source;
    fx->input.arm_b = &fx->b_src.source;
    fx->input.refs[ISP_EVAL_REF_COLOR_CHART] = &fx->ref_src.source;
}

static void fixture_run(fixture *fx, isp_eval_module_result *result)
{
    isp_eval_error err;

    isp_eval_error_clear(&err);
    result->module = ISP_EVAL_MODULE_UNKNOWN;
    CHECK(isp_eval_eval_ccm(&fx->input, result, &err) == ISP_EVAL_OK);
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *result, const char *id)
{
    size_t i;

    for (i = 0; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static void check_metric_values(const isp_eval_module_result *result, const char *id, double exp_a, double exp_b)
{
    const isp_eval_metric_result *metric = find_metric(result, id);

    CHECK(metric != NULL);
    if (metric != NULL) {
        CHECK(metric->valid);
        ++g_checks;
        if (!near_d(metric->a_value, exp_a, 1e-6)) {
            ++g_failures;
            fprintf(stderr, "FAIL metric %s a=%.9g expected=%.9g\n", id, metric->a_value, exp_a);
        }
        ++g_checks;
        if (!near_d(metric->b_value, exp_b, 1e-6)) {
            ++g_failures;
            fprintf(stderr, "FAIL metric %s b=%.9g expected=%.9g\n", id, metric->b_value, exp_b);
        }
    }
}

static void compute_expected(uint8_t ref_c[][3], uint8_t arm_c[][3], uint32_t count, double *median_out,
                             double *max_out, double *range_out, double *neutral_max_out, int *neutral_count_out)
{
    double values[16];
    uint32_t i;
    int neutral_count = 0;
    double neutral_max = 0.0;

    for (i = 0; i < count; ++i) {
        ccm_lab ref_lab;
        ccm_lab arm_lab;

        isp_eval_ccm_srgb8_to_lab((double)ref_c[i][0], (double)ref_c[i][1], (double)ref_c[i][2], &ref_lab);
        isp_eval_ccm_srgb8_to_lab((double)arm_c[i][0], (double)arm_c[i][1], (double)arm_c[i][2], &arm_lab);
        values[i] = isp_eval_ccm_delta_e00(&ref_lab, &arm_lab);
        if (isp_eval_ccm_lab_chroma(&ref_lab) <= 8.0) {
            if (neutral_count == 0 || values[i] > neutral_max) {
                neutral_max = values[i];
            }
            ++neutral_count;
        }
    }
    for (i = 1; i < count; ++i) {
        double v = values[i];
        uint32_t j = i;
        while (j > 0u && values[j - 1u] > v) {
            values[j] = values[j - 1u];
            --j;
        }
        values[j] = v;
    }
    if ((count % 2u) == 1u) {
        *median_out = values[count / 2u];
    } else {
        *median_out = 0.5 * (values[count / 2u - 1u] + values[count / 2u]);
    }
    *max_out = values[count - 1u];
    *range_out = values[count - 1u] - values[0];
    *neutral_max_out = neutral_max;
    *neutral_count_out = neutral_count;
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

static void make_shift_colors(uint8_t base[][3], uint8_t out[][3], int dr, int dg, int db)
{
    uint32_t i;

    for (i = 0; i < FIX_PATCHES; ++i) {
        out[i][0] = clamp_u8((int)base[i][0] + dr);
        out[i][1] = clamp_u8((int)base[i][1] + dg);
        out[i][2] = clamp_u8((int)base[i][2] + db);
    }
}

static void make_identity_colors(uint8_t base[][3], uint8_t out[][3])
{
    memcpy(out, base, sizeof(uint8_t) * FIX_PATCHES * 3u);
}

static void check_unverified(const isp_eval_module_result *result, const char *reason, int prefix_match)
{
    size_t i;

    CHECK(result->module == ISP_EVAL_MODULE_CCM);
    CHECK(result->verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(result->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(result->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result->verdict_reason[0] != '\0');
    if (reason != NULL) {
        if (prefix_match) {
            CHECK(starts_with(result->verdict_reason, reason));
        } else {
            CHECK(strcmp(result->verdict_reason, reason) == 0);
        }
    }
    CHECK(result->metric_count == 5u);
    for (i = 0; i < result->metric_count; ++i) {
        CHECK(!result->metrics[i].valid);
        CHECK(result->metrics[i].invalid_reason[0] != '\0');
    }
}

/* ---------------------------------------------------------------------- */
/* Scenario tests                                                         */
/* ---------------------------------------------------------------------- */

static void test_improvement_and_metrics(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    const isp_eval_metric_result *median_metric;
    const isp_eval_metric_result *neutral_metric;
    const isp_eval_metric_result *clip_metric;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(REF_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(REF_COLORS, b_colors);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(result.module == ISP_EVAL_MODULE_CCM);
    CHECK(result.metric_count == 5u);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(result.verdict_reason, "target_improved") == 0);
    CHECK(contains_text(result.side_effect_note, "clean"));
    CHECK(contains_text(result.side_effect_note, "neutral"));
    CHECK(contains_text(result.side_effect_note, "clip"));
    CHECK(contains_text(result.side_effect_note, "range"));
    CHECK(a_med > 1.0);
    CHECK(near_d(b_med, 0.0, 1e-12));

    median_metric = find_metric(&result, "ccm_de00_median");
    CHECK(median_metric != NULL);
    if (median_metric != NULL) {
        CHECK(median_metric->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(median_metric->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(median_metric->unit, "dE00") == 0);
        CHECK(median_metric->valid);
        CHECK(near_d(median_metric->a_value, a_med, 1e-6));
        CHECK(near_d(median_metric->b_value, b_med, 1e-6));
    }
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);

    neutral_metric = find_metric(&result, "ccm_neutral_de00_max");
    CHECK(neutral_metric != NULL);
    if (neutral_metric != NULL) {
        CHECK(neutral_metric->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(neutral_metric->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(neutral_metric->unit, "dE00") == 0);
        CHECK(neutral_metric->valid);
    }
    {
        const isp_eval_metric_result *max_metric = find_metric(&result, "ccm_de00_max");
        const isp_eval_metric_result *range_metric = find_metric(&result, "ccm_de00_range");
        CHECK(max_metric != NULL);
        CHECK(range_metric != NULL);
        if (max_metric != NULL) {
            CHECK(max_metric->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
            CHECK(max_metric->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
            CHECK(strcmp(max_metric->unit, "dE00") == 0);
        }
        if (range_metric != NULL) {
            CHECK(range_metric->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
            CHECK(range_metric->direction == ISP_EVAL_DIR_NONE);
            CHECK(strcmp(range_metric->unit, "dE00") == 0);
        }
    }
    clip_metric = find_metric(&result, "ccm_clip_fraction");
    CHECK(clip_metric != NULL);
    if (clip_metric != NULL) {
        CHECK(clip_metric->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(clip_metric->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(clip_metric->unit, "fraction") == 0);
        CHECK(clip_metric->valid);
        CHECK(near_d(isp_eval_metric_delta(clip_metric), 0.0, 1e-12));
    }
}

static void test_worst_patch_outlier_cost(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(REF_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(REF_COLORS, b_colors);
    b_colors[5][0] = (uint8_t)(255u - REF_COLORS[5][0]);
    b_colors[5][1] = (uint8_t)(255u - REF_COLORS[5][1]);
    b_colors[5][2] = (uint8_t)(255u - REF_COLORS[5][2]);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(near_d(b_med, 0.0, 1e-12));
    CHECK(b_max >= a_max + 1.0);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(result.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(contains_text(result.side_effect_note, "worst_patch"));
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_reversal(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_identity_colors(REF_COLORS, a_colors);
    make_shift_colors(REF_COLORS, b_colors, 24, -18, 30);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(result.verdict_reason, "target_outcome_worse") == 0);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_unchanged_self_comparison(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    size_t i;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(REF_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(a_colors, b_colors);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);

    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(result.verdict_reason, "target_no_significant_change") == 0);
    CHECK(result.metric_count == 5u);
    for (i = 0; i < result.metric_count; ++i) {
        CHECK(result.metrics[i].valid);
        CHECK(near_d(result.metrics[i].a_value, result.metrics[i].b_value, 1e-12));
        CHECK(near_d(isp_eval_metric_delta(&result.metrics[i]), 0.0, 1e-12));
    }
    check_metric_values(&result, "ccm_de00_median", a_med, a_med);

    /* A == B == reference must also report no significant change. */
    make_identity_colors(REF_COLORS, b_colors);
    fixture_init(fx, REF_COLORS, REF_COLORS, b_colors);
    fixture_run(fx, &result);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(result.verdict_reason, "target_no_significant_change") == 0);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_values(&result, "ccm_de00_median", 0.0, 0.0);
    check_metric_values(&result, "ccm_de00_max", 0.0, 0.0);
    check_metric_values(&result, "ccm_de00_range", 0.0, 0.0);
    check_metric_values(&result, "ccm_neutral_de00_max", 0.0, 0.0);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
    (void)b_med;
    (void)b_max;
    (void)b_range;
    (void)b_neutral;
}

static void test_neutral_degradation_improved_with_cost(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;
    uint32_t i;

    for (i = 0; i < FIX_PATCHES; ++i) {
        if (i < 4u) {
            a_colors[i][0] = clamp_u8((int)REF_COLORS[i][0] + 2);
            a_colors[i][1] = clamp_u8((int)REF_COLORS[i][1] - 2);
            a_colors[i][2] = REF_COLORS[i][2];
            b_colors[i][0] = clamp_u8((int)REF_COLORS[i][0] + 8);
            b_colors[i][1] = clamp_u8((int)REF_COLORS[i][1] - 5);
            b_colors[i][2] = clamp_u8((int)REF_COLORS[i][2] - 7);
        } else {
            a_colors[i][0] = REF_COLORS[i][2];
            a_colors[i][1] = REF_COLORS[i][1];
            a_colors[i][2] = REF_COLORS[i][0];
            b_colors[i][0] = REF_COLORS[i][0];
            b_colors[i][1] = REF_COLORS[i][1];
            b_colors[i][2] = REF_COLORS[i][2];
        }
    }
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(a_med > b_med);
    CHECK(b_neutral > a_neutral + 1.0);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(result.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(contains_text(result.side_effect_note, "COST"));
    CHECK(contains_text(result.side_effect_note, "neutral_gray"));
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_neutral_degradation_without_target_improvement(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;
    uint32_t i;

    for (i = 0; i < FIX_PATCHES; ++i) {
        if (i < 4u) {
            a_colors[i][0] = REF_COLORS[i][0];
            a_colors[i][1] = REF_COLORS[i][1];
            a_colors[i][2] = REF_COLORS[i][2];
            b_colors[i][0] = clamp_u8((int)REF_COLORS[i][0] + 8);
            b_colors[i][1] = clamp_u8((int)REF_COLORS[i][1] - 5);
            b_colors[i][2] = clamp_u8((int)REF_COLORS[i][2] - 7);
        } else {
            uint8_t inv_r = (uint8_t)(255u - REF_COLORS[i][0]);
            uint8_t inv_g = (uint8_t)(255u - REF_COLORS[i][1]);
            uint8_t inv_b = (uint8_t)(255u - REF_COLORS[i][2]);
            a_colors[i][0] = inv_r;
            a_colors[i][1] = inv_g;
            a_colors[i][2] = inv_b;
            b_colors[i][0] = inv_r;
            b_colors[i][1] = inv_g;
            b_colors[i][2] = inv_b;
        }
    }
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(near_d(a_med, b_med, 1e-12));
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(strcmp(result.verdict_reason, "side_effect_cost_without_target_improvement") == 0);
    CHECK(contains_text(result.side_effect_note, "neutral_gray"));
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_clipping_cost(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(REF_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(REF_COLORS, b_colors);
    b_colors[4][0] = 255u;
    b_colors[4][1] = 0u;
    b_colors[4][2] = 0u;
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(strcmp(result.verdict_reason, "target_improved_with_side_effect_cost") == 0);
    CHECK(contains_text(result.side_effect_note, "clipping"));
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    /* One 8x8 cell with inset 1 contributes 6*6=36 clipped pixels out of
     * 12 patches * 36 = 432 sampled pixels. */
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 36.0 / 432.0);
}

static void test_subthreshold_change(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_identity_colors(REF_COLORS, a_colors);
    make_shift_colors(REF_COLORS, b_colors, 1, 0, 0);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);

    CHECK(b_med < 0.5);
    CHECK(b_max < 1.0);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(strcmp(result.verdict_reason, "target_no_significant_change") == 0);
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_no_neutral_patch(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    const isp_eval_metric_result *neutral_metric;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(NONNEUTRAL_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(NONNEUTRAL_COLORS, b_colors);
    fixture_init(fx, NONNEUTRAL_COLORS, a_colors, b_colors);
    fixture_run(fx, &result);
    compute_expected(NONNEUTRAL_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral,
                     &neutral_count);
    compute_expected(NONNEUTRAL_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);
    CHECK(neutral_count == 0);

    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(result.verdict_reason, "target_improved") == 0);
    CHECK(contains_text(result.side_effect_note, "no_neutral_patch"));
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
    neutral_metric = find_metric(&result, "ccm_neutral_de00_max");
    CHECK(neutral_metric != NULL);
    if (neutral_metric != NULL) {
        CHECK(!neutral_metric->valid);
        CHECK(strcmp(neutral_metric->invalid_reason, "no_neutral_patch") == 0);
    }
}

static void test_grid_boundaries_and_inset(void)
{
    /* Different reference/ROI sizes, ROI offset, non-divisible boundaries
     * and insets; excluded border pixels use a clipped sentinel colour. */
    static uint8_t ref_buf[14u * 11u * 3u];
    static uint8_t a_buf[30u * 24u * 3u];
    static uint8_t b_buf[30u * 24u * 3u];
    mem_source ref_src;
    mem_source a_src;
    mem_source b_src;
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    isp_eval_module_result result;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_identity_colors(REF_COLORS, a_colors);
    make_identity_colors(REF_COLORS, b_colors);
    fill_chart_grid(ref_buf, 14u, 11u, 14u * 3u, 0u, 0u, 14u, 11u, 4u, 3u, 1u, REF_COLORS, FIX_PATCHES);
    fill_chart_grid(a_buf, 30u, 24u, 30u * 3u, 5u, 4u, 20u, 16u, 4u, 3u, 1u, a_colors, FIX_PATCHES);
    fill_chart_grid(b_buf, 30u, 24u, 30u * 3u, 5u, 4u, 20u, 16u, 4u, 3u, 1u, b_colors, FIX_PATCHES);

    mem_init(&ref_src);
    mem_set_rgb_frame(&ref_src, 0u, 14u, 11u, ref_buf, 14u * 3u);
    mem_set_info_rgb(&ref_src, 14u, 11u, 1u);
    mem_init(&a_src);
    mem_set_rgb_frame(&a_src, 0u, 30u, 24u, a_buf, 30u * 3u);
    mem_set_info_rgb(&a_src, 30u, 24u, 1u);
    mem_init(&b_src);
    mem_set_rgb_frame(&b_src, 0u, 30u, 24u, b_buf, 30u * 3u);
    mem_set_info_rgb(&b_src, 30u, 24u, 1u);

    manifest_setup(&manifest, 4u, 3u, 1u, 5u, 4u, 20u, 16u, 14u, 11u);
    memset(&input, 0, sizeof(input));
    input.manifest = &manifest;
    input.arm_a = &a_src.source;
    input.arm_b = &b_src.source;
    input.refs[ISP_EVAL_REF_COLOR_CHART] = &ref_src.source;

    CHECK(isp_eval_eval_ccm(&input, &result, NULL) == ISP_EVAL_OK);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(neutral_count == 4);
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_de00_max", a_max, b_max);
    check_metric_values(&result, "ccm_de00_range", a_range, b_range);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

static void test_grid_boundary_floor_rule(void)
{
    /* Frozen boundary rule for non-divisible width: W=5, cols=3 gives
     * x0/x1 = 0/1, 1/3, 3/5 (cells 1,2,2 pixels). Reference W=3 has one
     * pixel per patch. Arm B mixes pixels inside cells to verify averaging. */
    static const uint8_t ref_rgb[3u * 3u] = {204u, 204u, 204u, 128u, 128u, 128u, 52u, 52u, 52u};
    static const uint8_t a_rgb[5u * 3u] = {204u, 204u, 204u, 128u, 128u, 128u, 128u, 128u, 128u,
                                           52u,  52u,  52u,  52u,  52u,  52u};
    static const uint8_t b_rgb[5u * 3u] = {204u, 204u, 204u, 204u, 204u, 204u, 128u, 128u, 128u,
                                           52u,  52u,  52u,  128u, 128u, 128u};
    mem_source ref_src;
    mem_source a_src;
    mem_source b_src;
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    isp_eval_module_result result;
    ccm_lab ref1;
    ccm_lab ref2;
    ccm_lab mean1;
    ccm_lab mean2;
    double de1;
    double de2;
    double expected_max;
    double expected_min;
    double expected_median;
    double expected_range;
    const isp_eval_metric_result *median_metric;
    const isp_eval_metric_result *max_metric;
    const isp_eval_metric_result *range_metric;

    mem_init(&ref_src);
    mem_set_rgb_frame(&ref_src, 0u, 3u, 1u, ref_rgb, 3u * 3u);
    mem_set_info_rgb(&ref_src, 3u, 1u, 1u);
    mem_init(&a_src);
    mem_set_rgb_frame(&a_src, 0u, 5u, 1u, a_rgb, 5u * 3u);
    mem_set_info_rgb(&a_src, 5u, 1u, 1u);
    mem_init(&b_src);
    mem_set_rgb_frame(&b_src, 0u, 5u, 1u, b_rgb, 5u * 3u);
    mem_set_info_rgb(&b_src, 5u, 1u, 1u);

    manifest_setup(&manifest, 3u, 1u, 0u, 0u, 0u, 5u, 1u, 3u, 1u);
    memset(&input, 0, sizeof(input));
    input.manifest = &manifest;
    input.arm_a = &a_src.source;
    input.arm_b = &b_src.source;
    input.refs[ISP_EVAL_REF_COLOR_CHART] = &ref_src.source;
    CHECK(isp_eval_eval_ccm(&input, &result, NULL) == ISP_EVAL_OK);

    /* Arm A matches reference: all patch errors are 0; no clipped pixels. */
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);

    /* Arm B cell 1 mean = (204+128)/2 = 166, cell 2 mean = (52+128)/2 = 90. */
    isp_eval_ccm_srgb8_to_lab(128.0, 128.0, 128.0, &ref1);
    isp_eval_ccm_srgb8_to_lab(52.0, 52.0, 52.0, &ref2);
    isp_eval_ccm_srgb8_to_lab(166.0, 166.0, 166.0, &mean1);
    isp_eval_ccm_srgb8_to_lab(90.0, 90.0, 90.0, &mean2);
    de1 = isp_eval_ccm_delta_e00(&ref1, &mean1);
    de2 = isp_eval_ccm_delta_e00(&ref2, &mean2);
    expected_max = de1 > de2 ? de1 : de2;
    expected_min = de1 < de2 ? de1 : de2;
    expected_median = expected_min;
    expected_range = expected_max;

    median_metric = find_metric(&result, "ccm_de00_median");
    max_metric = find_metric(&result, "ccm_de00_max");
    range_metric = find_metric(&result, "ccm_de00_range");
    CHECK(median_metric != NULL);
    CHECK(max_metric != NULL);
    CHECK(range_metric != NULL);
    if (median_metric != NULL && max_metric != NULL && range_metric != NULL) {
        CHECK(near_d(median_metric->a_value, 0.0, 1e-12));
        CHECK(near_d(max_metric->a_value, 0.0, 1e-12));
        CHECK(near_d(range_metric->a_value, 0.0, 1e-12));
        CHECK(near_d(median_metric->b_value, expected_median, 1e-6));
        CHECK(near_d(max_metric->b_value, expected_max, 1e-6));
        CHECK(near_d(range_metric->b_value, expected_range, 1e-6));
    }
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
}

static void test_warmup_skipped(void)
{
    static fixture *fx = &g_fx;
    static uint8_t garbage[FIX_W * FIX_H * 3u];
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    double a_med;
    double b_med;
    double a_max;
    double b_max;
    double a_range;
    double b_range;
    double a_neutral;
    double b_neutral;
    int neutral_count;

    make_shift_colors(REF_COLORS, a_colors, 24, -18, 30);
    make_identity_colors(REF_COLORS, b_colors);
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    memset(garbage, 255, sizeof(garbage));

    fx->a_src.views[1] = fx->a_src.views[0];
    mem_set_rgb_frame(&fx->a_src, 0u, FIX_W, FIX_H, garbage, FIX_W * 3u);
    fx->b_src.views[1] = fx->b_src.views[0];
    mem_set_rgb_frame(&fx->b_src, 0u, FIX_W, FIX_H, garbage, FIX_W * 3u);
    mem_set_info_rgb(&fx->a_src, FIX_W, FIX_H, 2u);
    mem_set_info_rgb(&fx->b_src, FIX_W, FIX_H, 2u);
    fx->manifest.start_frame = 1u;
    fx->manifest.warmup_frames = 1u;
    fx->manifest.frame_count = 1u;

    fixture_run(fx, &result);
    compute_expected(REF_COLORS, a_colors, FIX_PATCHES, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
    compute_expected(REF_COLORS, b_colors, FIX_PATCHES, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(strcmp(result.verdict_reason, "target_improved") == 0);
    check_metric_values(&result, "ccm_de00_median", a_med, b_med);
    check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
    check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
}

typedef struct nv12_case {
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    uint8_t ref_rgb;
    uint8_t y_a;
    uint8_t y_b;
    uint8_t rgb_a_expected;
    uint8_t rgb_b_expected;
} nv12_case;

static void test_nv12_inputs(void)
{
    static const nv12_case cases[] = {
        {ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT601, 130u, 140u, 128u, 144u, 130u},
        {ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709, 128u, 140u, 128u, 140u, 128u}};
    size_t case_idx;

    for (case_idx = 0; case_idx < sizeof(cases) / sizeof(cases[0]); ++case_idx) {
        const nv12_case *nc = &cases[case_idx];
        uint8_t ref_rgb[2u * 2u * 3u];
        uint8_t y_a[4u];
        uint8_t y_b[4u];
        uint8_t uv[2u];
        mem_source ref_src;
        mem_source a_src;
        mem_source b_src;
        isp_eval_manifest manifest;
        isp_eval_eval_input input;
        isp_eval_module_result result;
        uint8_t ref_patch[1][3];
        uint8_t a_patch[1][3];
        uint8_t b_patch[1][3];
        double a_med;
        double b_med;
        double a_max;
        double b_max;
        double a_range;
        double b_range;
        double a_neutral;
        double b_neutral;
        int neutral_count;
        size_t i;

        for (i = 0; i < 12u; ++i) {
            ref_rgb[i] = nc->ref_rgb;
        }
        for (i = 0; i < 4u; ++i) {
            y_a[i] = nc->y_a;
            y_b[i] = nc->y_b;
        }
        uv[0] = 128u;
        uv[1] = 128u;
        ref_patch[0][0] = nc->ref_rgb;
        ref_patch[0][1] = nc->ref_rgb;
        ref_patch[0][2] = nc->ref_rgb;
        a_patch[0][0] = nc->rgb_a_expected;
        a_patch[0][1] = nc->rgb_a_expected;
        a_patch[0][2] = nc->rgb_a_expected;
        b_patch[0][0] = nc->rgb_b_expected;
        b_patch[0][1] = nc->rgb_b_expected;
        b_patch[0][2] = nc->rgb_b_expected;

        mem_init(&ref_src);
        mem_set_rgb_frame(&ref_src, 0u, 2u, 2u, ref_rgb, 6u);
        mem_set_info_rgb(&ref_src, 2u, 2u, 1u);
        mem_init(&a_src);
        mem_set_nv12_frame(&a_src, 0u, 2u, 2u, y_a, uv, 2u, 2u, nc->range, nc->matrix);
        mem_set_info_nv12(&a_src, 2u, 2u, 1u, nc->range, nc->matrix);
        mem_init(&b_src);
        mem_set_nv12_frame(&b_src, 0u, 2u, 2u, y_b, uv, 2u, 2u, nc->range, nc->matrix);
        mem_set_info_nv12(&b_src, 2u, 2u, 1u, nc->range, nc->matrix);

        manifest_setup(&manifest, 1u, 1u, 0u, 0u, 0u, 2u, 2u, 2u, 2u);
        memset(&input, 0, sizeof(input));
        input.manifest = &manifest;
        input.arm_a = &a_src.source;
        input.arm_b = &b_src.source;
        input.refs[ISP_EVAL_REF_COLOR_CHART] = &ref_src.source;
        CHECK(isp_eval_eval_ccm(&input, &result, NULL) == ISP_EVAL_OK);

        compute_expected(ref_patch, a_patch, 1u, &a_med, &a_max, &a_range, &a_neutral, &neutral_count);
        compute_expected(ref_patch, b_patch, 1u, &b_med, &b_max, &b_range, &b_neutral, &neutral_count);
        CHECK(near_d(b_med, 0.0, 1e-12));
        CHECK(a_med > 0.5);
        CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
        check_metric_values(&result, "ccm_de00_median", a_med, b_med);
        check_metric_values(&result, "ccm_de00_max", a_max, b_max);
        check_metric_values(&result, "ccm_de00_range", 0.0, 0.0);
        check_metric_values(&result, "ccm_neutral_de00_max", a_neutral, b_neutral);
        check_metric_values(&result, "ccm_clip_fraction", 0.0, 0.0);
    }
}

static void test_invalid_and_missing_inputs(void)
{
    fixture *fx = &g_fx;
    uint8_t a_colors[FIX_PATCHES][3];
    uint8_t b_colors[FIX_PATCHES][3];
    isp_eval_module_result result;
    isp_eval_error err;

    make_identity_colors(REF_COLORS, a_colors);
    make_identity_colors(REF_COLORS, b_colors);

    /* Missing ref section. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.refs[ISP_EVAL_REF_COLOR_CHART].present = false;
    fx->manifest.refs[ISP_EVAL_REF_COLOR_CHART].valid = false;
    fx->input.refs[ISP_EVAL_REF_COLOR_CHART] = NULL;
    fixture_run(fx, &result);
    check_unverified(&result, "missing_reference:color_chart", 0);

    /* Explicitly invalid reference. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.refs[ISP_EVAL_REF_COLOR_CHART].valid = false;
    strcpy(fx->manifest.refs[ISP_EVAL_REF_COLOR_CHART].invalid_reason, "no chart captured for this run");
    fx->input.refs[ISP_EVAL_REF_COLOR_CHART] = NULL;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_reference:color_chart:no chart captured for this run", 0);

    /* Declared valid but reference source not opened. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->input.refs[ISP_EVAL_REF_COLOR_CHART] = NULL;
    fixture_run(fx, &result);
    check_unverified(&result, "reference_not_opened:color_chart", 0);

    /* Reference opened but not a PPM/RGB24 single frame. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    mem_init(&fx->ref_src);
    mem_set_nv12_frame(&fx->ref_src, 0u, FIX_W, FIX_H, fx->ref_buf, fx->ref_buf + 768u, FIX_W, FIX_W,
                       ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT601);
    mem_set_info_nv12(&fx->ref_src, FIX_W, FIX_H, 1u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT601);
    fx->input.refs[ISP_EVAL_REF_COLOR_CHART] = &fx->ref_src.source;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_reference:color_chart:unsupported_format_expected_ppm", 0);

    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->ref_src.info.frame_count = 2u;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_reference:color_chart:not_single_frame", 0);

    /* Reference grid invalid for the reference frame itself. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->ref_src.info.width = 8u;
    fx->ref_src.info.height = 8u;
    fx->ref_src.views[0].width = 8u;
    fx->ref_src.views[0].height = 8u;
    fx->ref_src.views[0].stride[0] = 8u * 3u;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_chart_grid:color_chart", 0);

    /* Grid invalid for chart ROI (inset too large). */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.refs[ISP_EVAL_REF_COLOR_CHART].chart_inset = 4u;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_chart_grid:chart_roi", 0);

    /* Missing chart primary ROI. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    strcpy(fx->manifest.rois[0].name, "other");
    fixture_run(fx, &result);
    check_unverified(&result, "missing_roi:chart", 0);

    /* chart ROI present but role is guard, while another primary exists. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.rois[0].role = ISP_EVAL_ROI_GUARD;
    strcpy(fx->manifest.rois[1].name, "other");
    fx->manifest.rois[1].x = 0u;
    fx->manifest.rois[1].y = 0u;
    fx->manifest.rois[1].width = 8u;
    fx->manifest.rois[1].height = 8u;
    fx->manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    fx->manifest.roi_count = 2u;
    fixture_run(fx, &result);
    check_unverified(&result, "invalid_roi:chart_not_primary", 0);

    /* Switch not confirmed. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.switch_confirmed = false;
    fixture_run(fx, &result);
    check_unverified(&result, "switch_not_confirmed", 0);

    /* A/B source mismatch. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->b_src.info.width = 30u;
    fixture_run(fx, &result);
    check_unverified(&result, "ab_mismatch:", 1);

    /* Multi-frame input is unsupported by the single-frame evaluator. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->manifest.frame_count = 2u;
    fx->a_src.info.frame_count = 2u;
    fx->b_src.info.frame_count = 2u;
    fixture_run(fx, &result);
    check_unverified(&result, "unsupported_frame_count:2", 0);

    /* Missing arm source. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->input.arm_a = NULL;
    fixture_run(fx, &result);
    check_unverified(&result, "missing_source:arm_a", 0);

    /* Missing manifest pointer. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    fx->input.manifest = NULL;
    fixture_run(fx, &result);
    check_unverified(&result, "missing_manifest", 0);

    /* API misuse: null input / null output are hard INVALID_ARG errors. */
    fixture_init(fx, REF_COLORS, a_colors, b_colors);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_ccm(NULL, &result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_ccm(&fx->input, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');
}

int main(void)
{
    test_improvement_and_metrics();
    test_worst_patch_outlier_cost();
    test_reversal();
    test_unchanged_self_comparison();
    test_neutral_degradation_improved_with_cost();
    test_neutral_degradation_without_target_improvement();
    test_clipping_cost();
    test_subthreshold_change();
    test_no_neutral_patch();
    test_grid_boundaries_and_inset();
    test_grid_boundary_floor_rule();
    test_warmup_skipped();
    test_nv12_inputs();
    test_invalid_and_missing_inputs();

    if (g_failures != 0) {
        fprintf(stderr, "ccm evaluation test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("ccm evaluation test: %d checks passed\n", g_checks);
    return 0;
}
