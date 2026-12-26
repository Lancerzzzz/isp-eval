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

/*
 * Offline impulse/despike output-symptom evaluator.
 * Definitions, empirical thresholds and limitations are documented in
 * docs/despike.md. Pure C11, standard C library only (plus libm on UNIX).
 *
 * Analysis domain: single-frame NV12 8-bit Y luma raw codes (0..255).
 * A fixed outlier mask is derived from A only and applied identically to
 * both arms. Only output symptoms are reported: this evaluator cannot infer
 * permanent sensor defects or RAW ground-truth repair rates from one NV12
 * frame.
 */

#define SPIKE_ID_PEAK "impulse_peak_residual"
#define SPIKE_ID_ENERGY "outlier_energy"
#define SPIKE_ID_PRIMARY_BG "primary_background_luma"
#define SPIKE_ID_GUARD_DETAIL "guard_detail_gradient"
#define SPIKE_ID_GUARD_BRIGHT "guard_bright_peak_contrast"
#define SPIKE_ID_GUARD_BG "guard_background_luma"

/*
 * Project-empirical thresholds (NOT standards). Raw 8-bit Y code values
 * unless noted. See docs/despike.md section 5.
 */
#define SPIKE_TRIGGER_Y 12.0
#define SPIKE_ZERO_BASELINE 0.05
#define SPIKE_ABS_DELTA_MIN 1.0
#define SPIKE_REL_DELTA_MIN 0.10
#define SPIKE_LUMA_SHIFT_MAX 2.0
#define SPIKE_GUARD_BRIGHT_TRIGGER_Y 12.0
#define SPIKE_GUARD_DETAIL_MIN_BASE 2.0
#define SPIKE_GUARD_DETAIL_LOSS_ABS 0.5
#define SPIKE_GUARD_DETAIL_LOSS_REL 0.20
#define SPIKE_GUARD_BRIGHT_MIN_BASE 3.0
#define SPIKE_GUARD_BRIGHT_LOSS_ABS 1.5
#define SPIKE_GUARD_BRIGHT_LOSS_REL 0.20

typedef struct spike_metric_ptrs {
    isp_eval_metric_result *peak;
    isp_eval_metric_result *energy;
    isp_eval_metric_result *primary_bg;
    isp_eval_metric_result *guard_detail;
    isp_eval_metric_result *guard_bright;
    isp_eval_metric_result *guard_bg;
} spike_metric_ptrs;

typedef struct spike_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_offset[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_offset[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} spike_roi_layout;

typedef struct spike_analysis {
    bool trigger;
    size_t outlier_pixels;
    double peak_a;
    double peak_b;
    double energy_a;
    double energy_b;
    double primary_bg_a;
    double primary_bg_b;

    bool guard_present;
    bool detail_valid;
    bool bright_valid;
    double detail_a;
    double detail_b;
    double guard_bright_a;
    double guard_bright_b;
    double guard_bg_a;
    double guard_bg_b;
} spike_analysis;

static double spike_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static double spike_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static double spike_sq_diff_u8(uint8_t a, uint8_t b)
{
    double d = spike_abs_diff_u8(a, b);
    return d * d;
}

static void spike_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
{
    if (cap == 0) {
        return;
    }
    if (err != NULL && err->message[0] != '\0') {
        (void)snprintf(dst, cap, "%s", err->message);
        return;
    }
    (void)snprintf(dst, cap, "%s", (fallback != NULL && fallback[0] != '\0') ? fallback : "unverified");
}

static void spike_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (*used + 1 >= cap) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(note + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n > 0) {
        *used += (size_t)n;
        if (*used >= cap) {
            *used = cap - 1;
        }
    }
}

static bool spike_add_metrics(isp_eval_module_result *out, spike_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->peak = isp_eval_module_result_add_metric(
        out, SPIKE_ID_PEAK, "A-fixed impulse peak output residual (symptom)", ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->energy = isp_eval_module_result_add_metric(
        out, SPIKE_ID_ENERGY, "A-fixed outlier mean-square energy (symptom)", ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code^2");
    m->primary_bg = isp_eval_module_result_add_metric(
        out, SPIKE_ID_PRIMARY_BG, "Primary background luma (ROI median)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, SPIKE_ID_GUARD_DETAIL, "Guard detail RMS neighbour gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_bright = isp_eval_module_result_add_metric(
        out, SPIKE_ID_GUARD_BRIGHT, "Guard real bright-point contrast retention", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_bg = isp_eval_module_result_add_metric(
        out, SPIKE_ID_GUARD_BG, "Guard background luma (ROI median)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    return m->peak != NULL && m->energy != NULL && m->primary_bg != NULL && m->guard_detail != NULL &&
           m->guard_bright != NULL && m->guard_bg != NULL;
}

static void spike_invalidate_all(spike_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    isp_eval_metric_set_invalid(m->peak, r);
    isp_eval_metric_set_invalid(m->energy, r);
    isp_eval_metric_set_invalid(m->primary_bg, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
    isp_eval_metric_set_invalid(m->guard_bright, r);
    isp_eval_metric_set_invalid(m->guard_bg, r);
}

static isp_eval_status spike_finalize_unverified(isp_eval_module_result *out, spike_metric_ptrs *m, const char *reason,
                                                 isp_eval_error *err)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    spike_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    spike_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                                           note[0] != '\0' ? note : "not_measured");
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status spike_hard_fail(isp_eval_module_result *out, spike_metric_ptrs *m, const char *reason,
                                       isp_eval_error *err, isp_eval_status status)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    isp_eval_error local_err;

    spike_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    note[0] = '\0';
    spike_note_appendf(note, sizeof(note), &used, "not_measured: %s", reason);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                                           note[0] != '\0' ? note : "not_measured");
    isp_eval_error_clear(&local_err);
    (void)isp_eval_module_result_finalize(out, &local_err);
    return isp_eval_error_set(err, status, reason);
}

static bool spike_build_layout(const isp_eval_manifest *manifest, spike_roi_layout *layout)
{
    size_t i;

    memset(layout, 0, sizeof(*layout));
    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        size_t w = (size_t)roi->width;
        size_t h = (size_t)roi->height;
        size_t area;
        size_t *count;
        size_t *roi_list;
        size_t *offset_list;
        size_t *total;

        if (w == 0 || h == 0 || w > ((size_t)-1) / h) {
            return false;
        }
        area = w * h;
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            count = &layout->primary_count;
            roi_list = layout->primary_roi;
            offset_list = layout->primary_offset;
            total = &layout->primary_pixels;
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            count = &layout->guard_count;
            roi_list = layout->guard_roi;
            offset_list = layout->guard_offset;
            total = &layout->guard_pixels;
        } else {
            continue;
        }
        if (*total > ((size_t)-1) - area) {
            return false;
        }
        roi_list[*count] = i;
        offset_list[*count] = *total;
        ++(*count);
        *total += area;
    }
    return true;
}

static void spike_roi_median(const isp_eval_frame_view *frame, const isp_eval_roi *roi, double *out_median)
{
    uint64_t hist[256];
    uint64_t total = 0;
    uint64_t half;
    uint64_t cumulative = 0;
    uint32_t dy;
    uint32_t dx;
    uint32_t v;

    memset(hist, 0, sizeof(hist));
    for (dy = 0; dy < roi->height; ++dy) {
        const uint8_t *row =
            frame->data[0] + (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
        for (dx = 0; dx < roi->width; ++dx) {
            ++hist[row[dx]];
        }
        total += (uint64_t)roi->width;
    }
    if (total == 0) {
        *out_median = 0.0;
        return;
    }
    half = (total + 1u) / 2u;
    for (v = 0; v < 256u; ++v) {
        cumulative += hist[v];
        if (cumulative >= half) {
            *out_median = (double)v;
            return;
        }
    }
    *out_median = 255.0;
}

static void spike_analyze_frame(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                                const spike_roi_layout *layout, uint8_t *mask, spike_analysis *an)
{
    double primary_bg_a[ISP_EVAL_MAX_ROIS];
    double primary_bg_b[ISP_EVAL_MAX_ROIS];
    double energy_sum_a = 0.0;
    double energy_sum_b = 0.0;
    double guard_bg_luma_a = 0.0;
    double guard_bg_luma_b = 0.0;
    double detail_sum_a = 0.0;
    double detail_sum_b = 0.0;
    double detail_edges = 0.0;
    double guard_bright_sum_a = 0.0;
    double guard_bright_sum_b = 0.0;
    size_t guard_bright_pixels = 0;
    size_t r;

    memset(an, 0, sizeof(*an));

    /* Step 1: per-primary-ROI robust background level for each arm. */
    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        double area = (double)roi->width * (double)roi->height;
        spike_roi_median(&frame->a, roi, &primary_bg_a[r]);
        spike_roi_median(&frame->b, roi, &primary_bg_b[r]);
        an->primary_bg_a += primary_bg_a[r] * area;
        an->primary_bg_b += primary_bg_b[r] * area;
    }
    an->primary_bg_a /= (double)layout->primary_pixels;
    an->primary_bg_b /= (double)layout->primary_pixels;

    /* Step 2: A-only outlier mask; B is never consulted for detection. */
    memset(mask, 0, layout->primary_pixels);
    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        size_t base = layout->primary_offset[r];
        double bg = primary_bg_a[r];
        uint32_t dy;
        uint32_t dx;

        for (dy = 0; dy < roi->height; ++dy) {
            const uint8_t *row = frame->a.data[0] + (size_t)(roi->y + dy) * (size_t)frame->a.stride[0] +
                                 (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;
            for (dx = 0; dx < roi->width; ++dx) {
                if (spike_abs_double((double)row[dx] - bg) >= SPIKE_TRIGGER_Y) {
                    mask[row_off + dx] = 1u;
                    ++an->outlier_pixels;
                }
            }
        }
    }
    an->trigger = an->outlier_pixels > 0;
    if (!an->trigger) {
        return;
    }

    /* Step 3: peak and mean-square outlier energy on the fixed A mask. */
    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        size_t base = layout->primary_offset[r];
        double bg_a = primary_bg_a[r];
        double bg_b = primary_bg_b[r];
        uint32_t dy;
        uint32_t dx;

        for (dy = 0; dy < roi->height; ++dy) {
            size_t y = (size_t)(roi->y + dy);
            const uint8_t *row_a = frame->a.data[0] + y * (size_t)frame->a.stride[0] + (size_t)roi->x;
            const uint8_t *row_b = frame->b.data[0] + y * (size_t)frame->b.stride[0] + (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;
            for (dx = 0; dx < roi->width; ++dx) {
                double ra;
                double rb;

                if (mask[row_off + dx] == 0u) {
                    continue;
                }
                ra = spike_abs_double((double)row_a[dx] - bg_a);
                rb = spike_abs_double((double)row_b[dx] - bg_b);
                if (ra > an->peak_a) {
                    an->peak_a = ra;
                }
                if (rb > an->peak_b) {
                    an->peak_b = rb;
                }
                energy_sum_a += ra * ra;
                energy_sum_b += rb * rb;
            }
        }
    }
    an->energy_a = energy_sum_a / (double)an->outlier_pixels;
    an->energy_b = energy_sum_b / (double)an->outlier_pixels;

    /* Step 4: guard real-detail protection (fine lines + bright points). */
    if (layout->guard_pixels == 0) {
        an->guard_present = false;
        return;
    }
    an->guard_present = true;

    for (r = 0; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        double area = (double)roi->width * (double)roi->height;
        double bg_a;
        double bg_b;
        uint32_t dy;
        uint32_t dx;
        uint64_t edges = 0;

        spike_roi_median(&frame->a, roi, &bg_a);
        spike_roi_median(&frame->b, roi, &bg_b);
        guard_bg_luma_a += bg_a * area;
        guard_bg_luma_b += bg_b * area;

        if (roi->width > 1u) {
            edges += (uint64_t)(roi->width - 1u) * (uint64_t)roi->height;
        }
        if (roi->height > 1u) {
            edges += (uint64_t)roi->width * (uint64_t)(roi->height - 1u);
        }
        detail_edges += (double)edges;

        for (dy = 0; dy < roi->height; ++dy) {
            size_t y = (size_t)(roi->y + dy);
            const uint8_t *row_a = frame->a.data[0] + y * (size_t)frame->a.stride[0] + (size_t)roi->x;
            const uint8_t *row_b = frame->b.data[0] + y * (size_t)frame->b.stride[0] + (size_t)roi->x;

            for (dx = 0; dx < roi->width; ++dx) {
                double ya = (double)row_a[dx];
                double yb = (double)row_b[dx];

                if (dx + 1u < roi->width) {
                    detail_sum_a += spike_sq_diff_u8(row_a[dx], row_a[dx + 1u]);
                    detail_sum_b += spike_sq_diff_u8(row_b[dx], row_b[dx + 1u]);
                }
                if (dy + 1u < roi->height) {
                    const uint8_t *next_a = frame->a.data[0] + (size_t)(y + 1u) * (size_t)frame->a.stride[0] +
                                            (size_t)roi->x;
                    const uint8_t *next_b = frame->b.data[0] + (size_t)(y + 1u) * (size_t)frame->b.stride[0] +
                                            (size_t)roi->x;
                    detail_sum_a += spike_sq_diff_u8(row_a[dx], next_a[dx]);
                    detail_sum_b += spike_sq_diff_u8(row_b[dx], next_b[dx]);
                }
                if (ya - bg_a >= SPIKE_GUARD_BRIGHT_TRIGGER_Y) {
                    double vb = yb - bg_b;
                    ++guard_bright_pixels;
                    guard_bright_sum_a += ya - bg_a;
                    guard_bright_sum_b += vb > 0.0 ? vb : 0.0;
                }
            }
        }
    }
    an->guard_bg_a = guard_bg_luma_a / (double)layout->guard_pixels;
    an->guard_bg_b = guard_bg_luma_b / (double)layout->guard_pixels;
    an->detail_a = detail_edges > 0.0 ? sqrt(detail_sum_a / detail_edges) : 0.0;
    an->detail_b = detail_edges > 0.0 ? sqrt(detail_sum_b / detail_edges) : 0.0;
    an->detail_valid = detail_edges > 0.0 && an->detail_a >= SPIKE_GUARD_DETAIL_MIN_BASE;
    an->bright_valid = guard_bright_pixels > 0;
    if (guard_bright_pixels > 0) {
        an->guard_bright_a = guard_bright_sum_a / (double)guard_bright_pixels;
        an->guard_bright_b = guard_bright_sum_b / (double)guard_bright_pixels;
    }
}

/* -1 = worse, 0 = unchanged, 1 = improved for a lower-is-better metric. */
static int spike_change_lower(double a, double b)
{
    double threshold;

    if (a <= SPIKE_ZERO_BASELINE) {
        if (b - a >= SPIKE_ABS_DELTA_MIN) {
            return -1;
        }
        return 0;
    }
    threshold = SPIKE_REL_DELTA_MIN * a;
    if (threshold < SPIKE_ABS_DELTA_MIN) {
        threshold = SPIKE_ABS_DELTA_MIN;
    }
    if (a - b >= threshold) {
        return 1;
    }
    if (b - a >= threshold) {
        return -1;
    }
    return 0;
}

static isp_eval_outcome spike_aggregate_target(const spike_analysis *an)
{
    int c1 = spike_change_lower(an->peak_a, an->peak_b);
    int c2 = spike_change_lower(an->energy_a, an->energy_b);

    if (c1 < 0 || c2 < 0) {
        return ISP_EVAL_OUTCOME_WORSE;
    }
    if (c1 > 0 || c2 > 0) {
        return ISP_EVAL_OUTCOME_IMPROVED;
    }
    return ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
}

static void spike_guard_invalid_reason(const spike_analysis *an, char *buf, size_t cap)
{
    if (!an->detail_valid && !an->bright_valid) {
        (void)snprintf(buf, cap, "no_valid_guard_detail+no_valid_guard_bright_points");
    } else if (!an->detail_valid) {
        (void)snprintf(buf, cap, "no_valid_guard_detail");
    } else if (!an->bright_valid) {
        (void)snprintf(buf, cap, "no_valid_guard_bright_points");
    } else {
        (void)snprintf(buf, cap, "guard_valid");
    }
}

isp_eval_status isp_eval_eval_despike(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                      isp_eval_error *err)
{
    spike_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    spike_roi_layout layout;
    uint8_t *mask = NULL;
    uint32_t scoring_seen = 0;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    spike_analysis an;
    bool guard_present;
    bool guard_ok;
    bool detail_cost = false;
    bool bright_cost = false;
    bool mean_shift;
    bool any_cost;
    double detail_loss_rel = 0.0;
    double bright_loss_rel = 0.0;
    double primary_shift;
    double guard_shift;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    char guard_reason[ISP_EVAL_REASON_MAX];
    size_t note_used = 0;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_DESPIKE);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!spike_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add despike metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        spike_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return spike_finalize_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        spike_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "unsupported_sequence:despike requires frame_count=1 (got=%lu)",
                       (unsigned long)manifest->frame_count);
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->warmup_frames != 0u) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "unsupported_sequence:despike requires warmup_frames=0 (got=%lu)",
                       (unsigned long)manifest->warmup_frames);
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (!spike_build_layout(manifest, &layout) || layout.primary_pixels == 0) {
        return spike_hard_fail(out, &metrics, "roi_layout_invalid_or_overflow", err, ISP_EVAL_ERR_NO_MEMORY);
    }

    mask = (uint8_t *)malloc(layout.primary_pixels);
    if (mask == NULL) {
        return spike_hard_fail(out, &metrics, "no_memory:failed to allocate despike mask buffer", err,
                               ISP_EVAL_ERR_NO_MEMORY);
    }

    memset(&an, 0, sizeof(an));
    fail_reason[0] = '\0';
    for (;;) {
        isp_eval_pair_frame frame;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            spike_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
            failed = true;
            break;
        }
        if (frame.is_warmup) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "sequence_order_invalid:unexpected warmup frame_index=%lu",
                           (unsigned long)frame.frame_index);
            failed = true;
            break;
        }
        if (scoring_seen != 0u || frame.frame_index != manifest->start_frame) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "sequence_order_invalid:scoring frame_index=%lu expected=%lu",
                           (unsigned long)frame.frame_index, (unsigned long)manifest->start_frame);
            failed = true;
            break;
        }
        if (frame.a.format != ISP_EVAL_PIX_NV12 || frame.b.format != ISP_EVAL_PIX_NV12 ||
            frame.a.width != info.width || frame.a.height != info.height || frame.b.width != info.width ||
            frame.b.height != info.height) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "frame_view_mismatch:frame=%lu expected=%ux%u nv12 got_a=%s %ux%u got_b=%s %ux%u",
                           (unsigned long)frame.frame_index, (unsigned)info.width, (unsigned)info.height,
                           isp_eval_pixel_format_name(frame.a.format), (unsigned)frame.a.width,
                           (unsigned)frame.a.height, isp_eval_pixel_format_name(frame.b.format),
                           (unsigned)frame.b.width, (unsigned)frame.b.height);
            failed = true;
            break;
        }
        spike_analyze_frame(&frame, manifest, &layout, mask, &an);
        ++scoring_seen;
    }

    if (!failed && scoring_seen != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "insufficient_scoring_frames:got=%lu expected=1",
                       (unsigned long)scoring_seen);
        failed = true;
    }

    free(mask);

    if (failed) {
        return spike_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (!an.trigger) {
        return spike_finalize_unverified(out, &metrics, "no_impulse_trigger", err);
    }

    isp_eval_metric_set_valid(metrics.peak, an.peak_a, an.peak_b);
    isp_eval_metric_set_valid(metrics.energy, an.energy_a, an.energy_b);
    isp_eval_metric_set_valid(metrics.primary_bg, an.primary_bg_a, an.primary_bg_b);

    guard_present = an.guard_present;
    if (!guard_present) {
        const char *reason = "missing_roi:guard";
        isp_eval_metric_set_invalid(metrics.guard_detail, reason);
        isp_eval_metric_set_invalid(metrics.guard_bright, reason);
        isp_eval_metric_set_invalid(metrics.guard_bg, reason);
        guard_ok = false;
    } else {
        isp_eval_metric_set_valid(metrics.guard_bg, an.guard_bg_a, an.guard_bg_b);
        if (an.detail_valid) {
            isp_eval_metric_set_valid(metrics.guard_detail, an.detail_a, an.detail_b);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_detail, "no_valid_guard_detail");
        }
        if (an.bright_valid) {
            isp_eval_metric_set_valid(metrics.guard_bright, an.guard_bright_a, an.guard_bright_b);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_bright, "no_valid_guard_bright_points");
        }
        guard_ok = an.detail_valid && an.bright_valid;
    }

    if (an.detail_valid) {
        double loss = an.detail_a - an.detail_b;
        if (loss > 0.0) {
            detail_loss_rel = loss / an.detail_a;
            if (loss >= SPIKE_GUARD_DETAIL_LOSS_ABS && detail_loss_rel >= SPIKE_GUARD_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }
    if (an.bright_valid && an.guard_bright_a >= SPIKE_GUARD_BRIGHT_MIN_BASE) {
        double loss = an.guard_bright_a - an.guard_bright_b;
        if (loss > 0.0) {
            bright_loss_rel = loss / an.guard_bright_a;
            if (loss >= SPIKE_GUARD_BRIGHT_LOSS_ABS && bright_loss_rel >= SPIKE_GUARD_BRIGHT_LOSS_REL) {
                bright_cost = true;
            }
        }
    }

    primary_shift = an.primary_bg_b - an.primary_bg_a;
    guard_shift = an.guard_bg_b - an.guard_bg_a;
    mean_shift = spike_abs_double(primary_shift) > SPIKE_LUMA_SHIFT_MAX ||
                 (guard_present && spike_abs_double(guard_shift) > SPIKE_LUMA_SHIFT_MAX);
    any_cost = detail_cost || bright_cost || mean_shift;

    note[0] = '\0';
    note_used = 0;
    spike_guard_invalid_reason(&an, guard_reason, sizeof(guard_reason));
    if (any_cost) {
        spike_note_appendf(note, sizeof(note), &note_used, "side_effect_cost: output_symptom_only;");
        if (detail_cost) {
            spike_note_appendf(note, sizeof(note), &note_used,
                               " guard_detail_loss=%.1f%%>=%.0f%%(A=%.2f B=%.2f);", detail_loss_rel * 100.0,
                               SPIKE_GUARD_DETAIL_LOSS_REL * 100.0, an.detail_a, an.detail_b);
        }
        if (bright_cost) {
            spike_note_appendf(note, sizeof(note), &note_used,
                               " guard_bright_loss=%.1f%%>=%.0f%%(A=%.2f B=%.2f);", bright_loss_rel * 100.0,
                               SPIKE_GUARD_BRIGHT_LOSS_REL * 100.0, an.guard_bright_a, an.guard_bright_b);
        }
        if (mean_shift) {
            spike_note_appendf(note, sizeof(note), &note_used,
                               " luma_level_shift=primary:%.2f,guard:%.2f(>%.1f Y code);", primary_shift, guard_shift,
                               SPIKE_LUMA_SHIFT_MAX);
        }
        if (!guard_present) {
            spike_note_appendf(note, sizeof(note), &note_used, " missing_guard_roi:guard_details_unmeasured;");
        } else if (!guard_ok) {
            spike_note_appendf(note, sizeof(note), &note_used, " guard_protection_not_fully_assessed:%s;",
                               guard_reason);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "missing_roi:guard; guard real-detail protection not assessed (not clean)");
    } else if (!guard_ok) {
        char unmeasured[ISP_EVAL_REASON_MAX];
        (void)snprintf(unmeasured, sizeof(unmeasured),
                       "%s: guard real-detail protection not measured (not clean)", guard_reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, unmeasured);
    } else {
        spike_note_appendf(note, sizeof(note), &note_used,
                           "output_symptom_only; detail_loss=%.1f%%(<%.0f%%); bright_contrast_loss=%.1f%%(<%.0f%%); "
                           "primary_background_shift=%.2f(<=%.1f Y code); guard_background_shift=%.2f(<=%.1f Y code)",
                           detail_loss_rel * 100.0, SPIKE_GUARD_DETAIL_LOSS_REL * 100.0, bright_loss_rel * 100.0,
                           SPIKE_GUARD_BRIGHT_LOSS_REL * 100.0, primary_shift, SPIKE_LUMA_SHIFT_MAX, guard_shift,
                           SPIKE_LUMA_SHIFT_MAX);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    base_outcome = spike_aggregate_target(&an);
    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && mean_shift) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:luma_level_shift");
    }

    return isp_eval_module_result_finalize(out, err);
}
