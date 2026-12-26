/*
 * Shared v0.4 target-reference identity validation.
 *
 * Content-only check over frames already read by the caller. It never touches
 * sources (so warmup, stride and read-failure tests are unaffected), never
 * uses sample names/paths or global mean statistics, and only rejects a target
 * that is completely pixel-identical to an arm_a scoring frame (or, for
 * color_chart, identical over the whole matching-size image or every
 * contract-defined grid cell). This is a conservative exclusion of an
 * identical target, not a provenance determination.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TARGET_REF_MEAN_EPS 1.0e-9

typedef struct target_ref_plan {
    isp_eval_module module;
    bool color_chart;
    bool valid;
} target_ref_plan;

static const target_ref_plan g_target_ref_plans[] = {
    {ISP_EVAL_MODULE_COLOR_TO_GRAY, false, true},
    {ISP_EVAL_MODULE_HSV, true, true},
    {ISP_EVAL_MODULE_SATURATION, true, true},
    {ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS, false, true},
    {ISP_EVAL_MODULE_GAMMA, false, true},
    {ISP_EVAL_MODULE_ADAPTIVE_GAMMA, false, true},
    {ISP_EVAL_MODULE_COLOR_TRANSFORM, false, true},
    {ISP_EVAL_MODULE_DEHAZE, false, true},
    {ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION, false, true},
};

static void target_ref_write_equal_reason(char *reason, size_t reason_size, const char *kind_name,
                                          const char *scope, uint32_t frame_index)
{
    if (reason == NULL || reason_size == 0u) {
        return;
    }
    if (scope != NULL && scope[0] != '\0') {
        (void)snprintf(reason, reason_size, "reference_equals_input:%s:%s:frame=%lu", kind_name, scope,
                       (unsigned long)frame_index);
    } else {
        (void)snprintf(reason, reason_size, "reference_equals_input:%s:frame=%lu", kind_name,
                       (unsigned long)frame_index);
    }
    reason[reason_size - 1u] = '\0';
}

static bool target_ref_module_is_v04(isp_eval_module module)
{
    size_t i;

    for (i = 0u; i < sizeof(g_target_ref_plans) / sizeof(g_target_ref_plans[0]); ++i) {
        if (g_target_ref_plans[i].module == module) {
            return g_target_ref_plans[i].valid;
        }
    }
    return false;
}

static bool target_ref_module_is_chart(isp_eval_module module)
{
    size_t i;

    for (i = 0u; i < sizeof(g_target_ref_plans) / sizeof(g_target_ref_plans[0]); ++i) {
        if (g_target_ref_plans[i].module == module) {
            return g_target_ref_plans[i].color_chart;
        }
    }
    return false;
}

static bool target_ref_cell_box(uint32_t extent, uint32_t count, uint32_t index, uint32_t inset,
                                uint32_t *start_out, uint32_t *size_out)
{
    uint64_t x0;
    uint64_t x1;
    uint64_t s0;
    uint64_t s1;
    uint64_t twice_inset;

    if (count == 0u || index >= count || start_out == NULL || size_out == NULL) {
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

static bool target_ref_grid_valid(uint32_t width, uint32_t height, uint32_t cols, uint32_t rows, uint32_t inset)
{
    uint32_t col;
    uint32_t row;
    uint32_t sx;
    uint32_t sw;
    uint32_t sy;
    uint32_t sh;

    if (cols == 0u || rows == 0u || width == 0u || height == 0u) {
        return false;
    }
    for (col = 0u; col < cols; ++col) {
        if (!target_ref_cell_box(width, cols, col, inset, &sx, &sw)) {
            return false;
        }
    }
    for (row = 0u; row < rows; ++row) {
        if (!target_ref_cell_box(height, rows, row, inset, &sy, &sh)) {
            return false;
        }
    }
    return true;
}

static double target_ref_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static bool target_ref_convert_row(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t sw,
                                   uint8_t *rowbuf)
{
    isp_eval_error local_err;
    isp_eval_status status;

    if (sw == 0u || sw > 0xFFFFFFFFu / 3u) {
        return false;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_to_rgb8(frame, x, y, sw, 1u, rowbuf, (uint32_t)(sw * 3u), &local_err);
    return status == ISP_EVAL_OK;
}

static isp_eval_target_ref_check_result target_ref_full_frame_equal(const isp_eval_frame_view *arm,
                                                                    const isp_eval_frame_view *ref)
{
    uint8_t *rowbuf;
    uint32_t y;
    bool equal = true;

    if (arm->format != ISP_EVAL_PIX_NV12 || ref->format != ISP_EVAL_PIX_RGB24 || arm->width != ref->width ||
        arm->height != ref->height || arm->width == 0u || arm->height == 0u || ref->data[0] == NULL ||
        (uint64_t)ref->stride[0] < (uint64_t)ref->width * 3u ||
        arm->width > (uint32_t)(SIZE_MAX / 3u)) {
        return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
    }
    rowbuf = (uint8_t *)malloc((size_t)arm->width * 3u);
    if (rowbuf == NULL) {
        return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
    }
    for (y = 0u; y < arm->height; ++y) {
        const uint8_t *ref_row = ref->data[0] + (size_t)y * (size_t)ref->stride[0];

        if (!target_ref_convert_row(arm, 0u, y, arm->width, rowbuf)) {
            equal = false;
            break;
        }
        if (memcmp(rowbuf, ref_row, (size_t)arm->width * 3u) != 0) {
            equal = false;
            break;
        }
    }
    free(rowbuf);
    if (!equal) {
        return ISP_EVAL_TARGET_REF_INDEPENDENT;
    }
    return ISP_EVAL_TARGET_REF_SELF_REFERENTIAL;
}

static bool target_ref_compute_ref_means(const isp_eval_frame_view *ref, uint32_t cols, uint32_t rows,
                                         uint32_t inset, double *means_out)
{
    uint32_t col;
    uint32_t row;

    for (row = 0u; row < rows; ++row) {
        uint32_t sy;
        uint32_t sh;

        if (!target_ref_cell_box(ref->height, rows, row, inset, &sy, &sh)) {
            return false;
        }
        for (col = 0u; col < cols; ++col) {
            uint32_t sx;
            uint32_t sw;
            uint32_t x;
            uint32_t y;
            uint64_t sum[3] = {0u, 0u, 0u};
            uint64_t count;
            size_t out_base = ((size_t)row * (size_t)cols + (size_t)col) * 3u;

            if (!target_ref_cell_box(ref->width, cols, col, inset, &sx, &sw)) {
                return false;
            }
            for (y = 0u; y < sh; ++y) {
                const uint8_t *ref_row = ref->data[0] + (size_t)(sy + y) * (size_t)ref->stride[0];

                for (x = 0u; x < sw; ++x) {
                    size_t off = (size_t)(sx + x) * 3u;
                    sum[0] += ref_row[off];
                    sum[1] += ref_row[off + 1u];
                    sum[2] += ref_row[off + 2u];
                }
            }
            count = (uint64_t)sw * (uint64_t)sh;
            if (count == 0u) {
                return false;
            }
            means_out[out_base] = (double)sum[0] / (double)count;
            means_out[out_base + 1u] = (double)sum[1] / (double)count;
            means_out[out_base + 2u] = (double)sum[2] / (double)count;
        }
    }
    return true;
}

static bool target_ref_chart_grid_equal(const isp_eval_frame_view *arm, const isp_eval_roi *roi, uint32_t cols,
                                        uint32_t rows, uint32_t inset, const double *ref_means, uint8_t *rowbuf)
{
    uint32_t col;
    uint32_t row;

    for (row = 0u; row < rows; ++row) {
        uint32_t asy;
        uint32_t ash;

        if (!target_ref_cell_box(roi->height, rows, row, inset, &asy, &ash)) {
            return false;
        }
        for (col = 0u; col < cols; ++col) {
            uint32_t asx;
            uint32_t asw;
            uint32_t x;
            uint32_t y;
            uint64_t sum[3] = {0u, 0u, 0u};
            uint64_t count;
            double arm_mean[3];
            size_t mean_base = ((size_t)row * (size_t)cols + (size_t)col) * 3u;
            int c;

            if (!target_ref_cell_box(roi->width, cols, col, inset, &asx, &asw)) {
                return false;
            }
            for (y = 0u; y < ash; ++y) {
                if (!target_ref_convert_row(arm, roi->x + asx, roi->y + asy + y, asw, rowbuf)) {
                    return false;
                }
                for (x = 0u; x < asw; ++x) {
                    size_t off = (size_t)x * 3u;
                    sum[0] += rowbuf[off];
                    sum[1] += rowbuf[off + 1u];
                    sum[2] += rowbuf[off + 2u];
                }
            }
            count = (uint64_t)asw * (uint64_t)ash;
            if (count == 0u) {
                return false;
            }
            arm_mean[0] = (double)sum[0] / (double)count;
            arm_mean[1] = (double)sum[1] / (double)count;
            arm_mean[2] = (double)sum[2] / (double)count;
            for (c = 0; c < 3; ++c) {
                if (target_ref_abs(arm_mean[c] - ref_means[mean_base + (size_t)c]) > TARGET_REF_MEAN_EPS) {
                    return false;
                }
            }
        }
    }
    return true;
}

isp_eval_target_ref_check_result isp_eval_target_ref_check_frames(
    isp_eval_module module, isp_eval_ref_kind kind, const isp_eval_frame_view *target_ref,
    const isp_eval_frame_view *arm_frame, const isp_eval_roi *chart_primary_roi,
    const isp_eval_ref_spec *chart_refspec, uint32_t scoring_frame_index, char *reason, size_t reason_size)
{
    isp_eval_target_ref_check_result result;
    bool is_chart;

    if (reason != NULL && reason_size > 0u) {
        reason[0] = '\0';
    }
    if (target_ref == NULL || arm_frame == NULL || !target_ref_module_is_v04(module)) {
        return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
    }
    if (arm_frame->format != ISP_EVAL_PIX_NV12 || target_ref->format != ISP_EVAL_PIX_RGB24) {
        return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
    }
    is_chart = target_ref_module_is_chart(module);
    if (is_chart) {
        uint32_t cols;
        uint32_t rows;
        uint32_t inset;
        uint8_t *rowbuf = NULL;
        double *ref_means = NULL;
        uint64_t cells;
        if (kind != ISP_EVAL_REF_COLOR_CHART || chart_primary_roi == NULL || chart_refspec == NULL) {
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        if (chart_primary_roi->role != ISP_EVAL_ROI_PRIMARY || chart_primary_roi->width == 0u ||
            chart_primary_roi->height == 0u ||
            (uint64_t)chart_primary_roi->x + (uint64_t)chart_primary_roi->width > (uint64_t)arm_frame->width ||
            (uint64_t)chart_primary_roi->y + (uint64_t)chart_primary_roi->height > (uint64_t)arm_frame->height) {
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        cols = chart_refspec->chart_cols;
        rows = chart_refspec->chart_rows;
        inset = chart_refspec->chart_inset;
        if (!target_ref_grid_valid(target_ref->width, target_ref->height, cols, rows, inset) ||
            !target_ref_grid_valid(chart_primary_roi->width, chart_primary_roi->height, cols, rows, inset) ||
            target_ref->data[0] == NULL || (uint64_t)target_ref->stride[0] < (uint64_t)target_ref->width * 3u) {
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        if (target_ref->width == arm_frame->width && target_ref->height == arm_frame->height) {
            result = target_ref_full_frame_equal(arm_frame, target_ref);
            if (result == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                target_ref_write_equal_reason(reason, reason_size, "color_chart", "full_image", scoring_frame_index);
                return result;
            }
            if (result == ISP_EVAL_TARGET_REF_NOT_APPLICABLE) {
                return result;
            }
        }
        cells = (uint64_t)cols * (uint64_t)rows;
        if (cells == 0u || cells > (uint64_t)(SIZE_MAX / (3u * sizeof(double))) ||
            chart_primary_roi->width > (uint32_t)(SIZE_MAX / 3u)) {
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        rowbuf = (uint8_t *)malloc((size_t)chart_primary_roi->width * 3u);
        ref_means = (double *)malloc((size_t)(cells * 3u * sizeof(double)));
        if (rowbuf == NULL || ref_means == NULL) {
            free(rowbuf);
            free(ref_means);
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        if (!target_ref_compute_ref_means(target_ref, cols, rows, inset, ref_means)) {
            free(rowbuf);
            free(ref_means);
            return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
        }
        {
            bool all_equal = target_ref_chart_grid_equal(arm_frame, chart_primary_roi, cols, rows, inset,
                                                        ref_means, rowbuf);
            free(rowbuf);
            free(ref_means);
            if (all_equal) {
                target_ref_write_equal_reason(reason, reason_size, "color_chart", "grid", scoring_frame_index);
                return ISP_EVAL_TARGET_REF_SELF_REFERENTIAL;
            }
        }
        return ISP_EVAL_TARGET_REF_INDEPENDENT;
    }
    if (kind != ISP_EVAL_REF_FULL_COLOR && kind != ISP_EVAL_REF_DARK && kind != ISP_EVAL_REF_BRIGHT) {
        return ISP_EVAL_TARGET_REF_NOT_APPLICABLE;
    }
    result = target_ref_full_frame_equal(arm_frame, target_ref);
    if (result == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
        target_ref_write_equal_reason(reason, reason_size, isp_eval_ref_kind_name(kind), NULL,
                                      scoring_frame_index);
    }
    return result;
}
