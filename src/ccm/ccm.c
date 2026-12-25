#include "isp_eval/isp_eval.h"

#include "ccm_color.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * CCM (W6) evaluator.
 *
 * Contract references: docs/contract.md sections 3-4 and the frozen chart
 * sampling rule. Detailed definitions, empirical thresholds and limitations
 * are documented in docs/ccm.md.
 */

/* Empirical decision thresholds (documented in docs/ccm.md). */
#define CCM_MEDIAN_ABS_MIN 0.5
#define CCM_MEDIAN_REL_FRAC 0.10
#define CCM_NEUTRAL_CHROMA_MAX 8.0
#define CCM_SIDE_ABS_MIN 1.0
#define CCM_SIDE_REL_FRAC 0.10
#define CCM_CLIP_ABS_MIN 0.01
#define CCM_CLIP_REL_FRAC 0.10

#define CCM_METRIC_COUNT 5
#define CCM_METRIC_MEDIAN 0
#define CCM_METRIC_MAX 1
#define CCM_METRIC_RANGE 2
#define CCM_METRIC_NEUTRAL 3
#define CCM_METRIC_CLIP 4

typedef struct ccm_metric_spec {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} ccm_metric_spec;

static const ccm_metric_spec CCM_METRICS[CCM_METRIC_COUNT] = {
    {"ccm_de00_median", "CCM median deltaE00 (all patches)", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "dE00"},
    {"ccm_de00_max", "CCM worst-patch deltaE00 (max)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "dE00"},
    {"ccm_de00_range", "CCM deltaE00 range (max-min)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "dE00"},
    {"ccm_neutral_de00_max", "CCM neutral-patch deltaE00 (max)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "dE00"},
    {"ccm_clip_fraction", "CCM clipped-pixel fraction (sampled patches)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"}
};

typedef struct ccm_sample_stats {
    double mean[3];
    uint64_t clipped_pixels;
    uint64_t sampled_pixels;
} ccm_sample_stats;

static void text_append(char *buf, size_t cap, size_t *len, const char *text)
{
    size_t n;

    if (buf == NULL || cap == 0 || len == NULL || text == NULL || *len >= cap - 1) {
        return;
    }
    n = strlen(text);
    if (n > cap - 1 - *len) {
        n = cap - 1 - *len;
    }
    if (n > 0) {
        memcpy(buf + *len, text, n);
        *len += n;
    }
    buf[*len] = '\0';
}

static void number_append(char *buf, size_t cap, size_t *len, double value)
{
    char tmp[48];

    (void)snprintf(tmp, sizeof(tmp), "%.4g", value);
    text_append(buf, cap, len, tmp);
}

static void make_reason(char *out, size_t cap, const char *prefix, const char *detail)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (prefix == NULL) {
        prefix = "";
    }
    if (detail == NULL || detail[0] == '\0') {
        (void)snprintf(out, cap, "%s", prefix);
    } else {
        (void)snprintf(out, cap, "%s%s", prefix, detail);
    }
}

static isp_eval_status add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[CCM_METRIC_COUNT],
                                   isp_eval_error *err)
{
    size_t i;

    for (i = 0; i < CCM_METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, CCM_METRICS[i].id, CCM_METRICS[i].label,
                                                     CCM_METRICS[i].role, CCM_METRICS[i].direction,
                                                     CCM_METRICS[i].unit);
        if (slots[i] == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add CCM metric");
        }
    }
    return ISP_EVAL_OK;
}

static isp_eval_status finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    isp_eval_metric_result *slots[CCM_METRIC_COUNT];
    isp_eval_status status;
    const char *why = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    size_t i;

    isp_eval_module_result_set_unverified(out, why);
    status = add_metrics(out, slots, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    for (i = 0; i < CCM_METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], why);
    }
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "not evaluated: unverified input");
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status fail_no_memory(isp_eval_module_result *out, isp_eval_error *err)
{
    (void)finish_unverified(out, "no_memory", NULL);
    return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory while evaluating CCM");
}

static bool grid_extent_valid(uint32_t extent, uint32_t count, uint32_t inset)
{
    uint64_t min_span;
    uint64_t twice_inset;

    if (extent == 0 || count == 0) {
        return false;
    }
    /* Cell boundaries are floor(k*extent/count); the minimum cell span is
     * floor(extent/count), so every sample box is non-empty iff that span
     * exceeds 2*inset. */
    min_span = (uint64_t)extent / (uint64_t)count;
    twice_inset = 2u * (uint64_t)inset;
    return min_span > twice_inset;
}

static uint32_t grid_max_sample_width(uint32_t extent, uint32_t count, uint32_t inset)
{
    uint64_t span;
    uint64_t twice_inset;

    if (count == 0) {
        return 0;
    }
    span = (uint64_t)extent / (uint64_t)count;
    if (((uint64_t)extent % (uint64_t)count) != 0u) {
        ++span;
    }
    twice_inset = 2u * (uint64_t)inset;
    if (span <= twice_inset) {
        return 0;
    }
    return (uint32_t)(span - twice_inset);
}

static bool cell_sample_box(uint32_t extent, uint32_t count, uint32_t index, uint32_t inset, uint32_t *start_out,
                            uint32_t *size_out)
{
    uint64_t x0;
    uint64_t x1;
    uint64_t s0;
    uint64_t s1;
    uint64_t twice_inset;

    if (count == 0 || index >= count || start_out == NULL || size_out == NULL) {
        return false;
    }
    x0 = ((uint64_t)index * (uint64_t)extent) / (uint64_t)count;
    x1 = (((uint64_t)index + 1u) * (uint64_t)extent) / (uint64_t)count;
    twice_inset = 2u * (uint64_t)inset;
    if (x1 <= x0 || x1 - x0 <= twice_inset) {
        return false;
    }
    s0 = x0 + (uint64_t)inset;
    s1 = x1 - (uint64_t)inset;
    if (s1 <= s0 || s0 > 0xFFFFFFFFu || s1 > 0xFFFFFFFFu) {
        return false;
    }
    *start_out = (uint32_t)s0;
    *size_out = (uint32_t)(s1 - s0);
    return true;
}

static isp_eval_status sample_patch(const isp_eval_frame_view *frame, uint32_t frame_x, uint32_t frame_y,
                                    uint32_t grid_w, uint32_t grid_h, uint32_t cols, uint32_t rows, uint32_t inset,
                                    uint32_t col, uint32_t row, uint8_t *rowbuf, uint32_t rowbuf_max_width,
                                    ccm_sample_stats *stats, char *fail_reason, size_t fail_reason_cap)
{
    uint32_t sx = 0;
    uint32_t sy = 0;
    uint32_t sw = 0;
    uint32_t sh = 0;
    uint32_t rx;
    uint64_t total = 0;
    uint64_t clipped = 0;
    double sum_r = 0.0;
    double sum_g = 0.0;
    double sum_b = 0.0;
    isp_eval_error local_err;

    if (stats == NULL) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (!cell_sample_box(grid_w, cols, col, inset, &sx, &sw) ||
        !cell_sample_box(grid_h, rows, row, inset, &sy, &sh)) {
        make_reason(fail_reason, fail_reason_cap, "invalid_chart_grid:", "non-empty sample box required");
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    if (sw == 0 || sh == 0 || sw > rowbuf_max_width) {
        make_reason(fail_reason, fail_reason_cap, "sample_failed:", "row buffer too small");
        return ISP_EVAL_ERR_INTERNAL;
    }
    for (rx = 0; rx < sh; ++rx) {
        uint32_t abs_x = (uint32_t)((uint64_t)frame_x + (uint64_t)sx);
        uint32_t abs_y = (uint32_t)((uint64_t)frame_y + (uint64_t)sy + (uint64_t)rx);
        uint32_t i;
        isp_eval_status status;

        isp_eval_error_clear(&local_err);
        status = isp_eval_frame_to_rgb8(frame, abs_x, abs_y, sw, 1u, rowbuf, (uint32_t)(sw * 3u), &local_err);
        if (status != ISP_EVAL_OK) {
            make_reason(fail_reason, fail_reason_cap, "sample_failed:",
                        local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            return status;
        }
        for (i = 0; i < sw; ++i) {
            uint8_t r = rowbuf[(size_t)i * 3u];
            uint8_t g = rowbuf[(size_t)i * 3u + 1u];
            uint8_t b = rowbuf[(size_t)i * 3u + 2u];
            sum_r += (double)r;
            sum_g += (double)g;
            sum_b += (double)b;
            if (r == 0 || r == 255 || g == 0 || g == 255 || b == 0 || b == 255) {
                ++clipped;
            }
            ++total;
        }
    }
    if (total == 0) {
        make_reason(fail_reason, fail_reason_cap, "invalid_chart_grid:", "empty sample box");
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    stats->mean[0] = sum_r / (double)total;
    stats->mean[1] = sum_g / (double)total;
    stats->mean[2] = sum_b / (double)total;
    stats->clipped_pixels = clipped;
    stats->sampled_pixels = total;
    return ISP_EVAL_OK;
}

static int compare_double_asc(const void *lhs, const void *rhs)
{
    double a = *(const double *)lhs;
    double b = *(const double *)rhs;

    if (a < b) {
        return -1;
    }
    if (a > b) {
        return 1;
    }
    return 0;
}

static double median_of_sorted(const double *values, size_t count)
{
    if (count == 0) {
        return 0.0;
    }
    if ((count % 2u) == 1u) {
        return values[count / 2u];
    }
    return 0.5 * (values[count / 2u - 1u] + values[count / 2u]);
}

static double max_double(double a, double b)
{
    return a > b ? a : b;
}

static isp_eval_status validate_reference(const isp_eval_ref_spec *refspec, isp_eval_source *ref_source,
                                          isp_eval_frame_view *ref_frame, char *reason, size_t reason_cap)
{
    isp_eval_source_info info;
    isp_eval_error local_err;
    isp_eval_status status;
    char detail[ISP_EVAL_REASON_MAX];

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(ref_source, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "", local_err.message[0] != '\0' ? local_err.message
                                                                               : isp_eval_status_name(status));
        make_reason(reason, reason_cap, "invalid_reference:color_chart:info:", detail);
        return status;
    }
    if (info.format != ISP_EVAL_PIX_RGB24) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "unsupported_format_expected_ppm");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    if (info.frame_count != 1u) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "not_single_frame");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    if (info.width == 0 || info.height == 0 || info.range != ISP_EVAL_RANGE_FULL ||
        info.matrix != ISP_EVAL_MATRIX_RGB) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "not_rgb_full_range");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    if (!grid_extent_valid(info.width, refspec->chart_cols, refspec->chart_inset) ||
        !grid_extent_valid(info.height, refspec->chart_rows, refspec->chart_inset)) {
        make_reason(reason, reason_cap, "invalid_chart_grid:", "color_chart");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(ref_source, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "", local_err.message[0] != '\0' ? local_err.message
                                                                               : isp_eval_status_name(status));
        make_reason(reason, reason_cap, "invalid_reference:color_chart:reset:", detail);
        return status;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(ref_source, ref_frame, &local_err);
    if (status == ISP_EVAL_EOF) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "no_frame");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "", local_err.message[0] != '\0' ? local_err.message
                                                                               : isp_eval_status_name(status));
        make_reason(reason, reason_cap, "invalid_reference:color_chart:next:", detail);
        return status;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(ref_frame, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:frame:", local_err.message);
        return status;
    }
    if (ref_frame->format != ISP_EVAL_PIX_RGB24 || ref_frame->width != info.width ||
        ref_frame->height != info.height) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "frame_info_mismatch");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    return ISP_EVAL_OK;
}

static void build_side_effect_note(char *note, size_t cap, bool neutral_valid, double a_neutral, double b_neutral,
                                   double neutral_tol, double a_clip, double b_clip, double clip_tol, double a_max,
                                   double b_max, double worst_tol, double a_range, double b_range,
                                   bool neutral_cost, bool clip_cost, bool worst_cost)
{
    size_t len = 0;
    bool any_cost = neutral_cost || clip_cost || worst_cost;

    note[0] = '\0';
    if (any_cost) {
        text_append(note, cap, &len, "COST");
        text_append(note, cap, &len, "[");
        if (neutral_cost) {
            text_append(note, cap, &len, "neutral_gray");
        }
        if (clip_cost) {
            if (neutral_cost) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "clipping");
        }
        if (worst_cost) {
            if (neutral_cost || clip_cost) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "worst_patch");
        }
        text_append(note, cap, &len, "]: ");
    } else {
        text_append(note, cap, &len, "clean: ");
    }
    text_append(note, cap, &len, "neutral ");
    if (neutral_valid) {
        text_append(note, cap, &len, "A=");
        number_append(note, cap, &len, a_neutral);
        text_append(note, cap, &len, " B=");
        number_append(note, cap, &len, b_neutral);
        text_append(note, cap, &len, " tol=+");
        number_append(note, cap, &len, neutral_tol);
    } else {
        text_append(note, cap, &len, "unmeasured(no_neutral_patch)");
    }
    text_append(note, cap, &len, "; clip A=");
    number_append(note, cap, &len, a_clip);
    text_append(note, cap, &len, " B=");
    number_append(note, cap, &len, b_clip);
    text_append(note, cap, &len, " tol=+");
    number_append(note, cap, &len, clip_tol);
    text_append(note, cap, &len, "; max A=");
    number_append(note, cap, &len, a_max);
    text_append(note, cap, &len, " B=");
    number_append(note, cap, &len, b_max);
    text_append(note, cap, &len, " tol=+");
    number_append(note, cap, &len, worst_tol);
    text_append(note, cap, &len, "; range A=");
    number_append(note, cap, &len, a_range);
    text_append(note, cap, &len, " B=");
    number_append(note, cap, &len, b_range);
}

isp_eval_status isp_eval_eval_ccm(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *chart;
    const isp_eval_ref_spec *refspec;
    isp_eval_source *ref_source;
    isp_eval_frame_view ref_frame;
    isp_eval_metric_result *metrics[CCM_METRIC_COUNT];
    uint8_t *rowbuf = NULL;
    double *de_a = NULL;
    double *de_b = NULL;
    char reason[ISP_EVAL_REASON_MAX];
    char fail_reason[ISP_EVAL_REASON_MAX];
    uint32_t cols;
    uint32_t rows;
    uint32_t inset;
    uint32_t max_ref_w;
    uint32_t max_roi_w;
    uint32_t max_w;
    uint64_t patch_count;
    size_t pcount;
    size_t idx = 0;
    size_t neutral_count = 0;
    double neutral_a_max = 0.0;
    double neutral_b_max = 0.0;
    uint64_t sampled_a = 0;
    uint64_t sampled_b = 0;
    uint64_t clipped_a = 0;
    uint64_t clipped_b = 0;
    double med_a;
    double med_b;
    double max_a;
    double max_b;
    double min_a;
    double min_b;
    double range_a;
    double range_b;
    double clip_a;
    double clip_b;
    double med_tol;
    double neutral_tol;
    double worst_tol;
    double clip_tol;
    bool neutral_valid;
    bool neutral_cost = false;
    bool clip_cost = false;
    bool worst_cost = false;
    char note[ISP_EVAL_REASON_MAX];
    uint32_t row_idx;
    uint32_t col_idx;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_CCM);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(reason, sizeof(reason), "",
                    local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return finish_unverified(out, reason, err);
    }
    manifest = input->manifest;

    chart = isp_eval_manifest_find_roi(manifest, "chart");
    if (chart == NULL) {
        return finish_unverified(out, "missing_roi:chart", err);
    }
    if (chart->role != ISP_EVAL_ROI_PRIMARY) {
        return finish_unverified(out, "invalid_roi:chart_not_primary", err);
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason))) {
        return finish_unverified(out, reason[0] != '\0' ? reason : "missing_reference:color_chart", err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(reason, sizeof(reason), "unsupported_frame_count:%lu", (unsigned long)manifest->frame_count);
        return finish_unverified(out, reason, err);
    }

    refspec = &manifest->refs[ISP_EVAL_REF_COLOR_CHART];
    ref_source = input->refs[ISP_EVAL_REF_COLOR_CHART];
    cols = refspec->chart_cols;
    rows = refspec->chart_rows;
    inset = refspec->chart_inset;
    if (cols == 0 || rows == 0) {
        return finish_unverified(out, "invalid_chart_grid:zero_grid_dimension", err);
    }
    if (!grid_extent_valid(chart->width, cols, inset) || !grid_extent_valid(chart->height, rows, inset)) {
        return finish_unverified(out, "invalid_chart_grid:chart_roi", err);
    }

    memset(&ref_frame, 0, sizeof(ref_frame));
    status = validate_reference(refspec, ref_source, &ref_frame, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return finish_unverified(out, reason, err);
    }

    max_ref_w = grid_max_sample_width(ref_frame.width, cols, inset);
    max_roi_w = grid_max_sample_width(chart->width, cols, inset);
    max_w = max_ref_w > max_roi_w ? max_ref_w : max_roi_w;
    if (max_w == 0) {
        return finish_unverified(out, "invalid_chart_grid:empty_sample", err);
    }
    if ((uint64_t)max_w > (uint64_t)(0xFFFFFFFFu / 3u)) {
        return finish_unverified(out, "unsupported_sample_width", err);
    }
    rowbuf = (uint8_t *)malloc((size_t)max_w * 3u);
    if (rowbuf == NULL) {
        return fail_no_memory(out, err);
    }

    patch_count = (uint64_t)cols * (uint64_t)rows;
    if (patch_count == 0u || patch_count > (uint64_t)(SIZE_MAX / sizeof(double))) {
        free(rowbuf);
        return fail_no_memory(out, err);
    }
    pcount = (size_t)patch_count;
    de_a = (double *)malloc(pcount * sizeof(double));
    de_b = (double *)malloc(pcount * sizeof(double));
    if (de_a == NULL || de_b == NULL) {
        free(de_a);
        free(de_b);
        free(rowbuf);
        return fail_no_memory(out, err);
    }

    for (;;) {
        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
        if (status == ISP_EVAL_EOF) {
            free(de_a);
            free(de_b);
            free(rowbuf);
            return finish_unverified(out, "missing_compared_frame", err);
        }
        if (status != ISP_EVAL_OK) {
            char detail[ISP_EVAL_REASON_MAX];
            make_reason(detail, sizeof(detail), "",
                        local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            free(de_a);
            free(de_b);
            free(rowbuf);
            return finish_unverified(out, detail, err);
        }
        if (!pair.is_warmup) {
            break;
        }
    }

    for (row_idx = 0; row_idx < rows; ++row_idx) {
        for (col_idx = 0; col_idx < cols; ++col_idx) {
            ccm_sample_stats ref_stats;
            ccm_sample_stats a_stats;
            ccm_sample_stats b_stats;
            ccm_lab ref_lab;
            ccm_lab a_lab;
            ccm_lab b_lab;
            double de_ref_a;
            double de_ref_b;

            fail_reason[0] = '\0';
            status = sample_patch(&ref_frame, 0u, 0u, ref_frame.width, ref_frame.height, cols, rows, inset, col_idx,
                                  row_idx, rowbuf, max_w, &ref_stats, fail_reason, sizeof(fail_reason));
            if (status != ISP_EVAL_OK) {
                goto sample_failure;
            }
            status = sample_patch(&pair.a, chart->x, chart->y, chart->width, chart->height, cols, rows, inset,
                                  col_idx, row_idx, rowbuf, max_w, &a_stats, fail_reason, sizeof(fail_reason));
            if (status != ISP_EVAL_OK) {
                goto sample_failure;
            }
            status = sample_patch(&pair.b, chart->x, chart->y, chart->width, chart->height, cols, rows, inset,
                                  col_idx, row_idx, rowbuf, max_w, &b_stats, fail_reason, sizeof(fail_reason));
            if (status != ISP_EVAL_OK) {
                goto sample_failure;
            }
            sampled_a += a_stats.sampled_pixels;
            clipped_a += a_stats.clipped_pixels;
            sampled_b += b_stats.sampled_pixels;
            clipped_b += b_stats.clipped_pixels;

            isp_eval_ccm_srgb8_to_lab(ref_stats.mean[0], ref_stats.mean[1], ref_stats.mean[2], &ref_lab);
            isp_eval_ccm_srgb8_to_lab(a_stats.mean[0], a_stats.mean[1], a_stats.mean[2], &a_lab);
            isp_eval_ccm_srgb8_to_lab(b_stats.mean[0], b_stats.mean[1], b_stats.mean[2], &b_lab);
            de_ref_a = isp_eval_ccm_delta_e00(&ref_lab, &a_lab);
            de_ref_b = isp_eval_ccm_delta_e00(&ref_lab, &b_lab);
            de_a[idx] = de_ref_a;
            de_b[idx] = de_ref_b;
            ++idx;
            if (isp_eval_ccm_lab_chroma(&ref_lab) <= CCM_NEUTRAL_CHROMA_MAX) {
                if (neutral_count == 0 || de_ref_a > neutral_a_max) {
                    neutral_a_max = de_ref_a;
                }
                if (neutral_count == 0 || de_ref_b > neutral_b_max) {
                    neutral_b_max = de_ref_b;
                }
                ++neutral_count;
            }
        }
    }
    if (idx != pcount || sampled_a == 0u || sampled_b == 0u) {
        fail_reason[0] = '\0';
        make_reason(fail_reason, sizeof(fail_reason), "invalid_chart_grid:", "empty sample set");
        goto sample_failure;
    }
    goto sampling_done;

sample_failure:
    free(de_a);
    free(de_b);
    free(rowbuf);
    return finish_unverified(out, fail_reason[0] != '\0' ? fail_reason : "sample_failed", err);

sampling_done:
    qsort(de_a, pcount, sizeof(double), compare_double_asc);
    qsort(de_b, pcount, sizeof(double), compare_double_asc);
    med_a = median_of_sorted(de_a, pcount);
    med_b = median_of_sorted(de_b, pcount);
    min_a = de_a[0];
    min_b = de_b[0];
    max_a = de_a[pcount - 1u];
    max_b = de_b[pcount - 1u];
    range_a = max_a - min_a;
    range_b = max_b - min_b;
    clip_a = (double)clipped_a / (double)sampled_a;
    clip_b = (double)clipped_b / (double)sampled_b;
    free(de_a);
    free(de_b);
    free(rowbuf);
    de_a = NULL;
    de_b = NULL;
    rowbuf = NULL;

    status = add_metrics(out, metrics, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    isp_eval_metric_set_valid(metrics[CCM_METRIC_MEDIAN], med_a, med_b);
    isp_eval_metric_set_valid(metrics[CCM_METRIC_MAX], max_a, max_b);
    isp_eval_metric_set_valid(metrics[CCM_METRIC_RANGE], range_a, range_b);
    neutral_valid = neutral_count > 0u;
    if (neutral_valid) {
        isp_eval_metric_set_valid(metrics[CCM_METRIC_NEUTRAL], neutral_a_max, neutral_b_max);
    } else {
        isp_eval_metric_set_invalid(metrics[CCM_METRIC_NEUTRAL], "no_neutral_patch");
    }
    isp_eval_metric_set_valid(metrics[CCM_METRIC_CLIP], clip_a, clip_b);

    med_tol = max_double(CCM_MEDIAN_ABS_MIN, CCM_MEDIAN_REL_FRAC * med_a);
    if (med_b <= med_a - med_tol) {
        out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (med_b >= med_a + med_tol) {
        out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    neutral_tol = max_double(CCM_SIDE_ABS_MIN, CCM_SIDE_REL_FRAC * neutral_a_max);
    if (neutral_valid && neutral_b_max >= neutral_a_max + neutral_tol) {
        neutral_cost = true;
    }
    clip_tol = CCM_CLIP_ABS_MIN;
    if (clip_b - clip_a >= clip_tol) {
        bool relative_ok = (clip_a <= 0.0) ? (clip_b > 0.0) : (clip_b >= clip_a * (1.0 + CCM_CLIP_REL_FRAC));
        if (relative_ok) {
            clip_cost = true;
        }
    }
    worst_tol = max_double(CCM_SIDE_ABS_MIN, CCM_SIDE_REL_FRAC * max_a);
    if (max_b >= max_a + worst_tol) {
        worst_cost = true;
    }

    build_side_effect_note(note, sizeof(note), neutral_valid, neutral_a_max, neutral_b_max, neutral_tol, clip_a,
                           clip_b, clip_tol, max_a, max_b, worst_tol, range_a, range_b, neutral_cost, clip_cost,
                           worst_cost);
    isp_eval_module_result_set_side_effect(out, (neutral_cost || clip_cost || worst_cost)
                                                     ? ISP_EVAL_SIDE_EFFECT_COST
                                                     : ISP_EVAL_SIDE_EFFECT_CLEAN,
                                           note);
    return isp_eval_module_result_finalize(out, err);
}
