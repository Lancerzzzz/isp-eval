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
 * color_transform (R2Y/COLORTRANS) target-referenced offline evaluator
 * (v0.4, contract 1).
 *
 * Scope: single scoring-frame NV12 8-bit A/B output evaluated against one
 * required ref.full_color PPM (RGB8) target output reference of the same
 * dimensions. Normal pixel conversion always uses the frozen shared
 * isp_eval_frame_to_rgb8() with the frame's declared range/matrix; the
 * module never normalizes range or guesses a matrix. A diagnostic U/V-swap
 * margin is computed with the same declared range/matrix formula to detect
 * swapped chroma order relative to the target.
 *
 * ROI convention (schema 1, existing primary/guard roles only):
 *   primary "color_bars" -> target RGB deviation (matrix/UV order/range)
 *   guard   "range_guard" -> gray endpoints, black/white clipping and
 *                            neutral cast protection
 *
 * Definitions, empirical thresholds and limits are frozen in
 * docs/color_transform.md. Pure C11, standard library only.
 */

#define CT_ROI_PRIMARY "color_bars"
#define CT_ROI_GUARD "range_guard"
#define CT_MIN_ROI_PIXELS 4u
#define CT_EPS 1.0e-9

/* Target evidence thresholds (project-empirical, see docs). */
#define CT_TARGET_MIN_LUMA_RANGE 8.0
#define CT_TARGET_CHROMA_PIXEL_MIN 8.0
#define CT_TARGET_MEAN_CHROMA_MIN 2.0
#define CT_TARGET_CHROMA_FRACTION_MIN 0.01
#define CT_GUARD_DARK_MAX_LUMA 32.0
#define CT_GUARD_BRIGHT_MIN_LUMA 223.0
#define CT_GUARD_NEUTRAL_SPREAD_MAX 4.0
#define CT_GUARD_EVIDENCE_FRACTION_MIN 0.001
#define CT_UV_CHROMA_MIN 8.0

/* Target change / guard cost / anti-misjudgment thresholds. */
#define CT_TARGET_ABS_MIN 0.5
#define CT_TARGET_REL_MIN 0.05
#define CT_GUARD_ERROR_ABS 0.5
#define CT_GUARD_ERROR_REL 0.05
#define CT_ENDPOINT_ERROR_ABS 1.0
#define CT_ENDPOINT_ERROR_REL 0.10
#define CT_CLIP_TARGET_MARGIN 4.0
#define CT_CLIP_INCREASE_PP 1.0
#define CT_CAST_INCREASE_ABS 1.5
#define CT_CAST_INCREASE_REL 0.10
#define CT_UV_MARGIN_DROP_ABS 2.0
#define CT_UV_MARGIN_DROP_REL 0.05
#define CT_UV_SWAP_NEGATIVE -2.0

typedef struct ct_metrics {
    isp_eval_metric_result *target_error;
    isp_eval_metric_result *primary_max_error;
    isp_eval_metric_result *primary_bias;
    isp_eval_metric_result *primary_clip;
    isp_eval_metric_result *uv_order_margin;
    isp_eval_metric_result *guard_gray_error;
    isp_eval_metric_result *guard_luma_error;
    isp_eval_metric_result *guard_dark_error;
    isp_eval_metric_result *guard_bright_error;
    isp_eval_metric_result *guard_black_clip;
    isp_eval_metric_result *guard_white_clip;
    isp_eval_metric_result *guard_neutral_cast;
    isp_eval_metric_result *guard_mean_luma;
} ct_metrics;

typedef struct ct_roi_stats {
    double pixels;
    double rgb_error_sum;
    double luma_error_sum;
    double luma_sum;
    double channel_bias_sum[3];
    double max_pixel_error;
    double clip_pixels;
    double black_clip_pixels;
    double white_clip_pixels;
    double dark_pixels;
    double dark_error_sum;
    double bright_pixels;
    double bright_error_sum;
    double neutral_pixels;
    double neutral_cast_sum;
    double uv_chroma_pixels;
    double uv_margin_sum;
} ct_roi_stats;

typedef struct ct_ref_stats {
    double full_luma_min;
    double full_luma_max;
    double full_pixels;
    double primary_pixels;
    double primary_spread_sum;
    double primary_chroma_pixels;
    double guard_pixels;
    double guard_dark_pixels;
    double guard_bright_pixels;
    double guard_neutral_pixels;
} ct_ref_stats;

static double ct_abs_double(double value)
{
    return value < 0.0 ? -value : value;
}

static double ct_max_double(double a, double b)
{
    return a > b ? a : b;
}

static double ct_luma(double r, double g, double b)
{
    return 0.299 * r + 0.587 * g + 0.114 * b;
}

static double ct_spread(double r, double g, double b)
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

static double ct_abs_double_diff(double a, double b)
{
    return a >= b ? a - b : b - a;
}

static void ct_ref_pixel(const isp_eval_frame_view *ref, uint32_t x, uint32_t y, double rgb[3])
{
    const uint8_t *p = ref->data[0] + (size_t)y * (size_t)ref->stride[0] + (size_t)x * 3u;
    rgb[0] = (double)p[0];
    rgb[1] = (double)p[1];
    rgb[2] = (double)p[2];
}

static void ct_buf_pixel(const uint8_t *buf, uint32_t width, uint32_t dx, uint32_t dy, double rgb[3])
{
    const uint8_t *p = buf + ((size_t)dy * (size_t)width + (size_t)dx) * 3u;
    rgb[0] = (double)p[0];
    rgb[1] = (double)p[1];
    rgb[2] = (double)p[2];
}

/*
 * Same frozen limited/full and BT.601/BT.709 conversion formula as core
 * isp_eval_frame_to_rgb8(). It is used ONLY for the diagnostic U/V-swap
 * counterfactual (cb_code/cr_code fed in exchanged order); normal output
 * metrics always use the shared core conversion on the actual U/V order.
 */
static void ct_decode_rgb(const isp_eval_frame_view *frame, uint8_t y_code, uint8_t cb_code, uint8_t cr_code,
                          double out[3])
{
    double y = (double)y_code;
    double cb = (double)cb_code - 128.0;
    double cr = (double)cr_code - 128.0;
    double kr;
    double kb;
    double kg;
    double r;
    double g;
    double b;

    if (frame->range == ISP_EVAL_RANGE_LIMITED) {
        y = (y - 16.0) * (255.0 / 219.0);
        cb = cb * (255.0 / 224.0);
        cr = cr * (255.0 / 224.0);
    }
    if (frame->matrix == ISP_EVAL_MATRIX_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    kg = 1.0 - kr - kb;
    r = y + 2.0 * (1.0 - kr) * cr;
    b = y + 2.0 * (1.0 - kb) * cb;
    g = y - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr;
    if (r <= 0.0) {
        r = 0.0;
    } else if (r >= 255.0) {
        r = 255.0;
    } else {
        r = (double)(uint8_t)(r + 0.5);
    }
    if (g <= 0.0) {
        g = 0.0;
    } else if (g >= 255.0) {
        g = 255.0;
    } else {
        g = (double)(uint8_t)(g + 0.5);
    }
    if (b <= 0.0) {
        b = 0.0;
    } else if (b >= 255.0) {
        b = 255.0;
    } else {
        b = (double)(uint8_t)(b + 0.5);
    }
    out[0] = r;
    out[1] = g;
    out[2] = b;
}

static void ct_nv12_swapped_rgb(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, double out[3])
{
    const uint8_t *yrow = frame->data[0] + (size_t)y * (size_t)frame->stride[0];
    const uint8_t *uvrow = frame->data[1] + (size_t)(y / 2u) * (size_t)frame->stride[1];
    const uint8_t *uv = uvrow + (size_t)(x / 2u) * 2u;

    ct_decode_rgb(frame, yrow[x], uv[1], uv[0], out);
}

static void ct_copy_text(char *dst, size_t cap, const char *text)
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

static void ct_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
{
    if (cap == 0u) {
        return;
    }
    if (err != NULL && err->message[0] != '\0') {
        ct_copy_text(dst, cap, err->message);
        return;
    }
    ct_copy_text(dst, cap, (fallback != NULL && fallback[0] != '\0') ? fallback : "unverified");
}

static void ct_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool ct_add_metrics(isp_eval_module_result *out, ct_metrics *m)
{
    memset(m, 0, sizeof(*m));
    m->target_error = isp_eval_module_result_add_metric(
        out, "target_rgb_error", "Primary color_bars RGB MAE vs RGB8 target",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_max_error = isp_eval_module_result_add_metric(
        out, "primary_rgb_max_error", "Primary color_bars max per-pixel RGB MAE vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_bias = isp_eval_module_result_add_metric(
        out, "primary_channel_bias_max", "Primary color_bars max absolute mean RGB channel bias vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->primary_clip = isp_eval_module_result_add_metric(
        out, "primary_clip_pct", "Primary color_bars unintended clipping vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels");
    m->uv_order_margin = isp_eval_module_result_add_metric(
        out, "uv_order_margin", "Chromatic pixels U/V-swap MAE margin (swap_error - normal_error; negative=swapped)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code8");
    m->guard_gray_error = isp_eval_module_result_add_metric(
        out, "guard_gray_error", "Guard range_guard RGB MAE vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_luma_error = isp_eval_module_result_add_metric(
        out, "guard_luma_error", "Guard range_guard luma error vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_dark_error = isp_eval_module_result_add_metric(
        out, "guard_dark_endpoint_error", "Guard range_guard dark-endpoint RGB MAE vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_bright_error = isp_eval_module_result_add_metric(
        out, "guard_bright_endpoint_error", "Guard range_guard bright-endpoint RGB MAE vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_black_clip = isp_eval_module_result_add_metric(
        out, "guard_black_clip_pct", "Guard range_guard unintended black clipping vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels");
    m->guard_white_clip = isp_eval_module_result_add_metric(
        out, "guard_white_clip_pct", "Guard range_guard unintended white clipping vs target",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels");
    m->guard_neutral_cast = isp_eval_module_result_add_metric(
        out, "guard_neutral_cast", "Guard range_guard neutral-pixel output chroma cast (mean RGB spread)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    m->guard_mean_luma = isp_eval_module_result_add_metric(
        out, "guard_mean_luma", "Guard range_guard mean output luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "code8");
    return m->target_error != NULL && m->primary_max_error != NULL && m->primary_bias != NULL &&
           m->primary_clip != NULL && m->uv_order_margin != NULL && m->guard_gray_error != NULL &&
           m->guard_luma_error != NULL && m->guard_dark_error != NULL && m->guard_bright_error != NULL &&
           m->guard_black_clip != NULL && m->guard_white_clip != NULL && m->guard_neutral_cast != NULL &&
           m->guard_mean_luma != NULL;
}

static void ct_invalidate_all(ct_metrics *m, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->target_error, text);
    isp_eval_metric_set_invalid(m->primary_max_error, text);
    isp_eval_metric_set_invalid(m->primary_bias, text);
    isp_eval_metric_set_invalid(m->primary_clip, text);
    isp_eval_metric_set_invalid(m->uv_order_margin, text);
    isp_eval_metric_set_invalid(m->guard_gray_error, text);
    isp_eval_metric_set_invalid(m->guard_luma_error, text);
    isp_eval_metric_set_invalid(m->guard_dark_error, text);
    isp_eval_metric_set_invalid(m->guard_bright_error, text);
    isp_eval_metric_set_invalid(m->guard_black_clip, text);
    isp_eval_metric_set_invalid(m->guard_white_clip, text);
    isp_eval_metric_set_invalid(m->guard_neutral_cast, text);
    isp_eval_metric_set_invalid(m->guard_mean_luma, text);
}

static isp_eval_status ct_finish_unverified(isp_eval_module_result *out, ct_metrics *m, const char *reason,
                                            isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    ct_invalidate_all(m, text);
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    ct_note_appendf(note, sizeof(note), &used, "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static const isp_eval_roi *ct_find_roi(const isp_eval_manifest *manifest, const char *name,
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

static bool ct_validate_roi_geometry(const isp_eval_roi *roi, uint32_t frame_w, uint32_t frame_h, char *reason,
                                     size_t cap)
{
    uint64_t pixels;

    if (roi->width == 0u || roi->height == 0u || (uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)frame_w ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)frame_h) {
        (void)snprintf(reason, cap, "invalid_roi:%s:out_of_bounds", roi->name);
        return false;
    }
    pixels = (uint64_t)roi->width * (uint64_t)roi->height;
    if (pixels < (uint64_t)CT_MIN_ROI_PIXELS) {
        (void)snprintf(reason, cap, "roi_too_small:%s:min_%u_pixels", roi->name, (unsigned)CT_MIN_ROI_PIXELS);
        return false;
    }
    if ((uint64_t)roi->width > (uint64_t)(0xFFFFFFFFu / 3u)) {
        (void)snprintf(reason, cap, "roi_too_wide:%s", roi->name);
        return false;
    }
    return true;
}

static void ct_ref_stats_arm(const isp_eval_frame_view *ref, const isp_eval_roi *primary,
                             const isp_eval_roi *guard, ct_ref_stats *rs)
{
    uint32_t x;
    uint32_t y;
    uint32_t dx;
    uint32_t dy;

    memset(rs, 0, sizeof(*rs));
    rs->full_luma_min = 1.0e30;
    rs->full_luma_max = -1.0e30;

    for (y = 0u; y < ref->height; ++y) {
        for (x = 0u; x < ref->width; ++x) {
            double rgb[3];
            double luma;

            ct_ref_pixel(ref, x, y, rgb);
            luma = ct_luma(rgb[0], rgb[1], rgb[2]);
            if (luma < rs->full_luma_min) {
                rs->full_luma_min = luma;
            }
            if (luma > rs->full_luma_max) {
                rs->full_luma_max = luma;
            }
            rs->full_pixels += 1.0;
        }
    }
    for (dy = 0u; dy < primary->height; ++dy) {
        for (dx = 0u; dx < primary->width; ++dx) {
            double rgb[3];
            double spread;

            ct_ref_pixel(ref, primary->x + dx, primary->y + dy, rgb);
            spread = ct_spread(rgb[0], rgb[1], rgb[2]);
            rs->primary_spread_sum += spread;
            if (spread >= CT_TARGET_CHROMA_PIXEL_MIN) {
                rs->primary_chroma_pixels += 1.0;
            }
            rs->primary_pixels += 1.0;
        }
    }
    for (dy = 0u; dy < guard->height; ++dy) {
        for (dx = 0u; dx < guard->width; ++dx) {
            double rgb[3];
            double luma;
            double spread;

            ct_ref_pixel(ref, guard->x + dx, guard->y + dy, rgb);
            luma = ct_luma(rgb[0], rgb[1], rgb[2]);
            spread = ct_spread(rgb[0], rgb[1], rgb[2]);
            if (luma <= CT_GUARD_DARK_MAX_LUMA) {
                rs->guard_dark_pixels += 1.0;
            }
            if (luma >= CT_GUARD_BRIGHT_MIN_LUMA) {
                rs->guard_bright_pixels += 1.0;
            }
            if (spread <= CT_GUARD_NEUTRAL_SPREAD_MAX) {
                rs->guard_neutral_pixels += 1.0;
            }
            rs->guard_pixels += 1.0;
        }
    }
}

static int ct_clipped_pixel(const double out_rgb[3], const double ref_rgb[3])
{
    int c;

    for (c = 0; c < 3; ++c) {
        if (out_rgb[c] <= 0.5 && ref_rgb[c] > CT_CLIP_TARGET_MARGIN) {
            return 1;
        }
        if (out_rgb[c] >= 254.5 && ref_rgb[c] < 255.0 - CT_CLIP_TARGET_MARGIN) {
            return 1;
        }
    }
    return 0;
}

static int ct_black_clipped_pixel(const double out_rgb[3], const double ref_rgb[3])
{
    int c;

    for (c = 0; c < 3; ++c) {
        if (out_rgb[c] <= 0.5 && ref_rgb[c] > CT_CLIP_TARGET_MARGIN) {
            return 1;
        }
    }
    return 0;
}

static int ct_white_clipped_pixel(const double out_rgb[3], const double ref_rgb[3])
{
    int c;

    for (c = 0; c < 3; ++c) {
        if (out_rgb[c] >= 254.5 && ref_rgb[c] < 255.0 - CT_CLIP_TARGET_MARGIN) {
            return 1;
        }
    }
    return 0;
}

static void ct_accumulate_roi(const isp_eval_frame_view *frame, const isp_eval_frame_view *ref,
                              const isp_eval_roi *roi, const uint8_t *buf, bool is_guard, ct_roi_stats *st)
{
    uint32_t dx;
    uint32_t dy;

    for (dy = 0u; dy < roi->height; ++dy) {
        for (dx = 0u; dx < roi->width; ++dx) {
            double out_rgb[3];
            double ref_rgb[3];
            double out_luma;
            double ref_luma;
            double rgb_err;
            double ref_spread;

            ct_buf_pixel(buf, roi->width, dx, dy, out_rgb);
            ct_ref_pixel(ref, roi->x + dx, roi->y + dy, ref_rgb);
            out_luma = ct_luma(out_rgb[0], out_rgb[1], out_rgb[2]);
            ref_luma = ct_luma(ref_rgb[0], ref_rgb[1], ref_rgb[2]);
            rgb_err = (ct_abs_double(out_rgb[0] - ref_rgb[0]) + ct_abs_double(out_rgb[1] - ref_rgb[1]) +
                       ct_abs_double(out_rgb[2] - ref_rgb[2])) /
                      3.0;
            ref_spread = ct_spread(ref_rgb[0], ref_rgb[1], ref_rgb[2]);

            st->pixels += 1.0;
            st->rgb_error_sum += rgb_err;
            st->luma_error_sum += ct_abs_double(out_luma - ref_luma);
            st->luma_sum += out_luma;
            st->channel_bias_sum[0] += out_rgb[0] - ref_rgb[0];
            st->channel_bias_sum[1] += out_rgb[1] - ref_rgb[1];
            st->channel_bias_sum[2] += out_rgb[2] - ref_rgb[2];
            if (rgb_err > st->max_pixel_error) {
                st->max_pixel_error = rgb_err;
            }
            st->clip_pixels += (double)ct_clipped_pixel(out_rgb, ref_rgb);
            st->black_clip_pixels += (double)ct_black_clipped_pixel(out_rgb, ref_rgb);
            st->white_clip_pixels += (double)ct_white_clipped_pixel(out_rgb, ref_rgb);

            if (is_guard) {
                if (ref_luma <= CT_GUARD_DARK_MAX_LUMA) {
                    st->dark_pixels += 1.0;
                    st->dark_error_sum += rgb_err;
                }
                if (ref_luma >= CT_GUARD_BRIGHT_MIN_LUMA) {
                    st->bright_pixels += 1.0;
                    st->bright_error_sum += rgb_err;
                }
                if (ref_spread <= CT_GUARD_NEUTRAL_SPREAD_MAX) {
                    st->neutral_pixels += 1.0;
                    st->neutral_cast_sum += ct_spread(out_rgb[0], out_rgb[1], out_rgb[2]);
                }
            }

            if (ref_spread >= CT_UV_CHROMA_MIN) {
                double swapped_rgb[3];
                double swapped_err;

                ct_nv12_swapped_rgb(frame, roi->x + dx, roi->y + dy, swapped_rgb);
                swapped_err = (ct_abs_double_diff(swapped_rgb[0], ref_rgb[0]) +
                               ct_abs_double_diff(swapped_rgb[1], ref_rgb[1]) +
                               ct_abs_double_diff(swapped_rgb[2], ref_rgb[2])) /
                              3.0;
                st->uv_chroma_pixels += 1.0;
                st->uv_margin_sum += swapped_err - rgb_err;
            }
        }
    }
}

static bool ct_convert_roi(const isp_eval_frame_view *frame, const isp_eval_roi *roi, const char *arm_name,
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

static bool ct_process_pair(const isp_eval_frame_view *ref, const isp_eval_pair_frame *pair,
                            const isp_eval_roi *primary, const isp_eval_roi *guard, uint8_t *buf,
                            ct_roi_stats *primary_a, ct_roi_stats *primary_b, ct_roi_stats *guard_a,
                            ct_roi_stats *guard_b, char *reason, size_t cap)
{
    if (!ct_convert_roi(&pair->a, primary, "arm_a", CT_ROI_PRIMARY, buf, reason, cap)) {
        return false;
    }
    ct_accumulate_roi(&pair->a, ref, primary, buf, false, primary_a);
    if (!ct_convert_roi(&pair->a, guard, "arm_a", CT_ROI_GUARD, buf, reason, cap)) {
        return false;
    }
    ct_accumulate_roi(&pair->a, ref, guard, buf, true, guard_a);
    if (!ct_convert_roi(&pair->b, primary, "arm_b", CT_ROI_PRIMARY, buf, reason, cap)) {
        return false;
    }
    ct_accumulate_roi(&pair->b, ref, primary, buf, false, primary_b);
    if (!ct_convert_roi(&pair->b, guard, "arm_b", CT_ROI_GUARD, buf, reason, cap)) {
        return false;
    }
    ct_accumulate_roi(&pair->b, ref, guard, buf, true, guard_b);
    return true;
}

static bool ct_worsened_lower(double a_value, double b_value, double abs_min, double rel_min)
{
    double delta = b_value - a_value;
    double threshold = ct_max_double(abs_min, rel_min * ct_abs_double(a_value));
    return delta >= threshold && delta > 0.0;
}

isp_eval_status isp_eval_eval_color_transform(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                              isp_eval_error *err)
{
    ct_metrics metrics;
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
    ct_ref_stats ref_stats;
    ct_roi_stats primary_a;
    ct_roi_stats primary_b;
    ct_roi_stats guard_a;
    ct_roi_stats guard_b;
    uint8_t *buf = NULL;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    double target_a;
    double target_b;
    double max_error_a;
    double max_error_b;
    double bias_max_a;
    double bias_max_b;
    double primary_clip_a;
    double primary_clip_b;
    double uv_margin_a;
    double uv_margin_b;
    double guard_gray_a;
    double guard_gray_b;
    double guard_luma_a;
    double guard_luma_b;
    double guard_dark_a;
    double guard_dark_b;
    double guard_bright_a;
    double guard_bright_b;
    double guard_black_clip_a;
    double guard_black_clip_b;
    double guard_white_clip_a;
    double guard_white_clip_b;
    double guard_neutral_cast_a;
    double guard_neutral_cast_b;
    double guard_mean_luma_a;
    double guard_mean_luma_b;
    double target_range;
    double target_primary_mean_spread;
    double target_primary_chroma_fraction;
    double target_error_threshold;
    double guard_required;
    double uv_pixels_a;
    double uv_pixels_b;
    double uv_drop;
    double uv_drop_threshold;
    bool guard_gray_cost;
    bool guard_luma_cost;
    bool guard_dark_cost;
    bool guard_bright_cost;
    bool guard_black_clip_cost;
    bool guard_white_clip_cost;
    bool guard_cast_cost;
    bool primary_clip_cost;
    bool uv_cost;
    bool any_cost;
    bool base_improved;
    bool uv_still_swapped;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;
    uint64_t max_pixels;
    uint64_t max_bytes;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_COLOR_TRANSFORM);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!ct_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add color_transform metrics");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        ct_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    manifest = input->manifest;

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        ct_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        ct_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info_a.format != ISP_EVAL_PIX_NV12 || info_b.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got_a=%s:got_b=%s",
                       isp_eval_pixel_format_name(info_a.format), isp_eval_pixel_format_name(info_b.format));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }

    reason[0] = '\0';
    primary_roi = ct_find_roi(manifest, CT_ROI_PRIMARY, ISP_EVAL_ROI_PRIMARY, "primary", reason, sizeof(reason));
    if (primary_roi == NULL) {
        return ct_finish_unverified(out, &metrics, reason, err);
    }
    guard_roi = ct_find_roi(manifest, CT_ROI_GUARD, ISP_EVAL_ROI_GUARD, "guard", reason, sizeof(reason));
    if (guard_roi == NULL) {
        return ct_finish_unverified(out, &metrics, reason, err);
    }
    if (!ct_validate_roi_geometry(primary_roi, info_a.width, info_a.height, reason, sizeof(reason))) {
        return ct_finish_unverified(out, &metrics, reason, err);
    }
    if (!ct_validate_roi_geometry(guard_roi, info_a.width, info_a.height, reason, sizeof(reason))) {
        return ct_finish_unverified(out, &metrics, reason, err);
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return ct_finish_unverified(out, &metrics, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        ct_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "unsupported_reference:full_color:expected_ppm_single_frame:got=%s:frames=%lu",
                       isp_eval_pixel_format_name(ref_info.format), (unsigned long)ref_info.frame_count);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_info.width != info_a.width || ref_info.height != info_a.height) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "ab_mismatch:reference_dimensions:arm=%lux%lu:reference=%lux%lu",
                       (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)ref_info.width,
                       (unsigned long)ref_info.height);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "reference_reset_failed: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "reference_read_failed: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "invalid_reference_frame: %s",
                       local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_view.format != ISP_EVAL_PIX_RGB24 || ref_view.width != info_a.width ||
        ref_view.height != info_a.height) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "ab_mismatch:reference_frame:arm=%lux%lu:reference=%s_%lux%lu",
                       (unsigned long)info_a.width, (unsigned long)info_a.height,
                       isp_eval_pixel_format_name(ref_view.format), (unsigned long)ref_view.width,
                       (unsigned long)ref_view.height);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }

    ct_ref_stats_arm(&ref_view, primary_roi, guard_roi, &ref_stats);
    target_range = ref_stats.full_luma_max - ref_stats.full_luma_min;
    if (target_range + CT_EPS < CT_TARGET_MIN_LUMA_RANGE) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "reference_degenerate:full_color:flat_target:luma_range=%.3f:min=%.1f", target_range,
                       CT_TARGET_MIN_LUMA_RANGE);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    target_primary_mean_spread =
        ref_stats.primary_pixels > 0.0 ? ref_stats.primary_spread_sum / ref_stats.primary_pixels : 0.0;
    target_primary_chroma_fraction =
        ref_stats.primary_pixels > 0.0 ? ref_stats.primary_chroma_pixels / ref_stats.primary_pixels : 0.0;
    if (ref_stats.primary_chroma_pixels < 1.0 ||
        target_primary_mean_spread + CT_EPS < CT_TARGET_MEAN_CHROMA_MIN ||
        target_primary_chroma_fraction + CT_EPS < CT_TARGET_CHROMA_FRACTION_MIN) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "reference_degenerate:full_color:no_target_chroma_evidence:mean_spread=%.3f:"
                       "chroma_fraction=%.3f",
                       target_primary_mean_spread, target_primary_chroma_fraction);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    guard_required = ref_stats.guard_pixels * CT_GUARD_EVIDENCE_FRACTION_MIN;
    if (guard_required < 1.0) {
        guard_required = 1.0;
    }
    if (ref_stats.guard_dark_pixels < guard_required) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "guard_evidence_missing:range_guard:no_dark_endpoint:count=%.0f:min=%.0f",
                       ref_stats.guard_dark_pixels, guard_required);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_stats.guard_bright_pixels < guard_required) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "guard_evidence_missing:range_guard:no_bright_endpoint:count=%.0f:min=%.0f",
                       ref_stats.guard_bright_pixels, guard_required);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (ref_stats.guard_neutral_pixels < guard_required) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "guard_evidence_missing:range_guard:no_neutral_pixels:count=%.0f:min=%.0f",
                       ref_stats.guard_neutral_pixels, guard_required);
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }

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
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for color_transform roi buffer");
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
            ct_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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
                ISP_EVAL_MODULE_COLOR_TRANSFORM, ISP_EVAL_REF_FULL_COLOR, &ref_view, &frame.a, NULL, NULL,
                frame.frame_index, fail_reason, sizeof(fail_reason));
            if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
                failed = true;
                break;
            }
        }
        if (!ct_process_pair(&ref_view, &frame, primary_roi, guard_roi, buf, &primary_a, &primary_b, &guard_a,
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
        return ct_finish_unverified(out, &metrics, fail_reason, err);
    }

    target_a = primary_a.pixels > 0.0 ? primary_a.rgb_error_sum / primary_a.pixels : 0.0;
    target_b = primary_b.pixels > 0.0 ? primary_b.rgb_error_sum / primary_b.pixels : 0.0;
    max_error_a = primary_a.max_pixel_error;
    max_error_b = primary_b.max_pixel_error;
    bias_max_a = 0.0;
    bias_max_b = 0.0;
    if (primary_a.pixels > 0.0) {
        double r = ct_abs_double(primary_a.channel_bias_sum[0] / primary_a.pixels);
        double g = ct_abs_double(primary_a.channel_bias_sum[1] / primary_a.pixels);
        double b = ct_abs_double(primary_a.channel_bias_sum[2] / primary_a.pixels);
        bias_max_a = ct_max_double(r, ct_max_double(g, b));
    }
    if (primary_b.pixels > 0.0) {
        double r = ct_abs_double(primary_b.channel_bias_sum[0] / primary_b.pixels);
        double g = ct_abs_double(primary_b.channel_bias_sum[1] / primary_b.pixels);
        double b = ct_abs_double(primary_b.channel_bias_sum[2] / primary_b.pixels);
        bias_max_b = ct_max_double(r, ct_max_double(g, b));
    }
    primary_clip_a = primary_a.pixels > 0.0 ? 100.0 * primary_a.clip_pixels / primary_a.pixels : 0.0;
    primary_clip_b = primary_b.pixels > 0.0 ? 100.0 * primary_b.clip_pixels / primary_b.pixels : 0.0;
    uv_pixels_a = primary_a.uv_chroma_pixels + guard_a.uv_chroma_pixels;
    uv_pixels_b = primary_b.uv_chroma_pixels + guard_b.uv_chroma_pixels;
    uv_margin_a = uv_pixels_a > 0.0 ? (primary_a.uv_margin_sum + guard_a.uv_margin_sum) / uv_pixels_a : 0.0;
    uv_margin_b = uv_pixels_b > 0.0 ? (primary_b.uv_margin_sum + guard_b.uv_margin_sum) / uv_pixels_b : 0.0;
    guard_gray_a = guard_a.pixels > 0.0 ? guard_a.rgb_error_sum / guard_a.pixels : 0.0;
    guard_gray_b = guard_b.pixels > 0.0 ? guard_b.rgb_error_sum / guard_b.pixels : 0.0;
    guard_luma_a = guard_a.pixels > 0.0 ? guard_a.luma_error_sum / guard_a.pixels : 0.0;
    guard_luma_b = guard_b.pixels > 0.0 ? guard_b.luma_error_sum / guard_b.pixels : 0.0;
    guard_dark_a = guard_a.dark_pixels > 0.0 ? guard_a.dark_error_sum / guard_a.dark_pixels : 0.0;
    guard_dark_b = guard_b.dark_pixels > 0.0 ? guard_b.dark_error_sum / guard_b.dark_pixels : 0.0;
    guard_bright_a = guard_a.bright_pixels > 0.0 ? guard_a.bright_error_sum / guard_a.bright_pixels : 0.0;
    guard_bright_b = guard_b.bright_pixels > 0.0 ? guard_b.bright_error_sum / guard_b.bright_pixels : 0.0;
    guard_black_clip_a = guard_a.pixels > 0.0 ? 100.0 * guard_a.black_clip_pixels / guard_a.pixels : 0.0;
    guard_black_clip_b = guard_b.pixels > 0.0 ? 100.0 * guard_b.black_clip_pixels / guard_b.pixels : 0.0;
    guard_white_clip_a = guard_a.pixels > 0.0 ? 100.0 * guard_a.white_clip_pixels / guard_a.pixels : 0.0;
    guard_white_clip_b = guard_b.pixels > 0.0 ? 100.0 * guard_b.white_clip_pixels / guard_b.pixels : 0.0;
    guard_neutral_cast_a = guard_a.neutral_pixels > 0.0 ? guard_a.neutral_cast_sum / guard_a.neutral_pixels : 0.0;
    guard_neutral_cast_b = guard_b.neutral_pixels > 0.0 ? guard_b.neutral_cast_sum / guard_b.neutral_pixels : 0.0;
    guard_mean_luma_a = guard_a.pixels > 0.0 ? guard_a.luma_sum / guard_a.pixels : 0.0;
    guard_mean_luma_b = guard_b.pixels > 0.0 ? guard_b.luma_sum / guard_b.pixels : 0.0;

    isp_eval_metric_set_valid(metrics.target_error, target_a, target_b);
    isp_eval_metric_set_valid(metrics.primary_max_error, max_error_a, max_error_b);
    isp_eval_metric_set_valid(metrics.primary_bias, bias_max_a, bias_max_b);
    isp_eval_metric_set_valid(metrics.primary_clip, primary_clip_a, primary_clip_b);
    isp_eval_metric_set_valid(metrics.uv_order_margin, uv_margin_a, uv_margin_b);
    isp_eval_metric_set_valid(metrics.guard_gray_error, guard_gray_a, guard_gray_b);
    isp_eval_metric_set_valid(metrics.guard_luma_error, guard_luma_a, guard_luma_b);
    isp_eval_metric_set_valid(metrics.guard_dark_error, guard_dark_a, guard_dark_b);
    isp_eval_metric_set_valid(metrics.guard_bright_error, guard_bright_a, guard_bright_b);
    isp_eval_metric_set_valid(metrics.guard_black_clip, guard_black_clip_a, guard_black_clip_b);
    isp_eval_metric_set_valid(metrics.guard_white_clip, guard_white_clip_a, guard_white_clip_b);
    isp_eval_metric_set_valid(metrics.guard_neutral_cast, guard_neutral_cast_a, guard_neutral_cast_b);
    isp_eval_metric_set_valid(metrics.guard_mean_luma, guard_mean_luma_a, guard_mean_luma_b);

    target_error_threshold = ct_max_double(CT_TARGET_ABS_MIN, CT_TARGET_REL_MIN * ct_abs_double(target_a));
    if (target_a - target_b >= target_error_threshold && target_a > target_b) {
        base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (target_b - target_a >= target_error_threshold && target_b > target_a) {
        base_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }
    base_improved = base_outcome == ISP_EVAL_OUTCOME_IMPROVED;

    guard_gray_cost = ct_worsened_lower(guard_gray_a, guard_gray_b, CT_GUARD_ERROR_ABS, CT_GUARD_ERROR_REL);
    guard_luma_cost = ct_worsened_lower(guard_luma_a, guard_luma_b, CT_GUARD_ERROR_ABS, CT_GUARD_ERROR_REL);
    guard_dark_cost = ct_worsened_lower(guard_dark_a, guard_dark_b, CT_ENDPOINT_ERROR_ABS, CT_ENDPOINT_ERROR_REL);
    guard_bright_cost = ct_worsened_lower(guard_bright_a, guard_bright_b, CT_ENDPOINT_ERROR_ABS, CT_ENDPOINT_ERROR_REL);
    guard_black_clip_cost = (guard_black_clip_b - guard_black_clip_a) >= CT_CLIP_INCREASE_PP;
    guard_white_clip_cost = (guard_white_clip_b - guard_white_clip_a) >= CT_CLIP_INCREASE_PP;
    guard_cast_cost = (guard_neutral_cast_b - guard_neutral_cast_a) >=
                          ct_max_double(CT_CAST_INCREASE_ABS, CT_CAST_INCREASE_REL * guard_neutral_cast_a) &&
                      guard_neutral_cast_b > guard_neutral_cast_a;
    primary_clip_cost = (primary_clip_b - primary_clip_a) >= CT_CLIP_INCREASE_PP;
    uv_drop = uv_margin_a - uv_margin_b;
    uv_drop_threshold = ct_max_double(CT_UV_MARGIN_DROP_ABS, CT_UV_MARGIN_DROP_REL * ct_abs_double(uv_margin_a));
    uv_cost = uv_drop >= uv_drop_threshold && uv_drop > 0.0;
    any_cost = guard_gray_cost || guard_luma_cost || guard_dark_cost || guard_bright_cost || guard_black_clip_cost ||
               guard_white_clip_cost || guard_cast_cost || primary_clip_cost || uv_cost;
    uv_still_swapped = uv_margin_b < CT_UV_SWAP_NEGATIVE;

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        ct_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (guard_gray_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_gray_error_increase=%.3f;",
                            guard_gray_b - guard_gray_a);
        }
        if (guard_luma_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_luma_error_increase=%.3f;",
                            guard_luma_b - guard_luma_a);
        }
        if (guard_dark_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_dark_endpoint_error_increase=%.3f;",
                            guard_dark_b - guard_dark_a);
        }
        if (guard_bright_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_bright_endpoint_error_increase=%.3f;",
                            guard_bright_b - guard_bright_a);
        }
        if (guard_black_clip_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_black_clip_increase_pp=%.2f;",
                            guard_black_clip_b - guard_black_clip_a);
        }
        if (guard_white_clip_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_white_clip_increase_pp=%.2f;",
                            guard_white_clip_b - guard_white_clip_a);
        }
        if (guard_cast_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " guard_neutral_cast_increase=%.3f;",
                            guard_neutral_cast_b - guard_neutral_cast_a);
        }
        if (primary_clip_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " primary_clip_increase_pp=%.2f;",
                            primary_clip_b - primary_clip_a);
        }
        if (uv_cost) {
            ct_note_appendf(note, sizeof(note), &note_used, " uv_order_margin_drop=%.3f(A=%.3f,B=%.3f);", uv_drop,
                            uv_margin_a, uv_margin_b);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else {
        ct_note_appendf(note, sizeof(note), &note_used,
                        "range_guard_measured: gray_error=%.3f; luma_error=%.3f; dark_error=%.3f; "
                        "bright_error=%.3f; black_clip=%.2f%%; white_clip=%.2f%%; neutral_cast=%.3f; "
                        "uv_margin=%.3f; all within thresholds",
                        guard_gray_b, guard_luma_b, guard_dark_b, guard_bright_b, guard_black_clip_b,
                        guard_white_clip_b, guard_neutral_cast_b, uv_margin_b);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (base_improved && uv_still_swapped) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:uv_order_swapped");
    }
    return isp_eval_module_result_finalize(out, err);
}
