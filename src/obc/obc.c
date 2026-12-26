/*
 * OBC (optical black correction) output-effect evaluator.
 *
 * Evaluates same-source single-frame NV12 A/B outputs only. It never reads
 * RAW data or claims to measure RAW channel offsets; all statistics are on
 * the declared output NV12 Y/UV code planes.
 *
 * Primary ROI "black" is the dark-field region. Its mean Y code is compared
 * against the nominal black code of the declared frame range (limited: 16,
 * full: 0). Guard ROI "shadows" is a near-black resolvable step target used
 * to detect black clipping, dark-layer loss, and whole-image darkening.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Project-empirical thresholds; frozen in docs/obc.md. */
#define OBC_DARK_FIELD_MAX_ABOVE_BLACK 48.0
#define OBC_ZERO_BASELINE_BIAS 0.5
#define OBC_TARGET_MIN_ABS_DELTA 1.0
#define OBC_TARGET_MIN_REL_DELTA 0.10
#define OBC_UNDERSHOOT_COST_ABS 1.0
#define OBC_UNDERSHOOT_COST_DELTA 0.5
#define OBC_SHADOW_CLIP_INCREASE_PP 3.0
#define OBC_COLOR_CAST_COST_DELTA 1.5
#define OBC_SHADOW_MIN_DETAIL 0.5
#define OBC_SHADOW_DETAIL_COST_ABS 0.10
#define OBC_SHADOW_DETAIL_COST_REL 0.10
#define OBC_SHADOW_DETAIL_WORSE_ABS 0.15
#define OBC_SHADOW_DETAIL_WORSE_REL 0.20
#define OBC_EXCESS_DARKEN_COST_CODE 1.5
#define OBC_EXCESS_DARKEN_WORSE_CODE 3.0

enum {
    M_BLACK_BIAS = 0,
    M_BLACK_MEAN = 1,
    M_BLACK_UNDERSHOOT = 2,
    M_BLACK_COLOR_CAST = 3,
    M_SHADOW_CLIP = 4,
    M_SHADOW_DETAIL = 5,
    M_SHADOW_MEAN = 6,
    METRIC_COUNT = 7
};

typedef struct obc_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} obc_metric_desc;

static const obc_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "obc_black_bias_code", "black ROI mean Y deviation from nominal black", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "obc_black_mean_luma", "black ROI mean output Y", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
      "Y code" },
    { "obc_black_undershoot", "black ROI mean Y below nominal black", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "obc_black_color_cast", "black ROI chroma deviation from neutral", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "chroma code" },
    { "obc_shadow_clip_pct", "shadow guard black-clipped pixels", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "obc_shadow_detail_gradient", "shadow guard resolvable step gradient (RMS)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code" },
    { "obc_shadow_mean_luma", "shadow guard mean output Y", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
      "Y code" }
};

typedef struct obc_black_stats {
    double mean_y;
    double mean_u;
    double mean_v;
    double color_cast;
} obc_black_stats;

typedef struct obc_shadow_stats {
    double mean_y;
    double detail_rms;
    double clip_pct;
} obc_shadow_stats;

typedef struct obc_arm_stats {
    obc_black_stats black;
    obc_shadow_stats shadow;
} obc_arm_stats;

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

static double obc_dabs(double v)
{
    return v < 0.0 ? -v : v;
}

/* Small Newton iteration sqrt so the module stays libm-free. */
static double obc_sqrt(double value)
{
    double x;
    int i;

    if (!(value > 0.0)) {
        return 0.0;
    }
    x = value > 1.0 ? value : 1.0;
    for (i = 0; i < 60; ++i) {
        double next = 0.5 * (x + value / x);
        if (next == x) {
            break;
        }
        x = next;
    }
    return x;
}

static double obc_nominal_black(isp_eval_yuv_range range)
{
    return range == ISP_EVAL_RANGE_LIMITED ? 16.0 : 0.0;
}

static bool obc_shadow_is_clipped(uint8_t y, isp_eval_yuv_range range)
{
    if (range == ISP_EVAL_RANGE_LIMITED) {
        return y <= 16u;
    }
    return y == 0u;
}

static void measure_black_roi(const isp_eval_frame_view *frame, const isp_eval_roi *roi, obc_black_stats *out)
{
    double sum_y = 0.0;
    double sum_u = 0.0;
    double sum_v = 0.0;
    double cast_u;
    double cast_v;
    uint64_t count = 0u;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;
        const uint8_t *yrow = frame->data[0] + (size_t)gy * (size_t)frame->stride[0] + (size_t)roi->x;
        for (dx = 0u; dx < roi->width; ++dx) {
            uint32_t gx = roi->x + dx;
            const uint8_t *uv = frame->data[1] + (size_t)(gy / 2u) * (size_t)frame->stride[1] +
                                (size_t)(gx / 2u) * 2u;
            sum_y += (double)yrow[dx];
            sum_u += (double)uv[0];
            sum_v += (double)uv[1];
            ++count;
        }
    }
    out->mean_y = sum_y / (double)count;
    out->mean_u = sum_u / (double)count;
    out->mean_v = sum_v / (double)count;
    cast_u = obc_dabs(out->mean_u - 128.0);
    cast_v = obc_dabs(out->mean_v - 128.0);
    out->color_cast = cast_u > cast_v ? cast_u : cast_v;
}

static void measure_shadow_roi(const isp_eval_frame_view *frame, const isp_eval_roi *roi, obc_shadow_stats *out)
{
    double sum_y = 0.0;
    double sq_diff = 0.0;
    double edge_count = 0.0;
    uint64_t clip_count = 0u;
    uint64_t pixel_count = 0u;
    uint32_t dy;
    uint32_t dx;

    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;
        const uint8_t *row = frame->data[0] + (size_t)gy * (size_t)frame->stride[0] + (size_t)roi->x;
        const uint8_t *next_row = NULL;
        if (dy + 1u < roi->height) {
            next_row = frame->data[0] + (size_t)(gy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
        }
        for (dx = 0u; dx < roi->width; ++dx) {
            uint8_t yv = row[dx];
            sum_y += (double)yv;
            ++pixel_count;
            if (obc_shadow_is_clipped(yv, frame->range)) {
                ++clip_count;
            }
            if (dx + 1u < roi->width) {
                double d = (double)yv - (double)row[dx + 1u];
                sq_diff += d * d;
                edge_count += 1.0;
            }
            if (next_row != NULL) {
                double d = (double)yv - (double)next_row[dx];
                sq_diff += d * d;
                edge_count += 1.0;
            }
        }
    }
    out->mean_y = sum_y / (double)pixel_count;
    out->clip_pct = (double)clip_count / (double)pixel_count * 100.0;
    out->detail_rms = edge_count > 0.0 ? obc_sqrt(sq_diff / edge_count) : 0.0;
}

static double obc_roi_edge_count(const isp_eval_roi *roi)
{
    double edges = 0.0;

    if (roi->width > 1u) {
        edges += (double)(roi->width - 1u) * (double)roi->height;
    }
    if (roi->height > 1u) {
        edges += (double)roi->width * (double)(roi->height - 1u);
    }
    return edges;
}

static bool obc_add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT])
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

static void obc_mark_all_invalid(isp_eval_metric_result *slots[METRIC_COUNT], const char *reason)
{
    size_t i;
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], text);
    }
}

static isp_eval_status obc_finish_unverified(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                             const char *reason, isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    obc_mark_all_invalid(slots, text);
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    append_note(note, sizeof(note), &used, "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static void obc_copy_source_error(char *dst, size_t cap, const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        fmt_text(dst, cap, "%s", local_err->message);
    } else {
        fmt_text(dst, cap, "%s", isp_eval_status_name(status));
    }
}

isp_eval_status isp_eval_eval_obc(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *black_roi;
    const isp_eval_roi *shadows_roi;
    isp_eval_metric_result *slots[METRIC_COUNT];
    obc_arm_stats stats_a;
    obc_arm_stats stats_b;
    char reason[ISP_EVAL_REASON_MAX];
    char guard_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used;
    bool guard_present;
    bool guard_ok;
    size_t i;
    double nominal;
    double bias_a;
    double bias_b;
    double undershoot_a;
    double undershoot_b;
    double cast_a;
    double cast_b;
    double clip_a_pct;
    double clip_b_pct;
    double detail_a = 0.0;
    double detail_b = 0.0;
    double shadow_mean_a = 0.0;
    double shadow_mean_b = 0.0;
    double black_drop;
    double shadow_drop;
    double excess_darkening = 0.0;
    double detail_loss_abs = 0.0;
    double detail_loss_rel = 0.0;
    bool undershoot_cost;
    bool clip_cost;
    bool cast_cost;
    bool detail_cost;
    bool detail_worse;
    bool excess_cost;
    bool excess_worse;
    bool any_cost;
    bool severe;
    isp_eval_outcome outcome;
    double dark_max;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_OBC);
    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!obc_add_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add obc metrics");
    }
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        obc_copy_source_error(reason, sizeof(reason), &local_err, status);
        return obc_finish_unverified(out, slots, reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return obc_finish_unverified(out, slots, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        obc_copy_source_error(reason, sizeof(reason), &local_err, status);
        return obc_finish_unverified(out, slots, reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info.format));
        return obc_finish_unverified(out, slots, reason, err);
    }
    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        fmt_text(reason, sizeof(reason),
                 "unsupported_sequence:frame_count=%lu:warmup_frames=%lu:obc_evaluates_single_scoring_frame",
                 (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return obc_finish_unverified(out, slots, reason, err);
    }

    black_roi = isp_eval_manifest_find_roi(manifest, "black");
    if (black_roi == NULL) {
        return obc_finish_unverified(out, slots, "missing_roi:black", err);
    }
    if (black_roi->role != ISP_EVAL_ROI_PRIMARY) {
        return obc_finish_unverified(out, slots, "roi_role_invalid:black:expected_primary", err);
    }

    shadows_roi = isp_eval_manifest_find_roi(manifest, "shadows");
    guard_reason[0] = '\0';
    guard_present = false;
    if (shadows_roi == NULL) {
        copy_text(guard_reason, sizeof(guard_reason), "missing_roi:shadows");
    } else if (shadows_roi->role != ISP_EVAL_ROI_GUARD) {
        copy_text(guard_reason, sizeof(guard_reason), "roi_role_invalid:shadows:expected_guard");
    } else if (obc_roi_edge_count(shadows_roi) <= 0.0) {
        copy_text(guard_reason, sizeof(guard_reason), "no_shadow_evidence:guard_too_small");
        guard_present = true;
    } else {
        guard_present = true;
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_EOF) {
            copy_text(reason, sizeof(reason), "sequence_eof:no_scoring_frame");
        } else {
            obc_copy_source_error(reason, sizeof(reason), &local_err, status);
        }
        return obc_finish_unverified(out, slots, reason, err);
    }
    if (pair.is_warmup) {
        return obc_finish_unverified(out, slots, "unsupported_sequence:warmup_frame_not_scoring", err);
    }
    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12 ||
        pair.a.width != info.width || pair.a.height != info.height || pair.b.width != info.width ||
        pair.b.height != info.height) {
        fmt_text(reason, sizeof(reason),
                 "frame_view_mismatch:expected=%ux%u nv12 got_a=%s %ux%u got_b=%s %ux%u",
                 (unsigned)info.width, (unsigned)info.height, isp_eval_pixel_format_name(pair.a.format),
                 (unsigned)pair.a.width, (unsigned)pair.a.height, isp_eval_pixel_format_name(pair.b.format),
                 (unsigned)pair.b.width, (unsigned)pair.b.height);
        return obc_finish_unverified(out, slots, reason, err);
    }

    memset(&stats_a, 0, sizeof(stats_a));
    memset(&stats_b, 0, sizeof(stats_b));
    measure_black_roi(&pair.a, black_roi, &stats_a.black);
    measure_black_roi(&pair.b, black_roi, &stats_b.black);

    nominal = obc_nominal_black(pair.a.range);
    dark_max = nominal + OBC_DARK_FIELD_MAX_ABOVE_BLACK;
    if (stats_a.black.mean_y > dark_max) {
        fmt_text(reason, sizeof(reason), "black_roi_not_dark:arm_a:mean=%.2f:max=%.2f", stats_a.black.mean_y, dark_max);
        return obc_finish_unverified(out, slots, reason, err);
    }
    if (stats_b.black.mean_y > dark_max) {
        fmt_text(reason, sizeof(reason), "black_roi_not_dark:arm_b:mean=%.2f:max=%.2f", stats_b.black.mean_y, dark_max);
        return obc_finish_unverified(out, slots, reason, err);
    }

    guard_ok = guard_present && guard_reason[0] == '\0';
    if (guard_ok) {
        measure_shadow_roi(&pair.a, shadows_roi, &stats_a.shadow);
        measure_shadow_roi(&pair.b, shadows_roi, &stats_b.shadow);
        if (stats_a.shadow.detail_rms < OBC_SHADOW_MIN_DETAIL) {
            fmt_text(guard_reason, sizeof(guard_reason),
                     "no_shadow_evidence:shadow_detail_below_threshold:arm_a=%.2f<%.2f",
                     stats_a.shadow.detail_rms, OBC_SHADOW_MIN_DETAIL);
            guard_ok = false;
        }
    }

    bias_a = obc_dabs(stats_a.black.mean_y - nominal);
    bias_b = obc_dabs(stats_b.black.mean_y - nominal);
    undershoot_a = nominal > stats_a.black.mean_y ? nominal - stats_a.black.mean_y : 0.0;
    undershoot_b = nominal > stats_b.black.mean_y ? nominal - stats_b.black.mean_y : 0.0;
    cast_a = stats_a.black.color_cast;
    cast_b = stats_b.black.color_cast;

    isp_eval_metric_set_valid(slots[M_BLACK_BIAS], bias_a, bias_b);
    isp_eval_metric_set_valid(slots[M_BLACK_MEAN], stats_a.black.mean_y, stats_b.black.mean_y);
    isp_eval_metric_set_valid(slots[M_BLACK_UNDERSHOOT], undershoot_a, undershoot_b);
    isp_eval_metric_set_valid(slots[M_BLACK_COLOR_CAST], cast_a, cast_b);

    if (guard_ok) {
        clip_a_pct = stats_a.shadow.clip_pct;
        clip_b_pct = stats_b.shadow.clip_pct;
        detail_a = stats_a.shadow.detail_rms;
        detail_b = stats_b.shadow.detail_rms;
        shadow_mean_a = stats_a.shadow.mean_y;
        shadow_mean_b = stats_b.shadow.mean_y;
        isp_eval_metric_set_valid(slots[M_SHADOW_CLIP], clip_a_pct, clip_b_pct);
        isp_eval_metric_set_valid(slots[M_SHADOW_DETAIL], detail_a, detail_b);
        isp_eval_metric_set_valid(slots[M_SHADOW_MEAN], shadow_mean_a, shadow_mean_b);
    } else {
        clip_a_pct = 0.0;
        clip_b_pct = 0.0;
        isp_eval_metric_set_invalid(slots[M_SHADOW_CLIP], guard_reason);
        isp_eval_metric_set_invalid(slots[M_SHADOW_DETAIL], guard_reason);
        isp_eval_metric_set_invalid(slots[M_SHADOW_MEAN], guard_reason);
    }

    black_drop = stats_a.black.mean_y - stats_b.black.mean_y;
    if (guard_ok) {
        shadow_drop = shadow_mean_a - shadow_mean_b;
        if (black_drop > 0.0) {
            excess_darkening = shadow_drop - black_drop;
        }
        detail_loss_abs = detail_a - detail_b;
        if (detail_a > 0.0) {
            detail_loss_rel = detail_loss_abs / detail_a;
        }
    }

    undershoot_cost = undershoot_b >= OBC_UNDERSHOOT_COST_ABS &&
                      undershoot_b >= undershoot_a + OBC_UNDERSHOOT_COST_DELTA;
    clip_cost = guard_ok && (clip_b_pct >= clip_a_pct + OBC_SHADOW_CLIP_INCREASE_PP);
    cast_cost = cast_b >= cast_a + OBC_COLOR_CAST_COST_DELTA;
    detail_cost = guard_ok && detail_loss_abs >= OBC_SHADOW_DETAIL_COST_ABS &&
                  detail_loss_rel >= OBC_SHADOW_DETAIL_COST_REL;
    detail_worse = guard_ok && detail_loss_abs >= OBC_SHADOW_DETAIL_WORSE_ABS &&
                   detail_loss_rel >= OBC_SHADOW_DETAIL_WORSE_REL;
    excess_cost = guard_ok && excess_darkening >= OBC_EXCESS_DARKEN_COST_CODE;
    excess_worse = guard_ok && excess_darkening >= OBC_EXCESS_DARKEN_WORSE_CODE;
    any_cost = undershoot_cost || clip_cost || cast_cost || detail_cost || excess_cost;
    severe = undershoot_cost || clip_cost || detail_worse || excess_worse;

    if (severe) {
        outcome = ISP_EVAL_OUTCOME_WORSE;
    } else if (bias_a <= OBC_ZERO_BASELINE_BIAS) {
        if (bias_b - bias_a >= OBC_TARGET_MIN_ABS_DELTA) {
            outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    } else if (bias_a - bias_b >= OBC_TARGET_MIN_ABS_DELTA &&
               (bias_a - bias_b) / bias_a >= OBC_TARGET_MIN_REL_DELTA) {
        outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (bias_b - bias_a >= OBC_TARGET_MIN_ABS_DELTA &&
               (bias_b - bias_a) / bias_a >= OBC_TARGET_MIN_REL_DELTA) {
        outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    note[0] = '\0';
    note_used = 0u;
    if (!guard_ok) {
        append_note(note, sizeof(note), &note_used,
                    "not_measured: %s; shadow clipping/detail not assessed (not clean)", guard_reason);
        if (undershoot_cost) {
            append_note(note, sizeof(note), &note_used, "; observed black_undershoot(A=%.2f B=%.2f)", undershoot_a,
                        undershoot_b);
        }
        if (cast_cost) {
            append_note(note, sizeof(note), &note_used, "; observed black_color_cast(A=%.2f B=%.2f)", cast_a, cast_b);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    } else if (any_cost) {
        if (undershoot_cost) {
            append_note(note, sizeof(note), &note_used, "black_undershoot(A=%.2f B=%.2f nominal=%.1f)", undershoot_a,
                        undershoot_b, nominal);
        }
        if (clip_cost) {
            if (note_used > 0u) {
                append_note(note, sizeof(note), &note_used, "; ");
            }
            append_note(note, sizeof(note), &note_used, "shadow_clip(%.1f%%->%.1f%%, +%.1f pp)", clip_a_pct,
                        clip_b_pct, clip_b_pct - clip_a_pct);
        }
        if (detail_cost) {
            if (note_used > 0u) {
                append_note(note, sizeof(note), &note_used, "; ");
            }
            append_note(note, sizeof(note), &note_used, "shadow_detail_loss(%.1f%% A=%.2f B=%.2f)",
                        detail_loss_rel * 100.0, detail_a, detail_b);
        }
        if (excess_cost) {
            if (note_used > 0u) {
                append_note(note, sizeof(note), &note_used, "; ");
            }
            append_note(note, sizeof(note), &note_used, "excess_shadow_darkening(excess=%.2f code)", excess_darkening);
        }
        if (cast_cost) {
            if (note_used > 0u) {
                append_note(note, sizeof(note), &note_used, "; ");
            }
            append_note(note, sizeof(note), &note_used, "black_color_cast(A=%.2f B=%.2f)", cast_a, cast_b);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else {
        fmt_text(note, sizeof(note),
                 "clean: black_bias=%.2f->%.2f; color_cast=%.2f->%.2f; shadow_clip=%.1f%%->%.1f%%; "
                 "shadow_detail=%.2f->%.2f",
                 bias_a, bias_b, cast_a, cast_b, clip_a_pct, clip_b_pct, detail_a, detail_b);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = outcome;
    return isp_eval_module_result_finalize(out, err);
}
