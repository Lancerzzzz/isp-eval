/*
 * Temperature compensation temporal output-effect evaluator (offline,
 * output-domain only, no real temperature measurement or device loop).
 *
 * Evaluates same-source NV12 A/B sequences ordered cold->hot. Scoring frames
 * are split into a cold first half and a hot second half (floor(N/2) cold
 * frames, the rest hot). Every scoring frame is compared with the external
 * stable target PPM (ref.full_color) inside the named primary ROI
 * "scene_target". Cold->hot mean RGB drift and target RGB error are compared
 * between A and B, and the named guard ROI "color_guard" checks for added
 * color cast, chroma error/desaturation, luma/black-level error, clipping,
 * detail loss and cold->hot guard drift.
 *
 * source_frames / exposure_group / arm_*_config are trace metadata only and
 * are never interpreted as temperature values; the manifest cold->hot frame
 * order is taken as declared. Pixel values are never converted to degrees C.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Project-empirical thresholds; frozen in docs/temperature_compensation.md. */
#define TC_TARGET_DEGENERATE_RANGE 2.0
#define TC_TARGET_CLIP_MEAN_LOW 2.0
#define TC_TARGET_CLIP_MEAN_HIGH 253.0
#define TC_MIN_DRIFT_EVIDENCE 2.0
#define TC_ERROR_ZERO_BASELINE 0.25
#define TC_ERROR_MIN_ABS_DELTA 0.5
#define TC_ERROR_MIN_REL_DELTA 0.10
#define TC_DRIFT_ZERO_BASELINE 0.25
#define TC_DRIFT_MIN_ABS_DELTA 0.75
#define TC_DRIFT_MIN_REL_DELTA 0.15
#define TC_CAST_COST_ABS 1.5
#define TC_CAST_COST_REL 0.25
#define TC_CHROMA_COST_ABS 2.0
#define TC_CHROMA_COST_REL 0.20
#define TC_LUMA_COST_ABS 2.0
#define TC_LUMA_COST_REL 0.20
#define TC_DETAIL_MIN_BASE 1.0
#define TC_DETAIL_COST_ABS 0.5
#define TC_DETAIL_COST_REL 0.20
#define TC_CLIP_LOW 1.0
#define TC_CLIP_HIGH 254.0
#define TC_CLIP_COST_PP 2.0
#define TC_GUARD_DRIFT_COST_ABS 1.5
#define TC_GUARD_DRIFT_COST_REL 0.25
#define TC_LUMA_R 0.299
#define TC_LUMA_G 0.587
#define TC_LUMA_B 0.114

enum {
    M_TARGET_RGB_ERROR = 0,
    M_COLD_HOT_DRIFT = 1,
    M_GUARD_COLOR_CAST = 2,
    M_GUARD_CHROMA_ERROR = 3,
    M_GUARD_LUMA_ERROR = 4,
    M_GUARD_CLIP = 5,
    M_GUARD_DETAIL = 6,
    M_GUARD_COLD_HOT_DRIFT = 7,
    METRIC_COUNT = 8
};

typedef struct tc_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} tc_metric_desc;

static const tc_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "temperature_target_rgb_error", "scene_target RGB MAE vs stable full_color target",
      ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "RGB code" },
    { "temperature_cold_hot_drift", "scene_target cold-half to hot-half mean RGB drift",
      ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "RGB code" },
    { "color_guard_color_cast", "color_guard chroma channel-imbalance deviation from target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "RGB code" },
    { "color_guard_chroma_error", "color_guard chroma magnitude error vs target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "RGB code" },
    { "color_guard_luma_error", "color_guard luma error vs target", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "luma code" },
    { "color_guard_clip_pct", "color_guard clipped pixels where target is unclipped",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "color_guard_detail_gradient", "color_guard RMS neighbour luma gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_HIGHER_IS_BETTER, "luma code" },
    { "color_guard_cold_hot_drift", "color_guard cold-half to hot-half mean RGB drift",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "RGB code" }
};

typedef struct tc_guard_frame {
    double cast_sum;
    double chroma_err_sum;
    double luma_err_sum;
    double clip_count;
    double detail_sq;
    double rgb_sum[3];
} tc_guard_frame;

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

static double tc_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double tc_max(double a, double b)
{
    return a > b ? a : b;
}

static double tc_luma_rgb(const uint8_t *p)
{
    return TC_LUMA_R * (double)p[0] + TC_LUMA_G * (double)p[1] + TC_LUMA_B * (double)p[2];
}

static double tc_chroma_rgb(const uint8_t *p)
{
    double r = (double)p[0];
    double g = (double)p[1];
    double b = (double)p[2];
    double mx = r > g ? r : g;
    double mn = r < g ? r : g;

    if (b > mx) {
        mx = b;
    }
    if (b < mn) {
        mn = b;
    }
    return mx - mn;
}

static isp_eval_outcome tc_classify_change(double a, double b, double zero_baseline, double min_abs, double min_rel)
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

static bool tc_add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT])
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

static void tc_mark_all_invalid(isp_eval_metric_result *slots[METRIC_COUNT], const char *reason)
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        if (slots[i] != NULL) {
            isp_eval_metric_set_invalid(slots[i], reason);
        }
    }
}

static isp_eval_status tc_finish_unverified(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                            const char *reason, isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    tc_mark_all_invalid(slots, text);
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    append_note(note, sizeof(note), &used, "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status tc_hard_fail(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                    const char *reason, isp_eval_error *err, isp_eval_status status)
{
    isp_eval_error local_err;

    tc_mark_all_invalid(slots, reason);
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

static void tc_copy_source_error(char *dst, size_t cap, const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        fmt_text(dst, cap, "%s", local_err->message);
    } else {
        fmt_text(dst, cap, "%s", isp_eval_status_name(status));
    }
}

static bool tc_roi_pixel_count(const isp_eval_roi *roi, size_t *out_pixels)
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

static bool tc_load_reference_rgb(const isp_eval_eval_input *input, uint32_t arm_width, uint32_t arm_height,
                                  const isp_eval_roi *primary_roi, uint8_t *primary_rgb,
                                  const isp_eval_roi *guard_roi, uint8_t *guard_rgb, char *reason, size_t reason_cap,
                                  isp_eval_error *local_err, isp_eval_frame_view *view_out)
{
    char avail_reason[ISP_EVAL_REASON_MAX];
    isp_eval_source *src;
    isp_eval_source_info info;
    isp_eval_frame_view view;
    isp_eval_status status;
    uint32_t primary_stride;
    uint32_t guard_stride;

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, avail_reason, sizeof(avail_reason))) {
        copy_text(reason, reason_cap, avail_reason);
        return false;
    }
    src = input->refs[ISP_EVAL_REF_FULL_COLOR];
    if (src == NULL) {
        copy_text(reason, reason_cap, "reference_not_opened:full_color");
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_get_info(src, &info, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_info_failed:full_color:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    if (info.format != ISP_EVAL_PIX_RGB24) {
        fmt_text(reason, reason_cap, "reference_format_invalid:full_color:expected_ppm_rgb24:got=%s",
                 isp_eval_pixel_format_name(info.format));
        return false;
    }
    if (info.frame_count != 1u) {
        fmt_text(reason, reason_cap, "reference_sequence_invalid:full_color:expected_1_frame:got=%lu",
                 (unsigned long)info.frame_count);
        return false;
    }
    if (info.width != arm_width || info.height != arm_height) {
        fmt_text(reason, reason_cap,
                 "reference_dimension_mismatch:full_color:expected=%lux%lu:got=%lux%lu", (unsigned long)arm_width,
                 (unsigned long)arm_height, (unsigned long)info.width, (unsigned long)info.height);
        return false;
    }
    if (info.range != ISP_EVAL_RANGE_FULL || info.matrix != ISP_EVAL_MATRIX_RGB) {
        fmt_text(reason, reason_cap, "reference_format_invalid:full_color:expected_full_rgb");
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_reset(src, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_reset_failed:full_color:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_source_next(src, &view, local_err);
    if (status == ISP_EVAL_EOF) {
        copy_text(reason, reason_cap, "reference_read_failed:full_color:unexpected_eof");
        return false;
    }
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_read_failed:full_color:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    isp_eval_error_clear(local_err);
    status = isp_eval_frame_validate(&view, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "invalid_reference_frame:full_color:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    if (view.format != ISP_EVAL_PIX_RGB24 || view.width != arm_width || view.height != arm_height) {
        fmt_text(reason, reason_cap,
                 "reference_frame_mismatch:full_color:expected=%s %lux%lu:got=%s %lux%lu",
                 isp_eval_pixel_format_name(ISP_EVAL_PIX_RGB24), (unsigned long)arm_width,
                 (unsigned long)arm_height, isp_eval_pixel_format_name(view.format), (unsigned long)view.width,
                 (unsigned long)view.height);
        return false;
    }
    if (view_out != NULL) {
        *view_out = view;
    }
    primary_stride = (uint32_t)(primary_roi->width * 3u);
    isp_eval_error_clear(local_err);
    status = isp_eval_frame_to_rgb8(&view, primary_roi->x, primary_roi->y, primary_roi->width, primary_roi->height,
                                    primary_rgb, primary_stride, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_convert_failed:full_color:scene_target:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    guard_stride = (uint32_t)(guard_roi->width * 3u);
    isp_eval_error_clear(local_err);
    status = isp_eval_frame_to_rgb8(&view, guard_roi->x, guard_roi->y, guard_roi->width, guard_roi->height,
                                    guard_rgb, guard_stride, local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, reason_cap, "reference_convert_failed:full_color:color_guard:%s",
                 local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status));
        return false;
    }
    return true;
}

static void tc_target_stats(const uint8_t *rgb, size_t pixels, double *mean_luma, double *max_channel_range)
{
    double sum_luma = 0.0;
    double min_c[3] = { 255.0, 255.0, 255.0 };
    double max_c[3] = { 0.0, 0.0, 0.0 };
    size_t p;
    size_t c;
    double range = 0.0;

    for (p = 0u; p < pixels; ++p) {
        const uint8_t *px = rgb + p * 3u;
        sum_luma += tc_luma_rgb(px);
        for (c = 0u; c < 3u; ++c) {
            double v = (double)px[c];
            if (v < min_c[c]) {
                min_c[c] = v;
            }
            if (v > max_c[c]) {
                max_c[c] = v;
            }
        }
    }
    for (c = 0u; c < 3u; ++c) {
        double r = max_c[c] - min_c[c];
        if (r > range) {
            range = r;
        }
    }
    *mean_luma = pixels > 0u ? sum_luma / (double)pixels : 0.0;
    *max_channel_range = range;
}

static double tc_accumulate_scene(const uint8_t *out_rgb, const uint8_t *tgt_rgb, size_t pixels, double sum_rgb[3])
{
    double err_sum = 0.0;
    size_t p;

    for (p = 0u; p < pixels; ++p) {
        const uint8_t *o = out_rgb + p * 3u;
        const uint8_t *t = tgt_rgb + p * 3u;
        sum_rgb[0] += (double)o[0];
        sum_rgb[1] += (double)o[1];
        sum_rgb[2] += (double)o[2];
        err_sum += (tc_abs((double)o[0] - (double)t[0]) + tc_abs((double)o[1] - (double)t[1]) +
                    tc_abs((double)o[2] - (double)t[2])) /
                   3.0;
    }
    return err_sum;
}

static void tc_measure_guard_frame(const uint8_t *out_rgb, const uint8_t *tgt_rgb, uint32_t width, uint32_t height,
                                   tc_guard_frame *st)
{
    uint32_t y;
    uint32_t x;
    size_t row_bytes = (size_t)width * 3u;

    memset(st, 0, sizeof(*st));
    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            const uint8_t *o = out_rgb + (size_t)y * row_bytes + (size_t)x * 3u;
            const uint8_t *t = tgt_rgb + (size_t)y * row_bytes + (size_t)x * 3u;
            double lo = tc_luma_rgb(o);
            double lt = tc_luma_rgb(t);
            double co = tc_chroma_rgb(o);
            double ct = tc_chroma_rgb(t);
            double rg_o = (double)o[0] - (double)o[1];
            double bg_o = (double)o[2] - (double)o[1];
            double rg_t = (double)t[0] - (double)t[1];
            double bg_t = (double)t[2] - (double)t[1];

            st->cast_sum += (tc_abs(rg_o - rg_t) + tc_abs(bg_o - bg_t)) / 2.0;
            st->chroma_err_sum += tc_abs(co - ct);
            st->luma_err_sum += tc_abs(lo - lt);
            if ((lo <= TC_CLIP_LOW || lo >= TC_CLIP_HIGH) && lt > TC_CLIP_LOW && lt < TC_CLIP_HIGH) {
                st->clip_count += 1.0;
            }
            st->rgb_sum[0] += (double)o[0];
            st->rgb_sum[1] += (double)o[1];
            st->rgb_sum[2] += (double)o[2];
            if (x + 1u < width) {
                double dn = tc_luma_rgb(o + 3u);
                double d = dn - lo;
                st->detail_sq += d * d;
            }
            if (y + 1u < height) {
                double dn = tc_luma_rgb(o + row_bytes);
                double d = dn - lo;
                st->detail_sq += d * d;
            }
        }
    }
}

static bool tc_frame_view_matches(const isp_eval_frame_view *view, const isp_eval_source_info *info)
{
    return view->format == ISP_EVAL_PIX_NV12 && view->width == info->width && view->height == info->height &&
           view->range == info->range && view->matrix == info->matrix;
}

static double tc_detail_edge_count(uint32_t width, uint32_t height)
{
    double w = (double)width;
    double h = (double)height;

    return (w > 1.0 ? (w - 1.0) * h : 0.0) + (h > 1.0 ? w * (h - 1.0) : 0.0);
}

isp_eval_status isp_eval_eval_temperature_compensation(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                       isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *scene_roi;
    const isp_eval_roi *guard_roi;
    isp_eval_metric_result *slots[METRIC_COUNT];
    uint8_t *primary_tgt_rgb = NULL;
    uint8_t *guard_tgt_rgb = NULL;
    uint8_t *work_rgb = NULL;
    isp_eval_frame_view ref_view;
    size_t primary_pixels = 0u;
    size_t guard_pixels = 0u;
    size_t max_pixels;
    uint32_t cold_count;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;
    double target_mean_luma;
    double target_channel_range;
    double target_err_sum[2] = { 0.0, 0.0 };
    double scene_sum[2][2][3];
    double guard_sum[2][2][3];
    double cast_sum[2] = { 0.0, 0.0 };
    double chroma_err_sum[2] = { 0.0, 0.0 };
    double luma_err_sum[2] = { 0.0, 0.0 };
    double clip_sum[2] = { 0.0, 0.0 };
    double detail_sq_sum[2] = { 0.0, 0.0 };
    double detail_edge_samples = 0.0;
    double primary_samples;
    double guard_samples;
    double cold_primary_samples;
    double hot_primary_samples;
    double cold_guard_samples;
    double hot_guard_samples;
    double target_err[2];
    double drift[2] = { 0.0, 0.0 };
    double guard_drift[2] = { 0.0, 0.0 };
    double cast_err[2];
    double chroma_err[2];
    double luma_err[2];
    double clip_pct[2];
    double detail[2];
    isp_eval_outcome err_status;
    isp_eval_outcome drift_status;
    isp_eval_outcome outcome;
    bool mixed_outcome = false;
    bool cast_cost;
    bool chroma_cost;
    bool luma_cost;
    bool detail_cost;
    bool clip_cost;
    bool guard_drift_cost;
    bool any_cost;
    double detail_loss_abs;
    double detail_loss_rel = 0.0;
    size_t i;
    int arm;
    int state;
    size_t c;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION);
    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!tc_add_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add temperature_compensation metrics");
    }
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        tc_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
        return tc_finish_unverified(out, slots, fail_reason, err);
    }
    manifest = input->manifest;
    if (manifest == NULL) {
        return tc_finish_unverified(out, slots, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        tc_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
        return tc_finish_unverified(out, slots, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        fmt_text(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info.format));
        return tc_finish_unverified(out, slots, fail_reason, err);
    }
    if (manifest->frame_count < 2u) {
        fmt_text(fail_reason, sizeof(fail_reason), "insufficient_frames:frame_count=%lu<2",
                 (unsigned long)manifest->frame_count);
        return tc_finish_unverified(out, slots, fail_reason, err);
    }

    scene_roi = isp_eval_manifest_find_roi(manifest, "scene_target");
    if (scene_roi == NULL) {
        return tc_finish_unverified(out, slots, "missing_roi:scene_target", err);
    }
    if (scene_roi->role != ISP_EVAL_ROI_PRIMARY) {
        return tc_finish_unverified(out, slots, "roi_role_invalid:scene_target:expected_primary", err);
    }
    guard_roi = isp_eval_manifest_find_roi(manifest, "color_guard");
    if (guard_roi == NULL) {
        return tc_finish_unverified(out, slots, "missing_roi:color_guard", err);
    }
    if (guard_roi->role != ISP_EVAL_ROI_GUARD) {
        return tc_finish_unverified(out, slots, "roi_role_invalid:color_guard:expected_guard", err);
    }
    if (!tc_roi_pixel_count(scene_roi, &primary_pixels)) {
        return tc_finish_unverified(out, slots, "roi_overflow:scene_target", err);
    }
    if (!tc_roi_pixel_count(guard_roi, &guard_pixels)) {
        return tc_finish_unverified(out, slots, "roi_overflow:color_guard", err);
    }
    max_pixels = primary_pixels > guard_pixels ? primary_pixels : guard_pixels;
    memset(&ref_view, 0, sizeof(ref_view));

    primary_tgt_rgb = (uint8_t *)malloc(primary_pixels * 3u);
    guard_tgt_rgb = (uint8_t *)malloc(guard_pixels * 3u);
    work_rgb = (uint8_t *)malloc(max_pixels * 3u);
    if (primary_tgt_rgb == NULL || guard_tgt_rgb == NULL || work_rgb == NULL) {
        free(primary_tgt_rgb);
        free(guard_tgt_rgb);
        free(work_rgb);
        return tc_hard_fail(out, slots, "no_memory:failed to allocate temperature_compensation buffers", err,
                            ISP_EVAL_ERR_NO_MEMORY);
    }

    fail_reason[0] = '\0';
    if (!tc_load_reference_rgb(input, info.width, info.height, scene_roi, primary_tgt_rgb, guard_roi, guard_tgt_rgb,
                               fail_reason, sizeof(fail_reason), &local_err, &ref_view)) {
        failed = true;
    }
    if (!failed) {
        tc_target_stats(primary_tgt_rgb, primary_pixels, &target_mean_luma, &target_channel_range);
        if (target_channel_range < TC_TARGET_DEGENERATE_RANGE) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:full_color:flat_target:range=%.2f<%.2f",
                     target_channel_range, TC_TARGET_DEGENERATE_RANGE);
            failed = true;
        } else if (target_mean_luma <= TC_TARGET_CLIP_MEAN_LOW || target_mean_luma >= TC_TARGET_CLIP_MEAN_HIGH) {
            fmt_text(fail_reason, sizeof(fail_reason), "degenerate_reference:full_color:clipped_target:mean=%.2f",
                     target_mean_luma);
            failed = true;
        }
    }

    cold_count = manifest->frame_count / 2u;
    memset(scene_sum, 0, sizeof(scene_sum));
    memset(guard_sum, 0, sizeof(guard_sum));

    while (!failed) {
        isp_eval_pair_frame frame;
        double frame_detail_edges;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            tc_copy_source_error(fail_reason, sizeof(fail_reason), &local_err, status);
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
        if (!tc_frame_view_matches(&frame.a, &info) || !tc_frame_view_matches(&frame.b, &info)) {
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
                ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION, ISP_EVAL_REF_FULL_COLOR, &ref_view, &frame.a, NULL, NULL,
                frame.frame_index, identity_reason, sizeof(identity_reason));
            if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                copy_text(fail_reason, sizeof(fail_reason), identity_reason);
                failed = true;
                break;
            }
        }

        state = scoring_seen < cold_count ? 0 : 1;
        frame_detail_edges = tc_detail_edge_count(guard_roi->width, guard_roi->height);
        detail_edge_samples += frame_detail_edges;

        for (arm = 0; arm < 2; ++arm) {
            const isp_eval_frame_view *view = arm == 0 ? &frame.a : &frame.b;
            const char *arm_name = arm == 0 ? "arm_a" : "arm_b";
            tc_guard_frame gst;
            uint32_t primary_stride = (uint32_t)(scene_roi->width * 3u);
            uint32_t guard_stride = (uint32_t)(guard_roi->width * 3u);

            isp_eval_error_clear(&local_err);
            status = isp_eval_frame_to_rgb8(view, scene_roi->x, scene_roi->y, scene_roi->width, scene_roi->height,
                                            work_rgb, primary_stride, &local_err);
            if (status != ISP_EVAL_OK) {
                fmt_text(fail_reason, sizeof(fail_reason), "frame_convert_failed:%s frame %lu: %s", arm_name,
                         (unsigned long)frame.frame_index,
                         local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
                failed = true;
                break;
            }
            target_err_sum[arm] +=
                tc_accumulate_scene(work_rgb, primary_tgt_rgb, primary_pixels, scene_sum[arm][state]);

            isp_eval_error_clear(&local_err);
            status = isp_eval_frame_to_rgb8(view, guard_roi->x, guard_roi->y, guard_roi->width, guard_roi->height,
                                            work_rgb, guard_stride, &local_err);
            if (status != ISP_EVAL_OK) {
                fmt_text(fail_reason, sizeof(fail_reason), "frame_convert_failed:%s frame %lu: %s", arm_name,
                         (unsigned long)frame.frame_index,
                         local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
                failed = true;
                break;
            }
            tc_measure_guard_frame(work_rgb, guard_tgt_rgb, guard_roi->width, guard_roi->height, &gst);
            cast_sum[arm] += gst.cast_sum;
            chroma_err_sum[arm] += gst.chroma_err_sum;
            luma_err_sum[arm] += gst.luma_err_sum;
            clip_sum[arm] += gst.clip_count;
            detail_sq_sum[arm] += gst.detail_sq;
            guard_sum[arm][state][0] += gst.rgb_sum[0];
            guard_sum[arm][state][1] += gst.rgb_sum[1];
            guard_sum[arm][state][2] += gst.rgb_sum[2];
        }
        if (failed) {
            break;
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

    free(primary_tgt_rgb);
    free(guard_tgt_rgb);
    free(work_rgb);

    if (failed) {
        return tc_finish_unverified(out, slots, fail_reason, err);
    }

    primary_samples = (double)scoring_seen * (double)primary_pixels;
    guard_samples = (double)scoring_seen * (double)guard_pixels;
    cold_primary_samples = (double)cold_count * (double)primary_pixels;
    hot_primary_samples = (double)(scoring_seen - cold_count) * (double)primary_pixels;
    cold_guard_samples = (double)cold_count * (double)guard_pixels;
    hot_guard_samples = (double)(scoring_seen - cold_count) * (double)guard_pixels;

    for (arm = 0; arm < 2; ++arm) {
        double cold_mean[3];
        double hot_mean[3];
        double gcold[3];
        double ghot[3];

        target_err[arm] = target_err_sum[arm] / primary_samples;
        drift[arm] = 0.0;
        guard_drift[arm] = 0.0;
        for (c = 0u; c < 3u; ++c) {
            cold_mean[c] = scene_sum[arm][0][c] / cold_primary_samples;
            hot_mean[c] = scene_sum[arm][1][c] / hot_primary_samples;
            drift[arm] += tc_abs(hot_mean[c] - cold_mean[c]);
            gcold[c] = guard_sum[arm][0][c] / cold_guard_samples;
            ghot[c] = guard_sum[arm][1][c] / hot_guard_samples;
            guard_drift[arm] += tc_abs(ghot[c] - gcold[c]);
        }
        drift[arm] /= 3.0;
        guard_drift[arm] /= 3.0;
        cast_err[arm] = cast_sum[arm] / guard_samples;
        chroma_err[arm] = chroma_err_sum[arm] / guard_samples;
        luma_err[arm] = luma_err_sum[arm] / guard_samples;
        clip_pct[arm] = clip_sum[arm] / guard_samples * 100.0;
        detail[arm] = detail_edge_samples > 0.0 ? sqrt(detail_sq_sum[arm] / detail_edge_samples) : 0.0;
    }

    if (drift[0] < TC_MIN_DRIFT_EVIDENCE) {
        fmt_text(fail_reason, sizeof(fail_reason), "no_measurable_drift:cold_hot_drift=%.3f<%.2f", drift[0],
                 TC_MIN_DRIFT_EVIDENCE);
        return tc_finish_unverified(out, slots, fail_reason, err);
    }

    isp_eval_metric_set_valid(slots[M_TARGET_RGB_ERROR], target_err[0], target_err[1]);
    isp_eval_metric_set_valid(slots[M_COLD_HOT_DRIFT], drift[0], drift[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_COLOR_CAST], cast_err[0], cast_err[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_CHROMA_ERROR], chroma_err[0], chroma_err[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_LUMA_ERROR], luma_err[0], luma_err[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_CLIP], clip_pct[0], clip_pct[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_DETAIL], detail[0], detail[1]);
    isp_eval_metric_set_valid(slots[M_GUARD_COLD_HOT_DRIFT], guard_drift[0], guard_drift[1]);

    err_status = tc_classify_change(target_err[0], target_err[1], TC_ERROR_ZERO_BASELINE, TC_ERROR_MIN_ABS_DELTA,
                                    TC_ERROR_MIN_REL_DELTA);
    drift_status = tc_classify_change(drift[0], drift[1], TC_DRIFT_ZERO_BASELINE, TC_DRIFT_MIN_ABS_DELTA,
                                      TC_DRIFT_MIN_REL_DELTA);

    cast_cost = (cast_err[1] - cast_err[0]) >= TC_CAST_COST_ABS &&
                (cast_err[1] - cast_err[0]) >= TC_CAST_COST_REL * tc_max(cast_err[0], 1.0);
    chroma_cost = (chroma_err[1] - chroma_err[0]) >= TC_CHROMA_COST_ABS &&
                  (chroma_err[1] - chroma_err[0]) >= TC_CHROMA_COST_REL * tc_max(chroma_err[0], 1.0);
    luma_cost = (luma_err[1] - luma_err[0]) >= TC_LUMA_COST_ABS &&
                (luma_err[1] - luma_err[0]) >= TC_LUMA_COST_REL * tc_max(luma_err[0], 1.0);
    detail_loss_abs = detail[0] - detail[1];
    if (detail[0] > 0.0) {
        detail_loss_rel = detail_loss_abs / detail[0];
    }
    detail_cost = detail[0] >= TC_DETAIL_MIN_BASE && detail_loss_abs >= TC_DETAIL_COST_ABS &&
                  detail_loss_rel >= TC_DETAIL_COST_REL;
    clip_cost = (clip_pct[1] - clip_pct[0]) >= TC_CLIP_COST_PP;
    guard_drift_cost = (guard_drift[1] - guard_drift[0]) >= TC_GUARD_DRIFT_COST_ABS &&
                       (guard_drift[1] - guard_drift[0]) >=
                           TC_GUARD_DRIFT_COST_REL * tc_max(guard_drift[0], 1.0);
    any_cost = cast_cost || chroma_cost || luma_cost || detail_cost || clip_cost || guard_drift_cost;

    if (err_status == ISP_EVAL_OUTCOME_IMPROVED && drift_status == ISP_EVAL_OUTCOME_IMPROVED) {
        outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (err_status == ISP_EVAL_OUTCOME_WORSE || drift_status == ISP_EVAL_OUTCOME_WORSE) {
        if ((err_status == ISP_EVAL_OUTCOME_IMPROVED && drift_status == ISP_EVAL_OUTCOME_WORSE) ||
            (err_status == ISP_EVAL_OUTCOME_WORSE && drift_status == ISP_EVAL_OUTCOME_IMPROVED)) {
            outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
            mixed_outcome = true;
        } else {
            outcome = ISP_EVAL_OUTCOME_WORSE;
        }
    } else {
        outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        append_note(note, sizeof(note), &note_used, "side_effect_cost:");
        if (cast_cost) {
            append_note(note, sizeof(note), &note_used, " color_guard_color_cast=%.2f->%.2f;", cast_err[0],
                        cast_err[1]);
        }
        if (chroma_cost) {
            append_note(note, sizeof(note), &note_used, " color_guard_chroma_error=%.2f->%.2f;", chroma_err[0],
                        chroma_err[1]);
        }
        if (luma_cost) {
            append_note(note, sizeof(note), &note_used, " color_guard_luma_error=%.2f->%.2f;", luma_err[0],
                        luma_err[1]);
        }
        if (detail_cost) {
            append_note(note, sizeof(note), &note_used, " guard_detail_loss=%.1f%%(A=%.2f B=%.2f);",
                        detail_loss_rel * 100.0, detail[0], detail[1]);
        }
        if (clip_cost) {
            append_note(note, sizeof(note), &note_used, " guard_clip=%.1f%%->%.1f%%;", clip_pct[0], clip_pct[1]);
        }
        if (guard_drift_cost) {
            append_note(note, sizeof(note), &note_used, " guard_cold_hot_drift=%.2f->%.2f;", guard_drift[0],
                        guard_drift[1]);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else {
        fmt_text(note, sizeof(note),
                 "color_guard_clean: cast=%.2f->%.2f; chroma_err=%.2f->%.2f; luma_err=%.2f->%.2f; "
                 "detail_loss=%.1f%%(<%.0f%%); clip=%.1f%%->%.1f%%(<%.1fpp); guard_drift=%.2f->%.2f",
                 cast_err[0], cast_err[1], chroma_err[0], chroma_err[1], luma_err[0], luma_err[1],
                 detail_loss_rel * 100.0, TC_DETAIL_COST_REL * 100.0, clip_pct[0], clip_pct[1], TC_CLIP_COST_PP,
                 guard_drift[0], guard_drift[1]);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = outcome;
    if (mixed_outcome) {
        fmt_text(fail_reason, sizeof(fail_reason), "conflicting_target_metrics:target_rgb_error=%s,cold_hot_drift=%s",
                 isp_eval_outcome_name(err_status), isp_eval_outcome_name(drift_status));
        isp_eval_module_result_set_unverified(out, fail_reason);
    }

    return isp_eval_module_result_finalize(out, err);
}
