/*
 * Adaptive gamma temporal output-effect evaluator (offline, output-domain only).
 *
 * Evaluates same-source NV12 A/B sequences whose scoring frames are split into
 * a dark first half and a bright second half (floor(N/2) dark frames, the rest
 * bright). Each scoring frame is compared against the external target PPM for
 * its state (ref.dark for the dark half, ref.bright for the bright half) inside
 * the named primary ROI "scene_target". The named guard ROI "flicker_guard"
 * is checked for within-state temporal flicker while the preset dark->bright
 * scene step is deliberately excluded from the flicker statistic.
 *
 * This module never reads RAW data, never claims device closed-loop
 * convergence and is not a real-time/on-device adaptive gamma implementation.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Project-empirical thresholds; frozen in docs/adaptive_gamma.md. */
#define AG_TARGET_DEGENERATE_RANGE 2.0
#define AG_TARGET_CLIP_MEAN_LOW 2.0
#define AG_TARGET_CLIP_MEAN_HIGH 253.0
#define AG_TARGET_MIN_SEPARATION_MEAN 12.0
#define AG_TARGET_MIN_SEPARATION_ABS 8.0
#define AG_TARGET_REL_FLOOR 16.0
#define AG_TARGET_ZERO_BASELINE 0.01
#define AG_TARGET_MIN_ABS_DELTA 0.02
#define AG_TARGET_MIN_REL_DELTA 0.10
#define AG_SCENE_MIN_STEP_LUMA 8.0
#define AG_OVERSHOOT_MARGIN 8.0
#define AG_OVERSHOOT_COST_PP 2.0
#define AG_OVERSHOOT_COST_REL 0.25
#define AG_CLIP_LOW 2.0
#define AG_CLIP_HIGH 253.0
#define AG_CLIP_COST_PP 2.0
#define AG_CLIP_COST_REL 0.25
#define AG_FLICKER_COST_ABS 0.5
#define AG_FLICKER_COST_REL 0.25
#define AG_FLICKER_COST_FLOOR 0.5
#define AG_LUMA_R 0.299
#define AG_LUMA_G 0.587
#define AG_LUMA_B 0.114

enum {
    M_TARGET_REL = 0,
    M_DARK_REL = 1,
    M_BRIGHT_REL = 2,
    M_TARGET_MAE = 3,
    M_SCENE_STEP = 4,
    M_FLICKER = 5,
    M_OVERSHOOT = 6,
    M_CLIP = 7,
    METRIC_COUNT = 8
};

typedef struct ag_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} ag_metric_desc;

static const ag_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "adaptive_gamma_target_rel_error", "scene_target relative luma error vs matched dark/bright target",
      ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio" },
    { "adaptive_gamma_dark_target_rel_error", "scene_target relative luma error in dark half",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio" },
    { "adaptive_gamma_bright_target_rel_error", "scene_target relative luma error in bright half",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio" },
    { "adaptive_gamma_target_luma_mae", "scene_target mean absolute luma error vs matched target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "luma code" },
    { "adaptive_gamma_scene_step_luma", "bright-half mean scene_target luma minus dark-half mean",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "luma code" },
    { "adaptive_gamma_flicker_guard_temporal_delta", "flicker_guard mean abs Y change within each stable state",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "adaptive_gamma_target_overshoot_pct", "scene_target pixels over target luma by >8.0 luma code",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "adaptive_gamma_target_clip_excess_pct", "scene_target clipped pixels where target is unclipped",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" }
};

typedef struct ag_frame_stats {
    double rel_sum;
    double mae_sum;
    double luma_sum;
    double overshoot_count;
    double clip_count;
} ag_frame_stats;

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1u] = '\0';
}

static void fmt_text(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (buf == NULL || cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    buf[cap - 1u] = '\0';
}

static void append_note(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (buf == NULL || cap == 0u || len == NULL || *len >= cap - 1u) {
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (written < 0) {
        return;
    }
    if ((size_t)written >= cap - *len) {
        *len = cap - 1u;
    } else {
        *len += (size_t)written;
    }
}

static double ag_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double ag_max(double a, double b)
{
    return a > b ? a : b;
}

static double ag_luma_rgb(const uint8_t *p)
{
    return AG_LUMA_R * (double)p[0] + AG_LUMA_G * (double)p[1] + AG_LUMA_B * (double)p[2];
}

static isp_eval_outcome ag_classify_change(double a, double b, double zero_baseline, double min_abs, double min_rel)
{
    if (a <= zero_baseline) {
        if (b - a >= min_abs) {
            return ISP_EVAL_OUTCOME_WORSE;
        }
        return ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }
    if (a - b >= min_abs && (a - b) / a >= min_rel) {
        return ISP_EVAL_OUTCOME_IMPROVED;
    }
    if (b - a >= min_abs && (b - a) / a >= min_rel) {
        return ISP_EVAL_OUTCOME_WORSE;
    }
    return ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
}

static bool ag_add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT])
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, k_metric_desc[i].id, k_metric_desc[i].label,
                                                    k_metric_desc[i].role, k_metric_desc[i].direction,
                                                    k_metric_desc[i].unit);
        if (slots[i] == NULL) {
            return false;
        }
    }
    return true;
}

static void ag_mark_all_invalid(isp_eval_metric_result *slots[METRIC_COUNT], const char *reason)
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        if (slots[i] != NULL) {
            isp_eval_metric_set_invalid(slots[i], reason);
        }
    }
}

static isp_eval_status ag_finish_unverified(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                            const char *reason, isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    ag_mark_all_invalid(slots, text);
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    append_note(note, sizeof(note), &used, "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status ag_hard_fail(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                    const char *reason, isp_eval_error *err, isp_eval_status status)
{
    isp_eval_error local_err;

    ag_mark_all_invalid(slots, reason);
    isp_eval_module_result_set_unverified(out, reason);
    {
        char note[ISP_EVAL_REASON_MAX];
        size_t used = 0u;
        note[0] = '\0';
        append_note(note, sizeof(note), &used, "not_measured: %s", reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    }
    isp_eval_error_clear(&local_err);
    (void)isp_eval_module_result_finalize(out, &local_err);
    return isp_eval_error_set(err, status, reason);
}

static void ag_copy_source_error(char *dst, size_t cap, const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        fmt_text(dst, cap, "%s", local_err->message);
    } else {
        fmt_text(dst, cap, "%s", isp_eval_status_name(status));
    }
}

static bool ag_roi_pixel_count(const isp_eval_roi *roi, size_t *out_pixels)
{
    uint64_t pixels;

    if (roi->width == 0u || roi->height == 0u) {
        return false;
    }
    if (roi->width > UINT32_MAX / 3u) {
        return false;
    }
    pixels = (uint64_t)roi->width * (uint64_t)roi->height;
    if (pixels == 0u || pixels > (uint64_t)(SIZE_MAX / 3u)) {
        return false;
    }
    *out_pixels = (size_t)pixels;
    return true;
}

static bool ag_load_reference_rgb(const isp_eval_eval_input *input, isp_eval_ref_kind kind, uint32_t arm_width,
                                  uint32_t arm_height, const isp_eval_roi *roi, uint8_t *rgb_out, char *reason,
                                  size_t reason_cap, isp_eval_error *local_err,
                                  isp_eval_frame_view *view_out)
{
    const char *kind_name = isp_eval_ref_kind_name(kind);
    char avail_reason[ISP_EVAL_REASON_MAX];
    isp_eval_source *src;
    isp_eval_source_info info;
    isp_eval_frame_view view;
    isp_eval_status status;
    uint32_t stride;

    if (!isp_eval_ref_available(input, kind, avail_reason, sizeof(avail_reason))) {
        copy_text(reason, reason_cap, avail_reason);
        return false;
    }
    src = input->refs[kind];
    if (src == NULL) {
        fmt_text(reason, reason_cap, "reference_not_opened:%s", kind_name);
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_get_info(src, &info, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_info_failed:%s:%s", kind_name,
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    if (info.format != ISP_EVAL_PIX_RGB24) {
        fmt_text(reason, reason_cap, "reference_format_invalid:%s:expected_ppm_rgb24:got=%s", kind_name,
                 isp_eval_pixel_format_name(info.format));
        return false;
    }
    if (info.frame_count != 1u) {
        fmt_text(reason, reason_cap, "reference_sequence_invalid:%s:expected_1_frame:got=%lu", kind_name,
                 (unsigned long)info.frame_count);
        return false;
    }
    if (info.width != arm_width || info.height != arm_height) {
        fmt_text(reason, reason_cap, "reference_dimension_mismatch:%s:expected=%lux%lu:got=%lux%lu", kind_name,
                 (unsigned long)arm_width, (unsigned long)arm_height, (unsigned long)info.width,
                 (unsigned long)info.height);
        return false;
    }
    if (info.range != ISP_EVAL_RANGE_FULL || info.matrix != ISP_EVAL_MATRIX_RGB) {
        fmt_text(reason, reason_cap, "reference_format_invalid:%s:expected_full_rgb", kind_name);
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_reset(src, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_reset_failed:%s:%s", kind_name,
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_next(src, &view, local_err);
    if (status == ISP_EVAL_EOF) {
        fmt_text(reason, reason_cap, "reference_read_failed:%s:unexpected_eof", kind_name);
        return false;
    }
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_read_failed:%s:%s", kind_name,
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_frame_validate(&view, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "invalid_reference_frame:%s:%s", kind_name,
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    if (view.format != ISP_EVAL_PIX_RGB24 || view.width != arm_width || view.height != arm_height) {
        fmt_text(reason, reason_cap, "reference_frame_mismatch:%s:expected=%s %lux%lu:got=%s %lux%lu", kind_name,
                 isp_eval_pixel_format_name(ISP_EVAL_PIX_RGB24), (unsigned long)arm_width,
                 (unsigned long)arm_height, isp_eval_pixel_format_name(view.format), (unsigned long)view.width,
                 (unsigned long)view.height);
        return false;
    }
    if (view_out != NULL) {
        *view_out = view;
    }
    stride = (uint32_t)(roi->width * 3u);
    isp_eval_error_clear(local_err);
    status = isp_eval_frame_to_rgb8(&view, roi->x, roi->y, roi->width, roi->height, rgb_out, stride, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_convert_failed:%s:%s", kind_name,
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    return true;
}

static void ag_target_stats(const uint8_t *rgb, size_t pixels, double *mean_luma, double *min_luma, double *max_luma)
{
    double sum = 0.0;
    double mn = 0.0;
    double mx = 0.0;
    size_t p;

    for (p = 0u; p < pixels; ++p) {
        double l = ag_luma_rgb(rgb + p * 3u);
        if (p == 0u) {
            mn = l;
            mx = l;
        } else {
            if (l < mn) {
                mn = l;
            }
            if (l > mx) {
                mx = l;
            }
        }
        sum += l;
    }
    *mean_luma = pixels > 0u ? sum / (double)pixels : 0.0;
    *min_luma = mn;
    *max_luma = mx;
}

static double ag_mean_abs_luma_diff(const uint8_t *rgb_dark, const uint8_t *rgb_bright, size_t pixels)
{
    double sum = 0.0;
    size_t p;

    for (p = 0u; p < pixels; ++p) {
        double ld = ag_luma_rgb(rgb_dark + p * 3u);
        double lb = ag_luma_rgb(rgb_bright + p * 3u);
        sum += ag_abs(lb - ld);
    }
    return pixels > 0u ? sum / (double)pixels : 0.0;
}

static void ag_measure_scene(const uint8_t *out_rgb, const uint8_t *tgt_rgb, size_t pixels, ag_frame_stats *st)
{
    size_t p;

    memset(st, 0, sizeof(*st));
    for (p = 0u; p < pixels; ++p) {
        const uint8_t *o = out_rgb + p * 3u;
        const uint8_t *t = tgt_rgb + p * 3u;
        double lo = ag_luma_rgb(o);
        double lt = ag_luma_rgb(t);
        double diff = ag_abs(lo - lt);
        double denom = lt > AG_TARGET_REL_FLOOR ? lt : AG_TARGET_REL_FLOOR;

        st->rel_sum += diff / denom;
        st->mae_sum += diff;
        st->luma_sum += lo;
        if (lo > lt + AG_OVERSHOOT_MARGIN) {
            st->overshoot_count += 1.0;
        }
        if ((lo <= AG_CLIP_LOW || lo >= AG_CLIP_HIGH) && lt > AG_CLIP_LOW && lt < AG_CLIP_HIGH) {
            st->clip_count += 1.0;
        }
    }
}

static void ag_guard_prev_init(const isp_eval_frame_view *frame, const isp_eval_roi *roi, uint8_t *prev)
{
    uint32_t row;
    size_t offset = 0u;

    for (row = 0u; row < roi->height; ++row) {
        const uint8_t *src = frame->data[0] + (size_t)(roi->y + row) * (size_t)frame->stride[0] + (size_t)roi->x;
        memcpy(prev + offset, src, (size_t)roi->width);
        offset += (size_t)roi->width;
    }
}

static double ag_guard_flicker_update(const isp_eval_frame_view *frame, const isp_eval_roi *roi, uint8_t *prev)
{
    uint32_t row;
    uint32_t col;
    size_t offset = 0u;
    double sum = 0.0;

    for (row = 0u; row < roi->height; ++row) {
        const uint8_t *src = frame->data[0] + (size_t)(roi->y + row) * (size_t)frame->stride[0] + (size_t)roi->x;
        for (col = 0u; col < roi->width; ++col) {
            double cur = (double)src[col];
            double diff = cur - (double)prev[offset];
            sum += diff < 0.0 ? -diff : diff;
            prev[offset] = src[col];
            ++offset;
        }
    }
    return sum;
}

static bool ag_frame_view_matches(const isp_eval_frame_view *view, const isp_eval_source_info *info)
{
    return view->format == ISP_EVAL_PIX_NV12 && view->width == info->width && view->height == info->height &&
           view->range == info->range && view->matrix == info->matrix;
}

isp_eval_status isp_eval_eval_adaptive_gamma(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                             isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *scene_roi;
    const isp_eval_roi *flicker_roi;
    isp_eval_metric_result *slots[METRIC_COUNT];
    uint8_t *dark_rgb = NULL;
    uint8_t *bright_rgb = NULL;
    isp_eval_frame_view dark_ref_view;
    isp_eval_frame_view bright_ref_view;
    uint8_t *out_rgb = NULL;
    uint8_t *prev_a = NULL;
    uint8_t *prev_b = NULL;
    size_t primary_pixels = 0u;
    size_t guard_pixels = 0u;
    uint32_t dark_count;
    uint32_t bright_count;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    uint32_t dark_transitions = 0u;
    uint32_t bright_transitions = 0u;
    int prev_state = -1;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;
    double total_rel_a = 0.0;
    double total_rel_b = 0.0;
    double total_mae_a = 0.0;
    double total_mae_b = 0.0;
    double total_over_a = 0.0;
    double total_over_b = 0.0;
    double total_clip_a = 0.0;
    double total_clip_b = 0.0;
    double dark_rel_a = 0.0;
    double dark_rel_b = 0.0;
    double bright_rel_a = 0.0;
    double bright_rel_b = 0.0;
    double dark_luma_a = 0.0;
    double dark_luma_b = 0.0;
    double bright_luma_a = 0.0;
    double bright_luma_b = 0.0;
    double flicker_sum_a = 0.0;
    double flicker_sum_b = 0.0;
    double flicker_samples = 0.0;
    double target_dark_mean;
    double target_dark_min;
    double target_dark_max;
    double target_bright_mean;
    double target_bright_min;
    double target_bright_max;
    double target_mean_abs_diff;
    double total_samples;
    double dark_samples;
    double bright_samples;
    double overall_a;
    double overall_b;
    double dark_a;
    double dark_b;
    double bright_a;
    double bright_b;
    double mae_a;
    double mae_b;
    double scene_step_a;
    double scene_step_b;
    double flicker_a = 0.0;
    double flicker_b = 0.0;
    double overshoot_a;
    double overshoot_b;
    double clip_a;
    double clip_b;
    bool flicker_valid;
    char flicker_reason[ISP_EVAL_REASON_MAX];
    bool flicker_cost;
    bool overshoot_cost;
    bool clip_cost;
    bool any_cost;
    isp_eval_outcome base_outcome;
    isp_eval_outcome dark_status;
    isp_eval_outcome bright_status;
    size_t i;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_ADAPTIVE_GAMMA);
    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!ag_add_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add adaptive_gamma metrics");
    }
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        ag_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
        return ag_finish_unverified(out, slots, fail_reason, err);
    }
    manifest = input->manifest;
    if (manifest == NULL) {
        return ag_finish_unverified(out, slots, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        ag_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
        return ag_finish_unverified(out, slots, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        fmt_text(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info.format));
        return ag_finish_unverified(out, slots, fail_reason, err);
    }
    if (manifest->frame_count < 2u) {
        fmt_text(fail_reason, sizeof(fail_reason), "insufficient_frames:frame_count=%lu<2",
                 (unsigned long)manifest->frame_count);
        return ag_finish_unverified(out, slots, fail_reason, err);
    }

    scene_roi = isp_eval_manifest_find_roi(manifest, "scene_target");
    if (scene_roi == NULL) {
        return ag_finish_unverified(out, slots, "missing_roi:scene_target", err);
    }
    if (scene_roi->role != ISP_EVAL_ROI_PRIMARY) {
        return ag_finish_unverified(out, slots, "roi_role_invalid:scene_target:expected_primary", err);
    }
    flicker_roi = isp_eval_manifest_find_roi(manifest, "flicker_guard");
    if (flicker_roi == NULL) {
        return ag_finish_unverified(out, slots, "missing_roi:flicker_guard", err);
    }
    if (flicker_roi->role != ISP_EVAL_ROI_GUARD) {
        return ag_finish_unverified(out, slots, "roi_role_invalid:flicker_guard:expected_guard", err);
    }
    if (!ag_roi_pixel_count(scene_roi, &primary_pixels)) {
        return ag_finish_unverified(out, slots, "roi_overflow:scene_target", err);
    }
    if (!ag_roi_pixel_count(flicker_roi, &guard_pixels)) {
        return ag_finish_unverified(out, slots, "roi_overflow:flicker_guard", err);
    }
    memset(&dark_ref_view, 0, sizeof(dark_ref_view));
    memset(&bright_ref_view, 0, sizeof(bright_ref_view));

    dark_rgb = (uint8_t *)malloc(primary_pixels * 3u);
    bright_rgb = (uint8_t *)malloc(primary_pixels * 3u);
    out_rgb = (uint8_t *)malloc(primary_pixels * 3u);
    prev_a = (uint8_t *)malloc(guard_pixels);
    prev_b = (uint8_t *)malloc(guard_pixels);
    if (dark_rgb == NULL || bright_rgb == NULL || out_rgb == NULL || prev_a == NULL || prev_b == NULL) {
        free(dark_rgb);
        free(bright_rgb);
        free(out_rgb);
        free(prev_a);
        free(prev_b);
        return ag_hard_fail(out, slots, "no_memory:failed to allocate adaptive_gamma buffers", err,
                            ISP_EVAL_ERR_NO_MEMORY);
    }

    fail_reason[0] = '\0';
    if (!ag_load_reference_rgb(input, ISP_EVAL_REF_DARK, info.width, info.height, scene_roi, dark_rgb, fail_reason,
                               sizeof(fail_reason), &local_err, &dark_ref_view)) {
        failed = true;
    }
    if (!failed &&
        !ag_load_reference_rgb(input, ISP_EVAL_REF_BRIGHT, info.width, info.height, scene_roi, bright_rgb, fail_reason,
                               sizeof(fail_reason), &local_err, &bright_ref_view)) {
        failed = true;
    }
    if (!failed) {
        ag_target_stats(dark_rgb, primary_pixels, &target_dark_mean, &target_dark_min, &target_dark_max);
        if (target_dark_max - target_dark_min < AG_TARGET_DEGENERATE_RANGE) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:dark:flat_target:range=%.2f<%.2f",
                     target_dark_max - target_dark_min, AG_TARGET_DEGENERATE_RANGE);
            failed = true;
        } else if (target_dark_mean <= AG_TARGET_CLIP_MEAN_LOW || target_dark_mean >= AG_TARGET_CLIP_MEAN_HIGH) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:dark:clipped_target:mean=%.2f",
                     target_dark_mean);
            failed = true;
        }
    }
    if (!failed) {
        ag_target_stats(bright_rgb, primary_pixels, &target_bright_mean, &target_bright_min, &target_bright_max);
        if (target_bright_max - target_bright_min < AG_TARGET_DEGENERATE_RANGE) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:bright:flat_target:range=%.2f<%.2f",
                     target_bright_max - target_bright_min, AG_TARGET_DEGENERATE_RANGE);
            failed = true;
        } else if (target_bright_mean <= AG_TARGET_CLIP_MEAN_LOW || target_bright_mean >= AG_TARGET_CLIP_MEAN_HIGH) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:bright:clipped_target:mean=%.2f",
                     target_bright_mean);
            failed = true;
        }
    }
    if (!failed) {
        target_mean_abs_diff = ag_mean_abs_luma_diff(dark_rgb, bright_rgb, primary_pixels);
        if (target_bright_mean - target_dark_mean < AG_TARGET_MIN_SEPARATION_MEAN ||
            target_mean_abs_diff < AG_TARGET_MIN_SEPARATION_ABS) {
            fmt_text(fail_reason, sizeof(fail_reason),
                     "references_not_distinguishable:dark_bright:bright_mean=%.2f:dark_mean=%.2f:mean_abs_diff=%.2f",
                     target_bright_mean, target_dark_mean, target_mean_abs_diff);
            failed = true;
        }
    }

    dark_count = manifest->frame_count / 2u;
    bright_count = manifest->frame_count - dark_count;

    while (!failed) {
        isp_eval_pair_frame frame;
        int state;
        const uint8_t *tgt_rgb;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            ag_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
            failed = true;
            break;
        }

        if (frame.is_warmup) {
            uint32_t expected = manifest->start_frame - manifest->warmup_frames + warmup_seen;
            if (scoring_seen != 0u || warmup_seen >= manifest->warmup_frames || frame.frame_index != expected) {
                fmt_text(fail_reason, sizeof(fail_reason),
                         "sequence_order_invalid:warmup frame_index=%lu expected=%lu scoring_seen=%lu",
                         (unsigned long)frame.frame_index, (unsigned long)expected, (unsigned long)scoring_seen);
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
                fmt_text(fail_reason, sizeof(fail_reason),
                         "sequence_order_invalid:scoring frame_index=%lu expected=%lu warmup_seen=%lu/%lu",
                         (unsigned long)frame.frame_index, (unsigned long)expected,
                         (unsigned long)warmup_seen, (unsigned long)manifest->warmup_frames);
                failed = true;
                break;
            }
        }
        if (!ag_frame_view_matches(&frame.a, &info) || !ag_frame_view_matches(&frame.b, &info)) {
            fmt_text(fail_reason, sizeof(fail_reason),
                     "frame_view_mismatch:frame=%lu expected=%s %ux%u %s/%s got_a=%s %ux%u %s/%s got_b=%s %ux%u %s/%s",
                     (unsigned long)frame.frame_index, isp_eval_pixel_format_name(ISP_EVAL_PIX_NV12),
                     (unsigned)info.width, (unsigned)info.height, isp_eval_range_name(info.range),
                     isp_eval_matrix_name(info.matrix), isp_eval_pixel_format_name(frame.a.format),
                     (unsigned)frame.a.width, (unsigned)frame.a.height, isp_eval_range_name(frame.a.range),
                     isp_eval_matrix_name(frame.a.matrix), isp_eval_pixel_format_name(frame.b.format),
                     (unsigned)frame.b.width, (unsigned)frame.b.height, isp_eval_range_name(frame.b.range),
                     isp_eval_matrix_name(frame.b.matrix));
            failed = true;
            break;
        }
        {
            char identity_reason[ISP_EVAL_REASON_MAX];
            isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
                ISP_EVAL_MODULE_ADAPTIVE_GAMMA, ISP_EVAL_REF_DARK, &dark_ref_view, &frame.a, NULL, NULL,
                frame.frame_index, identity_reason, sizeof(identity_reason));
            if (trc != ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                trc = isp_eval_target_ref_check_frames(
                    ISP_EVAL_MODULE_ADAPTIVE_GAMMA, ISP_EVAL_REF_BRIGHT, &bright_ref_view, &frame.a, NULL, NULL,
                    frame.frame_index, identity_reason, sizeof(identity_reason));
            }
            if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                copy_text(fail_reason, sizeof(fail_reason), identity_reason);
                failed = true;
                break;
            }
        }

        state = scoring_seen < dark_count ? 0 : 1;
        tgt_rgb = state == 0 ? dark_rgb : bright_rgb;

        {
            ag_frame_stats stat_a;
            ag_frame_stats stat_b;
            uint32_t scene_stride = (uint32_t)(scene_roi->width * 3u);

            isp_eval_error_clear(&local_err);
            status = isp_eval_frame_to_rgb8(&frame.a, scene_roi->x, scene_roi->y, scene_roi->width,
                                            scene_roi->height, out_rgb, scene_stride, &local_err);
            if (status != ISP_EVAL_OK) {
                fmt_text(fail_reason, sizeof(fail_reason), "frame_convert_failed:arm_a frame %lu: %s",
                         (unsigned long)frame.frame_index,
                         local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
                failed = true;
                break;
            }
            ag_measure_scene(out_rgb, tgt_rgb, primary_pixels, &stat_a);

            isp_eval_error_clear(&local_err);
            status = isp_eval_frame_to_rgb8(&frame.b, scene_roi->x, scene_roi->y, scene_roi->width,
                                            scene_roi->height, out_rgb, scene_stride, &local_err);
            if (status != ISP_EVAL_OK) {
                fmt_text(fail_reason, sizeof(fail_reason), "frame_convert_failed:arm_b frame %lu: %s",
                         (unsigned long)frame.frame_index,
                         local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
                failed = true;
                break;
            }
            ag_measure_scene(out_rgb, tgt_rgb, primary_pixels, &stat_b);

            total_rel_a += stat_a.rel_sum;
            total_rel_b += stat_b.rel_sum;
            total_mae_a += stat_a.mae_sum;
            total_mae_b += stat_b.mae_sum;
            total_over_a += stat_a.overshoot_count;
            total_over_b += stat_b.overshoot_count;
            total_clip_a += stat_a.clip_count;
            total_clip_b += stat_b.clip_count;
            if (state == 0) {
                dark_rel_a += stat_a.rel_sum;
                dark_rel_b += stat_b.rel_sum;
                dark_luma_a += stat_a.luma_sum;
                dark_luma_b += stat_b.luma_sum;
            } else {
                bright_rel_a += stat_a.rel_sum;
                bright_rel_b += stat_b.rel_sum;
                bright_luma_a += stat_a.luma_sum;
                bright_luma_b += stat_b.luma_sum;
            }
        }

        if (state == prev_state) {
            flicker_sum_a += ag_guard_flicker_update(&frame.a, flicker_roi, prev_a);
            flicker_sum_b += ag_guard_flicker_update(&frame.b, flicker_roi, prev_b);
            flicker_samples += (double)guard_pixels;
            if (state == 0) {
                ++dark_transitions;
            } else {
                ++bright_transitions;
            }
        } else {
            ag_guard_prev_init(&frame.a, flicker_roi, prev_a);
            ag_guard_prev_init(&frame.b, flicker_roi, prev_b);
            prev_state = state;
        }
        ++scoring_seen;
    }

    if (!failed && (scoring_seen != manifest->frame_count || warmup_seen != manifest->warmup_frames)) {
        fmt_text(fail_reason, sizeof(fail_reason),
                 "insufficient_scoring_frames:got=%lu expected=%lu warmup_got=%lu expected=%lu",
                 (unsigned long)scoring_seen, (unsigned long)manifest->frame_count, (unsigned long)warmup_seen,
                 (unsigned long)manifest->warmup_frames);
        failed = true;
    }

    free(dark_rgb);
    free(bright_rgb);
    free(out_rgb);
    free(prev_a);
    free(prev_b);

    if (failed) {
        return ag_finish_unverified(out, slots, fail_reason, err);
    }

    total_samples = (double)scoring_seen * (double)primary_pixels;
    dark_samples = (double)dark_count * (double)primary_pixels;
    bright_samples = (double)bright_count * (double)primary_pixels;
    overall_a = total_rel_a / total_samples;
    overall_b = total_rel_b / total_samples;
    dark_a = dark_rel_a / dark_samples;
    dark_b = dark_rel_b / dark_samples;
    bright_a = bright_rel_a / bright_samples;
    bright_b = bright_rel_b / bright_samples;
    mae_a = total_mae_a / total_samples;
    mae_b = total_mae_b / total_samples;
    scene_step_a = bright_luma_a / bright_samples - dark_luma_a / dark_samples;
    scene_step_b = bright_luma_b / bright_samples - dark_luma_b / dark_samples;

    if (scene_step_a < AG_SCENE_MIN_STEP_LUMA) {
        fmt_text(fail_reason, sizeof(fail_reason), "scene_not_triggered:bright_minus_dark_luma=%.2f<%.2f",
                 scene_step_a, AG_SCENE_MIN_STEP_LUMA);
        return ag_finish_unverified(out, slots, fail_reason, err);
    }

    flicker_valid = (dark_transitions > 0u && bright_transitions > 0u && flicker_samples > 0.0);
    flicker_reason[0] = '\0';
    if (flicker_valid) {
        flicker_a = flicker_sum_a / flicker_samples;
        flicker_b = flicker_sum_b / flicker_samples;
    } else {
        fmt_text(flicker_reason, sizeof(flicker_reason), "insufficient_stable_pairs:dark=%lu,bright=%lu",
                 (unsigned long)dark_transitions, (unsigned long)bright_transitions);
    }
    overshoot_a = total_over_a / total_samples * 100.0;
    overshoot_b = total_over_b / total_samples * 100.0;
    clip_a = total_clip_a / total_samples * 100.0;
    clip_b = total_clip_b / total_samples * 100.0;

    isp_eval_metric_set_valid(slots[M_TARGET_REL], overall_a, overall_b);
    isp_eval_metric_set_valid(slots[M_DARK_REL], dark_a, dark_b);
    isp_eval_metric_set_valid(slots[M_BRIGHT_REL], bright_a, bright_b);
    isp_eval_metric_set_valid(slots[M_TARGET_MAE], mae_a, mae_b);
    isp_eval_metric_set_valid(slots[M_SCENE_STEP], scene_step_a, scene_step_b);
    if (flicker_valid) {
        isp_eval_metric_set_valid(slots[M_FLICKER], flicker_a, flicker_b);
    } else {
        isp_eval_metric_set_invalid(slots[M_FLICKER], flicker_reason);
    }
    isp_eval_metric_set_valid(slots[M_OVERSHOOT], overshoot_a, overshoot_b);
    isp_eval_metric_set_valid(slots[M_CLIP], clip_a, clip_b);

    base_outcome = ag_classify_change(overall_a, overall_b, AG_TARGET_ZERO_BASELINE, AG_TARGET_MIN_ABS_DELTA,
                                      AG_TARGET_MIN_REL_DELTA);
    dark_status = ag_classify_change(dark_a, dark_b, AG_TARGET_ZERO_BASELINE, AG_TARGET_MIN_ABS_DELTA,
                                     AG_TARGET_MIN_REL_DELTA);
    bright_status = ag_classify_change(bright_a, bright_b, AG_TARGET_ZERO_BASELINE, AG_TARGET_MIN_ABS_DELTA,
                                       AG_TARGET_MIN_REL_DELTA);

    flicker_cost = false;
    if (flicker_valid) {
        double delta = flicker_b - flicker_a;
        flicker_cost = delta >= AG_FLICKER_COST_ABS &&
                       delta >= AG_FLICKER_COST_REL * ag_max(flicker_a, AG_FLICKER_COST_FLOOR);
    }
    overshoot_cost = (overshoot_b - overshoot_a) >= AG_OVERSHOOT_COST_PP &&
                     (overshoot_b - overshoot_a) >=
                         AG_OVERSHOOT_COST_REL * ag_max(overshoot_a, AG_OVERSHOOT_COST_PP);
    clip_cost = (clip_b - clip_a) >= AG_CLIP_COST_PP &&
                (clip_b - clip_a) >= AG_CLIP_COST_REL * ag_max(clip_a, AG_CLIP_COST_PP);
    any_cost = flicker_cost || overshoot_cost || clip_cost;

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        append_note(note, sizeof(note), &note_used, "side_effect_cost:");
        if (flicker_cost) {
            append_note(note, sizeof(note), &note_used, " flicker_guard_temporal_delta=%.3f->%.3f(>=%.2f Y code);",
                        flicker_a, flicker_b, AG_FLICKER_COST_ABS);
        }
        if (overshoot_cost) {
            append_note(note, sizeof(note), &note_used, " target_overshoot=%.1f%%->%.1f%%;", overshoot_a,
                        overshoot_b);
        }
        if (clip_cost) {
            append_note(note, sizeof(note), &note_used, " target_clip_excess=%.1f%%->%.1f%%;", clip_a, clip_b);
        }
        if (!flicker_valid) {
            append_note(note, sizeof(note), &note_used, " flicker_not_assessed:%s;", flicker_reason);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!flicker_valid) {
        fmt_text(note, sizeof(note), "flicker_guard_not_measured: %s; overshoot/clip checked (not clean)",
                 flicker_reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    } else {
        fmt_text(note, sizeof(note),
                 "flicker_guard_stable: temporal_delta=%.3f->%.3f(<%.2f Y code); overshoot=%.1f%%->%.1f%%(<%.1fpp); "
                 "clip=%.1f%%->%.1f%%(<%.1fpp)",
                 flicker_a, flicker_b, AG_FLICKER_COST_ABS, overshoot_a, overshoot_b, AG_OVERSHOOT_COST_PP, clip_a,
                 clip_b, AG_CLIP_COST_PP);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (!flicker_valid) {
        fmt_text(fail_reason, sizeof(fail_reason),
                 "insufficient_frames:scoring_frames=%lu;need>=2_frames_per_scene_state", (unsigned long)scoring_seen);
        isp_eval_module_result_set_unverified(out, fail_reason);
    } else if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED &&
               (dark_status == ISP_EVAL_OUTCOME_WORSE || bright_status == ISP_EVAL_OUTCOME_WORSE)) {
        fmt_text(fail_reason, sizeof(fail_reason),
                 "anti_misjudgment:state_tradeoff:dark=%.4f->%.4f bright=%.4f->%.4f", dark_a, dark_b, bright_a,
                 bright_b);
        isp_eval_module_result_set_unverified(out, fail_reason);
    }

    return isp_eval_module_result_finalize(out, err);
}
