/*
 * W7 demosaic effect evaluator (contract version 1).
 *
 * Compares two externally demosaiced single-frame PPM/RGB24 outputs
 * (arm A = baseline/off, arm B = candidate/on) against one shared full-color
 * PPM reference. It never reads Bayer/RAW data and is not an ISP.
 *
 * Masks are derived ONLY from the full-color reference and the manifest
 * ROIs, so both arms are always evaluated on exactly the same pixel set:
 *   - edge mask: reference luma gradient magnitude >= DEMOSAIC_EDGE_GRAD_MIN
 *   - neutral mask: reference max(|Cb|, |Cr|) <= DEMOSAIC_NEUTRAL_CHROMA_MAX
 *   - primary ROIs feed target metrics; guard ROIs feed side-effect metrics
 *
 * See docs/demosaic.md for formulas, units, empirical thresholds and the
 * provable domain.
 */

#include "isp_eval/analysis.h"

#include "isp_eval/error.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Empirical thresholds/constants (frozen in docs/demosaic.md). */
#define DEMOSAIC_NEUTRAL_CHROMA_MAX 8.0   /* code8, max(|Cb|, |Cr|) */
#define DEMOSAIC_EDGE_GRAD_MIN 12.0       /* code8/px, |dx| + |dy| luma gradient */
#define DEMOSAIC_MIN_EDGE_PIXELS 8u       /* minimum reference edge pixels */
#define DEMOSAIC_MIN_COLOR_PIXELS 8u      /* minimum real-color pixels */
#define DEMOSAIC_ABS_DELTA_MIN 0.5        /* code8 or code8/px */
#define DEMOSAIC_REL_DELTA_MIN 0.05       /* 5 % of the A-side value */

typedef enum demosaic_change {
    DEMOSAIC_CHANGE_UNCHANGED = 0,
    DEMOSAIC_CHANGE_IMPROVED = 1,
    DEMOSAIC_CHANGE_WORSE = 2
} demosaic_change;

typedef struct demosaic_primary_stats {
    uint64_t neutral_edge_count;
    double neutral_chroma_a;
    double neutral_chroma_b;
    double neutral_mae_a;
    double neutral_mae_b;
    uint64_t color_edge_count;
    double color_mae_a;
    double color_mae_b;
} demosaic_primary_stats;

typedef struct demosaic_guard_stats {
    uint64_t edge_count;
    double sharpness_a;
    double sharpness_b;
    double edge_mae_a;
    double edge_mae_b;
    uint64_t zipper_pairs;
    double zipper_a;
    double zipper_b;
    uint64_t color_count;
    double color_mae_a;
    double color_mae_b;
} demosaic_guard_stats;

static double demosaic_abs(double value)
{
    return value < 0.0 ? -value : value;
}

static void frame_rgb_at(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, double rgb[3])
{
    const uint8_t *p = frame->data[0] + (size_t)y * (size_t)frame->stride[0] + (size_t)x * 3u;
    rgb[0] = (double)p[0];
    rgb[1] = (double)p[1];
    rgb[2] = (double)p[2];
}

/* BT.601 full-range RGB -> Y/Cb/Cr on the 8-bit code scale (Cb/Cr centered). */
static void rgb_to_ycc(const double rgb[3], double *y, double *cb, double *cr)
{
    double r = rgb[0];
    double g = rgb[1];
    double b = rgb[2];
    *y = 0.299 * r + 0.587 * g + 0.114 * b;
    *cb = -0.168736 * r - 0.331264 * g + 0.5 * b;
    *cr = 0.5 * r - 0.418688 * g - 0.081312 * b;
}

static double frame_luma_at(const isp_eval_frame_view *frame, uint32_t x, uint32_t y)
{
    double rgb[3];
    frame_rgb_at(frame, x, y, rgb);
    return 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2];
}

/*
 * L1 luma gradient magnitude in code8 per pixel step, computed strictly
 * inside the ROI [x0, x1) x [y0, y1): interior pixels use central
 * differences, ROI-border pixels use the available one-sided difference
 * inside the ROI, and single-row/column ROIs use 0 on that axis. This keeps
 * ROI measurements independent of pixels outside the ROI.
 */
static double roi_gradient_at(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t x0, uint32_t y0,
                              uint32_t x1, uint32_t y1)
{
    double dx = 0.0;
    double dy = 0.0;

    if (x1 > x0 + 1u) {
        if (x == x0) {
            dx = frame_luma_at(frame, x0 + 1u, y) - frame_luma_at(frame, x0, y);
        } else if (x + 1u >= x1) {
            dx = frame_luma_at(frame, x1 - 1u, y) - frame_luma_at(frame, x1 - 2u, y);
        } else {
            dx = (frame_luma_at(frame, x + 1u, y) - frame_luma_at(frame, x - 1u, y)) * 0.5;
        }
    }
    if (y1 > y0 + 1u) {
        if (y == y0) {
            dy = frame_luma_at(frame, x, y0 + 1u) - frame_luma_at(frame, x, y0);
        } else if (y + 1u >= y1) {
            dy = frame_luma_at(frame, x, y1 - 1u) - frame_luma_at(frame, x, y1 - 2u);
        } else {
            dy = (frame_luma_at(frame, x, y + 1u) - frame_luma_at(frame, x, y - 1u)) * 0.5;
        }
    }
    return demosaic_abs(dx) + demosaic_abs(dy);
}

static double rgb_mae_between(const double a[3], const double b[3])
{
    return (demosaic_abs(a[0] - b[0]) + demosaic_abs(a[1] - b[1]) + demosaic_abs(a[2] - b[2])) / 3.0;
}

static double chroma_l1_between(double cb0, double cr0, double cb1, double cr1)
{
    return (demosaic_abs(cb0 - cb1) + demosaic_abs(cr0 - cr1)) * 0.5;
}

static void accumulate_zipper_pair(const isp_eval_frame_view *ref, const isp_eval_frame_view *a,
                                   const isp_eval_frame_view *b, uint32_t qx, uint32_t qy, double ref_yp,
                                   double a_yp, double b_yp, demosaic_guard_stats *gs)
{
    double ref_yq = frame_luma_at(ref, qx, qy);
    double a_yq = frame_luma_at(a, qx, qy);
    double b_yq = frame_luma_at(b, qx, qy);

    ++gs->zipper_pairs;
    gs->zipper_a += demosaic_abs((a_yp - ref_yp) - (a_yq - ref_yq));
    gs->zipper_b += demosaic_abs((b_yp - ref_yp) - (b_yq - ref_yq));
}

static void accumulate_rois(const isp_eval_manifest *manifest, const isp_eval_frame_view *ref,
                            const isp_eval_frame_view *a, const isp_eval_frame_view *b,
                            demosaic_primary_stats *ps, demosaic_guard_stats *gs)
{
    size_t i;
    size_t roi_count = manifest->roi_count;
    if (roi_count > ISP_EVAL_MAX_ROIS) {
        roi_count = ISP_EVAL_MAX_ROIS;
    }

    for (i = 0; i < roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        bool is_primary = roi->role == ISP_EVAL_ROI_PRIMARY;
        bool is_guard = roi->role == ISP_EVAL_ROI_GUARD;
        uint32_t x0;
        uint32_t y0;
        uint32_t x1;
        uint32_t y1;
        uint32_t x;
        uint32_t y;

        if (!is_primary && !is_guard) {
            continue;
        }
        x0 = roi->x;
        y0 = roi->y;
        x1 = roi->x + roi->width;
        y1 = roi->y + roi->height;

        for (y = y0; y < y1; ++y) {
            for (x = x0; x < x1; ++x) {
                double ref_rgb[3];
                double a_rgb[3];
                double b_rgb[3];
                double ref_y;
                double ref_cb;
                double ref_cr;
                double a_y;
                double a_cb;
                double a_cr;
                double b_y;
                double b_cb;
                double b_cr;
                double chroma_mag;
                double ref_grad;
                bool neutral;
                bool edge;

                frame_rgb_at(ref, x, y, ref_rgb);
                rgb_to_ycc(ref_rgb, &ref_y, &ref_cb, &ref_cr);
                chroma_mag = demosaic_abs(ref_cb) > demosaic_abs(ref_cr) ? demosaic_abs(ref_cb)
                                                                        : demosaic_abs(ref_cr);
                neutral = chroma_mag <= DEMOSAIC_NEUTRAL_CHROMA_MAX;
                ref_grad = roi_gradient_at(ref, x, y, x0, y0, x1, y1);
                edge = ref_grad >= DEMOSAIC_EDGE_GRAD_MIN;

                frame_rgb_at(a, x, y, a_rgb);
                frame_rgb_at(b, x, y, b_rgb);
                rgb_to_ycc(a_rgb, &a_y, &a_cb, &a_cr);
                rgb_to_ycc(b_rgb, &b_y, &b_cb, &b_cr);

                if (is_primary) {
                    if (edge && neutral) {
                        ++ps->neutral_edge_count;
                        ps->neutral_chroma_a += chroma_l1_between(a_cb, a_cr, ref_cb, ref_cr);
                        ps->neutral_chroma_b += chroma_l1_between(b_cb, b_cr, ref_cb, ref_cr);
                        ps->neutral_mae_a += rgb_mae_between(a_rgb, ref_rgb);
                        ps->neutral_mae_b += rgb_mae_between(b_rgb, ref_rgb);
                    } else if (edge && !neutral) {
                        ++ps->color_edge_count;
                        ps->color_mae_a += rgb_mae_between(a_rgb, ref_rgb);
                        ps->color_mae_b += rgb_mae_between(b_rgb, ref_rgb);
                    }
                } else {
                    if (edge) {
                        ++gs->edge_count;
                        gs->sharpness_a += roi_gradient_at(a, x, y, x0, y0, x1, y1);
                        gs->sharpness_b += roi_gradient_at(b, x, y, x0, y0, x1, y1);
                        gs->edge_mae_a += rgb_mae_between(a_rgb, ref_rgb);
                        gs->edge_mae_b += rgb_mae_between(b_rgb, ref_rgb);
                        if (x + 1u < x1) {
                            accumulate_zipper_pair(ref, a, b, x + 1u, y, ref_y, a_y, b_y, gs);
                        }
                        if (y + 1u < y1) {
                            accumulate_zipper_pair(ref, a, b, x, y + 1u, ref_y, a_y, b_y, gs);
                        }
                    }
                    if (!neutral) {
                        ++gs->color_count;
                        gs->color_mae_a += rgb_mae_between(a_rgb, ref_rgb);
                        gs->color_mae_b += rgb_mae_between(b_rgb, ref_rgb);
                    }
                }
            }
        }
    }
}

static double change_threshold(double a_value)
{
    double rel = DEMOSAIC_REL_DELTA_MIN * demosaic_abs(a_value);
    return rel > DEMOSAIC_ABS_DELTA_MIN ? rel : DEMOSAIC_ABS_DELTA_MIN;
}

static demosaic_change classify_change(double a_value, double b_value, isp_eval_metric_direction direction)
{
    double threshold = change_threshold(a_value);

    if (direction == ISP_EVAL_DIR_HIGHER_IS_BETTER) {
        if (b_value - a_value >= threshold) {
            return DEMOSAIC_CHANGE_IMPROVED;
        }
        if (a_value - b_value >= threshold) {
            return DEMOSAIC_CHANGE_WORSE;
        }
        return DEMOSAIC_CHANGE_UNCHANGED;
    }
    if (direction == ISP_EVAL_DIR_LOWER_IS_BETTER) {
        if (a_value - b_value >= threshold) {
            return DEMOSAIC_CHANGE_IMPROVED;
        }
        if (b_value - a_value >= threshold) {
            return DEMOSAIC_CHANGE_WORSE;
        }
        return DEMOSAIC_CHANGE_UNCHANGED;
    }
    return DEMOSAIC_CHANGE_UNCHANGED;
}

static isp_eval_metric_result *add_metric(isp_eval_module_result *out, const char *id, const char *label,
                                          isp_eval_metric_role role, isp_eval_metric_direction direction,
                                          const char *unit)
{
    return isp_eval_module_result_add_metric(out, id, label, role, direction, unit);
}

static isp_eval_status finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    isp_eval_metric_result *metric;
    isp_eval_status status;
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_module_result_set_unverified(out, text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, text);
    metric = add_metric(out, "neutral_false_color", "Neutral edge false color vs full-color ref",
                        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    if (metric == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append target metric");
    }
    isp_eval_metric_set_invalid(metric, text);
    status = isp_eval_module_result_finalize(out, err);
    return status;
}

static isp_eval_status finish_reasonf(isp_eval_module_result *out, isp_eval_error *err, const char *format, ...)
{
    char reason[ISP_EVAL_REASON_MAX];
    va_list args;

    va_start(args, format);
    (void)vsnprintf(reason, sizeof(reason), format, args);
    va_end(args);
    return finish_unverified(out, reason, err);
}

static isp_eval_status add_invalid_metric(isp_eval_module_result *out, isp_eval_error *err, const char *id,
                                          const char *label, isp_eval_metric_role role,
                                          isp_eval_metric_direction direction, const char *unit,
                                          const char *reason)
{
    isp_eval_metric_result *metric = add_metric(out, id, label, role, direction, unit);
    if (metric == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append metric");
    }
    isp_eval_metric_set_invalid(metric, reason);
    return ISP_EVAL_OK;
}

static isp_eval_status add_valid_metric(isp_eval_module_result *out, isp_eval_error *err, const char *id,
                                        const char *label, isp_eval_metric_role role,
                                        isp_eval_metric_direction direction, const char *unit, double a_value,
                                        double b_value)
{
    isp_eval_metric_result *metric = add_metric(out, id, label, role, direction, unit);
    if (metric == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append metric");
    }
    isp_eval_metric_set_valid(metric, a_value, b_value);
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_eval_demosaic(const isp_eval_eval_input *input, isp_eval_module_result *out,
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
    isp_eval_status status;
    char reason[ISP_EVAL_REASON_MAX];
    size_t guard_roi_count = 0;
    size_t i;
    demosaic_primary_stats ps;
    demosaic_guard_stats gs;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_DEMOSAIC);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        const char *text = local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status);
        return finish_unverified(out, text, err);
    }
    manifest = input->manifest;

    /* Require PPM/RGB24 arms. */
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        const char *text = local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status);
        return finish_unverified(out, text, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        const char *text = local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status);
        return finish_unverified(out, text, err);
    }
    if (info_a.format != ISP_EVAL_PIX_RGB24 || info_b.format != ISP_EVAL_PIX_RGB24) {
        return finish_unverified(out, "unsupported_format: demosaic requires ppm/rgb24 arms", err);
    }
    if (manifest->frame_count != 1u) {
        return finish_unverified(out, "unsupported_sequence: demosaic requires frame_count=1", err);
    }

    /* Required shared full-color reference. */
    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        const char *text = local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status);
        return finish_unverified(out, text, err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        return finish_unverified(out, "unsupported_format: full_color reference must be ppm single frame", err);
    }
    if (ref_info.width != info_a.width || ref_info.height != info_a.height) {
        return finish_reasonf(out, err, "ab_mismatch: reference dimensions arm=%lux%lu reference=%lux%lu",
                              (unsigned long)info_a.width, (unsigned long)info_a.height,
                              (unsigned long)ref_info.width, (unsigned long)ref_info.height);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        return finish_reasonf(out, err, "reference_reset_failed: %s",
                              local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        return finish_reasonf(out, err, "reference_read_failed: %s",
                              local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        return finish_reasonf(out, err, "invalid_reference_frame: %s",
                              local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    if (ref_view.width != info_a.width || ref_view.height != info_a.height ||
        ref_view.format != ISP_EVAL_PIX_RGB24) {
        return finish_reasonf(out, err, "ab_mismatch: reference frame dimensions arm=%lux%lu reference=%lux%lu",
                              (unsigned long)info_a.width, (unsigned long)info_a.height,
                              (unsigned long)ref_view.width, (unsigned long)ref_view.height);
    }

    /* Fetch the single compared A/B frame (skipping any warmup pairs). */
    status = ISP_EVAL_EOF;
    isp_eval_error_clear(&local_err);
    for (;;) {
        status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
        if (status != ISP_EVAL_OK) {
            break;
        }
        if (!pair.is_warmup) {
            break;
        }
    }
    if (status == ISP_EVAL_EOF) {
        return finish_unverified(out, "no_compared_frame", err);
    }
    if (status != ISP_EVAL_OK) {
        const char *text = local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status);
        return finish_unverified(out, text, err);
    }
    if (pair.a.format != ISP_EVAL_PIX_RGB24 || pair.b.format != ISP_EVAL_PIX_RGB24) {
        return finish_unverified(out, "unsupported_format: demosaic requires ppm/rgb24 arms", err);
    }
    if (pair.a.width != info_a.width || pair.a.height != info_a.height || pair.b.width != info_a.width ||
        pair.b.height != info_a.height) {
        return finish_unverified(out, "source_info_mismatch: arm frame dimensions differ from source info", err);
    }

    memset(&ps, 0, sizeof(ps));
    memset(&gs, 0, sizeof(gs));
    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        if (manifest->rois[i].role == ISP_EVAL_ROI_GUARD) {
            ++guard_roi_count;
        }
    }
    accumulate_rois(manifest, &ref_view, &pair.a, &pair.b, &ps, &gs);

    /* ---- Target metrics (primary ROIs, reference-derived masks) ---- */
    {
        bool has_target = false;
        bool any_improved = false;
        bool any_worse = false;

        if (ps.neutral_edge_count >= (uint64_t)DEMOSAIC_MIN_EDGE_PIXELS) {
            double count = (double)ps.neutral_edge_count;
            double nfc_a = ps.neutral_chroma_a / count;
            double nfc_b = ps.neutral_chroma_b / count;
            double nee_a = ps.neutral_mae_a / count;
            double nee_b = ps.neutral_mae_b / count;
            demosaic_change c1;
            demosaic_change c2;

            status = add_valid_metric(out, err, "neutral_false_color",
                                      "Neutral edge false color vs full-color ref",
                                      ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", nfc_a,
                                      nfc_b);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            status = add_valid_metric(out, err, "neutral_edge_error",
                                      "Neutral edge RGB MAE vs full-color ref", ISP_EVAL_METRIC_ROLE_TARGET,
                                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", nee_a, nee_b);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            has_target = true;
            c1 = classify_change(nfc_a, nfc_b, ISP_EVAL_DIR_LOWER_IS_BETTER);
            c2 = classify_change(nee_a, nee_b, ISP_EVAL_DIR_LOWER_IS_BETTER);
            if (c1 == DEMOSAIC_CHANGE_IMPROVED || c2 == DEMOSAIC_CHANGE_IMPROVED) {
                any_improved = true;
            }
            if (c1 == DEMOSAIC_CHANGE_WORSE || c2 == DEMOSAIC_CHANGE_WORSE) {
                any_worse = true;
            }
        }
        if (ps.color_edge_count >= (uint64_t)DEMOSAIC_MIN_COLOR_PIXELS) {
            double count = (double)ps.color_edge_count;
            double cee_a = ps.color_mae_a / count;
            double cee_b = ps.color_mae_b / count;
            demosaic_change c3;

            status = add_valid_metric(out, err, "color_edge_error",
                                      "Real-color edge RGB MAE vs full-color ref", ISP_EVAL_METRIC_ROLE_TARGET,
                                      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", cee_a, cee_b);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            has_target = true;
            c3 = classify_change(cee_a, cee_b, ISP_EVAL_DIR_LOWER_IS_BETTER);
            if (c3 == DEMOSAIC_CHANGE_IMPROVED) {
                any_improved = true;
            }
            if (c3 == DEMOSAIC_CHANGE_WORSE) {
                any_worse = true;
            }
        }

        if (!has_target) {
            const char *reason_text = (ps.neutral_edge_count == 0u && ps.color_edge_count == 0u)
                                          ? "no_valid_edge_pixels"
                                          : "insufficient_edge_pixels";
            status = add_invalid_metric(out, err, "neutral_false_color",
                                        "Neutral edge false color vs full-color ref",
                                        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                        reason_text);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            status = add_invalid_metric(out, err, "neutral_edge_error",
                                        "Neutral edge RGB MAE vs full-color ref", ISP_EVAL_METRIC_ROLE_TARGET,
                                        ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", reason_text);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            isp_eval_module_result_set_unverified(out, reason_text);
        } else if (any_worse) {
            out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else if (any_improved) {
            out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else {
            out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    }

    /* ---- Side-effect metrics (guard ROIs) ---- */
    {
        bool has_edge = gs.edge_count >= (uint64_t)DEMOSAIC_MIN_EDGE_PIXELS;
        bool has_color = gs.color_count >= (uint64_t)DEMOSAIC_MIN_COLOR_PIXELS;
        bool has_zipper = gs.zipper_pairs > 0u;
        const char *edge_invalid_reason;
        const char *color_invalid_reason;

        if (guard_roi_count == 0u) {
            edge_invalid_reason = "missing_guard_roi";
            color_invalid_reason = "missing_guard_roi";
        } else if (has_edge) {
            edge_invalid_reason = "not_applicable";
            color_invalid_reason = has_color ? "not_applicable"
                                             : (gs.color_count == 0u
                                                    ? "no_real_color_pixels_in_guard_roi"
                                                    : "insufficient_real_color_pixels_in_guard_roi");
        } else {
            edge_invalid_reason = gs.edge_count == 0u ? "no_valid_guard_edge_pixels" : "insufficient_guard_edge_pixels";
            color_invalid_reason = has_color ? "not_applicable"
                                             : (gs.color_count == 0u
                                                    ? "no_real_color_pixels_in_guard_roi"
                                                    : "insufficient_real_color_pixels_in_guard_roi");
        }

        if (has_edge) {
            double count = (double)gs.edge_count;
            double sharp_a = gs.sharpness_a / count;
            double sharp_b = gs.sharpness_b / count;
            double edge_mae_a = gs.edge_mae_a / count;
            double edge_mae_b = gs.edge_mae_b / count;

            status = add_valid_metric(out, err, "guard_sharpness", "Guard edge sharpness (luma gradient)",
                                      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code8/px",
                                      sharp_a, sharp_b);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            if (has_zipper) {
                double pairs = (double)gs.zipper_pairs;
                status = add_valid_metric(out, err, "guard_zipper", "Guard zipper artifact (luma error jump)",
                                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                          gs.zipper_a / pairs, gs.zipper_b / pairs);
            } else {
                status = add_invalid_metric(out, err, "guard_zipper", "Guard zipper artifact (luma error jump)",
                                            ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                            "no_adjacent_guard_edge_pairs");
            }
            if (status != ISP_EVAL_OK) {
                return status;
            }
            status = add_valid_metric(out, err, "guard_edge_error", "Guard edge RGB MAE vs full-color ref",
                                      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                      edge_mae_a, edge_mae_b);
            if (status != ISP_EVAL_OK) {
                return status;
            }
        } else {
            status = add_invalid_metric(out, err, "guard_sharpness", "Guard edge sharpness (luma gradient)",
                                        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code8/px",
                                        edge_invalid_reason);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            status = add_invalid_metric(out, err, "guard_zipper", "Guard zipper artifact (luma error jump)",
                                        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                        edge_invalid_reason);
            if (status != ISP_EVAL_OK) {
                return status;
            }
            status = add_invalid_metric(out, err, "guard_edge_error", "Guard edge RGB MAE vs full-color ref",
                                        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                        edge_invalid_reason);
            if (status != ISP_EVAL_OK) {
                return status;
            }
        }

        if (has_color) {
            double count = (double)gs.color_count;
            status = add_valid_metric(out, err, "guard_color_error",
                                      "Guard real-color RGB MAE vs full-color ref",
                                      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                      gs.color_mae_a / count, gs.color_mae_b / count);
            if (status != ISP_EVAL_OK) {
                return status;
            }
        } else {
            status = add_invalid_metric(out, err, "guard_color_error",
                                        "Guard real-color RGB MAE vs full-color ref",
                                        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                                        color_invalid_reason);
            if (status != ISP_EVAL_OK) {
                return status;
            }
        }

        if (!has_edge) {
            const char *note = guard_roi_count == 0u
                                   ? "missing_guard_roi"
                                   : (gs.edge_count == 0u ? "no_valid_guard_edge_pixels"
                                                          : "insufficient_guard_edge_pixels");
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
        } else {
            bool cost_sharp = false;
            bool cost_zipper = false;
            bool cost_edge = false;
            bool cost_color = false;
            char note[ISP_EVAL_REASON_MAX];

            {
                double count = (double)gs.edge_count;
                cost_sharp = classify_change(gs.sharpness_a / count, gs.sharpness_b / count,
                                             ISP_EVAL_DIR_HIGHER_IS_BETTER) == DEMOSAIC_CHANGE_WORSE;
                cost_edge = classify_change(gs.edge_mae_a / count, gs.edge_mae_b / count,
                                            ISP_EVAL_DIR_LOWER_IS_BETTER) == DEMOSAIC_CHANGE_WORSE;
            }
            if (has_zipper) {
                double pairs = (double)gs.zipper_pairs;
                cost_zipper = classify_change(gs.zipper_a / pairs, gs.zipper_b / pairs,
                                              ISP_EVAL_DIR_LOWER_IS_BETTER) == DEMOSAIC_CHANGE_WORSE;
            }
            if (has_color) {
                double count = (double)gs.color_count;
                cost_color = classify_change(gs.color_mae_a / count, gs.color_mae_b / count,
                                             ISP_EVAL_DIR_LOWER_IS_BETTER) == DEMOSAIC_CHANGE_WORSE;
            }

            note[0] = '\0';
            if (cost_sharp || cost_zipper || cost_edge || cost_color) {
                size_t used = 0;
                (void)snprintf(note, sizeof(note), "cost:");
                used = strlen(note);
                if (cost_sharp) {
                    (void)snprintf(note + used, sizeof(note) - used, " guard_sharpness_drop");
                    used = strlen(note);
                }
                if (cost_zipper) {
                    (void)snprintf(note + used, sizeof(note) - used, " guard_zipper_increase");
                    used = strlen(note);
                }
                if (cost_edge) {
                    (void)snprintf(note + used, sizeof(note) - used, " guard_edge_error_increase");
                    used = strlen(note);
                }
                if (cost_color) {
                    (void)snprintf(note + used, sizeof(note) - used, " guard_color_error_increase");
                }
                isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
            } else {
                (void)snprintf(note, sizeof(note),
                               "clean: guard reference-edge pixels measured; sharpness, zipper, edge error and "
                               "real-color error within thresholds");
                isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
            }
        }
    }

    status = isp_eval_module_result_finalize(out, err);
    return status;
}
