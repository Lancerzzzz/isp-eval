#include "isp_eval/isp_eval.h"

#include "sat_color.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * v0.4 saturation evaluator (target-referenced colour chart, output domain
 * only). Measures target chroma distance to the reference chart and guards
 * neutral grays, non-target hue drift, value shift and clipping. Detailed
 * definitions, empirical thresholds and limitations are in docs/saturation.md.
 */

/* Empirical decision thresholds (documented in docs/saturation.md). */
#define SAT_HUE_CHROMA_MIN 0.08
#define SAT_TARGET_ABS_MIN 0.005
#define SAT_TARGET_REL_FRAC 0.10
#define SAT_SIDE_ABS_MIN 0.01
#define SAT_SIDE_REL_FRAC 0.10
#define SAT_HUE_COST_ABS_MIN 2.0
#define SAT_HUE_COST_REL_FRAC 0.10
#define SAT_VALUE_COST_ABS_MIN 0.02
#define SAT_VALUE_COST_REL_FRAC 0.10
#define SAT_GUARD_CHROMA_ABS_MIN 0.01
#define SAT_GUARD_CHROMA_REL_FRAC 0.10
#define SAT_GUARD_COLORED_ABS_MIN 0.01
#define SAT_GUARD_COLORED_REL_FRAC 0.10
#define SAT_GUARD_VALUE_ABS_MIN 0.05
#define SAT_GUARD_VALUE_REL_FRAC 0.10
#define SAT_GUARD_COLOR_CHROMA_FLOOR 0.06
#define SAT_CLIP_ABS_MIN 0.01
#define SAT_CLIP_REL_FRAC 0.10

#define SAT_METRIC_COUNT 10
#define SAT_M_CHROMA_MEAN 0
#define SAT_M_CHROMA_MAX 1
#define SAT_M_CHROMA_BIAS 2
#define SAT_M_HUE_DEG 3
#define SAT_M_VAL_ERR 4
#define SAT_M_GUARD_CHROMA 5
#define SAT_M_GUARD_COLORED 6
#define SAT_M_GUARD_VALUE 7
#define SAT_M_GUARD_CLIP 8
#define SAT_M_PRIMARY_CLIP 9

typedef struct sat_metric_spec {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} sat_metric_spec;

static const sat_metric_spec SAT_METRICS[SAT_METRIC_COUNT] = {
    {"sat_chroma_error_mean", "Target chroma error to reference (mean absolute)", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_chroma_error_max", "Target chroma error to reference (max patch)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_chroma_bias_mean", "Signed target chroma bias (patch mean, output-ref)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_NONE, "fraction"},
    {"sat_hue_drift_deg", "Non-target circular hue drift vs reference (mean)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "deg"},
    {"sat_value_error_mean", "HSV value error to reference (mean)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_neutral_guard_chroma", "Neutral guard mean chroma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_neutral_guard_colored_fraction", "Neutral guard pixels above chroma floor",
     ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_neutral_guard_value", "Neutral guard mean HSV value", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
     "fraction"},
    {"sat_neutral_guard_clip_fraction", "Neutral guard clipped pixel fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"},
    {"sat_primary_clip_fraction", "Chart sample clipped pixel fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction"}
};

typedef struct sat_sample_stats {
    double sum_rgb[3];
    double chroma_sum;
    double value_sum;
    uint64_t colored_pixels;
    uint64_t clipped_pixels;
    uint64_t sampled_pixels;
    double mean_rgb[3];
} sat_sample_stats;

typedef struct sat_reference_check {
    double first_rgb[3];
    bool have_first;
    bool all_same;
    size_t chromatic_patches;
} sat_reference_check;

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

static isp_eval_status add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[SAT_METRIC_COUNT],
                                   isp_eval_error *err)
{
    size_t i;

    for (i = 0; i < SAT_METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, SAT_METRICS[i].id, SAT_METRICS[i].label,
                                                     SAT_METRICS[i].role, SAT_METRICS[i].direction,
                                                     SAT_METRICS[i].unit);
        if (slots[i] == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add saturation metric");
        }
    }
    return ISP_EVAL_OK;
}

static isp_eval_status finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    isp_eval_metric_result *slots[SAT_METRIC_COUNT];
    isp_eval_status status;
    const char *why = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    size_t i;

    isp_eval_module_result_set_unverified(out, why);
    status = add_metrics(out, slots, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    for (i = 0; i < SAT_METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], why);
    }
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "not evaluated: unverified input");
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status fail_no_memory(isp_eval_module_result *out, isp_eval_error *err)
{
    (void)finish_unverified(out, "no_memory", NULL);
    return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory while evaluating saturation");
}

static bool grid_extent_valid(uint32_t extent, uint32_t count, uint32_t inset)
{
    uint64_t min_span;
    uint64_t twice_inset;

    if (extent == 0u || count == 0u) {
        return false;
    }
    min_span = (uint64_t)extent / (uint64_t)count;
    twice_inset = 2u * (uint64_t)inset;
    return min_span > twice_inset;
}

static uint32_t grid_max_sample_width(uint32_t extent, uint32_t count, uint32_t inset)
{
    uint64_t span;
    uint64_t twice_inset;

    if (count == 0u) {
        return 0u;
    }
    span = (uint64_t)extent / (uint64_t)count;
    if (((uint64_t)extent % (uint64_t)count) != 0u) {
        ++span;
    }
    twice_inset = 2u * (uint64_t)inset;
    if (span <= twice_inset) {
        return 0u;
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

static isp_eval_status sample_region(const isp_eval_frame_view *frame, uint32_t abs_x, uint32_t abs_y, uint32_t sw,
                                     uint32_t sh, uint8_t *rowbuf, uint32_t rowbuf_max_width,
                                     sat_sample_stats *stats, char *fail_reason, size_t fail_reason_cap)
{
    uint32_t rx;
    uint64_t total = 0;
    uint64_t clipped = 0;
    uint64_t colored = 0;
    double sum_r = 0.0;
    double sum_g = 0.0;
    double sum_b = 0.0;
    double chroma_sum = 0.0;
    double value_sum = 0.0;
    isp_eval_error local_err;

    if (stats == NULL || sw == 0u || sh == 0u || sw > rowbuf_max_width) {
        make_reason(fail_reason, fail_reason_cap, "sample_failed:", "invalid sample width");
        return ISP_EVAL_ERR_INTERNAL;
    }
    memset(stats, 0, sizeof(*stats));
    for (rx = 0; rx < sh; ++rx) {
        uint32_t i;
        isp_eval_status status;

        isp_eval_error_clear(&local_err);
        status = isp_eval_frame_to_rgb8(frame, abs_x, abs_y + rx, sw, 1u, rowbuf, (uint32_t)(sw * 3u), &local_err);
        if (status != ISP_EVAL_OK) {
            make_reason(fail_reason, fail_reason_cap, "sample_failed:",
                        local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            return status;
        }
        for (i = 0; i < sw; ++i) {
            uint8_t r = rowbuf[(size_t)i * 3u];
            uint8_t g = rowbuf[(size_t)i * 3u + 1u];
            uint8_t b = rowbuf[(size_t)i * 3u + 2u];
            uint8_t mx = r > g ? r : g;
            uint8_t mn = r < g ? r : g;
            double chroma;

            if (b > mx) {
                mx = b;
            }
            if (b < mn) {
                mn = b;
            }
            chroma = (double)(mx - mn) / 255.0;
            sum_r += (double)r;
            sum_g += (double)g;
            sum_b += (double)b;
            chroma_sum += chroma;
            value_sum += (double)mx / 255.0;
            if (chroma > (double)SAT_GUARD_COLOR_CHROMA_FLOOR) {
                ++colored;
            }
            if (r == 0u || r == 255u || g == 0u || g == 255u || b == 0u || b == 255u) {
                ++clipped;
            }
            ++total;
        }
    }
    if (total == 0u) {
        make_reason(fail_reason, fail_reason_cap, "sample_failed:", "empty sample region");
        return ISP_EVAL_ERR_INTERNAL;
    }
    stats->sum_rgb[0] = sum_r;
    stats->sum_rgb[1] = sum_g;
    stats->sum_rgb[2] = sum_b;
    stats->chroma_sum = chroma_sum;
    stats->value_sum = value_sum;
    stats->colored_pixels = colored;
    stats->clipped_pixels = clipped;
    stats->sampled_pixels = total;
    stats->mean_rgb[0] = sum_r / (double)total;
    stats->mean_rgb[1] = sum_g / (double)total;
    stats->mean_rgb[2] = sum_b / (double)total;
    return ISP_EVAL_OK;
}

static isp_eval_status sample_patch(const isp_eval_frame_view *frame, uint32_t frame_x, uint32_t frame_y,
                                    uint32_t grid_w, uint32_t grid_h, uint32_t cols, uint32_t rows, uint32_t inset,
                                    uint32_t col, uint32_t row, uint8_t *rowbuf, uint32_t rowbuf_max_width,
                                    sat_sample_stats *stats, char *fail_reason, size_t fail_reason_cap)
{
    uint32_t sx = 0;
    uint32_t sy = 0;
    uint32_t sw = 0;
    uint32_t sh = 0;

    if (stats == NULL) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (!cell_sample_box(grid_w, cols, col, inset, &sx, &sw) ||
        !cell_sample_box(grid_h, rows, row, inset, &sy, &sh)) {
        make_reason(fail_reason, fail_reason_cap, "invalid_chart_grid:", "non-empty sample box required");
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    if (sw == 0u || sh == 0u || sw > rowbuf_max_width) {
        make_reason(fail_reason, fail_reason_cap, "sample_failed:", "row buffer too small");
        return ISP_EVAL_ERR_INTERNAL;
    }
    return sample_region(frame, frame_x + sx, frame_y + sy, sw, sh, rowbuf, rowbuf_max_width, stats, fail_reason,
                         fail_reason_cap);
}

static bool rgb_patch_equal(const double first[3], const double second[3])
{
    int i;

    for (i = 0; i < 3; ++i) {
        double diff = first[i] - second[i];
        if (diff < 0.0) {
            diff = -diff;
        }
        if (diff > 1.0e-9) {
            return false;
        }
    }
    return true;
}

static double max_double(double a, double b)
{
    return a > b ? a : b;
}

static double abs_double(double v)
{
    return v < 0.0 ? -v : v;
}

static isp_eval_status validate_reference(const isp_eval_ref_spec *refspec, isp_eval_source *ref_source,
                                          isp_eval_frame_view *ref_frame, char *reason, size_t reason_cap)
{
    isp_eval_source_info info;
    isp_eval_error local_err;
    isp_eval_status status;
    char detail[ISP_EVAL_REASON_MAX];

    if (refspec == NULL || ref_source == NULL || ref_frame == NULL) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "missing_source");
        return ISP_EVAL_ERR_MISSING_INPUT;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(ref_source, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "",
                    local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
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
    if (info.width == 0u || info.height == 0u || info.range != ISP_EVAL_RANGE_FULL ||
        info.matrix != ISP_EVAL_MATRIX_RGB) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "not_rgb_full_range");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    if (!grid_extent_valid(info.width, refspec->chart_cols, refspec->chart_inset) ||
        !grid_extent_valid(info.height, refspec->chart_rows, refspec->chart_inset)) {
        make_reason(reason, reason_cap, "invalid_chart_grid:", "color_chart_reference");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(ref_source, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "",
                    local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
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
        make_reason(detail, sizeof(detail), "",
                    local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        make_reason(reason, reason_cap, "invalid_reference:color_chart:next:", detail);
        return status;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(ref_frame, &local_err);
    if (status != ISP_EVAL_OK) {
        make_reason(detail, sizeof(detail), "",
                    local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        make_reason(reason, reason_cap, "invalid_reference:color_chart:frame:", detail);
        return status;
    }
    if (ref_frame->format != ISP_EVAL_PIX_RGB24 || ref_frame->width != info.width ||
        ref_frame->height != info.height) {
        make_reason(reason, reason_cap, "invalid_reference:color_chart:", "frame_info_mismatch");
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    return ISP_EVAL_OK;
}

static void update_reference_check(sat_reference_check *check, const double mean_rgb[3], double chroma)
{
    if (!check->have_first) {
        check->first_rgb[0] = mean_rgb[0];
        check->first_rgb[1] = mean_rgb[1];
        check->first_rgb[2] = mean_rgb[2];
        check->have_first = true;
        check->all_same = true;
    } else if (!rgb_patch_equal(check->first_rgb, mean_rgb)) {
        check->all_same = false;
    }
    if (chroma >= (double)SAT_HUE_CHROMA_MIN) {
        ++check->chromatic_patches;
    }
}

static bool clip_cost_triggered(double a, double b)
{
    if (b - a < (double)SAT_CLIP_ABS_MIN) {
        return false;
    }
    if (a <= 0.0) {
        return b > 0.0;
    }
    return b >= a * (1.0 + (double)SAT_CLIP_REL_FRAC);
}

static void build_side_effect_note(char *note, size_t cap, bool any_cost, bool hue_valid, bool hue_cost,
                                   bool value_cost, bool worst_cost, bool guard_chroma_cost, bool guard_colored_cost,
                                   bool guard_value_cost, bool guard_clip_cost, bool primary_clip_cost,
                                   double mean_a, double mean_b, double target_tol, double bias_a, double bias_b,
                                   double hue_a, double hue_b, double hue_tol, double val_a, double val_b,
                                   double val_tol, double worst_a, double worst_b, double guard_chroma_a,
                                   double guard_chroma_b, double guard_colored_a, double guard_colored_b,
                                   double guard_value_a, double guard_value_b, double guard_clip_a,
                                   double guard_clip_b, double primary_clip_a, double primary_clip_b)
{
    size_t len = 0;

    note[0] = '\0';
    if (any_cost) {
        bool first = true;
        text_append(note, cap, &len, "COST[");
        if (hue_cost) {
            text_append(note, cap, &len, "hue_drift");
            first = false;
        }
        if (value_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "value_shift");
            first = false;
        }
        if (worst_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "worst_patch");
            first = false;
        }
        if (guard_chroma_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "neutral_guard_chroma");
            first = false;
        }
        if (guard_colored_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "neutral_guard_color_bleed");
            first = false;
        }
        if (guard_value_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "neutral_guard_value");
            first = false;
        }
        if (guard_clip_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "neutral_guard_clipping");
            first = false;
        }
        if (primary_clip_cost) {
            if (!first) {
                text_append(note, cap, &len, ",");
            }
            text_append(note, cap, &len, "primary_clipping");
        }
        text_append(note, cap, &len, "]: ");
    } else {
        text_append(note, cap, &len, "clean: ");
    }
    text_append(note, cap, &len, "chroma ");
    number_append(note, cap, &len, mean_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, mean_b);
    text_append(note, cap, &len, " tol=+");
    number_append(note, cap, &len, target_tol);
    text_append(note, cap, &len, " bias ");
    number_append(note, cap, &len, bias_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, bias_b);
    text_append(note, cap, &len, "; hue ");
    if (hue_valid) {
        number_append(note, cap, &len, hue_a);
        text_append(note, cap, &len, "->");
        number_append(note, cap, &len, hue_b);
        text_append(note, cap, &len, "deg tol=+");
        number_append(note, cap, &len, hue_tol);
    } else {
        text_append(note, cap, &len, "unmeasured(no_chromatic_pair)");
    }
    text_append(note, cap, &len, "; val ");
    number_append(note, cap, &len, val_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, val_b);
    text_append(note, cap, &len, " tol=+");
    number_append(note, cap, &len, val_tol);
    text_append(note, cap, &len, "; worst ");
    number_append(note, cap, &len, worst_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, worst_b);
    text_append(note, cap, &len, "; guard c ");
    number_append(note, cap, &len, guard_chroma_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, guard_chroma_b);
    text_append(note, cap, &len, " n ");
    number_append(note, cap, &len, guard_colored_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, guard_colored_b);
    text_append(note, cap, &len, " v ");
    number_append(note, cap, &len, guard_value_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, guard_value_b);
    text_append(note, cap, &len, "; clip p ");
    number_append(note, cap, &len, primary_clip_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, primary_clip_b);
    text_append(note, cap, &len, " g ");
    number_append(note, cap, &len, guard_clip_a);
    text_append(note, cap, &len, "->");
    number_append(note, cap, &len, guard_clip_b);
}

isp_eval_status isp_eval_eval_saturation(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                         isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *patches;
    const isp_eval_roi *guard;
    const isp_eval_ref_spec *refspec;
    isp_eval_source *ref_source;
    isp_eval_frame_view ref_frame;
    isp_eval_metric_result *metrics[SAT_METRIC_COUNT];
    uint8_t *rowbuf = NULL;
    sat_sample_stats ref_stats;
    sat_sample_stats a_stats;
    sat_sample_stats b_stats;
    sat_reference_check ref_check;
    char reason[ISP_EVAL_REASON_MAX];
    char fail_reason[ISP_EVAL_REASON_MAX];
    uint32_t cols;
    uint32_t rows;
    uint32_t inset;
    uint32_t max_ref_w;
    uint32_t max_roi_w;
    uint32_t max_w;
    uint32_t row_idx;
    uint32_t col_idx;
    uint64_t patch_count;
    uint64_t cells_done = 0;
    uint64_t primary_clipped_a = 0;
    uint64_t primary_clipped_b = 0;
    uint64_t primary_sampled_a = 0;
    uint64_t primary_sampled_b = 0;
    double sum_err_a = 0.0;
    double sum_err_b = 0.0;
    double sum_bias_a = 0.0;
    double sum_bias_b = 0.0;
    double max_err_a = 0.0;
    double max_err_b = 0.0;
    double sum_hue_a = 0.0;
    double sum_hue_b = 0.0;
    size_t hue_pairs = 0;
    double sum_val_a = 0.0;
    double sum_val_b = 0.0;
    sat_sample_stats guard_a;
    sat_sample_stats guard_b;
    double mean_err_a;
    double mean_err_b;
    double bias_a;
    double bias_b;
    double mean_val_a;
    double mean_val_b;
    double hue_a = 0.0;
    double hue_b = 0.0;
    bool hue_valid;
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
    double target_tol;
    double hue_tol = 0.0;
    double val_tol;
    bool hue_cost = false;
    bool value_cost = false;
    bool worst_cost = false;
    bool guard_chroma_cost = false;
    bool guard_colored_cost = false;
    bool guard_value_cost = false;
    bool guard_clip_cost = false;
    bool primary_clip_cost = false;
    bool any_cost;
    char note[ISP_EVAL_REASON_MAX];
    isp_eval_outcome outcome;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_SATURATION);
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

    patches = isp_eval_manifest_find_roi(manifest, "color_patches");
    if (patches == NULL) {
        return finish_unverified(out, "missing_roi:color_patches", err);
    }
    if (patches->role != ISP_EVAL_ROI_PRIMARY) {
        return finish_unverified(out, "invalid_roi:color_patches_not_primary", err);
    }
    guard = isp_eval_manifest_find_roi(manifest, "neutral_guard");
    if (guard == NULL) {
        return finish_unverified(out, "missing_roi:neutral_guard", err);
    }
    if (guard->role != ISP_EVAL_ROI_GUARD) {
        return finish_unverified(out, "invalid_roi:neutral_guard_not_guard", err);
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason))) {
        return finish_unverified(out, reason[0] != '\0' ? reason : "missing_reference:color_chart", err);
    }
    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        (void)snprintf(reason, sizeof(reason), "unsupported_sequence:frame_count=%lu:warmup_frames=%lu",
                       (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return finish_unverified(out, reason, err);
    }

    refspec = &manifest->refs[ISP_EVAL_REF_COLOR_CHART];
    ref_source = input->refs[ISP_EVAL_REF_COLOR_CHART];
    cols = refspec->chart_cols;
    rows = refspec->chart_rows;
    inset = refspec->chart_inset;
    if (cols == 0u || rows == 0u) {
        return finish_unverified(out, "invalid_chart_grid:zero_grid_dimension", err);
    }
    if (!grid_extent_valid(patches->width, cols, inset) || !grid_extent_valid(patches->height, rows, inset)) {
        return finish_unverified(out, "invalid_chart_grid:color_patches", err);
    }
    memset(&ref_frame, 0, sizeof(ref_frame));
    status = validate_reference(refspec, ref_source, &ref_frame, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return finish_unverified(out, reason, err);
    }

    max_ref_w = grid_max_sample_width(ref_frame.width, cols, inset);
    max_roi_w = grid_max_sample_width(patches->width, cols, inset);
    max_w = max_ref_w > max_roi_w ? max_ref_w : max_roi_w;
    if (guard->width > max_w) {
        max_w = guard->width;
    }
    if (max_w == 0u) {
        return finish_unverified(out, "invalid_chart_grid:empty_sample", err);
    }
    if ((uint64_t)max_w > (uint64_t)(0xFFFFFFFFu / 3u)) {
        return finish_unverified(out, "unsupported_sample_width", err);
    }
    rowbuf = (uint8_t *)malloc((size_t)max_w * 3u);
    if (rowbuf == NULL) {
        return fail_no_memory(out, err);
    }

    for (;;) {
        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
        if (status == ISP_EVAL_EOF) {
            free(rowbuf);
            return finish_unverified(out, "missing_compared_frame", err);
        }
        if (status != ISP_EVAL_OK) {
            make_reason(reason, sizeof(reason), "",
                        local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            free(rowbuf);
            return finish_unverified(out, reason, err);
        }
        if (!pair.is_warmup) {
            break;
        }
    }

    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12) {
        free(rowbuf);
        return finish_unverified(out, "unsupported_format:expected_nv12", err);
    }
    if (pair.a.width != pair.b.width || pair.a.height != pair.b.height) {
        free(rowbuf);
        return finish_unverified(out, "invalid_frame_view:dimensions_mismatch", err);
    }
    if ((uint64_t)patches->x + (uint64_t)patches->width > (uint64_t)pair.a.width ||
        (uint64_t)patches->y + (uint64_t)patches->height > (uint64_t)pair.a.height ||
        (uint64_t)guard->x + (uint64_t)guard->width > (uint64_t)pair.a.width ||
        (uint64_t)guard->y + (uint64_t)guard->height > (uint64_t)pair.a.height) {
        free(rowbuf);
        return finish_unverified(out, "invalid_roi:roi_exceeds_frame_view", err);
    }

    fail_reason[0] = '\0';
    status = sample_region(&pair.a, guard->x, guard->y, guard->width, guard->height, rowbuf, max_w, &guard_a,
                           fail_reason, sizeof(fail_reason));
    if (status == ISP_EVAL_OK) {
        status = sample_region(&pair.b, guard->x, guard->y, guard->width, guard->height, rowbuf, max_w, &guard_b,
                               fail_reason, sizeof(fail_reason));
    }
    if (status != ISP_EVAL_OK) {
        free(rowbuf);
        return finish_unverified(out, fail_reason[0] != '\0' ? fail_reason : "sample_failed", err);
    }

    memset(&ref_check, 0, sizeof(ref_check));
    ref_check.all_same = true;
    for (row_idx = 0; row_idx < rows; ++row_idx) {
        for (col_idx = 0; col_idx < cols; ++col_idx) {
            sat_color_value ref_hsv;
            sat_color_value a_hsv;
            sat_color_value b_hsv;
            double ref_chroma;
            double err_a;
            double err_b;

            fail_reason[0] = '\0';
            status = sample_patch(&ref_frame, 0u, 0u, ref_frame.width, ref_frame.height, cols, rows, inset, col_idx,
                                  row_idx, rowbuf, max_w, &ref_stats, fail_reason, sizeof(fail_reason));
            if (status == ISP_EVAL_OK) {
                status = sample_patch(&pair.a, patches->x, patches->y, patches->width, patches->height, cols, rows,
                                      inset, col_idx, row_idx, rowbuf, max_w, &a_stats, fail_reason,
                                      sizeof(fail_reason));
            }
            if (status == ISP_EVAL_OK) {
                status = sample_patch(&pair.b, patches->x, patches->y, patches->width, patches->height, cols, rows,
                                      inset, col_idx, row_idx, rowbuf, max_w, &b_stats, fail_reason,
                                      sizeof(fail_reason));
            }
            if (status != ISP_EVAL_OK) {
                free(rowbuf);
                return finish_unverified(out, fail_reason[0] != '\0' ? fail_reason : "sample_failed", err);
            }
            ++cells_done;
            primary_clipped_a += a_stats.clipped_pixels;
            primary_clipped_b += b_stats.clipped_pixels;
            primary_sampled_a += a_stats.sampled_pixels;
            primary_sampled_b += b_stats.sampled_pixels;

            isp_eval_sat_rgb8_to_hsv(ref_stats.mean_rgb[0], ref_stats.mean_rgb[1], ref_stats.mean_rgb[2], &ref_hsv);
            isp_eval_sat_rgb8_to_hsv(a_stats.mean_rgb[0], a_stats.mean_rgb[1], a_stats.mean_rgb[2], &a_hsv);
            isp_eval_sat_rgb8_to_hsv(b_stats.mean_rgb[0], b_stats.mean_rgb[1], b_stats.mean_rgb[2], &b_hsv);
            ref_chroma = isp_eval_sat_rgb8_chroma(ref_stats.mean_rgb[0], ref_stats.mean_rgb[1], ref_stats.mean_rgb[2]);
            update_reference_check(&ref_check, ref_stats.mean_rgb, ref_chroma);

            err_a = abs_double(a_hsv.c - ref_hsv.c);
            err_b = abs_double(b_hsv.c - ref_hsv.c);
            sum_err_a += err_a;
            sum_err_b += err_b;
            sum_bias_a += a_hsv.c - ref_hsv.c;
            sum_bias_b += b_hsv.c - ref_hsv.c;
            if (cells_done == 1u || err_a > max_err_a) {
                max_err_a = err_a;
            }
            if (cells_done == 1u || err_b > max_err_b) {
                max_err_b = err_b;
            }
            sum_val_a += abs_double(a_hsv.v - ref_hsv.v);
            sum_val_b += abs_double(b_hsv.v - ref_hsv.v);
            if (ref_hsv.c >= (double)SAT_HUE_CHROMA_MIN && a_hsv.c >= (double)SAT_HUE_CHROMA_MIN &&
                b_hsv.c >= (double)SAT_HUE_CHROMA_MIN) {
                sum_hue_a += isp_eval_sat_hue_distance_deg(a_hsv.h, ref_hsv.h);
                sum_hue_b += isp_eval_sat_hue_distance_deg(b_hsv.h, ref_hsv.h);
                ++hue_pairs;
            }
        }
    }

    patch_count = (uint64_t)cols * (uint64_t)rows;
    if (cells_done != patch_count || patch_count == 0u || primary_sampled_a == 0u || primary_sampled_b == 0u) {
        free(rowbuf);
        return finish_unverified(out, "invalid_chart_grid:empty_sample", err);
    }
    if (ref_check.all_same) {
        free(rowbuf);
        return finish_unverified(out, "degenerate_reference:color_chart:constant_patches", err);
    }
    if (ref_check.chromatic_patches == 0u) {
        free(rowbuf);
        return finish_unverified(out, "degenerate_reference:color_chart:no_chromatic_patch", err);
    }
    free(rowbuf);
    rowbuf = NULL;
    {
        char identity_reason[ISP_EVAL_REASON_MAX];
        isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
            ISP_EVAL_MODULE_SATURATION, ISP_EVAL_REF_COLOR_CHART, &ref_frame, &pair.a, patches, refspec,
            pair.frame_index, identity_reason, sizeof(identity_reason));
        if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
            return finish_unverified(out, identity_reason, err);
        }
    }

    mean_err_a = sum_err_a / (double)patch_count;
    mean_err_b = sum_err_b / (double)patch_count;
    bias_a = sum_bias_a / (double)patch_count;
    bias_b = sum_bias_b / (double)patch_count;
    mean_val_a = sum_val_a / (double)patch_count;
    mean_val_b = sum_val_b / (double)patch_count;
    hue_valid = hue_pairs > 0u;
    if (hue_valid) {
        hue_a = sum_hue_a / (double)hue_pairs;
        hue_b = sum_hue_b / (double)hue_pairs;
    }
    guard_chroma_a = guard_a.chroma_sum / (double)guard_a.sampled_pixels;
    guard_chroma_b = guard_b.chroma_sum / (double)guard_b.sampled_pixels;
    guard_colored_a = (double)guard_a.colored_pixels / (double)guard_a.sampled_pixels;
    guard_colored_b = (double)guard_b.colored_pixels / (double)guard_b.sampled_pixels;
    guard_value_a = guard_a.value_sum / (double)guard_a.sampled_pixels;
    guard_value_b = guard_b.value_sum / (double)guard_b.sampled_pixels;
    guard_clip_a = (double)guard_a.clipped_pixels / (double)guard_a.sampled_pixels;
    guard_clip_b = (double)guard_b.clipped_pixels / (double)guard_b.sampled_pixels;
    primary_clip_a = (double)primary_clipped_a / (double)primary_sampled_a;
    primary_clip_b = (double)primary_clipped_b / (double)primary_sampled_b;

    status = add_metrics(out, metrics, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    isp_eval_metric_set_valid(metrics[SAT_M_CHROMA_MEAN], mean_err_a, mean_err_b);
    isp_eval_metric_set_valid(metrics[SAT_M_CHROMA_MAX], max_err_a, max_err_b);
    isp_eval_metric_set_valid(metrics[SAT_M_CHROMA_BIAS], bias_a, bias_b);
    if (hue_valid) {
        isp_eval_metric_set_valid(metrics[SAT_M_HUE_DEG], hue_a, hue_b);
    } else {
        isp_eval_metric_set_invalid(metrics[SAT_M_HUE_DEG], "no_chromatic_pair");
    }
    isp_eval_metric_set_valid(metrics[SAT_M_VAL_ERR], mean_val_a, mean_val_b);
    isp_eval_metric_set_valid(metrics[SAT_M_GUARD_CHROMA], guard_chroma_a, guard_chroma_b);
    isp_eval_metric_set_valid(metrics[SAT_M_GUARD_COLORED], guard_colored_a, guard_colored_b);
    isp_eval_metric_set_valid(metrics[SAT_M_GUARD_VALUE], guard_value_a, guard_value_b);
    isp_eval_metric_set_valid(metrics[SAT_M_GUARD_CLIP], guard_clip_a, guard_clip_b);
    isp_eval_metric_set_valid(metrics[SAT_M_PRIMARY_CLIP], primary_clip_a, primary_clip_b);

    target_tol = max_double((double)SAT_TARGET_ABS_MIN, (double)SAT_TARGET_REL_FRAC * mean_err_a);
    if (mean_err_b <= mean_err_a - target_tol) {
        outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (mean_err_b >= mean_err_a + target_tol) {
        outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    if (hue_valid) {
        hue_tol = max_double((double)SAT_HUE_COST_ABS_MIN, (double)SAT_HUE_COST_REL_FRAC * hue_a);
        if (hue_b >= hue_a + hue_tol) {
            hue_cost = true;
        }
    }
    val_tol = max_double((double)SAT_VALUE_COST_ABS_MIN, (double)SAT_VALUE_COST_REL_FRAC * mean_val_a);
    if (mean_val_b >= mean_val_a + val_tol) {
        value_cost = true;
    }
    if (max_err_b >= max_err_a + max_double((double)SAT_SIDE_ABS_MIN, (double)SAT_SIDE_REL_FRAC * max_err_a)) {
        worst_cost = true;
    }
    if (guard_chroma_b >= guard_chroma_a + max_double((double)SAT_GUARD_CHROMA_ABS_MIN,
                                                      (double)SAT_GUARD_CHROMA_REL_FRAC * guard_chroma_a)) {
        guard_chroma_cost = true;
    }
    if (guard_colored_b - guard_colored_a >= (double)SAT_GUARD_COLORED_ABS_MIN &&
        (guard_colored_a <= 0.0 ? guard_colored_b > 0.0
                                : guard_colored_b >= guard_colored_a * (1.0 + (double)SAT_GUARD_COLORED_REL_FRAC))) {
        guard_colored_cost = true;
    }
    if (abs_double(guard_value_b - guard_value_a) >= max_double((double)SAT_GUARD_VALUE_ABS_MIN,
                                                                 (double)SAT_GUARD_VALUE_REL_FRAC * guard_value_a)) {
        guard_value_cost = true;
    }
    guard_clip_cost = clip_cost_triggered(guard_clip_a, guard_clip_b);
    primary_clip_cost = clip_cost_triggered(primary_clip_a, primary_clip_b);
    any_cost = hue_cost || value_cost || worst_cost || guard_chroma_cost || guard_colored_cost || guard_value_cost ||
               guard_clip_cost || primary_clip_cost;

    build_side_effect_note(note, sizeof(note), any_cost, hue_valid, hue_cost, value_cost, worst_cost,
                           guard_chroma_cost, guard_colored_cost, guard_value_cost, guard_clip_cost,
                           primary_clip_cost, mean_err_a, mean_err_b, target_tol, bias_a, bias_b, hue_a, hue_b,
                           hue_tol, mean_val_a, mean_val_b, val_tol, max_err_a, max_err_b, guard_chroma_a,
                           guard_chroma_b, guard_colored_a, guard_colored_b, guard_value_a, guard_value_b,
                           guard_clip_a, guard_clip_b, primary_clip_a, primary_clip_b);
    isp_eval_module_result_set_side_effect(out, any_cost ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_CLEAN,
                                           note);
    out->target_outcome = outcome;
    return isp_eval_module_result_finalize(out, err);
}
