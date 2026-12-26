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
 * Offline defect-pixel-correction (DPC) output-symptom evaluator.
 * Definitions, empirical thresholds and limitations are documented in
 * docs/dpc.md. Pure C11, standard C library only (plus libm on UNIX).
 *
 * Analysis domain: single-frame NV12 8-bit Y luma raw codes (0..255).
 * The A-derived target mask is fixed before looking at B, so both arms are
 * measured on the same known anomaly positions. Only output symptoms are
 * reported: this evaluator cannot infer permanent sensor defects or RAW
 * ground-truth repair rates from one NV12 frame.
 */

#define DPC_ID_BRIGHT_POINT "bright_point_residual"
#define DPC_ID_DARK_POINT "dark_point_residual"
#define DPC_ID_CLUSTER "cluster_residual"
#define DPC_ID_PRIMARY_BG "primary_background_luma"
#define DPC_ID_GUARD_DETAIL "guard_detail_gradient"
#define DPC_ID_GUARD_BRIGHT "guard_bright_peak_contrast"
#define DPC_ID_GUARD_BG "guard_background_luma"

/*
 * Project-empirical thresholds (NOT standards). Raw 8-bit Y code values
 * unless noted. See docs/dpc.md section 5.
 */
#define DPC_DEFECT_TRIGGER_Y 12.0
#define DPC_CLUSTER_MAX_PIXELS 64u
#define DPC_CLUSTER_MAX_DIM 8u
#define DPC_ZERO_BASELINE 0.05
#define DPC_ABS_DELTA_MIN 1.0
#define DPC_REL_DELTA_MIN 0.10
#define DPC_LUMA_SHIFT_MAX 2.0
#define DPC_GUARD_BRIGHT_TRIGGER_Y 12.0
#define DPC_GUARD_DETAIL_MIN_BASE 2.0
#define DPC_GUARD_DETAIL_LOSS_ABS 0.5
#define DPC_GUARD_DETAIL_LOSS_REL 0.20
#define DPC_GUARD_BRIGHT_MIN_BASE 3.0
#define DPC_GUARD_BRIGHT_LOSS_ABS 1.5
#define DPC_GUARD_BRIGHT_LOSS_REL 0.20

typedef struct dpc_metric_ptrs {
    isp_eval_metric_result *bright_point;
    isp_eval_metric_result *dark_point;
    isp_eval_metric_result *cluster;
    isp_eval_metric_result *primary_bg;
    isp_eval_metric_result *guard_detail;
    isp_eval_metric_result *guard_bright;
    isp_eval_metric_result *guard_bg;
} dpc_metric_ptrs;

typedef struct dpc_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_offset[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_offset[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} dpc_roi_layout;

typedef struct dpc_analysis {
    bool trigger;
    size_t point_bright_pixels;
    size_t point_dark_pixels;
    size_t cluster_pixels;
    double bright_a;
    double bright_b;
    double dark_a;
    double dark_b;
    double cluster_a;
    double cluster_b;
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
} dpc_analysis;

static double dpc_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static double dpc_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static double dpc_sq_diff_u8(uint8_t a, uint8_t b)
{
    double d = dpc_abs_diff_u8(a, b);
    return d * d;
}

static void dpc_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static void dpc_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool dpc_add_metrics(isp_eval_module_result *out, dpc_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->bright_point = isp_eval_module_result_add_metric(
        out, DPC_ID_BRIGHT_POINT, "A-fixed isolated bright-point output residual (symptom)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->dark_point = isp_eval_module_result_add_metric(
        out, DPC_ID_DARK_POINT, "A-fixed isolated dark-point output residual (symptom)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->cluster = isp_eval_module_result_add_metric(
        out, DPC_ID_CLUSTER, "A-fixed small-cluster output residual (symptom)", ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->primary_bg = isp_eval_module_result_add_metric(
        out, DPC_ID_PRIMARY_BG, "Primary background luma (ROI median)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, DPC_ID_GUARD_DETAIL, "Guard detail RMS neighbour gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_bright = isp_eval_module_result_add_metric(
        out, DPC_ID_GUARD_BRIGHT, "Guard real bright-point contrast retention", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_bg = isp_eval_module_result_add_metric(
        out, DPC_ID_GUARD_BG, "Guard background luma (ROI median)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    return m->bright_point != NULL && m->dark_point != NULL && m->cluster != NULL && m->primary_bg != NULL &&
           m->guard_detail != NULL && m->guard_bright != NULL && m->guard_bg != NULL;
}

static void dpc_invalidate_all(dpc_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    isp_eval_metric_set_invalid(m->bright_point, r);
    isp_eval_metric_set_invalid(m->dark_point, r);
    isp_eval_metric_set_invalid(m->cluster, r);
    isp_eval_metric_set_invalid(m->primary_bg, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
    isp_eval_metric_set_invalid(m->guard_bright, r);
    isp_eval_metric_set_invalid(m->guard_bg, r);
}

static isp_eval_status dpc_finalize_unverified(isp_eval_module_result *out, dpc_metric_ptrs *m, const char *reason,
                                               isp_eval_error *err)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    dpc_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    dpc_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status dpc_hard_fail(isp_eval_module_result *out, dpc_metric_ptrs *m, const char *reason,
                                     isp_eval_error *err, isp_eval_status status)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    isp_eval_error local_err;

    dpc_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    note[0] = '\0';
    dpc_note_appendf(note, sizeof(note), &used, "not_measured: %s", reason);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    isp_eval_error_clear(&local_err);
    (void)isp_eval_module_result_finalize(out, &local_err);
    return isp_eval_error_set(err, status, reason);
}

static bool dpc_build_layout(const isp_eval_manifest *manifest, dpc_roi_layout *layout)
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

static void dpc_roi_median(const isp_eval_frame_view *frame, const isp_eval_roi *roi, double *out_median)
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

static void dpc_analyze_frame(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                              const dpc_roi_layout *layout, uint8_t *polarity, uint8_t *labels, size_t *stack,
                              dpc_analysis *an)
{
    double primary_bg_a[ISP_EVAL_MAX_ROIS];
    double primary_bg_b[ISP_EVAL_MAX_ROIS];
    double bright_sum_a = 0.0;
    double bright_sum_b = 0.0;
    double dark_sum_a = 0.0;
    double dark_sum_b = 0.0;
    double cluster_sum_a = 0.0;
    double cluster_sum_b = 0.0;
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
        dpc_roi_median(&frame->a, roi, &primary_bg_a[r]);
        dpc_roi_median(&frame->b, roi, &primary_bg_b[r]);
        an->primary_bg_a += primary_bg_a[r] * area;
        an->primary_bg_b += primary_bg_b[r] * area;
    }
    an->primary_bg_a /= (double)layout->primary_pixels;
    an->primary_bg_b /= (double)layout->primary_pixels;

    /* Step 2: A-only anomaly mask; B is never consulted for detection. */
    memset(polarity, 0, layout->primary_pixels);
    memset(labels, 0, layout->primary_pixels);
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
                double d = (double)row[dx] - bg;
                if (d >= DPC_DEFECT_TRIGGER_Y) {
                    polarity[row_off + dx] = 1u;
                } else if (d <= -DPC_DEFECT_TRIGGER_Y) {
                    polarity[row_off + dx] = 2u;
                }
            }
        }
    }

    /* Step 3: 8-connected same-polarity components inside each primary ROI. */
    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        size_t base = layout->primary_offset[r];
        size_t w = (size_t)roi->width;
        size_t h = (size_t)roi->height;
        size_t dy;
        size_t dx;

        for (dy = 0; dy < h; ++dy) {
            for (dx = 0; dx < w; ++dx) {
                size_t idx = base + dy * w + dx;
                uint8_t pol;
                size_t head = 0;
                size_t tail = 0;
                size_t min_x;
                size_t max_x;
                size_t min_y;
                size_t max_y;
                size_t bbox_w;
                size_t bbox_h;
                uint8_t final_label;
                size_t k;

                if (polarity[idx] == 0u || labels[idx] != 0u) {
                    continue;
                }
                pol = polarity[idx];
                min_x = dx;
                max_x = dx;
                min_y = dy;
                max_y = dy;
                labels[idx] = 4u;
                stack[tail++] = idx;

                while (head < tail) {
                    size_t cur = stack[head++];
                    size_t local = cur - base;
                    size_t cdy = local / w;
                    size_t cdx = local % w;
                    int oy;
                    int ox;

                    if (cdx < min_x) {
                        min_x = cdx;
                    }
                    if (cdx > max_x) {
                        max_x = cdx;
                    }
                    if (cdy < min_y) {
                        min_y = cdy;
                    }
                    if (cdy > max_y) {
                        max_y = cdy;
                    }
                    for (oy = -1; oy <= 1; ++oy) {
                        int ny = (int)cdy + oy;
                        if (ny < 0 || (size_t)ny >= h) {
                            continue;
                        }
                        for (ox = -1; ox <= 1; ++ox) {
                            int nx = (int)cdx + ox;
                            size_t nidx;
                            if (ox == 0 && oy == 0) {
                                continue;
                            }
                            if (nx < 0 || (size_t)nx >= w) {
                                continue;
                            }
                            nidx = base + (size_t)ny * w + (size_t)nx;
                            if (polarity[nidx] == pol && labels[nidx] == 0u) {
                                labels[nidx] = 4u;
                                stack[tail++] = nidx;
                            }
                        }
                    }
                }

                bbox_w = max_x - min_x + 1u;
                bbox_h = max_y - min_y + 1u;
                if (tail == 1u) {
                    final_label = pol == 1u ? 1u : 2u;
                } else if (tail >= 2u && tail <= (size_t)DPC_CLUSTER_MAX_PIXELS &&
                           bbox_w <= (size_t)DPC_CLUSTER_MAX_DIM && bbox_h <= (size_t)DPC_CLUSTER_MAX_DIM) {
                    final_label = 3u;
                } else {
                    final_label = 255u; /* too large to be a point/small cluster; ignore */
                }
                for (k = 0; k < tail; ++k) {
                    labels[stack[k]] = final_label;
                }
            }
        }
    }

    for (r = 0; r < layout->primary_pixels; ++r) {
        if (labels[r] == 1u) {
            ++an->point_bright_pixels;
        } else if (labels[r] == 2u) {
            ++an->point_dark_pixels;
        } else if (labels[r] == 3u) {
            ++an->cluster_pixels;
        }
    }
    an->trigger = an->point_bright_pixels > 0 || an->point_dark_pixels > 0 || an->cluster_pixels > 0;
    if (!an->trigger) {
        return;
    }

    /* Step 4: residual magnitudes on the fixed A mask, each arm vs own bg. */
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
                uint8_t cls = labels[row_off + dx];
                double ra;
                double rb;

                if (cls != 1u && cls != 2u && cls != 3u) {
                    continue;
                }
                ra = dpc_abs_double((double)row_a[dx] - bg_a);
                rb = dpc_abs_double((double)row_b[dx] - bg_b);
                if (cls == 1u) {
                    bright_sum_a += ra;
                    bright_sum_b += rb;
                } else if (cls == 2u) {
                    dark_sum_a += ra;
                    dark_sum_b += rb;
                } else {
                    cluster_sum_a += ra;
                    cluster_sum_b += rb;
                }
            }
        }
    }
    an->bright_a = an->point_bright_pixels > 0 ? bright_sum_a / (double)an->point_bright_pixels : 0.0;
    an->bright_b = an->point_bright_pixels > 0 ? bright_sum_b / (double)an->point_bright_pixels : 0.0;
    an->dark_a = an->point_dark_pixels > 0 ? dark_sum_a / (double)an->point_dark_pixels : 0.0;
    an->dark_b = an->point_dark_pixels > 0 ? dark_sum_b / (double)an->point_dark_pixels : 0.0;
    an->cluster_a = an->cluster_pixels > 0 ? cluster_sum_a / (double)an->cluster_pixels : 0.0;
    an->cluster_b = an->cluster_pixels > 0 ? cluster_sum_b / (double)an->cluster_pixels : 0.0;

    /* Step 5: guard real-detail protection (fine lines + bright points). */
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

        dpc_roi_median(&frame->a, roi, &bg_a);
        dpc_roi_median(&frame->b, roi, &bg_b);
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
                    detail_sum_a += dpc_sq_diff_u8(row_a[dx], row_a[dx + 1u]);
                    detail_sum_b += dpc_sq_diff_u8(row_b[dx], row_b[dx + 1u]);
                }
                if (dy + 1u < roi->height) {
                    const uint8_t *next_a = frame->a.data[0] + (size_t)(y + 1u) * (size_t)frame->a.stride[0] +
                                            (size_t)roi->x;
                    const uint8_t *next_b = frame->b.data[0] + (size_t)(y + 1u) * (size_t)frame->b.stride[0] +
                                            (size_t)roi->x;
                    detail_sum_a += dpc_sq_diff_u8(row_a[dx], next_a[dx]);
                    detail_sum_b += dpc_sq_diff_u8(row_b[dx], next_b[dx]);
                }
                if (ya - bg_a >= DPC_GUARD_BRIGHT_TRIGGER_Y) {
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
    an->detail_valid = detail_edges > 0.0 && an->detail_a >= DPC_GUARD_DETAIL_MIN_BASE;
    an->bright_valid = guard_bright_pixels > 0;
    if (guard_bright_pixels > 0) {
        an->guard_bright_a = guard_bright_sum_a / (double)guard_bright_pixels;
        an->guard_bright_b = guard_bright_sum_b / (double)guard_bright_pixels;
    }
}

/* -1 = worse, 0 = unchanged, 1 = improved for a lower-is-better metric. */
static int dpc_change_lower(double a, double b)
{
    double threshold;

    if (a <= DPC_ZERO_BASELINE) {
        if (b - a >= DPC_ABS_DELTA_MIN) {
            return -1;
        }
        return 0;
    }
    threshold = DPC_REL_DELTA_MIN * a;
    if (threshold < DPC_ABS_DELTA_MIN) {
        threshold = DPC_ABS_DELTA_MIN;
    }
    if (a - b >= threshold) {
        return 1;
    }
    if (b - a >= threshold) {
        return -1;
    }
    return 0;
}

static isp_eval_outcome dpc_aggregate_target(const dpc_analysis *an)
{
    int c1 = dpc_change_lower(an->bright_a, an->bright_b);
    int c2 = dpc_change_lower(an->dark_a, an->dark_b);
    int c3 = dpc_change_lower(an->cluster_a, an->cluster_b);

    if (c1 < 0 || c2 < 0 || c3 < 0) {
        return ISP_EVAL_OUTCOME_WORSE;
    }
    if (c1 > 0 || c2 > 0 || c3 > 0) {
        return ISP_EVAL_OUTCOME_IMPROVED;
    }
    return ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
}

static void dpc_guard_invalid_reason(const dpc_analysis *an, char *buf, size_t cap)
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

isp_eval_status isp_eval_eval_dpc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err)
{
    dpc_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    dpc_roi_layout layout;
    uint8_t *polarity = NULL;
    uint8_t *labels = NULL;
    size_t *stack = NULL;
    uint32_t scoring_seen = 0;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    dpc_analysis an;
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
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_DPC);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!dpc_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add dpc metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        dpc_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return dpc_finalize_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        dpc_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_sequence:dpc requires frame_count=1 (got=%lu)",
                       (unsigned long)manifest->frame_count);
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->warmup_frames != 0u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_sequence:dpc requires warmup_frames=0 (got=%lu)",
                       (unsigned long)manifest->warmup_frames);
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (!dpc_build_layout(manifest, &layout) || layout.primary_pixels == 0) {
        return dpc_hard_fail(out, &metrics, "roi_layout_invalid_or_overflow", err, ISP_EVAL_ERR_NO_MEMORY);
    }

    polarity = (uint8_t *)malloc(layout.primary_pixels);
    labels = (uint8_t *)malloc(layout.primary_pixels);
    stack = (size_t *)malloc(layout.primary_pixels * sizeof(*stack));
    if (polarity == NULL || labels == NULL || stack == NULL) {
        free(polarity);
        free(labels);
        free(stack);
        return dpc_hard_fail(out, &metrics, "no_memory:failed to allocate dpc mask buffers", err,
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
            dpc_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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
        dpc_analyze_frame(&frame, manifest, &layout, polarity, labels, stack, &an);
        ++scoring_seen;
    }

    if (!failed && scoring_seen != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "insufficient_scoring_frames:got=%lu expected=1",
                       (unsigned long)scoring_seen);
        failed = true;
    }

    free(polarity);
    free(labels);
    free(stack);

    if (failed) {
        return dpc_finalize_unverified(out, &metrics, fail_reason, err);
    }
    if (!an.trigger) {
        return dpc_finalize_unverified(out, &metrics, "no_defect_trigger", err);
    }

    /* Target residuals on the fixed A mask. */
    isp_eval_metric_set_valid(metrics.bright_point, an.bright_a, an.bright_b);
    isp_eval_metric_set_valid(metrics.dark_point, an.dark_a, an.dark_b);
    isp_eval_metric_set_valid(metrics.cluster, an.cluster_a, an.cluster_b);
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
            if (loss >= DPC_GUARD_DETAIL_LOSS_ABS && detail_loss_rel >= DPC_GUARD_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }
    if (an.bright_valid && an.guard_bright_a >= DPC_GUARD_BRIGHT_MIN_BASE) {
        double loss = an.guard_bright_a - an.guard_bright_b;
        if (loss > 0.0) {
            bright_loss_rel = loss / an.guard_bright_a;
            if (loss >= DPC_GUARD_BRIGHT_LOSS_ABS && bright_loss_rel >= DPC_GUARD_BRIGHT_LOSS_REL) {
                bright_cost = true;
            }
        }
    }

    primary_shift = an.primary_bg_b - an.primary_bg_a;
    guard_shift = an.guard_bg_b - an.guard_bg_a;
    mean_shift = dpc_abs_double(primary_shift) > DPC_LUMA_SHIFT_MAX ||
                 (guard_present && dpc_abs_double(guard_shift) > DPC_LUMA_SHIFT_MAX);
    any_cost = detail_cost || bright_cost || mean_shift;

    note[0] = '\0';
    note_used = 0;
    dpc_guard_invalid_reason(&an, guard_reason, sizeof(guard_reason));
    if (any_cost) {
        dpc_note_appendf(note, sizeof(note), &note_used, "side_effect_cost: output_symptom_only;");
        if (detail_cost) {
            dpc_note_appendf(note, sizeof(note), &note_used,
                             " guard_detail_loss=%.1f%%>=%.0f%%(A=%.2f B=%.2f);", detail_loss_rel * 100.0,
                             DPC_GUARD_DETAIL_LOSS_REL * 100.0, an.detail_a, an.detail_b);
        }
        if (bright_cost) {
            dpc_note_appendf(note, sizeof(note), &note_used,
                             " guard_bright_loss=%.1f%%>=%.0f%%(A=%.2f B=%.2f);", bright_loss_rel * 100.0,
                             DPC_GUARD_BRIGHT_LOSS_REL * 100.0, an.guard_bright_a, an.guard_bright_b);
        }
        if (mean_shift) {
            dpc_note_appendf(note, sizeof(note), &note_used,
                             " luma_level_shift=primary:%.2f,guard:%.2f(>%.1f Y code);", primary_shift, guard_shift,
                             DPC_LUMA_SHIFT_MAX);
        }
        if (!guard_present) {
            dpc_note_appendf(note, sizeof(note), &note_used, " missing_guard_roi:guard_details_unmeasured;");
        } else if (!guard_ok) {
            dpc_note_appendf(note, sizeof(note), &note_used, " guard_protection_not_fully_assessed:%s;",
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
        dpc_note_appendf(note, sizeof(note), &note_used,
                         "output_symptom_only; detail_loss=%.1f%%(<%.0f%%); bright_contrast_loss=%.1f%%(<%.0f%%); "
                         "primary_background_shift=%.2f(<=%.1f Y code); guard_background_shift=%.2f(<=%.1f Y code)",
                         detail_loss_rel * 100.0, DPC_GUARD_DETAIL_LOSS_REL * 100.0, bright_loss_rel * 100.0,
                         DPC_GUARD_BRIGHT_LOSS_REL * 100.0, primary_shift, DPC_LUMA_SHIFT_MAX, guard_shift,
                         DPC_LUMA_SHIFT_MAX);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    base_outcome = dpc_aggregate_target(&an);
    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && mean_shift) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:luma_level_shift");
    }

    return isp_eval_module_result_finalize(out, err);
}
