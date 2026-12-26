/*
 * Gamma evaluator (target-referenced, single frame).
 *
 * Evaluates same-source single-frame NV12 A/B outputs against a valid
 * single-frame ref.full_color PPM target gamma response. Target metrics are
 * gray-level errors along the declared target curve; lifting brightness or
 * adding contrast is not a benefit by itself. Guard ROI "color_guard"
 * protects colors, clipping, color banding and detail.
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

/* Project-empirical thresholds; frozen in docs/gamma.md. */
#define GB_TARGET_MIN_ABS_DELTA 0.5
#define GB_TARGET_MIN_REL_DELTA 0.10
#define GB_BANDING_MIN_ABS 1.0
#define GB_CLIP_MIN_ABS 1.0
#define GB_INVERSION_MIN_ABS 0.5
#define GB_PRIMARY_MIN_PIXELS 4u
#define GB_TARGET_MIN_RANGE 16.0
#define GB_TARGET_MIN_CONTRAST 6.0
#define GB_TARGET_MIN_LEVELS 4u
#define GB_TARGET_MIN_GRADIENT_PAIRS 2u
#define GB_GUARD_MIN_PIXELS 4u
#define GB_GRADIENT_MIN_DELTA 1.0
#define GB_BANDING_GRADIENT_MIN_DELTA 2.0
#define GB_FLAT_MAX_DELTA 0.5
#define GB_GUARD_GRADIENT_MIN_DELTA 2.0
#define GB_CLIP_LUMA_LOW 4.0
#define GB_CLIP_LUMA_HIGH 251.0
#define GB_CLIP_TARGET_LOW 8.0
#define GB_CLIP_TARGET_HIGH 247.0
#define GB_COLOR_CLIP_LOW 1u
#define GB_COLOR_CLIP_HIGH 254u
#define GB_COLOR_TARGET_MARGIN_LOW 6u
#define GB_COLOR_TARGET_MARGIN_HIGH 249u
#define GB_COLOR_ERROR_COST_ABS 1.0
#define GB_COLOR_ERROR_COST_REL 0.10
#define GB_CLIP_COST_PP 1.0
#define GB_DETAIL_COST_ABS 0.5
#define GB_DETAIL_COST_REL 0.10
#define GB_BANDING_COST_PP 1.0

enum {
    M_CURVE_MAE = 0,
    M_CURVE_RMSE = 1,
    M_INVERSION_PCT = 2,
    M_BANDING_PCT = 3,
    M_EXTRA_CLIP_PCT = 4,
    M_GUARD_COLOR_ERROR = 5,
    M_GUARD_BLACK_CLIP_PCT = 6,
    M_GUARD_WHITE_CLIP_PCT = 7,
    M_GUARD_COLOR_CLIP_PCT = 8,
    M_GUARD_COLOR_DETAIL_RMS = 9,
    M_GUARD_COLOR_BANDING_PCT = 10,
    METRIC_COUNT = 11
};

typedef struct gb_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} gb_metric_desc;

static const gb_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "gamma_gray_curve_mae", "gray_ramp mean |luma - target luma|", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "gamma_gray_curve_rmse", "gray_ramp RMS luma error vs target curve", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code" },
    { "gamma_gray_inversion_pct", "gray_ramp adjacent pairs inverted vs target", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pairs" },
    { "gamma_gray_banding_pct", "gray_ramp target-gradient pairs flattened", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pairs" },
    { "gamma_gray_extra_clip_pct", "gray_ramp pixels clipped beyond target", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "gamma_guard_color_error", "color_guard mean RGB error vs target", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "gamma_guard_black_clip_pct", "color_guard pixels black-clipped beyond target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "gamma_guard_white_clip_pct", "color_guard pixels white-clipped beyond target",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "gamma_guard_color_clip_pct", "color_guard pixels with extra RGB channel clipping",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" },
    { "gamma_guard_color_detail_rms", "color_guard adjacent RGB difference RMS",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code8" },
    { "gamma_guard_color_banding_pct", "color_guard target-gradient pairs flattened",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pairs" }
};

enum gb_change {
    GB_CHANGE_NONE = 0,
    GB_CHANGE_IMPROVED = 1,
    GB_CHANGE_WORSE = 2
};

typedef struct gb_primary_stats {
    uint64_t count;
    uint64_t gradient_pairs;
    uint64_t banding_gradient_pairs;
    uint64_t inversion_a;
    uint64_t inversion_b;
    uint64_t banding_a;
    uint64_t banding_b;
    uint64_t extra_clip_a;
    uint64_t extra_clip_b;
    double sum_abs_a;
    double sum_abs_b;
    double sum_sq_err_a;
    double sum_sq_err_b;
    double sum_luma_r;
    double sum_sq_luma_r;
    bool seen_ref[256];
    uint32_t distinct_ref;
    double min_ref_luma;
    double max_ref_luma;
} gb_primary_stats;

typedef struct gb_guard_stats {
    uint64_t count;
    uint64_t edges;
    uint64_t gradient_pairs;
    uint64_t black_clip_a;
    uint64_t black_clip_b;
    uint64_t white_clip_a;
    uint64_t white_clip_b;
    uint64_t color_clip_a;
    uint64_t color_clip_b;
    uint64_t banding_a;
    uint64_t banding_b;
    double sum_abs_rgb_a;
    double sum_abs_rgb_b;
    double sum_sq_rgb_diff_a;
    double sum_sq_rgb_diff_b;
} gb_guard_stats;

typedef struct gb_sample {
    uint8_t a[3];
    uint8_t b[3];
    uint8_t r[3];
    double la;
    double lb;
    double lr;
} gb_sample;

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

static double gb_abs(double v)
{
    return v < 0.0 ? -v : v;
}

/* Newton iteration sqrt so the module does not depend on libm. */
static double gb_sqrt(double value)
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
static double gb_luma(const uint8_t rgb[3])
{
    return (299.0 * (double)rgb[0] + 587.0 * (double)rgb[1] + 114.0 * (double)rgb[2]) / 1000.0;
}

static double gb_rgb_max_abs_diff(const uint8_t p[3], const uint8_t q[3])
{
    double d0 = gb_abs((double)p[0] - (double)q[0]);
    double d1 = gb_abs((double)p[1] - (double)q[1]);
    double d2 = gb_abs((double)p[2] - (double)q[2]);
    double m = d0 > d1 ? d0 : d1;
    return m > d2 ? m : d2;
}

static double gb_rgb_sq_diff(const uint8_t p[3], const uint8_t q[3])
{
    double d0 = (double)p[0] - (double)q[0];
    double d1 = (double)p[1] - (double)q[1];
    double d2 = (double)p[2] - (double)q[2];
    return d0 * d0 + d1 * d1 + d2 * d2;
}

static bool gb_color_extra_clipped(const uint8_t out[3], const uint8_t ref[3])
{
    int c;

    for (c = 0; c < 3; ++c) {
        if (out[c] <= (uint8_t)GB_COLOR_CLIP_LOW && ref[c] >= (uint8_t)GB_COLOR_TARGET_MARGIN_LOW) {
            return true;
        }
        if (out[c] >= (uint8_t)GB_COLOR_CLIP_HIGH && ref[c] <= (uint8_t)GB_COLOR_TARGET_MARGIN_HIGH) {
            return true;
        }
    }
    return false;
}

static const char *gb_err_text(const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        return local_err->message;
    }
    return isp_eval_status_name(status);
}

static isp_eval_status gb_init_metrics(isp_eval_module_result *out, isp_eval_error *err)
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

static isp_eval_status gb_finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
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

static const isp_eval_roi *gb_find_roi(const isp_eval_manifest *manifest, const char *name,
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

static isp_eval_status gb_get_rgb(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint8_t rgb[3],
                                  char *reason, size_t cap)
{
    isp_eval_error local_err;
    isp_eval_status status;

    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_get_rgb8(frame, x, y, rgb, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, cap, "pixel_read_failed: %s", gb_err_text(&local_err, status));
    }
    return status;
}

static isp_eval_status gb_get_sample(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                     const isp_eval_frame_view *ref, uint32_t x, uint32_t y, gb_sample *out,
                                     char *reason, size_t cap)
{
    isp_eval_status status;
    const uint8_t *rp;

    status = gb_get_rgb(arm_a, x, y, out->a, reason, cap);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    status = gb_get_rgb(arm_b, x, y, out->b, reason, cap);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    rp = ref->data[0] + (size_t)y * (size_t)ref->stride[0] + (size_t)x * 3u;
    out->r[0] = rp[0];
    out->r[1] = rp[1];
    out->r[2] = rp[2];
    out->la = gb_luma(out->a);
    out->lb = gb_luma(out->b);
    out->lr = gb_luma(out->r);
    return ISP_EVAL_OK;
}

static void gb_primary_pair(const gb_sample *cur, const gb_sample *nb, gb_primary_stats *ps)
{
    double dref = nb->lr - cur->lr;
    double abs_dref = gb_abs(dref);

    if (abs_dref < GB_GRADIENT_MIN_DELTA) {
        return;
    }
    ++ps->gradient_pairs;
    {
        double da = nb->la - cur->la;
        double db = nb->lb - cur->lb;

        if (da * dref < 0.0 && gb_abs(da) >= GB_GRADIENT_MIN_DELTA) {
            ++ps->inversion_a;
        }
        if (db * dref < 0.0 && gb_abs(db) >= GB_GRADIENT_MIN_DELTA) {
            ++ps->inversion_b;
        }
        if (abs_dref >= GB_BANDING_GRADIENT_MIN_DELTA) {
            ++ps->banding_gradient_pairs;
            if (gb_abs(da) < GB_FLAT_MAX_DELTA) {
                ++ps->banding_a;
            }
            if (gb_abs(db) < GB_FLAT_MAX_DELTA) {
                ++ps->banding_b;
            }
        }
    }
}

static isp_eval_status gb_measure_primary(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                          const isp_eval_frame_view *ref, const isp_eval_roi *roi,
                                          gb_primary_stats *ps, char *reason, size_t cap)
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
            gb_sample cur;
            isp_eval_status status = gb_get_sample(arm_a, arm_b, ref, gx, gy, &cur, reason, cap);
            double ea;
            double eb;
            int level;

            if (status != ISP_EVAL_OK) {
                return status;
            }
            ++ps->count;
            ea = gb_abs(cur.la - cur.lr);
            eb = gb_abs(cur.lb - cur.lr);
            ps->sum_abs_a += ea;
            ps->sum_abs_b += eb;
            ps->sum_sq_err_a += ea * ea;
            ps->sum_sq_err_b += eb * eb;
            ps->sum_luma_r += cur.lr;
            ps->sum_sq_luma_r += cur.lr * cur.lr;
            if (((cur.la <= GB_CLIP_LUMA_LOW) || (cur.la >= GB_CLIP_LUMA_HIGH)) &&
                (cur.lr > GB_CLIP_TARGET_LOW && cur.lr < GB_CLIP_TARGET_HIGH)) {
                ++ps->extra_clip_a;
            }
            if (((cur.lb <= GB_CLIP_LUMA_LOW) || (cur.lb >= GB_CLIP_LUMA_HIGH)) &&
                (cur.lr > GB_CLIP_TARGET_LOW && cur.lr < GB_CLIP_TARGET_HIGH)) {
                ++ps->extra_clip_b;
            }
            if (cur.lr < ps->min_ref_luma) {
                ps->min_ref_luma = cur.lr;
            }
            if (cur.lr > ps->max_ref_luma) {
                ps->max_ref_luma = cur.lr;
            }
            level = (int)(cur.lr + 0.5);
            if (level < 0) {
                level = 0;
            } else if (level > 255) {
                level = 255;
            }
            if (!ps->seen_ref[level]) {
                ps->seen_ref[level] = true;
                ++ps->distinct_ref;
            }

            if (dx + 1u < roi->width) {
                gb_sample nb;
                status = gb_get_sample(arm_a, arm_b, ref, gx + 1u, gy, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                gb_primary_pair(&cur, &nb, ps);
            }
            if (dy + 1u < roi->height) {
                gb_sample nb;
                status = gb_get_sample(arm_a, arm_b, ref, gx, gy + 1u, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                gb_primary_pair(&cur, &nb, ps);
            }
        }
    }
    return ISP_EVAL_OK;
}

static void gb_guard_pair(const gb_sample *cur, const gb_sample *nb, gb_guard_stats *gs)
{
    double dref = gb_rgb_max_abs_diff(cur->r, nb->r);

    ++gs->edges;
    gs->sum_sq_rgb_diff_a += gb_rgb_sq_diff(cur->a, nb->a);
    gs->sum_sq_rgb_diff_b += gb_rgb_sq_diff(cur->b, nb->b);
    if (dref >= GB_GUARD_GRADIENT_MIN_DELTA) {
        ++gs->gradient_pairs;
        if (gb_rgb_max_abs_diff(cur->a, nb->a) < GB_FLAT_MAX_DELTA) {
            ++gs->banding_a;
        }
        if (gb_rgb_max_abs_diff(cur->b, nb->b) < GB_FLAT_MAX_DELTA) {
            ++gs->banding_b;
        }
    }
}

static isp_eval_status gb_measure_guard(const isp_eval_frame_view *arm_a, const isp_eval_frame_view *arm_b,
                                        const isp_eval_frame_view *ref, const isp_eval_roi *roi,
                                        gb_guard_stats *gs, char *reason, size_t cap)
{
    uint32_t dy;
    uint32_t dx;

    memset(gs, 0, sizeof(*gs));
    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;
        for (dx = 0u; dx < roi->width; ++dx) {
            uint32_t gx = roi->x + dx;
            gb_sample cur;
            isp_eval_status status = gb_get_sample(arm_a, arm_b, ref, gx, gy, &cur, reason, cap);
            int c;

            if (status != ISP_EVAL_OK) {
                return status;
            }
            ++gs->count;
            for (c = 0; c < 3; ++c) {
                gs->sum_abs_rgb_a += gb_abs((double)cur.a[c] - (double)cur.r[c]);
                gs->sum_abs_rgb_b += gb_abs((double)cur.b[c] - (double)cur.r[c]);
            }
            if (cur.la <= GB_CLIP_LUMA_LOW && cur.lr > GB_CLIP_TARGET_LOW) {
                ++gs->black_clip_a;
            }
            if (cur.lb <= GB_CLIP_LUMA_LOW && cur.lr > GB_CLIP_TARGET_LOW) {
                ++gs->black_clip_b;
            }
            if (cur.la >= GB_CLIP_LUMA_HIGH && cur.lr < GB_CLIP_TARGET_HIGH) {
                ++gs->white_clip_a;
            }
            if (cur.lb >= GB_CLIP_LUMA_HIGH && cur.lr < GB_CLIP_TARGET_HIGH) {
                ++gs->white_clip_b;
            }
            if (gb_color_extra_clipped(cur.a, cur.r)) {
                ++gs->color_clip_a;
            }
            if (gb_color_extra_clipped(cur.b, cur.r)) {
                ++gs->color_clip_b;
            }

            if (dx + 1u < roi->width) {
                gb_sample nb;
                status = gb_get_sample(arm_a, arm_b, ref, gx + 1u, gy, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                gb_guard_pair(&cur, &nb, gs);
            }
            if (dy + 1u < roi->height) {
                gb_sample nb;
                status = gb_get_sample(arm_a, arm_b, ref, gx, gy + 1u, &nb, reason, cap);
                if (status != ISP_EVAL_OK) {
                    return status;
                }
                gb_guard_pair(&cur, &nb, gs);
            }
        }
    }
    return ISP_EVAL_OK;
}

static enum gb_change gb_classify_lower(double a, double b, double min_abs, double min_rel)
{
    double gain = a - b;
    double loss = b - a;

    if (gain >= min_abs && (a <= 1e-12 ? false : gain / a >= min_rel)) {
        return GB_CHANGE_IMPROVED;
    }
    if (loss >= min_abs && (a <= 1e-12 ? true : loss / a >= min_rel)) {
        return GB_CHANGE_WORSE;
    }
    return GB_CHANGE_NONE;
}

isp_eval_status isp_eval_eval_gamma(const isp_eval_eval_input *input, isp_eval_module_result *out,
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
    gb_primary_stats ps;
    gb_guard_stats gs;
    double contrast_r;
    double detail_a;
    double detail_b;
    double color_err_a;
    double color_err_b;
    double black_pct_a;
    double black_pct_b;
    double white_pct_a;
    double white_pct_b;
    double color_clip_pct_a;
    double color_clip_pct_b;
    double banding_pct_a;
    double banding_pct_b;
    bool guard_measured;
    bool cost_color_error = false;
    bool cost_black = false;
    bool cost_white = false;
    bool cost_color_clip = false;
    bool cost_detail = false;
    bool cost_banding = false;
    char note[ISP_EVAL_REASON_MAX];

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_GAMMA);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    status = gb_init_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, gb_err_text(&local_err, status), err);
    }
    manifest = input->manifest;

    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        fmt_text(reason, sizeof(reason),
                 "unsupported_sequence:frame_count=%lu:warmup_frames=%lu:requires_single_scoring_frame",
                 (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return gb_finish_unverified(out, reason, err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, gb_err_text(&local_err, status), err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, gb_err_text(&local_err, status), err);
    }
    if (info_a.format != ISP_EVAL_PIX_NV12 || info_b.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info_a.format));
        return gb_finish_unverified(out, reason, err);
    }

    primary_roi = gb_find_roi(manifest, "gray_ramp", ISP_EVAL_ROI_PRIMARY, reason, sizeof(reason));
    if (primary_roi == NULL) {
        return gb_finish_unverified(out, reason, err);
    }
    guard_roi = gb_find_roi(manifest, "color_guard", ISP_EVAL_ROI_GUARD, reason, sizeof(reason));
    if (guard_roi == NULL) {
        return gb_finish_unverified(out, reason, err);
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return gb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, gb_err_text(&local_err, status), err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        return gb_finish_unverified(out, "unsupported_format:full_color_reference_must_be_ppm_single_frame",
                                    err);
    }
    if (ref_info.width != info_a.width || ref_info.height != info_a.height) {
        fmt_text(reason, sizeof(reason),
                 "ab_mismatch:reference_dimensions_arm=%lux%lu_reference=%lux%lu",
                 (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_info.width,
                 (unsigned long)ref_info.height);
        return gb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "reference_reset_failed: %s", gb_err_text(&local_err, status));
        return gb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "reference_read_failed: %s", gb_err_text(&local_err, status));
        return gb_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "invalid_reference_frame: %s", gb_err_text(&local_err, status));
        return gb_finish_unverified(out, reason, err);
    }
    if (ref_view.format != ISP_EVAL_PIX_RGB24 || ref_view.width != info_a.width ||
        ref_view.height != info_a.height) {
        fmt_text(reason, sizeof(reason),
                 "ab_mismatch:reference_frame_arm=%lux%lu_reference=%lux%lu",
                 (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_view.width,
                 (unsigned long)ref_view.height);
        return gb_finish_unverified(out, reason, err);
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
        return gb_finish_unverified(out, "no_compared_frame", err);
    }
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, gb_err_text(&local_err, status), err);
    }
    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(pair.a.format));
        return gb_finish_unverified(out, reason, err);
    }
    if (pair.a.width != info_a.width || pair.a.height != info_a.height || pair.b.width != info_a.width ||
        pair.b.height != info_a.height) {
        return gb_finish_unverified(out, "source_info_mismatch:arm_frame_dimensions_differ_from_source_info",
                                    err);
    }

    status = gb_measure_primary(&pair.a, &pair.b, &ref_view, primary_roi, &ps, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, reason, err);
    }
    if (ps.count < (uint64_t)GB_PRIMARY_MIN_PIXELS) {
        return gb_finish_unverified(out, "insufficient_target_evidence:gray_ramp_too_small", err);
    }
    {
        double mean_r = ps.sum_luma_r / (double)ps.count;
        double var_r = ps.sum_sq_luma_r / (double)ps.count - mean_r * mean_r;

        contrast_r = gb_sqrt(var_r > 0.0 ? var_r : 0.0);
    }
    if (ps.distinct_ref < GB_TARGET_MIN_LEVELS ||
        (ps.max_ref_luma - ps.min_ref_luma) < GB_TARGET_MIN_RANGE ||
        contrast_r < GB_TARGET_MIN_CONTRAST ||
        ps.gradient_pairs < (uint64_t)GB_TARGET_MIN_GRADIENT_PAIRS) {
        return gb_finish_unverified(out, "degenerate_reference:gray_ramp_flat_or_low_range", err);
    }
    {
        isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
            ISP_EVAL_MODULE_GAMMA, ISP_EVAL_REF_FULL_COLOR, &ref_view, &pair.a, NULL, NULL, pair.frame_index,
            reason, sizeof(reason));
        if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
            return gb_finish_unverified(out, reason, err);
        }
    }

    isp_eval_metric_set_valid(&out->metrics[M_CURVE_MAE], ps.sum_abs_a / (double)ps.count,
                              ps.sum_abs_b / (double)ps.count);
    isp_eval_metric_set_valid(&out->metrics[M_CURVE_RMSE], gb_sqrt(ps.sum_sq_err_a / (double)ps.count),
                              gb_sqrt(ps.sum_sq_err_b / (double)ps.count));
    isp_eval_metric_set_valid(&out->metrics[M_INVERSION_PCT],
                              (double)ps.inversion_a / (double)ps.gradient_pairs * 100.0,
                              (double)ps.inversion_b / (double)ps.gradient_pairs * 100.0);
    isp_eval_metric_set_valid(&out->metrics[M_BANDING_PCT],
                              ps.banding_gradient_pairs > 0u
                                  ? (double)ps.banding_a / (double)ps.banding_gradient_pairs * 100.0
                                  : 0.0,
                              ps.banding_gradient_pairs > 0u
                                  ? (double)ps.banding_b / (double)ps.banding_gradient_pairs * 100.0
                                  : 0.0);
    isp_eval_metric_set_valid(&out->metrics[M_EXTRA_CLIP_PCT],
                              (double)ps.extra_clip_a / (double)ps.count * 100.0,
                              (double)ps.extra_clip_b / (double)ps.count * 100.0);

    status = gb_measure_guard(&pair.a, &pair.b, &ref_view, guard_roi, &gs, reason, sizeof(reason));
    if (status != ISP_EVAL_OK) {
        return gb_finish_unverified(out, reason, err);
    }
    if (gs.count == 0u) {
        return gb_finish_unverified(out, "insufficient_guard_evidence:color_guard_empty", err);
    }
    detail_a = gs.edges > 0u ? gb_sqrt(gs.sum_sq_rgb_diff_a / (double)gs.edges) : 0.0;
    detail_b = gs.edges > 0u ? gb_sqrt(gs.sum_sq_rgb_diff_b / (double)gs.edges) : 0.0;
    color_err_a = gs.sum_abs_rgb_a / (3.0 * (double)gs.count);
    color_err_b = gs.sum_abs_rgb_b / (3.0 * (double)gs.count);
    black_pct_a = (double)gs.black_clip_a / (double)gs.count * 100.0;
    black_pct_b = (double)gs.black_clip_b / (double)gs.count * 100.0;
    white_pct_a = (double)gs.white_clip_a / (double)gs.count * 100.0;
    white_pct_b = (double)gs.white_clip_b / (double)gs.count * 100.0;
    color_clip_pct_a = (double)gs.color_clip_a / (double)gs.count * 100.0;
    color_clip_pct_b = (double)gs.color_clip_b / (double)gs.count * 100.0;
    banding_pct_a = gs.gradient_pairs > 0u ? (double)gs.banding_a / (double)gs.gradient_pairs * 100.0 : 0.0;
    banding_pct_b = gs.gradient_pairs > 0u ? (double)gs.banding_b / (double)gs.gradient_pairs * 100.0 : 0.0;

    isp_eval_metric_set_valid(&out->metrics[M_GUARD_COLOR_ERROR], color_err_a, color_err_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_BLACK_CLIP_PCT], black_pct_a, black_pct_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_WHITE_CLIP_PCT], white_pct_a, white_pct_b);
    isp_eval_metric_set_valid(&out->metrics[M_GUARD_COLOR_CLIP_PCT], color_clip_pct_a, color_clip_pct_b);
    if (gs.edges > 0u) {
        isp_eval_metric_set_valid(&out->metrics[M_GUARD_COLOR_DETAIL_RMS], detail_a, detail_b);
    } else {
        isp_eval_metric_set_invalid(&out->metrics[M_GUARD_COLOR_DETAIL_RMS],
                                    "no_adjacent_pairs_in_color_guard");
    }
    if (gs.gradient_pairs > 0u) {
        isp_eval_metric_set_valid(&out->metrics[M_GUARD_COLOR_BANDING_PCT], banding_pct_a, banding_pct_b);
    } else {
        isp_eval_metric_set_invalid(&out->metrics[M_GUARD_COLOR_BANDING_PCT],
                                    "no_gradient_pairs_in_color_guard");
    }

    guard_measured = gs.count >= (uint64_t)GB_GUARD_MIN_PIXELS && gs.edges > 0u;
    if (guard_measured) {
        if ((color_err_b - color_err_a) >= GB_COLOR_ERROR_COST_ABS &&
            (color_err_a <= 1e-12 ? true : (color_err_b - color_err_a) / color_err_a >= GB_COLOR_ERROR_COST_REL)) {
            cost_color_error = true;
        }
        if ((black_pct_b - black_pct_a) >= GB_CLIP_COST_PP) {
            cost_black = true;
        }
        if ((white_pct_b - white_pct_a) >= GB_CLIP_COST_PP) {
            cost_white = true;
        }
        if ((color_clip_pct_b - color_clip_pct_a) >= GB_CLIP_COST_PP) {
            cost_color_clip = true;
        }
        if (detail_a >= GB_DETAIL_COST_ABS && (detail_a - detail_b) >= GB_DETAIL_COST_ABS &&
            (detail_a - detail_b) / detail_a >= GB_DETAIL_COST_REL) {
            cost_detail = true;
        }
        if (gs.gradient_pairs > 0u && (banding_pct_b - banding_pct_a) >= GB_BANDING_COST_PP) {
            cost_banding = true;
        }
        if (cost_color_error || cost_black || cost_white || cost_color_clip || cost_detail || cost_banding) {
            fmt_text(note, sizeof(note),
                     "guard_cost:color_error=%d:black_clip=%d:white_clip=%d:color_clip=%d:detail_loss=%d:"
                     "banding=%d;color_err=%.3f->%.3f;clip_bw=%.2f/%.2f->%.2f/%.2f;color_clip=%.2f->%.2f;"
                     "detail_rms=%.3f->%.3f;banding=%.2f->%.2f",
                     cost_color_error ? 1 : 0, cost_black ? 1 : 0, cost_white ? 1 : 0, cost_color_clip ? 1 : 0,
                     cost_detail ? 1 : 0, cost_banding ? 1 : 0, color_err_a, color_err_b, black_pct_a,
                     white_pct_a, black_pct_b, white_pct_b, color_clip_pct_a, color_clip_pct_b, detail_a,
                     detail_b, banding_pct_a, banding_pct_b);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
        } else {
            fmt_text(note, sizeof(note),
                     "guard_clean:color_err=%.3f->%.3f;clip_bw=%.2f/%.2f->%.2f/%.2f;color_clip=%.2f->%.2f;"
                     "detail_rms=%.3f->%.3f;banding=%.2f->%.2f",
                     color_err_a, color_err_b, black_pct_a, white_pct_a, black_pct_b, white_pct_b,
                     color_clip_pct_a, color_clip_pct_b, detail_a, detail_b, banding_pct_a, banding_pct_b);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
        }
    } else {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "not_measured:insufficient_guard_evidence:color_guard_requires_pixels>=4_and_adjacent_pairs");
    }

    {
        enum gb_change c_mae = gb_classify_lower(out->metrics[M_CURVE_MAE].a_value,
                                                 out->metrics[M_CURVE_MAE].b_value, GB_TARGET_MIN_ABS_DELTA,
                                                 GB_TARGET_MIN_REL_DELTA);
        enum gb_change c_rmse = gb_classify_lower(out->metrics[M_CURVE_RMSE].a_value,
                                                  out->metrics[M_CURVE_RMSE].b_value, GB_TARGET_MIN_ABS_DELTA,
                                                  GB_TARGET_MIN_REL_DELTA);
        enum gb_change c_inv = gb_classify_lower(out->metrics[M_INVERSION_PCT].a_value,
                                                 out->metrics[M_INVERSION_PCT].b_value, GB_INVERSION_MIN_ABS,
                                                 GB_TARGET_MIN_REL_DELTA);
        enum gb_change c_band = gb_classify_lower(out->metrics[M_BANDING_PCT].a_value,
                                                  out->metrics[M_BANDING_PCT].b_value, GB_BANDING_MIN_ABS,
                                                  GB_TARGET_MIN_REL_DELTA);
        enum gb_change c_clip = gb_classify_lower(out->metrics[M_EXTRA_CLIP_PCT].a_value,
                                                  out->metrics[M_EXTRA_CLIP_PCT].b_value, GB_CLIP_MIN_ABS,
                                                  GB_TARGET_MIN_REL_DELTA);

        if (c_mae == GB_CHANGE_WORSE || c_rmse == GB_CHANGE_WORSE || c_inv == GB_CHANGE_WORSE ||
            c_band == GB_CHANGE_WORSE || c_clip == GB_CHANGE_WORSE) {
            out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else if (c_mae == GB_CHANGE_IMPROVED || c_rmse == GB_CHANGE_IMPROVED ||
                   c_inv == GB_CHANGE_IMPROVED || c_band == GB_CHANGE_IMPROVED ||
                   c_clip == GB_CHANGE_IMPROVED) {
            out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else {
            out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    }
    return isp_eval_module_result_finalize(out, err);
}
