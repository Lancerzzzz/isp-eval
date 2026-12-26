/*
 * Contrast / brightness / lightness evaluator (target-referenced, single frame).
 *
 * Evaluates same-source single-frame NV12 A/B outputs against a valid
 * single-frame ref.full_color PPM target. All target metrics are errors
 * against the declared target mapping; brightening or boosting contrast is
 * not a benefit by itself. Guard ROI "detail_guard" protects texture,
 * black/white tonal ends and color against side effects.
 *
 * Output-domain only: never reads RAW data or certifies device internals.
 * Zero heap allocation; all sampling honors frame strides and ROI bounds.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Project-empirical thresholds; frozen in docs/contrast_brightness.md. */
#define CB_TARGET_MIN_ABS_DELTA 0.5
#define CB_TARGET_MIN_REL_DELTA 0.10
#define CB_PRIMARY_MIN_PIXELS 4u
#define CB_TARGET_MIN_RANGE 16.0
#define CB_TARGET_MIN_CONTRAST 6.0
#define CB_TARGET_MIN_LEVELS 3u
#define CB_GUARD_MIN_PIXELS 4u
#define CB_GUARD_MIN_DETAIL 0.5
#define CB_GUARD_MIN_SPREAD 1.0
#define CB_CLIP_LUMA_LOW 4.0
#define CB_CLIP_LUMA_HIGH 251.0
#define CB_CLIP_TARGET_LOW 8.0
#define CB_CLIP_TARGET_HIGH 247.0
#define CB_DETAIL_COST_ABS 0.5
#define CB_DETAIL_COST_REL 0.10
#define CB_SPREAD_COST_ABS 1.0
#define CB_SPREAD_COST_REL 0.10
#define CB_CLIP_COST_PP 1.0
#define CB_COLOR_ERROR_COST_ABS 1.0
#define CB_COLOR_ERROR_COST_REL 0.10

enum {
    M_TONE_MAE = 0,
    M_BRIGHTNESS_ERROR = 1,
    M_CONTRAST_ERROR = 2,
    M_GUARD_DETAIL_RMS = 3,
    M_GUARD_LUMA_SPREAD = 4,
    M_GUARD_BLACK_CLIP_PCT = 5,
    M_GUARD_WHITE_CLIP_PCT = 6,
    M_GUARD_COLOR_ERROR = 7,
    METRIC_COUNT = 8
};

typedef struct cb_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} cb_metric_desc;

static const cb_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "cb_tone_mapping_mae", "tone_steps mean |luma - target luma|", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "cb_brightness_error", "tone_steps |mean luma - target mean luma|", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "cb_contrast_error", "tone_steps |luma contrast RMS - target contrast RMS|", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "cb_guard_detail_rms", "detail_guard adjacent luma gradient RMS", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code" },
    { "cb_guard_luma_spread", "detail_guard luma RMS deviation from mean", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code" },
    { "cb_guard_black_clip_pct", "detail_guard pixels black-clipped beyond target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "cb_guard_white_clip_pct", "detail_guard pixels white-clipped beyond target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "cb_guard_color_error", "detail_guard mean RGB error vs target", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" }
};

enum cb_change {
    CB_CHANGE_NONE = 0,
    CB_CHANGE_IMPROVED = 1,
    CB_CHANGE_WORSE = 2
};

typedef struct cb_primary_stats {
    uint64_t count;
    double sum_abs_a;
    double sum_abs_b;
    double sum_luma_a;
    double sum_luma_b;
    double sum_luma_r;
    double sum_sq_a;
    double sum_sq_b;
    double sum_sq_r;
    bool seen_ref[256];
    uint32_t distinct_ref;
    double min_ref_luma;
    double max_ref_luma;
} cb_primary_stats;

typedef struct cb_guard_stats {
    uint64_t count;
    uint64_t edges;
    uint64_t black_clip_a;
    uint64_t black_clip_b;
    uint64_t white_clip_a;
    uint64_t white_clip_b;
    double sum_luma_a;
    double sum_luma_b;
    double sum_sq_luma_a;
    double sum_sq_luma_b;
    double sum_abs_rgb_a;
    double sum_abs_rgb_b;
    double sum_sq_diff_a;
    double sum_sq_diff_b;
} cb_guard_stats;

typedef struct cb_sample {
    uint8_t a[3];
    uint8_t b[3];
    uint8_t r[3];
    double la;
    double lb;
    double lr;
} cb_sample;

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

static double cb_abs(double v)
{
    return v < 0.0 ? -v : v;
}

/* Newton iteration sqrt so the module does not depend on libm. */
static double cb_sqrt(double value)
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

/* Full-range RGB luma in 0..255 code; exact integers for neutral RGB. */
static double cb_luma(const uint8_t rgb[3])
{
    return (299.0 * (double)rgb[0] + 587.0 * (double)rgb[1] + 114.0 * (double)rgb[2]) / 1000.0;
}

static const char *cb_err_text(const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        return local_err->message;
    }
    return isp_eval_status_name(status);
}

static isp_eval_status cb_init_metrics(isp_eval_module_result *out, isp_eval_error *err)
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_result *metric =
            isp_eval_module_result_add_metric(out, k_metric_desc[i].id, k_metric_desc[i].label,
                                              k_metric_desc[i].role, k_metric_desc[i].direction,
                                              k_metric_desc[i].unit);
        if (metric == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append metric");
        }
        isp_eval_metric_set_invalid(metric, "not_evaluated");
    }
    return ISP_EVAL_OK;
}

static isp_eval_status cb_finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t i;

    for (i = 0u; i < out->metric_count; ++i) {
        isp_eval_metric_set_invalid(&out->metrics[i], text);
    }
    isp_eval_module_result_set_unverified(out, text);
    fmt_text(note, sizeof(note), "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static const isp_eval_roi *cb_find_roi(const isp_eval_manifest *manifest, const char *name,
                                       isp_eval_roi_role role, char *reason, size_t cap)
{
    bool name_seen = false;
    size_t i;

    for (i = 0u; i < manifest->roi_count && i < (size_t)ISP_EVAL_MAX_ROIS; ++i) {
        if (strcmp(manifest->rois[i].name, name) == 0) {
            name_seen = true;
            if (manifest->rois[i].role == role) {
                return &manifest->rois[i];
            }
        }
    }
    if (name_seen) {
        fmt_text(reason, cap, "roi_role_invalid:%s:expected_%s", name,
                 role == ISP_EVAL_ROI_PRIMARY ? "primary" : "guard");
    } else {
        fmt_text(reason, cap, "missing_roi:%s", name);
    }
    return NULL;
}

static isp_eval_status cb_get_rgb(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint8_t rgb[3],
                                  char *reason, size_t cap)
{
    isp_eval_error local_err;
    isp_eval_status status;

    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_get_rgb8(frame, x, y, rgb, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, cap, "pixel_read_failed: %s", cb_err_text(&local_err, status));
    }
    return status;
}

static isp_eval_status cb_get_sample(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                     const isp_eval_frame_view *ref, uint32_t x, uint32_t y, cb_sample *out,
                                     char *reason, size_t cap)
{
    isp_eval_status status;
    const uint8_t *rp;

    status = cb_get_rgb(arm_a, x, y, out->a, reason, cap);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    status = cb_get_rgb(arm_b, x, y, out->b, reason, cap);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    rp = ref->data[0] + (size_t)y * (size_t)ref->stride[0] + (size_t)x * 3u;
    out->r[0] = rp[0];
    out->r[1] = rp[1];
    out->r[2] = rp[2];
    out->la = cb_luma(out->a);
    out->lb = cb_luma(out->b);
    out->lr = cb_luma(out->r);
    return ISP_EVAL_OK;
}

static isp_eval_status cb_measure_primary(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                          const isp_eval_frame_view *ref, const isp_eval_roi *roi,
                                          cb_primary_stats *ps, char *reason, size_t cap)
{
    uint32_t dy;
    uint32_t dx;

    memset(ps, 0, sizeof(*ps));
    ps->min_ref_luma = 1000.0;
    ps->max_ref_luma = -1000.0;

    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;
        for (dx = 0u; dx < roi->width; ++dx) {
            uint32_t gx = roi->x + dx;
            cb_sample s;
            isp_eval_status status = cb_get_sample(arm_a, arm_b, ref, gx, gy, &s, reason, cap);
            int level;

            if (status != ISP_EVAL_OK) {
                return status;
            }
            ps->sum_abs_a += cb_abs(s.la - s.lr);
            ps->sum_abs_b += cb_abs(s.lb - s.lr);
            ps->sum_luma_a += s.la;
            ps->sum_luma_b += s.lb;
            ps->sum_luma_r += s.lr;
            ps->sum_sq_a += s.la * s.la;
            ps->sum_sq_b += s.lb * s.lb;
            ps->sum_sq_r += s.lr * s.lr;
            if (s.lr < ps->min_ref_luma) {
                ps->min_ref_luma = s.lr;
            }
            if (s.lr > ps->max_ref_luma) {
                ps->max_ref_luma = s.lr;
            }
            level = (int)(s.lr + 0.5);
            if (level < 0) {
                level = 0;
            } else if (level > 255) {
                level = 255;
            }
            if (!ps->seen_ref[level]) {
                ps->seen_ref[level] = true;
                ++ps->distinct_ref;
            }
            ++ps->count;
        }
    }
    return ISP_EVAL_OK;
}

static isp_eval_status cb_measure_guard(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                        const isp_eval_frame_view *ref, const isp_eval_roi *roi,
                                        cb_guard_stats *gs, char *reason, size_t cap)
{
    uint32_t dy;
    uint32_t dx;

    memset(gs, 0, sizeof(*gs));
    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;
        for (dx = 0u; dx < roi->width; ++dx) {
            uint32_t gx = roi->x + dx;
            cb_sample cur;
            isp_eval_status status = cb_get_sample(arm_a, arm_b, ref, gx, gy, &cur, reason, cap);

            if (status != ISP_EVAL_OK) {
                return status;
            }
            ++gs->count;
            if (cur.la <= CB_CLIP_LUMA_LOW && cur.lr > CB_CLIP_TARGET_LOW) {
                ++gs->black_clip_a;
            }
            if (cur.lb <= CB_CLIP_LUMA_LOW && cur.lr > CB_CLIP_TARGET_LOW) {
                ++gs->black_clip_b;
            }
            if (cur.la >= CB_CLIP_LUMA_HIGH && cur.lr < CB_CLIP_TARGET_HIGH) {
                ++gs->white_clip_a;
            }
            if (cur.lb >= CB_CLIP_LUMA_HIGH && cur.lr < CB_CLIP_TARGET_HIGH) {
                ++gs->white_clip_b;
            }
            gs->sum_luma_a += cur.la;
            gs->sum_luma_b += cur.lb;
            gs->sum_sq_luma_a += cur.la * cur.la;
            gs->sum_sq_luma_b += cur.lb * cur.lb;
            gs->sum_abs_rgb_a += cb_abs((double)cur.a[0] - (double)cur.r[0]) +
                                 cb_abs((double)cur.a[1] - (double)cur.r[1]) +
                                 cb_abs((double)cur.a[2] - (double)cur.r[2]);
            gs->sum_abs_rgb_b += cb_abs((double)cur.b[0] - (double)cur.r[0]) +
                                 cb_abs((double)cur.b[1] - (double)cur.r[1]) +
                                 cb_abs((double)cur.b[2] - (double)cur.r[2]);

            if (dx + 1u < roi->width) {
                cb_sample nb;
                status = cb_get_sample(arm_a, arm_b, ref, gx + 1u, gy, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                ++gs->edges;
                {
                    double da = cur.la - nb.la;
                    double db = cur.lb - nb.lb;
                    gs->sum_sq_diff_a += da * da;
                    gs->sum_sq_diff_b += db * db;
                }
            }
            if (dy + 1u < roi->height) {
                cb_sample nb;
                status = cb_get_sample(arm_a, arm_b, ref, gx, gy + 1u, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                ++gs->edges;
                {
                    double da = cur.la - nb.la;
                    double db = cur.lb - nb.lb;
                    gs->sum_sq_diff_a += da * da;
                    gs->sum_sq_diff_b += db * db;
                }
            }
        }
    }
    return ISP_EVAL_OK;
}

static enum cb_change cb_classify_lower(double a, double b, double min_abs, double min_rel)
{
    double gain = a - b;
    double loss = b - a;

    if (gain >= min_abs && (a <= 1e-12 ? false : gain / a >= min_rel)) {
        return CB_CHANGE_IMPROVED;
    }
    if (loss >= min_abs && (a <= 1e-12 ? true : loss / a >= min_rel)) {
        return CB_CHANGE_WORSE;
    }
    return CB_CHANGE_NONE;
}

isp_eval_status isp_eval_eval_contrast_brightness(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                  isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_source_info info_a;
    isp_eval_source_info info_b;
    isp_eval_source_info ref_info;
    isp_eval_frame_view ref_view;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *primary_roi;
    const isp_eval_roi *guard_roi;
    isp_eval_status status;
    char reason[ISP_EVAL_REASON_MAX];
    cb_primary_stats ps;
    cb_guard_stats gs;
    double mean_a;
    double mean_b;
    double mean_r;
    double contrast_a;
    double contrast_b;
    double contrast_r;
    double detail_a;
    double detail_b;
    double spread_a;
    double spread_b;
    double color_err_a;
    double color_err_b;
    double black_pct_a;
    double black_pct_b;
    double white_pct_a;
    double white_pct_b;
    enum cb_change tone_change;
    enum cb_change bright_change;
    enum cb_change contrast_change;
    bool guard_measured;
    bool cost_detail = false;
    bool cost_spread = false;
    bool cost_black = false;
    bool cost_white = false;
    bool cost_color = false;
    char note[ISP_EVAL_REASON_MAX];

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    status = cb_init_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, cb_err_text(&local_err, status), err);
    }
    manifest = input->manifest;

    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        fmt_text(reason, sizeof(reason),
                 "unsupported_sequence:frame_count=%lu:warmup_frames=%lu:requires_single_scoring_frame",
                 (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return cb_finish_unverified(out, reason, err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, cb_err_text(&local_err, status), err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, cb_err_text(&local_err, status), err);
    }
    if (info_a.format != ISP_EVAL_PIX_NV12 || info_b.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info_a.format));
        return cb_finish_unverified(out, reason, err);
    }

    primary_roi = cb_find_roi(manifest, "tone_steps", ISP_EVAL_ROI_PRIMARY, reason, sizeof(reason));
    if (primary_roi == NULL) {
        return cb_finish_unverified(out, reason, err);
    }
    guard_roi = cb_find_roi(manifest, "detail_guard", ISP_EVAL_ROI_GUARD, reason, sizeof(reason));
    if (guard_roi == NULL) {
        return cb_finish_unverified(out, reason, err);
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return cb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, cb_err_text(&local_err, status), err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        return cb_finish_unverified(out, "unsupported_format:full_color_reference_must_be_ppm_single_frame",
                                    err);
    }
    if (ref_info.width != info_a.width || ref_info.height != info_a.height) {
        fmt_text(reason, sizeof(reason),
                 "ab_mismatch:reference_dimensions_arm=%lux%lu_reference=%lux%lu",
                 (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_info.width,
                 (unsigned long)ref_info.height);
        return cb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "reference_reset_failed: %s", cb_err_text(&local_err, status));
        return cb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "reference_read_failed: %s", cb_err_text(&local_err, status));
        return cb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "invalid_reference_frame: %s", cb_err_text(&local_err, status));
        return cb_finish_unverified(out, reason, err);
    }
    if (ref_view.format != ISP_EVAL_PIX_RGB24 || ref_view.width != info_a.width ||
        ref_view.height != info_a.height) {
        fmt_text(reason, sizeof(reason),
                 "ab_mismatch:reference_frame_arm=%lux%lu_reference=%lux%lu",
                 (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_view.width,
                 (unsigned long)ref_view.height);
        return cb_finish_unverified(out, reason, err);
    }

    status = ISP_EVAL_EOF;
    for (;;) {
        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
        if (status != ISP_EVAL_OK) {
            break;
        }
        if (!pair.is_warmup) {
            break;
        }
    }
    if (status == ISP_EVAL_EOF) {
        return cb_finish_unverified(out, "no_compared_frame", err);
    }
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, cb_err_text(&local_err, status), err);
    }
    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(pair.a.format));
        return cb_finish_unverified(out, reason, err);
    }
    if (pair.a.width != info_a.width || pair.a.height != info_a.height || pair.b.width != info_a.width ||
        pair.b.height != info_a.height) {
        return cb_finish_unverified(out, "source_info_mismatch:arm_frame_dimensions_differ_from_source_info",
                                    err);
    }

    status = cb_measure_primary(&pair.a, &pair.b, &ref_view, primary_roi, &ps, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, reason, err);
    }
    if (ps.count < (uint64_t)CB_PRIMARY_MIN_PIXELS) {
        return cb_finish_unverified(out, "insufficient_target_evidence:tone_steps_too_small", err);
    }
    mean_a = ps.sum_luma_a / (double)ps.count;
    mean_b = ps.sum_luma_b / (double)ps.count;
    mean_r = ps.sum_luma_r / (double)ps.count;
    contrast_a = 0.0;
    contrast_b = 0.0;
    contrast_r = 0.0;
    {
        double var_a = ps.sum_sq_a / (double)ps.count - mean_a * mean_a;
        double var_b = ps.sum_sq_b / (double)ps.count - mean_b * mean_b;
        double var_r = ps.sum_sq_r / (double)ps.count - mean_r * mean_r;

        contrast_a = cb_sqrt(var_a > 0.0 ? var_a : 0.0);
        contrast_b = cb_sqrt(var_b > 0.0 ? var_b : 0.0);
        contrast_r = cb_sqrt(var_r > 0.0 ? var_r : 0.0);
    }
    if (ps.distinct_ref < CB_TARGET_MIN_LEVELS ||
        (ps.max_ref_luma - ps.min_ref_luma) < CB_TARGET_MIN_RANGE ||
        contrast_r < CB_TARGET_MIN_CONTRAST) {
        return cb_finish_unverified(out, "degenerate_reference:tone_steps_flat_or_low_range", err);
    }
    {
        isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
            ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS, ISP_EVAL_REF_FULL_COLOR, &ref_view, &pair.a, NULL, NULL,
            pair.frame_index, reason, sizeof(reason));
        if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
            return cb_finish_unverified(out, reason, err);
        }
    }

    isp_eval_metric_set_valid(&out->metrics[M_TONE_MAE], ps.sum_abs_a / (double)ps.count,
                              ps.sum_abs_b / (double)ps.count);
    isp_eval_metric_set_valid(&out->metrics[M_BRIGHTNESS_ERROR], cb_abs(mean_a - mean_r),
                              cb_abs(mean_b - mean_r));
    isp_eval_metric_set_valid(&out->metrics[M_CONTRAST_ERROR], cb_abs(contrast_a - contrast_r),
                              cb_abs(contrast_b - contrast_r));

    status = cb_measure_guard(&pair.a, &pair.b, &ref_view, guard_roi, &gs, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return cb_finish_unverified(out, reason, err);
    }
    if (gs.count == 0u) {
        return cb_finish_unverified(out, "insufficient_guard_evidence:detail_guard_empty", err);
    }
    detail_a = gs.edges > 0u ? cb_sqrt(gs.sum_sq_diff_a / (double)gs.edges) : 0.0;
    detail_b = gs.edges > 0u ? cb_sqrt(gs.sum_sq_diff_b / (double)gs.edges) : 0.0;
    {
        double mean_ga = gs.sum_luma_a / (double)gs.count;
        double mean_gb = gs.sum_luma_b / (double)gs.count;
        double var_ga = gs.sum_sq_luma_a / (double)gs.count - mean_ga * mean_ga;
        double var_gb = gs.sum_sq_luma_b / (double)gs.count - mean_gb * mean_gb;

        spread_a = cb_sqrt(var_ga > 0.0 ? var_ga : 0.0);
        spread_b = cb_sqrt(var_gb > 0.0 ? var_gb : 0.0);
    }
    black_pct_a = (double)gs.black_clip_a / (double)gs.count * 100.0;
    black_pct_b = (double)gs.black_clip_b / (double)gs.count * 100.0;
    white_pct_a = (double)gs.white_clip_a / (double)gs.count * 100.0;
    white_pct_b = (double)gs.white_clip_b / (double)gs.count * 100.0;
    color_err_a = gs.sum_abs_rgb_a / (3.0 * (double)gs.count);
    color_err_b = gs.sum_abs_rgb_b / (3.0 * (double)gs.count);

    if (gs.edges > 0u) {
        isp_eval_metric_set_valid(&out->metrics[M_GUARD_DETAIL_RMS], detail_a, detail_b);
    } else {
        isp_eval_metric_set_invalid(&out->metrics[M_GUARD_DETAIL_RMS], "no_adjacent_pairs_in_detail_guard");
    }
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_LUMA_SPREAD], spread_a, spread_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_BLACK_CLIP_PCT], black_pct_a, black_pct_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_WHITE_CLIP_PCT], white_pct_a, white_pct_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_COLOR_ERROR], color_err_a, color_err_b);

    guard_measured = gs.count >= (uint64_t)CB_GUARD_MIN_PIXELS && gs.edges > 0u &&
                     (detail_a >= CB_GUARD_MIN_DETAIL || spread_a >= CB_GUARD_MIN_SPREAD);
    if (guard_measured) {
        if (detail_a >= CB_GUARD_MIN_DETAIL && (detail_a - detail_b) >= CB_DETAIL_COST_ABS &&
            (detail_a - detail_b) / detail_a >= CB_DETAIL_COST_REL) {
            cost_detail = true;
        }
        if (spread_a >= CB_GUARD_MIN_SPREAD && (spread_a - spread_b) >= CB_SPREAD_COST_ABS &&
            (spread_a - spread_b) / spread_a >= CB_SPREAD_COST_REL) {
            cost_spread = true;
        }
        if ((black_pct_b - black_pct_a) >= CB_CLIP_COST_PP) {
            cost_black = true;
        }
        if ((white_pct_b - white_pct_a) >= CB_CLIP_COST_PP) {
            cost_white = true;
        }
        if ((color_err_b - color_err_a) >= CB_COLOR_ERROR_COST_ABS &&
            (color_err_a <= 1e-12 ? true : (color_err_b - color_err_a) / color_err_a >= CB_COLOR_ERROR_COST_REL)) {
            cost_color = true;
        }
        if (cost_detail || cost_spread || cost_black || cost_white || cost_color) {
            fmt_text(note, sizeof(note),
                     "guard_cost:detail_loss=%d:spread_loss=%d:black_clip_increase=%d:white_clip_increase=%d:"
                     "color_error_increase=%d;detail_rms=%.3f->%.3f;spread=%.3f->%.3f;clip_bw=%.2f/%.2f->%.2f/%.2f",
                     cost_detail ? 1 : 0, cost_spread ? 1 : 0, cost_black ? 1 : 0, cost_white ? 1 : 0,
                     cost_color ? 1 : 0, detail_a, detail_b, spread_a, spread_b, black_pct_a, white_pct_a,
                     black_pct_b, white_pct_b);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
        } else {
            fmt_text(note, sizeof(note),
                     "guard_clean:detail_rms=%.3f->%.3f;spread=%.3f->%.3f;clip_bw=%.2f/%.2f->%.2f/%.2f;"
                     "color_error=%.3f->%.3f",
                     detail_a, detail_b, spread_a, spread_b, black_pct_a, white_pct_a, black_pct_b, white_pct_b,
                     color_err_a, color_err_b);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
        }
    } else {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "not_measured:insufficient_guard_evidence:detail_guard_requires_pixels>=4_and_texture_or_spread");
    }

    tone_change = cb_classify_lower(out->metrics[M_TONE_MAE].a_value, out->metrics[M_TONE_MAE].b_value,
                                     CB_TARGET_MIN_ABS_DELTA, CB_TARGET_MIN_REL_DELTA);
    bright_change = cb_classify_lower(out->metrics[M_BRIGHTNESS_ERROR].a_value,
                                      out->metrics[M_BRIGHTNESS_ERROR].b_value, CB_TARGET_MIN_ABS_DELTA,
                                      CB_TARGET_MIN_REL_DELTA);
    contrast_change = cb_classify_lower(out->metrics[M_CONTRAST_ERROR].a_value,
                                        out->metrics[M_CONTRAST_ERROR].b_value, CB_TARGET_MIN_ABS_DELTA,
                                        CB_TARGET_MIN_REL_DELTA);
    if (tone_change == CB_CHANGE_WORSE || bright_change == CB_CHANGE_WORSE ||
        contrast_change == CB_CHANGE_WORSE) {
        out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else if (tone_change == CB_CHANGE_IMPROVED || bright_change == CB_CHANGE_IMPROVED ||
               contrast_change == CB_CHANGE_IMPROVED) {
        out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else {
        out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }
    return isp_eval_module_result_finalize(out, err);
}
