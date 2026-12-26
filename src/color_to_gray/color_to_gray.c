#include "isp_eval/analysis.h"
#include "isp_eval/error.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * color_to_gray target-referenced offline evaluator (v0.4, contract 1).
 *
 * Scope: single scoring-frame NV12 8-bit A/B output evaluated against one
 * required ref.full_color PPM (RGB8) target neutral-gray output image of the
 * same dimensions. All NV12 pixel conversions use the frozen shared
 * isp_eval_frame_to_rgb8() with the frame's declared range/matrix; this
 * module never re-normalizes range or guesses a matrix.
 *
 * ROI convention (schema 1, existing primary/guard roles only):
 *   primary "color_bars"  -> target error vs neutral-gray target
 *   guard   "gray_steps"  -> gray/step hierarchy, brightness, clipping and
 *                            neutral-cast protection
 *
 * Definitions, empirical thresholds and limits are frozen in
 * docs/color_to_gray.md. Pure C11, standard library only.
 */

#define C2G_ROI_PRIMARY "color_bars"
#define C2G_ROI_GUARD "gray_steps"
#define C2G_MIN_ROI_PIXELS 4u
#define C2G_EPS 1.0e-9

/* Target evidence thresholds (project-empirical, see docs). */
#define C2G_TARGET_MIN_LUMA_RANGE 8.0
#define C2G_TARGET_NEUTRAL_MEAN_MAX 2.0
#define C2G_TARGET_NEUTRAL_MAX_SPREAD 16.0
#define C2G_GUARD_TARGET_MIN_RANGE 8.0
#define C2G_GUARD_TARGET_MIN_DETAIL 0.25

/* Target change / guard cost / anti-misjudgment thresholds. */
#define C2G_TARGET_ABS_MIN 0.5
#define C2G_TARGET_REL_MIN 0.05
#define C2G_GUARD_ERROR_ABS 0.5
#define C2G_GUARD_ERROR_REL 0.05
#define C2G_LUMA_REGRESSION_ABS 0.5
#define C2G_LUMA_REGRESSION_REL 0.05
#define C2G_CHROMA_NEUTRAL_TOL 4.0
#define C2G_GUARD_DETAIL_LOSS_ABS 0.25
#define C2G_GUARD_DETAIL_LOSS_REL 0.10
#define C2G_CLIP_TARGET_MARGIN 4.0
#define C2G_CLIP_INCREASE_PP 1.0
#define C2G_CAST_INCREASE_ABS 1.5
#define C2G_CAST_INCREASE_REL 0.10

typedef struct c2g_metrics {
    isp_eval_metric_result *target_error;
    isp_eval_metric_result *primary_chroma;
    isp_eval_metric_result *primary_luma_error;
    isp_eval_metric_result *primary_mean_luma;
    isp_eval_metric_result *primary_clip;
    isp_eval_metric_result *guard_target_error;
    isp_eval_metric_result *guard_luma_error;
    isp_eval_metric_result *guard_step_detail;
    isp_eval_metric_result *guard_clip;
    isp_eval_metric_result *guard_chroma;
    isp_eval_metric_result *guard_mean_luma;
} c2g_metrics;

typedef struct c2g_roi_stats {
    double pixels;
    double rgb_error_sum;
    double chroma_sum;
    double luma_error_sum;
    double luma_sum;
    double clip_pixels;
    double luma_grad_sq;
    double luma_edges;
} c2g_roi_stats;

typedef struct c2g_ref_stats {
    double full_luma_min;
    double full_luma_max;
    double full_spread_sum;
    double full_spread_max;
    double full_pixels;
    double primary_chroma_sum;
    double primary_pixels;
    double guard_luma_min;
    double guard_luma_max;
    double guard_detail;
} c2g_ref_stats;

static double c2g_abs_double(double value)
{
    return value < 0.0 ? -value : value;
}

static double c2g_max_double(double a, double b)
{
    return a > b ? a : b;
}

static double c2g_luma(double r, double g, double b)
{
    return 0.299 * r + 0.587 * g + 0.114 * b;
}

static double c2g_spread(double r, double g, double b)
{
    double lo = r < g ? r : g;
    double hi = r > g ? r : g;
    if (b < lo) {
        lo = b;
    }
    if (b > hi) {
        hi = b;
    }
    return hi - lo;
}

static void c2g_ref_pixel(const isp_eval_frame_view *ref, uint32_t x, uint32_t y, double rgb[3])
{
    const uint8_t *p = ref->data[0] + (size_t)y * (size_t)ref->stride[0] + (size_t)x * 3u;
    rgb[0] = (double)p[0];
    rgb[1] = (double)p[1];
    rgb[2] = (double)p[2];
}

static void c2g_buf_pixel(const uint8_t *buf, uint32_t width, uint32_t dx, uint32_t dy, double rgb[3])
{
    const uint8_t *p = buf + ((size_t)dy * (size_t)width + (size_t)dx) * 3u;
    rgb[0] = (double)p[0];
    rgb[1] = (double)p[1];
    rgb[2] = (double)p[2];
}

static void c2g_copy_text(char *dst, size_t cap, const char *text)
{
    if (cap == 0u) {
        return;
    }
    if (text == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", text);
    dst[cap - 1u] = '\0';
}

static void c2g_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
{
    if (cap == 0u) {
        return;
    }
    if (err != NULL && err->message[0] != '\0') {
        c2g_copy_text(dst, cap, err->message);
        return;
    }
    c2g_copy_text(dst, cap, (fallback != NULL && fallback[0] != '\0') ? fallback : "unverified");
}

static void c2g_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list args;
    int n;

    if (*used + 1u >= cap) {
        return;
    }
    va_start(args, fmt);
    n = vsnprintf(note + *used, cap - *used, fmt, args);
    va_end(args);
    if (n > 0) {
        *used += (size_t)n;
        if (*used >= cap) {
            *used = cap - 1u;
        }
    }
}

static bool c2g_add_metrics(isp_eval_module_result *out, c2g_metrics *m)
{
    memset(m, 0, sizeof(*m));
    m->target_error = isp_eval_module_result_add_metric(
        out, "target_gray_error", "Primary color_bars RGB MAE vs neutral gray target",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_chroma = isp_eval_module_result_add_metric(
        out, "primary_chroma_residual", "Primary color_bars output chroma residual (mean max-min RGB spread)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_luma_error = isp_eval_module_result_add_metric(
        out, "primary_luma_error", "Primary color_bars luma error vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_mean_luma = isp_eval_module_result_add_metric(
        out, "primary_mean_luma", "Primary color_bars mean output luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "code8");
    m->primary_clip = isp_eval_module_result_add_metric(
        out, "primary_clip_pct", "Primary color_bars unintended clipping vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels");
    m->guard_target_error = isp_eval_module_result_add_metric(
        out, "guard_target_error", "Guard gray_steps RGB MAE vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_luma_error = isp_eval_module_result_add_metric(
        out, "guard_luma_error", "Guard gray_steps luma error vs target (levels/brightness)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_step_detail = isp_eval_module_result_add_metric(
        out, "guard_step_detail", "Guard gray_steps adjacent-luma gradient RMS (step hierarchy)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code8/px");
    m->guard_clip = isp_eval_module_result_add_metric(
        out, "guard_clip_pct", "Guard gray_steps unintended clipping vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels");
    m->guard_chroma = isp_eval_module_result_add_metric(
        out, "guard_chroma_residual", "Guard gray_steps output chroma residual (mean max-min RGB spread)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_mean_luma = isp_eval_module_result_add_metric(
        out, "guard_mean_luma", "Guard gray_steps mean output luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "code8");
    return m->target_error != NULL && m->primary_chroma != NULL && m->primary_luma_error != NULL &&
           m->primary_mean_luma != NULL && m->primary_clip != NULL && m->guard_target_error != NULL &&
           m->guard_luma_error != NULL && m->guard_step_detail != NULL && m->guard_clip != NULL &&
           m->guard_chroma != NULL && m->guard_mean_luma != NULL;
}

static void c2g_invalidate_all(c2g_metrics *m, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->target_error, text);
    isp_eval_metric_set_invalid(m->primary_chroma, text);
    isp_eval_metric_set_invalid(m->primary_luma_error, text);
    isp_eval_metric_set_invalid(m->primary_mean_luma, text);
    isp_eval_metric_set_invalid(m->primary_clip, text);
    isp_eval_metric_set_invalid(m->guard_target_error, text);
    isp_eval_metric_set_invalid(m->guard_luma_error, text);
    isp_eval_metric_set_invalid(m->guard_step_detail, text);
    isp_eval_metric_set_invalid(m->guard_clip, text);
    isp_eval_metric_set_invalid(m->guard_chroma, text);
    isp_eval_metric_set_invalid(m->guard_mean_luma, text);
}

static isp_eval_status c2g_finish_unverified(isp_eval_module_result *out, c2g_metrics *m, const char *reason,
                                             isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    c2g_invalidate_all(m, text);
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    c2g_note_appendf(note, sizeof(note), &used, "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static const isp_eval_roi *c2g_find_roi(const isp_eval_manifest *manifest, const char *name,
                                        isp_eval_roi_role expected, const char *expected_name, char *reason,
                                        size_t cap)
{
    size_t i;

    for (i = 0u; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        if (strcmp(roi->name, name) == 0) {
            if (roi->role != expected) {
                (void)snprintf(reason, cap, "roi_role_invalid:%s:expected_%s", name, expected_name);
                return NULL;
            }
            return roi;
        }
    }
    (void)snprintf(reason, cap, "missing_roi:%s", name);
    return NULL;
}

static bool c2g_validate_roi_geometry(const isp_eval_roi *roi, uint32_t frame_w, uint32_t frame_h, char *reason,
                                      size_t cap)
{
    uint64_t pixels;

    if (roi->width == 0u || roi->height == 0u || (uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)frame_w ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)frame_h) {
        (void)snprintf(reason, cap, "invalid_roi:%s:out_of_bounds", roi->name);
        return false;
    }
    pixels = (uint64_t)roi->width * (uint64_t)roi->height;
    if (pixels < (uint64_t)C2G_MIN_ROI_PIXELS) {
        (void)snprintf(reason, cap, "roi_too_small:%s:min_%u_pixels", roi->name, (unsigned)C2G_MIN_ROI_PIXELS);
        return false;
    }
    if ((uint64_t)roi->width > (uint64_t)(0xFFFFFFFFu / 3u)) {
        (void)snprintf(reason, cap, "roi_too_wide:%s", roi->name);
        return false;
    }
    return true;
}

static void c2g_ref_stats_arm(const isp_eval_frame_view *ref, const isp_eval_roi *primary,
                              const isp_eval_roi *guard, c2g_ref_stats *rs)
{
    uint32_t x;
    uint32_t y;
    uint32_t dx;
    uint32_t dy;
    double detail_sq = 0.0;
    double detail_edges = 0.0;

    memset(rs, 0, sizeof(*rs));
    rs->full_luma_min = 1.0e30;
    rs->full_luma_max = -1.0e30;
    rs->guard_luma_min = 1.0e30;
    rs->guard_luma_max = -1.0e30;

    for (y = 0u; y < ref->height; ++y) {
        for (x = 0u; x < ref->width; ++x) {
            double rgb[3];
            double luma;
            double spread;

            c2g_ref_pixel(ref, x, y, rgb);
            luma = c2g_luma(rgb[0], rgb[1], rgb[2]);
            spread = c2g_spread(rgb[0], rgb[1], rgb[2]);
            if (luma < rs->full_luma_min) {
                rs->full_luma_min = luma;
            }
            if (luma > rs->full_luma_max) {
                rs->full_luma_max = luma;
            }
            rs->full_spread_sum += spread;
            if (spread > rs->full_spread_max) {
                rs->full_spread_max = spread;
            }
            rs->full_pixels += 1.0;
        }
    }

    for (dy = 0u; dy < primary->height; ++dy) {
        for (dx = 0u; dx < primary->width; ++dx) {
            double rgb[3];

            c2g_ref_pixel(ref, primary->x + dx, primary->y + dy, rgb);
            rs->primary_chroma_sum += c2g_spread(rgb[0], rgb[1], rgb[2]);
            rs->primary_pixels += 1.0;
        }
    }

    for (dy = 0u; dy < guard->height; ++dy) {
        for (dx = 0u; dx < guard->width; ++dx) {
            double rgb[3];
            double luma;

            c2g_ref_pixel(ref, guard->x + dx, guard->y + dy, rgb);
            luma = c2g_luma(rgb[0], rgb[1], rgb[2]);
            if (luma < rs->guard_luma_min) {
                rs->guard_luma_min = luma;
            }
            if (luma > rs->guard_luma_max) {
                rs->guard_luma_max = luma;
            }
            if (dx + 1u < guard->width) {
                double right[3];
                double luma_r;
                double d;

                c2g_ref_pixel(ref, guard->x + dx + 1u, guard->y + dy, right);
                luma_r = c2g_luma(right[0], right[1], right[2]);
                d = luma_r - luma;
                detail_sq += d * d;
                detail_edges += 1.0;
            }
            if (dy + 1u < guard->height) {
                double down[3];
                double luma_d;
                double d;

                c2g_ref_pixel(ref, guard->x + dx, guard->y + dy + 1u, down);
                luma_d = c2g_luma(down[0], down[1], down[2]);
                d = luma_d - luma;
                detail_sq += d * d;
                detail_edges += 1.0;
            }
        }
    }
    rs->guard_detail = detail_edges > 0.0 ? sqrt(detail_sq / detail_edges) : 0.0;
}

static int c2g_clipped_pixel(const double out_rgb[3], const double ref_rgb[3])
{
    int c;

    for (c = 0; c < 3; ++c) {
        if (out_rgb[c] <= 0.5 && ref_rgb[c] > C2G_CLIP_TARGET_MARGIN) {
            return 1;
        }
        if (out_rgb[c] >= 254.5 && ref_rgb[c] < 255.0 - C2G_CLIP_TARGET_MARGIN) {
            return 1;
        }
    }
    return 0;
}

static void c2g_accumulate_roi(const isp_eval_frame_view *ref, const isp_eval_roi *roi, const uint8_t *buf,
                               bool with_detail, c2g_roi_stats *st)
{
    uint32_t dx;
    uint32_t dy;
    double detail_sq = 0.0;
    double detail_edges = 0.0;

    for (dy = 0u; dy < roi->height; ++dy) {
        for (dx = 0u; dx < roi->width; ++dx) {
            double out_rgb[3];
            double ref_rgb[3];
            double out_luma;
            double ref_luma;
            double rgb_err;
            double d;

            c2g_buf_pixel(buf, roi->width, dx, dy, out_rgb);
            c2g_ref_pixel(ref, roi->x + dx, roi->y + dy, ref_rgb);
            out_luma = c2g_luma(out_rgb[0], out_rgb[1], out_rgb[2]);
            ref_luma = c2g_luma(ref_rgb[0], ref_rgb[1], ref_rgb[2]);
            rgb_err = (c2g_abs_double(out_rgb[0] - ref_rgb[0]) + c2g_abs_double(out_rgb[1] - ref_rgb[1]) +
                       c2g_abs_double(out_rgb[2] - ref_rgb[2])) /
                      3.0;
            d = c2g_abs_double(out_luma - ref_luma);

            st->pixels += 1.0;
            st->rgb_error_sum += rgb_err;
            st->chroma_sum += c2g_spread(out_rgb[0], out_rgb[1], out_rgb[2]);
            st->luma_error_sum += d;
            st->luma_sum += out_luma;
            st->clip_pixels += (double)c2g_clipped_pixel(out_rgb, ref_rgb);

            if (with_detail) {
                if (dx + 1u < roi->width) {
                    double right_rgb[3];
                    double right_luma;
                    double delta;

                    c2g_buf_pixel(buf, roi->width, dx + 1u, dy, right_rgb);
                    right_luma = c2g_luma(right_rgb[0], right_rgb[1], right_rgb[2]);
                    delta = right_luma - out_luma;
                    detail_sq += delta * delta;
                    detail_edges += 1.0;
                }
                if (dy + 1u < roi->height) {
                    double down_rgb[3];
                    double down_luma;
                    double delta;

                    c2g_buf_pixel(buf, roi->width, dx, dy + 1u, down_rgb);
                    down_luma = c2g_luma(down_rgb[0], down_rgb[1], down_rgb[2]);
                    delta = down_luma - out_luma;
                    detail_sq += delta * delta;
                    detail_edges += 1.0;
                }
            }
        }
    }
    if (with_detail) {
        st->luma_grad_sq = detail_sq;
        st->luma_edges = detail_edges;
    }
}

static bool c2g_convert_roi(const isp_eval_frame_view *frame, const isp_eval_roi *roi, const char *arm_name,
                            const char *roi_name, uint8_t *buf, char *reason, size_t cap)
{
    isp_eval_error local_err;
    isp_eval_status status;

    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_to_rgb8(frame, roi->x, roi->y, roi->width, roi->height, buf, roi->width * 3u,
                                    &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(reason, cap, "frame_convert_failed:%s:%s:%s", arm_name, roi_name,
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        reason[cap - 1u] = '\0';
        return false;
    }
    return true;
}

static bool c2g_process_pair(const isp_eval_frame_view *ref, const isp_eval_pair_frame *pair,
                             const isp_eval_roi *primary, const isp_eval_roi *guard, uint8_t *buf,
                             c2g_roi_stats *primary_a, c2g_roi_stats *primary_b, c2g_roi_stats *guard_a,
                             c2g_roi_stats *guard_b, char *reason, size_t cap)
{
    if (!c2g_convert_roi(&pair->a, primary, "arm_a", C2G_ROI_PRIMARY, buf, reason, cap)) {
        return false;
    }
    c2g_accumulate_roi(ref, primary, buf, false, primary_a);
    if (!c2g_convert_roi(&pair->a, guard, "arm_a", C2G_ROI_GUARD, buf, reason, cap)) {
        return false;
    }
    c2g_accumulate_roi(ref, guard, buf, true, guard_a);
    if (!c2g_convert_roi(&pair->b, primary, "arm_b", C2G_ROI_PRIMARY, buf, reason, cap)) {
        return false;
    }
    c2g_accumulate_roi(ref, primary, buf, false, primary_b);
    if (!c2g_convert_roi(&pair->b, guard, "arm_b", C2G_ROI_GUARD, buf, reason, cap)) {
        return false;
    }
    c2g_accumulate_roi(ref, guard, buf, true, guard_b);
    return true;
}

static bool c2g_worsened_lower(double a_value, double b_value, double abs_min, double rel_min)
{
    double delta = b_value - a_value;
    double threshold = c2g_max_double(abs_min, rel_min * c2g_abs_double(a_value));
    return delta >= threshold && delta > 0.0;
}

isp_eval_status isp_eval_eval_color_to_gray(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                            isp_eval_error *err)
{
    c2g_metrics metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info_a;
    isp_eval_source_info info_b;
    isp_eval_source_info ref_info;
    isp_eval_frame_view ref_view;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *primary_roi;
    const isp_eval_roi *guard_roi;
    c2g_ref_stats ref_stats;
    c2g_roi_stats primary_a;
    c2g_roi_stats primary_b;
    c2g_roi_stats guard_a;
    c2g_roi_stats guard_b;
    uint8_t *buf = NULL;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    double target_a;
    double target_b;
    double primary_chroma_a;
    double primary_chroma_b;
    double primary_luma_error_a;
    double primary_luma_error_b;
    double primary_mean_luma_a;
    double primary_mean_luma_b;
    double primary_clip_a;
    double primary_clip_b;
    double guard_target_error_a;
    double guard_target_error_b;
    double guard_luma_error_a;
    double guard_luma_error_b;
    double guard_detail_a;
    double guard_detail_b;
    double guard_clip_a;
    double guard_clip_b;
    double guard_chroma_a;
    double guard_chroma_b;
    double guard_mean_luma_a;
    double guard_mean_luma_b;
    double target_primary_chroma_mean;
    double target_guard_range;
    double target_range;
    double target_mean_spread;
    double target_error_threshold;
    bool guard_error_cost;
    bool guard_luma_cost;
    bool guard_detail_cost;
    bool guard_clip_cost;
    bool guard_cast_cost;
    bool primary_clip_cost;
    bool any_cost;
    bool chroma_neutralized;
    bool luma_regression;
    bool base_improved;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;
    uint64_t max_pixels;
    uint64_t max_bytes;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_COLOR_TO_GRAY);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!c2g_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add color_to_gray metrics");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        c2g_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    manifest = input->manifest;

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        c2g_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        c2g_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info_a.format != ISP_EVAL_PIX_NV12 || info_b.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got_a=%s:got_b=%s",
                       isp_eval_pixel_format_name(info_a.format), isp_eval_pixel_format_name(info_b.format));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }

    reason[0] = '\0';
    primary_roi = c2g_find_roi(manifest, C2G_ROI_PRIMARY, ISP_EVAL_ROI_PRIMARY, "primary", reason, sizeof(reason));
    if (primary_roi == NULL) {
        return c2g_finish_unverified(out, &metrics, reason, err);
    }
    guard_roi = c2g_find_roi(manifest, C2G_ROI_GUARD, ISP_EVAL_ROI_GUARD, "guard", reason, sizeof(reason));
    if (guard_roi == NULL) {
        return c2g_finish_unverified(out, &metrics, reason, err);
    }
    if (!c2g_validate_roi_geometry(primary_roi, info_a.width, info_a.height, reason, sizeof(reason))) {
        return c2g_finish_unverified(out, &metrics, reason, err);
    }
    if (!c2g_validate_roi_geometry(guard_roi, info_a.width, info_a.height, reason, sizeof(reason))) {
        return c2g_finish_unverified(out, &metrics, reason, err);
    }
    if (guard_roi->width < 2u && guard_roi->height < 2u) {
        return c2g_finish_unverified(out, &metrics, "roi_too_small:gray_steps:requires_adjacent_step_pairs", err);
    }

    /* Required shared neutral-gray target reference. */
    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return c2g_finish_unverified(out, &metrics, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        c2g_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "unsupported_reference:full_color:expected_ppm_single_frame:got=%s:frames=%lu",
                       isp_eval_pixel_format_name(ref_info.format), (unsigned long)ref_info.frame_count);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_info.width != info_a.width || ref_info.height != info_a.height) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "ab_mismatch:reference_dimensions:arm=%lux%lu:reference=%lux%lu",
                       (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_info.width,
                       (unsigned long)ref_info.height);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "reference_reset_failed: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "reference_read_failed: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "invalid_reference_frame: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_view.format != ISP_EVAL_PIX_RGB24 || ref_view.width != info_a.width ||
        ref_view.height != info_a.height) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "ab_mismatch:reference_frame:arm=%lux%lu:reference=%s_%lux%lu",
                       (unsigned long)info_a.width, (unsigned long)info_a.height,
                       isp_eval_pixel_format_name(ref_view.format), (unsigned long)ref_view.width,
                       (unsigned long)ref_view.height);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }

    c2g_ref_stats_arm(&ref_view, primary_roi, guard_roi, &ref_stats);
    target_range = ref_stats.full_luma_max - ref_stats.full_luma_min;
    target_mean_spread = ref_stats.full_pixels > 0.0 ? ref_stats.full_spread_sum / ref_stats.full_pixels : 0.0;
    if (target_range + C2G_EPS < C2G_TARGET_MIN_LUMA_RANGE) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "reference_degenerate:full_color:flat_target:luma_range=%.3f:min=%.1f", target_range,
                       C2G_TARGET_MIN_LUMA_RANGE);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (target_mean_spread > C2G_TARGET_NEUTRAL_MEAN_MAX + C2G_EPS ||
        ref_stats.full_spread_max > C2G_TARGET_NEUTRAL_MAX_SPREAD + C2G_EPS) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "invalid_reference:full_color:target_not_neutral:mean_spread=%.3f:max_spread=%.3f",
                       target_mean_spread, ref_stats.full_spread_max);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    target_guard_range = ref_stats.guard_luma_max - ref_stats.guard_luma_min;
    if (target_guard_range + C2G_EPS < C2G_GUARD_TARGET_MIN_RANGE) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "guard_evidence_missing:gray_steps:flat_target:luma_range=%.3f:min=%.1f", target_guard_range,
                       C2G_GUARD_TARGET_MIN_RANGE);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_stats.guard_detail + C2G_EPS < C2G_GUARD_TARGET_MIN_DETAIL) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "guard_evidence_missing:gray_steps:insufficient_target_step_detail:detail=%.4f:min=%.2f",
                       ref_stats.guard_detail, C2G_GUARD_TARGET_MIN_DETAIL);
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }
    target_primary_chroma_mean =
        ref_stats.primary_pixels > 0.0 ? ref_stats.primary_chroma_sum / ref_stats.primary_pixels : 0.0;

    max_pixels = (uint64_t)primary_roi->width * (uint64_t)primary_roi->height;
    {
        uint64_t guard_pixels = (uint64_t)guard_roi->width * (uint64_t)guard_roi->height;
        if (guard_pixels > max_pixels) {
            max_pixels = guard_pixels;
        }
    }
    max_bytes = max_pixels * 3u;
    if (max_bytes == 0u || max_bytes > (uint64_t)SIZE_MAX) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "roi conversion buffer size invalid");
    }
    buf = (uint8_t *)malloc((size_t)max_bytes);
    if (buf == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for color_to_gray roi buffer");
    }

    memset(&primary_a, 0, sizeof(primary_a));
    memset(&primary_b, 0, sizeof(primary_b));
    memset(&guard_a, 0, sizeof(guard_a));
    memset(&guard_b, 0, sizeof(guard_b));
    fail_reason[0] = '\0';

    for (;;) {
        isp_eval_pair_frame frame;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            c2g_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
            failed = true;
            break;
        }
        if (frame.is_warmup) {
            uint32_t expected = manifest->start_frame - manifest->warmup_frames + warmup_seen;
            if (scoring_seen != 0u || warmup_seen >= manifest->warmup_frames || frame.frame_index != expected) {
                (void)snprintf(fail_reason, sizeof(fail_reason),
                               "sequence_order_invalid:warmup frame_index=%lu expected=%lu scoring_seen=%lu",
                               (unsigned long)frame.frame_index, (unsigned long)expected,
                               (unsigned long)scoring_seen);
                failed = true;
                break;
            }
            ++warmup_seen;
            continue;
        }
        {
            uint32_t expected = manifest->start_frame + scoring_seen;
            if (warmup_seen != manifest->warmup_frames || scoring_seen >= manifest->frame_count ||
                frame.frame_index != expected) {
                (void)snprintf(fail_reason, sizeof(fail_reason),
                               "sequence_order_invalid:scoring frame_index=%lu expected=%lu warmup_seen=%lu/%lu",
                               (unsigned long)frame.frame_index, (unsigned long)expected,
                               (unsigned long)warmup_seen, (unsigned long)manifest->warmup_frames);
                failed = true;
                break;
            }
        }
        if (frame.a.format != ISP_EVAL_PIX_NV12 || frame.b.format != ISP_EVAL_PIX_NV12 ||
            frame.a.width != info_a.width || frame.a.height != info_a.height || frame.b.width != info_a.width ||
            frame.b.height != info_a.height) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "frame_view_mismatch:frame=%lu expected=%ux%u_nv12 got_a=%s_%ux%u got_b=%s_%ux%u",
                           (unsigned long)frame.frame_index, (unsigned)info_a.width, (unsigned)info_a.height,
                           isp_eval_pixel_format_name(frame.a.format), (unsigned)frame.a.width,
                           (unsigned)frame.a.height, isp_eval_pixel_format_name(frame.b.format),
                           (unsigned)frame.b.width, (unsigned)frame.b.height);
            failed = true;
            break;
        }
        if (frame.a.range != info_a.range || frame.a.matrix != info_a.matrix || frame.b.range != info_a.range ||
            frame.b.matrix != info_a.matrix) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "frame_metadata_mismatch:declared_range=%s:declared_matrix=%s:"
                           "a=%s/%s:b=%s/%s",
                           isp_eval_range_name(info_a.range), isp_eval_matrix_name(info_a.matrix),
                           isp_eval_range_name(frame.a.range), isp_eval_matrix_name(frame.a.matrix),
                           isp_eval_range_name(frame.b.range), isp_eval_matrix_name(frame.b.matrix));
            failed = true;
            break;
        }
        {
            isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
                ISP_EVAL_MODULE_COLOR_TO_GRAY, ISP_EVAL_REF_FULL_COLOR, &ref_view, &frame.a, NULL, NULL,
                frame.frame_index, fail_reason, sizeof(fail_reason));
            if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                failed = true;
                break;
            }
        }
        if (!c2g_process_pair(&ref_view, &frame, primary_roi, guard_roi, buf, &primary_a, &primary_b, &guard_a,
                              &guard_b, fail_reason, sizeof(fail_reason))) {
            failed = true;
            break;
        }
        processed = true;
        ++scoring_seen;
    }

    if (!failed && (scoring_seen != manifest->frame_count || warmup_seen != manifest->warmup_frames || !processed)) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "insufficient_scoring_frames:got=%lu expected=%lu warmup_got=%lu expected=%lu",
                       (unsigned long)scoring_seen, (unsigned long)manifest->frame_count,
                       (unsigned long)warmup_seen, (unsigned long)manifest->warmup_frames);
        failed = true;
    }
    free(buf);
    buf = NULL;
    if (failed) {
        return c2g_finish_unverified(out, &metrics, fail_reason, err);
    }

    target_a = primary_a.pixels > 0.0 ? primary_a.rgb_error_sum / primary_a.pixels : 0.0;
    target_b = primary_b.pixels > 0.0 ? primary_b.rgb_error_sum / primary_b.pixels : 0.0;
    primary_chroma_a = primary_a.pixels > 0.0 ? primary_a.chroma_sum / primary_a.pixels : 0.0;
    primary_chroma_b = primary_b.pixels > 0.0 ? primary_b.chroma_sum / primary_b.pixels : 0.0;
    primary_luma_error_a = primary_a.pixels > 0.0 ? primary_a.luma_error_sum / primary_a.pixels : 0.0;
    primary_luma_error_b = primary_b.pixels > 0.0 ? primary_b.luma_error_sum / primary_b.pixels : 0.0;
    primary_mean_luma_a = primary_a.pixels > 0.0 ? primary_a.luma_sum / primary_a.pixels : 0.0;
    primary_mean_luma_b = primary_b.pixels > 0.0 ? primary_b.luma_sum / primary_b.pixels : 0.0;
    primary_clip_a = primary_a.pixels > 0.0 ? 100.0 * primary_a.clip_pixels / primary_a.pixels : 0.0;
    primary_clip_b = primary_b.pixels > 0.0 ? 100.0 * primary_b.clip_pixels / primary_b.pixels : 0.0;
    guard_target_error_a = guard_a.pixels > 0.0 ? guard_a.rgb_error_sum / guard_a.pixels : 0.0;
    guard_target_error_b = guard_b.pixels > 0.0 ? guard_b.rgb_error_sum / guard_b.pixels : 0.0;
    guard_luma_error_a = guard_a.pixels > 0.0 ? guard_a.luma_error_sum / guard_a.pixels : 0.0;
    guard_luma_error_b = guard_b.pixels > 0.0 ? guard_b.luma_error_sum / guard_b.pixels : 0.0;
    guard_detail_a = guard_a.luma_edges > 0.0 ? sqrt(guard_a.luma_grad_sq / guard_a.luma_edges) : 0.0;
    guard_detail_b = guard_b.luma_edges > 0.0 ? sqrt(guard_b.luma_grad_sq / guard_b.luma_edges) : 0.0;
    guard_clip_a = guard_a.pixels > 0.0 ? 100.0 * guard_a.clip_pixels / guard_a.pixels : 0.0;
    guard_clip_b = guard_b.pixels > 0.0 ? 100.0 * guard_b.clip_pixels / guard_b.pixels : 0.0;
    guard_chroma_a = guard_a.pixels > 0.0 ? guard_a.chroma_sum / guard_a.pixels : 0.0;
    guard_chroma_b = guard_b.pixels > 0.0 ? guard_b.chroma_sum / guard_b.pixels : 0.0;
    guard_mean_luma_a = guard_a.pixels > 0.0 ? guard_a.luma_sum / guard_a.pixels : 0.0;
    guard_mean_luma_b = guard_b.pixels > 0.0 ? guard_b.luma_sum / guard_b.pixels : 0.0;

    isp_eval_metric_set_valid(metrics.target_error, target_a, target_b);
    isp_eval_metric_set_valid(metrics.primary_chroma, primary_chroma_a, primary_chroma_b);
    isp_eval_metric_set_valid(metrics.primary_luma_error, primary_luma_error_a, primary_luma_error_b);
    isp_eval_metric_set_valid(metrics.primary_mean_luma, primary_mean_luma_a, primary_mean_luma_b);
    isp_eval_metric_set_valid(metrics.primary_clip, primary_clip_a, primary_clip_b);
    isp_eval_metric_set_valid(metrics.guard_target_error, guard_target_error_a, guard_target_error_b);
    isp_eval_metric_set_valid(metrics.guard_luma_error, guard_luma_error_a, guard_luma_error_b);
    isp_eval_metric_set_valid(metrics.guard_step_detail, guard_detail_a, guard_detail_b);
    isp_eval_metric_set_valid(metrics.guard_clip, guard_clip_a, guard_clip_b);
    isp_eval_metric_set_valid(metrics.guard_chroma, guard_chroma_a, guard_chroma_b);
    isp_eval_metric_set_valid(metrics.guard_mean_luma, guard_mean_luma_a, guard_mean_luma_b);

    target_error_threshold = c2g_max_double(C2G_TARGET_ABS_MIN, C2G_TARGET_REL_MIN * c2g_abs_double(target_a));
    if (target_a - target_b >= target_error_threshold && target_a > target_b) {
        base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (target_b - target_a >= target_error_threshold && target_b > target_a) {
        base_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }
    base_improved = base_outcome == ISP_EVAL_OUTCOME_IMPROVED;

    guard_error_cost = c2g_worsened_lower(guard_target_error_a, guard_target_error_b, C2G_GUARD_ERROR_ABS,
                                          C2G_GUARD_ERROR_REL);
    guard_luma_cost = c2g_worsened_lower(guard_luma_error_a, guard_luma_error_b, C2G_GUARD_ERROR_ABS,
                                         C2G_GUARD_ERROR_REL);
    guard_detail_cost =
        guard_detail_a >= C2G_GUARD_TARGET_MIN_DETAIL &&
        (guard_detail_a - guard_detail_b) >=
            c2g_max_double(C2G_GUARD_DETAIL_LOSS_ABS, C2G_GUARD_DETAIL_LOSS_REL * guard_detail_a) &&
        guard_detail_b < guard_detail_a &&
        (ref_stats.guard_detail - guard_detail_b) >=
            c2g_max_double(C2G_GUARD_DETAIL_LOSS_ABS, C2G_GUARD_DETAIL_LOSS_REL * ref_stats.guard_detail);
    guard_clip_cost = (guard_clip_b - guard_clip_a) >= C2G_CLIP_INCREASE_PP;
    primary_clip_cost = (primary_clip_b - primary_clip_a) >= C2G_CLIP_INCREASE_PP;
    guard_cast_cost = (guard_chroma_b - guard_chroma_a) >=
                          c2g_max_double(C2G_CAST_INCREASE_ABS, C2G_CAST_INCREASE_REL * guard_chroma_a) &&
                      guard_chroma_b > guard_chroma_a;
    any_cost = guard_error_cost || guard_luma_cost || guard_detail_cost || guard_clip_cost || guard_cast_cost ||
               primary_clip_cost;

    chroma_neutralized = primary_chroma_b <= target_primary_chroma_mean + C2G_CHROMA_NEUTRAL_TOL;
    luma_regression = c2g_worsened_lower(primary_luma_error_a, primary_luma_error_b, C2G_LUMA_REGRESSION_ABS,
                                         C2G_LUMA_REGRESSION_REL);

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        c2g_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (guard_error_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " guard_target_error_increase=%.3f;",
                             guard_target_error_b - guard_target_error_a);
        }
        if (guard_luma_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " guard_luma_error_increase=%.3f;",
                             guard_luma_error_b - guard_luma_error_a);
        }
        if (guard_detail_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " guard_step_detail_loss=%.3f(A=%.3f,B=%.3f);",
                             guard_detail_a - guard_detail_b, guard_detail_a, guard_detail_b);
        }
        if (guard_clip_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " guard_clip_increase_pp=%.2f;",
                             guard_clip_b - guard_clip_a);
        }
        if (primary_clip_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " primary_clip_increase_pp=%.2f;",
                             primary_clip_b - primary_clip_a);
        }
        if (guard_cast_cost) {
            c2g_note_appendf(note, sizeof(note), &note_used, " guard_chroma_cast_increase=%.3f;",
                             guard_chroma_b - guard_chroma_a);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else {
        c2g_note_appendf(note, sizeof(note), &note_used,
                         "gray_steps_preserved: target_error=%.3f; luma_error=%.3f; step_detail=%.3f; "
                         "clip=%.2f%%; chroma_residual=%.3f; all within thresholds",
                         guard_target_error_b, guard_luma_error_b, guard_detail_b, guard_clip_b, guard_chroma_b);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (base_improved && !chroma_neutralized) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:chroma_not_neutralized");
    } else if (base_improved && luma_regression) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:luma_error_regression");
    }
    return isp_eval_module_result_finalize(out, err);
}
