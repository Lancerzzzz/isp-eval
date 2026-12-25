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
 * Frozen 3DNR analyzer (definitions and empirical thresholds are documented
 * in docs/3dnr.md). Pure C11, standard library only.
 *
 * Analysis domain: NV12 8-bit Y luma code values (raw codes 0..255, no range
 * expansion). Frames are streamed through isp_eval_pair_reader; warmup pairs
 * are discarded and only is_warmup == false pairs are accumulated.
 */

/* Metric ids (frozen). */
#define DNR_ID_TEMPORAL_STD "temporal_std"
#define DNR_ID_PRIMARY_TEXTURE "primary_spatial_texture"
#define DNR_ID_PRIMARY_MEAN "primary_mean_luma"
#define DNR_ID_GUARD_TEMPORAL_STD "guard_temporal_std"
#define DNR_ID_GUARD_GHOST "guard_ghost_ratio"
#define DNR_ID_GUARD_DETAIL "guard_detail_gradient"
#define DNR_ID_GUARD_FREEZE "guard_freeze_fraction"
#define DNR_ID_GUARD_LAG "guard_lag_residual_coeff"

/*
 * Project-empirical thresholds (NOT standards). All quantities are in raw
 * 8-bit Y code values unless stated otherwise. See docs/3dnr.md.
 */
#define DNR_ZERO_BASELINE_STD 0.05
#define DNR_TARGET_MIN_ABS_DELTA 0.25
#define DNR_TARGET_MIN_REL_DELTA 0.10
#define DNR_PRIMARY_MEAN_SHIFT_MAX 2.0
#define DNR_MOTION_MIN_STD 2.5
#define DNR_MOTION_VS_PRIMARY_RATIO 1.8
#define DNR_MOTION_PIXEL_DIFF_MIN 8.0
#define DNR_LAG_COEFF_COST 0.15
#define DNR_BG_LEVEL_BAND 24.0
#define DNR_DETAIL_MIN_BASE 1.0
#define DNR_DETAIL_LOSS_REL 0.20
#define DNR_DETAIL_LOSS_ABS 0.5
#define DNR_FREEZE_COLLAPSE_RATIO 0.10
#define DNR_FREEZE_FRACTION_LEVEL 0.999
#define DNR_CONST_VAR_EPS 1.0e-9

typedef struct dnr_pixel_accum {
    uint64_t sum;
    uint64_t sumsq;
} dnr_pixel_accum;

typedef struct dnr_metric_ptrs {
    isp_eval_metric_result *temporal_std;
    isp_eval_metric_result *primary_texture;
    isp_eval_metric_result *primary_mean;
    isp_eval_metric_result *guard_temporal_std;
    isp_eval_metric_result *guard_ghost;
    isp_eval_metric_result *guard_detail;
    isp_eval_metric_result *guard_freeze;
    isp_eval_metric_result *guard_lag;
} dnr_metric_ptrs;

typedef struct dnr_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_offset[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_offset[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} dnr_roi_layout;

static double dnr_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static double dnr_sq_diff_u8(uint8_t a, uint8_t b)
{
    double d = dnr_abs_diff_u8(a, b);
    return d * d;
}

static double dnr_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static void dnr_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static bool dnr_add_metrics(isp_eval_module_result *out, dnr_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->temporal_std = isp_eval_module_result_add_metric(
        out, DNR_ID_TEMPORAL_STD, "Primary temporal luma std (mean per-pixel)", ISP_EVAL_METRIC_ROLE_TARGET,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->primary_texture = isp_eval_module_result_add_metric(
        out, DNR_ID_PRIMARY_TEXTURE, "Primary spatial texture (mean abs neighbour gradient)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code");
    m->primary_mean = isp_eval_module_result_add_metric(
        out, DNR_ID_PRIMARY_MEAN, "Primary mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    m->guard_temporal_std = isp_eval_module_result_add_metric(
        out, DNR_ID_GUARD_TEMPORAL_STD, "Guard temporal luma std (mean per-pixel)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    m->guard_ghost = isp_eval_module_result_add_metric(
        out, DNR_ID_GUARD_GHOST, "Guard motion-region difference proxy (B vs A)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, DNR_ID_GUARD_DETAIL, "Guard detail RMS neighbour gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_freeze = isp_eval_module_result_add_metric(
        out, DNR_ID_GUARD_FREEZE, "Guard frozen-pixel fraction", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "fraction");
    m->guard_lag = isp_eval_module_result_add_metric(
        out, DNR_ID_GUARD_LAG, "Guard signed lag residual coefficient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    return m->temporal_std != NULL && m->primary_texture != NULL && m->primary_mean != NULL &&
           m->guard_temporal_std != NULL && m->guard_ghost != NULL && m->guard_detail != NULL &&
           m->guard_freeze != NULL && m->guard_lag != NULL;
}

static void dnr_invalidate_all(dnr_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    isp_eval_metric_set_invalid(m->temporal_std, r);
    isp_eval_metric_set_invalid(m->primary_texture, r);
    isp_eval_metric_set_invalid(m->primary_mean, r);
    isp_eval_metric_set_invalid(m->guard_temporal_std, r);
    isp_eval_metric_set_invalid(m->guard_ghost, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
    isp_eval_metric_set_invalid(m->guard_freeze, r);
    isp_eval_metric_set_invalid(m->guard_lag, r);
}

static void dnr_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

/* Convert a pair-reader failure (or other missing evidence) to UNVERIFIED. */
static isp_eval_status dnr_finish_unverified(isp_eval_module_result *out, dnr_metric_ptrs *m, const char *reason,
                                             isp_eval_error *err)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    isp_eval_status status;

    dnr_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    note[0] = '\0';
    dnr_note_appendf(note, sizeof(note), &used, "not_measured: %s", (reason != NULL && reason[0] != '\0') ? reason : "unverified");
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    status = isp_eval_module_result_finalize(out, err);
    return status == ISP_EVAL_OK ? ISP_EVAL_OK : status;
}

static bool dnr_build_layout(const isp_eval_manifest *manifest, dnr_roi_layout *layout)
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

static double dnr_accum_mean(const dnr_pixel_accum *acc, double frames)
{
    return (double)acc->sum / frames;
}

static double dnr_accum_std(const dnr_pixel_accum *acc, double frames, double *variance_out)
{
    double mean = (double)acc->sum / frames;
    double var = (double)acc->sumsq / frames - mean * mean;
    if (var < 0.0) {
        var = 0.0;
    }
    if (variance_out != NULL) {
        *variance_out = var;
    }
    return sqrt(var);
}

static void dnr_accumulate_primary_frame(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                                         const dnr_roi_layout *layout, dnr_pixel_accum *acc_a, dnr_pixel_accum *acc_b)
{
    size_t r;

    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        size_t base = layout->primary_offset[r];
        uint32_t dy;
        uint32_t dx;

        for (dy = 0; dy < roi->height; ++dy) {
            uint32_t y = roi->y + dy;
            const uint8_t *row_a = frame->a.data[0] + (size_t)y * (size_t)frame->a.stride[0] + (size_t)roi->x;
            const uint8_t *row_b = frame->b.data[0] + (size_t)y * (size_t)frame->b.stride[0] + (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;
            for (dx = 0; dx < roi->width; ++dx) {
                uint8_t ya = row_a[dx];
                uint8_t yb = row_b[dx];
                dnr_pixel_accum *pa = &acc_a[row_off + dx];
                dnr_pixel_accum *pb = &acc_b[row_off + dx];
                pa->sum += (uint64_t)ya;
                pa->sumsq += (uint64_t)ya * (uint64_t)ya;
                pb->sum += (uint64_t)yb;
                pb->sumsq += (uint64_t)yb * (uint64_t)yb;
            }
        }
    }
}

static void dnr_accumulate_guard_frame(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                                      const dnr_roi_layout *layout, dnr_pixel_accum *acc_a, dnr_pixel_accum *acc_b,
                                      const uint8_t *prev_a, bool have_prev, double *ghost_num, double *ghost_den,
                                      double *detail_sum_a, double *detail_sum_b, double *detail_edges)
{
    size_t r;

    for (r = 0; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        size_t base = layout->guard_offset[r];
        uint32_t dy;
        uint32_t dx;
        uint64_t edges = 0;

        if (roi->width > 1u) {
            edges += (uint64_t)(roi->width - 1u) * (uint64_t)roi->height;
        }
        if (roi->height > 1u) {
            edges += (uint64_t)roi->width * (uint64_t)(roi->height - 1u);
        }
        *detail_edges += (double)edges;

        for (dy = 0; dy < roi->height; ++dy) {
            uint32_t y = roi->y + dy;
            const uint8_t *row_a = frame->a.data[0] + (size_t)y * (size_t)frame->a.stride[0] + (size_t)roi->x;
            const uint8_t *row_b = frame->b.data[0] + (size_t)y * (size_t)frame->b.stride[0] + (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;

            /* Spatial detail (horizontal and vertical neighbour differences). */
            for (dx = 0; dx + 1u < roi->width; ++dx) {
                *detail_sum_a += dnr_sq_diff_u8(row_a[dx], row_a[dx + 1u]);
                *detail_sum_b += dnr_sq_diff_u8(row_b[dx], row_b[dx + 1u]);
            }
            if (dy + 1u < roi->height) {
                const uint8_t *next_a =
                    frame->a.data[0] + (size_t)(y + 1u) * (size_t)frame->a.stride[0] + (size_t)roi->x;
                const uint8_t *next_b =
                    frame->b.data[0] + (size_t)(y + 1u) * (size_t)frame->b.stride[0] + (size_t)roi->x;
                for (dx = 0; dx < roi->width; ++dx) {
                    *detail_sum_a += dnr_sq_diff_u8(row_a[dx], next_a[dx]);
                    *detail_sum_b += dnr_sq_diff_u8(row_b[dx], next_b[dx]);
                }
            }

            /* Temporal pixel accumulation and motion-masked difference proxy. */
            for (dx = 0; dx < roi->width; ++dx) {
                size_t idx = row_off + dx;
                uint8_t ya = row_a[dx];
                uint8_t yb = row_b[dx];

                acc_a[idx].sum += (uint64_t)ya;
                acc_a[idx].sumsq += (uint64_t)ya * (uint64_t)ya;
                acc_b[idx].sum += (uint64_t)yb;
                acc_b[idx].sumsq += (uint64_t)yb * (uint64_t)yb;

                if (have_prev) {
                    double motion_a = dnr_abs_diff_u8(ya, prev_a[idx]);
                    if (motion_a >= DNR_MOTION_PIXEL_DIFF_MIN) {
                        *ghost_den += motion_a;
                        *ghost_num += dnr_abs_diff_u8(yb, ya);
                    }
                }
            }
        }
    }
}

static void dnr_init_guard_prev(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                                const dnr_roi_layout *layout, uint8_t *prev_a)
{
    size_t r;

    for (r = 0; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        size_t base = layout->guard_offset[r];
        uint32_t dy;

        for (dy = 0; dy < roi->height; ++dy) {
            const uint8_t *row_a = frame->a.data[0] + (size_t)(roi->y + dy) * (size_t)frame->a.stride[0] +
                                   (size_t)roi->x;
            memcpy(prev_a + base + (size_t)dy * (size_t)roi->width, row_a, (size_t)roi->width);
        }
    }
}

static double dnr_guard_local_mean_a(const isp_eval_pair_frame *frame, const isp_eval_roi *roi, uint32_t dx,
                                     uint32_t dy)
{
    uint32_t y0 = dy > 0u ? dy - 1u : 0u;
    uint32_t y1 = dy + 1u < roi->height ? dy + 1u : roi->height - 1u;
    uint32_t x0 = dx > 0u ? dx - 1u : 0u;
    uint32_t x1 = dx + 1u < roi->width ? dx + 1u : roi->width - 1u;
    double sum = 0.0;
    uint32_t count = 0u;
    uint32_t yy;
    uint32_t xx;

    for (yy = y0; yy <= y1; ++yy) {
        const uint8_t *row = frame->a.data[0] + (size_t)(roi->y + yy) * (size_t)frame->a.stride[0] + (size_t)roi->x;
        for (xx = x0; xx <= x1; ++xx) {
            sum += (double)row[xx];
            ++count;
        }
    }
    return count > 0u ? sum / (double)count : 0.0;
}

/*
 * Signed lag projection over vacated motion pixels (see docs/3dnr.md §3.4).
 * Control pixels (|A_t - A_{t-1}| < motion threshold) in each guard ROI give
 * a robust background level (histogram median) and a static residual
 * baseline r_bg. Vacated pixels are moving pixels whose current A_t is closer
 * to the background level than A_{t-1}. Residual e = (B-A) - r_bg is regressed
 * jointly on d = A_{t-1} - A_t and spatial nuisance s = mean3x3(A_t) - A_t.
 */
static void dnr_process_guard_transition(const isp_eval_pair_frame *frame, const isp_eval_manifest *manifest,
                                         const dnr_roi_layout *layout, uint8_t *prev_a, bool *lag_ctrl_missing,
                                         double *s_dd, double *s_ds, double *s_ss, double *s_ed, double *s_es,
                                         double *vacated_count)
{
    size_t r;

    for (r = 0; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        size_t base = layout->guard_offset[r];
        uint32_t hist[256];
        uint32_t ctrl_total = 0u;
        uint32_t a_bg = 0u;
        uint32_t ctrl_res_cnt = 0u;
        double ctrl_res_sum = 0.0;
        double t_dd = 0.0;
        double t_ds = 0.0;
        double t_ss = 0.0;
        double t_rd = 0.0;
        double t_rs = 0.0;
        double t_sum_d = 0.0;
        double t_sum_s = 0.0;
        uint64_t t_vacated = 0u;
        uint32_t dy;
        uint32_t dx;

        memset(hist, 0, sizeof(hist));

        /* Pass 1: histogram of A_t over static/control pixels of this guard ROI. */
        for (dy = 0; dy < roi->height; ++dy) {
            const uint8_t *row_a = frame->a.data[0] + (size_t)(roi->y + dy) * (size_t)frame->a.stride[0] +
                                   (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;
            for (dx = 0; dx < roi->width; ++dx) {
                int diff = (int)prev_a[row_off + dx] - (int)row_a[dx];
                if (diff < 0) {
                    diff = -diff;
                }
                if ((double)diff < DNR_MOTION_PIXEL_DIFF_MIN) {
                    ++hist[row_a[dx]];
                    ++ctrl_total;
                }
            }
        }
        if (ctrl_total > 0u) {
            uint32_t half = (ctrl_total + 1u) / 2u;
            uint32_t cumulative = 0u;
            uint32_t v;
            for (v = 0u; v < 256u; ++v) {
                cumulative += hist[v];
                if (cumulative >= half) {
                    a_bg = v;
                    break;
                }
            }
        }

        /* Pass 2: static residual baseline, vacated motion regression, prev update. */
        for (dy = 0; dy < roi->height; ++dy) {
            const uint8_t *row_a = frame->a.data[0] + (size_t)(roi->y + dy) * (size_t)frame->a.stride[0] +
                                   (size_t)roi->x;
            const uint8_t *row_b = frame->b.data[0] + (size_t)(roi->y + dy) * (size_t)frame->b.stride[0] +
                                   (size_t)roi->x;
            size_t row_off = base + (size_t)dy * (size_t)roi->width;

            for (dx = 0; dx < roi->width; ++dx) {
                size_t idx = row_off + dx;
                uint8_t cur_a = row_a[dx];
                uint8_t cur_b = row_b[dx];
                uint8_t prev = prev_a[idx];
                int diff = (int)prev - (int)cur_a;
                int adiff = diff < 0 ? -diff : diff;

                if ((double)adiff < DNR_MOTION_PIXEL_DIFF_MIN) {
                    if (ctrl_total > 0u &&
                        dnr_abs_double((double)cur_a - (double)a_bg) <= DNR_BG_LEVEL_BAND) {
                        ctrl_res_sum += (double)cur_b - (double)cur_a;
                        ++ctrl_res_cnt;
                    }
                } else if (ctrl_total > 0u &&
                           dnr_abs_double((double)cur_a - (double)a_bg) <
                               dnr_abs_double((double)prev - (double)a_bg)) {
                    double d = (double)prev - (double)cur_a;
                    double res = (double)cur_b - (double)cur_a;
                    double s = dnr_guard_local_mean_a(frame, roi, dx, dy) - (double)cur_a;
                    t_dd += d * d;
                    t_ds += d * s;
                    t_ss += s * s;
                    t_rd += res * d;
                    t_rs += res * s;
                    t_sum_d += d;
                    t_sum_s += s;
                    ++t_vacated;
                }
                prev_a[idx] = cur_a;
            }
        }

        if (ctrl_total == 0u || ctrl_res_cnt == 0u) {
            *lag_ctrl_missing = true;
        } else {
            double r_bg = ctrl_res_sum / (double)ctrl_res_cnt;
            *s_dd += t_dd;
            *s_ds += t_ds;
            *s_ss += t_ss;
            *s_ed += t_rd - r_bg * t_sum_d;
            *s_es += t_rs - r_bg * t_sum_s;
            *vacated_count += (double)t_vacated;
        }
    }
}

static double dnr_spatial_texture(const isp_eval_manifest *manifest, const dnr_roi_layout *layout,
                                  const dnr_pixel_accum *acc, double frames)
{
    size_t r;
    double sum = 0.0;
    double count = 0.0;

    for (r = 0; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        size_t base = layout->primary_offset[r];
        uint32_t dy;
        uint32_t dx;

        for (dy = 0; dy < roi->height; ++dy) {
            for (dx = 0; dx < roi->width; ++dx) {
                size_t idx = base + (size_t)dy * (size_t)roi->width + dx;
                double mean_cur = dnr_accum_mean(&acc[idx], frames);
                if (dx + 1u < roi->width) {
                    double mean_right = dnr_accum_mean(&acc[idx + 1u], frames);
                    sum += dnr_abs_double(mean_right - mean_cur);
                    count += 1.0;
                }
                if (dy + 1u < roi->height) {
                    double mean_down = dnr_accum_mean(&acc[idx + (size_t)roi->width], frames);
                    sum += dnr_abs_double(mean_down - mean_cur);
                    count += 1.0;
                }
            }
        }
    }
    return count > 0.0 ? sum / count : 0.0;
}

static isp_eval_status dnr_hard_fail(isp_eval_module_result *out, dnr_metric_ptrs *m, const char *reason,
                                     isp_eval_error *err, isp_eval_status status)
{
    isp_eval_error local_err;

    dnr_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    {
        char note[ISP_EVAL_REASON_MAX];
        size_t used = 0;
        note[0] = '\0';
        dnr_note_appendf(note, sizeof(note), &used, "not_measured: %s", reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    }
    isp_eval_error_clear(&local_err);
    (void)isp_eval_module_result_finalize(out, &local_err);
    return isp_eval_error_set(err, status, reason);
}

isp_eval_status isp_eval_eval_3dnr(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)
{
    dnr_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    dnr_roi_layout layout;
    dnr_pixel_accum *primary_acc_a = NULL;
    dnr_pixel_accum *primary_acc_b = NULL;
    dnr_pixel_accum *guard_acc_a = NULL;
    dnr_pixel_accum *guard_acc_b = NULL;
    uint8_t *prev_a = NULL;
    uint32_t warmup_seen = 0;
    uint32_t scoring_seen = 0;
    bool have_prev = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    double ghost_sum_num = 0.0;
    double ghost_sum_den = 0.0;
    double detail_sum_a = 0.0;
    double detail_sum_b = 0.0;
    double detail_edge_count = 0.0;
    double lag_s_dd = 0.0;
    double lag_s_ds = 0.0;
    double lag_s_ss = 0.0;
    double lag_s_ed = 0.0;
    double lag_s_es = 0.0;
    double lag_vacated_count = 0.0;
    bool lag_ctrl_missing = false;
    double frames;
    double primary_std_a;
    double primary_std_b;
    double primary_mean_a;
    double primary_mean_b;
    double primary_tex_a;
    double primary_tex_b;
    double guard_std_a = 0.0;
    double guard_std_b = 0.0;
    double guard_freezes_a = 0.0;
    double guard_freezes_b = 0.0;
    double guard_detail_a = 0.0;
    double guard_detail_b = 0.0;
    double guard_ghost_ratio = 0.0;
    double guard_lag_coeff = 0.0;
    bool guard_present = false;
    bool motion_evidence = false;
    bool ghost_measurable = false;
    bool lag_measurable = false;
    const char *lag_invalid_reason = NULL;
    double primary_mean_delta;
    bool mean_shift = false;
    bool freeze = false;
    bool detail_cost = false;
    bool lag_cost = false;
    bool any_cost = false;
    isp_eval_outcome base_outcome;
    double detail_loss_rel = 0.0;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_3DNR);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!dnr_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add 3dnr metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        dnr_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return dnr_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return dnr_finish_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        dnr_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return dnr_finish_unverified(out, &metrics, fail_reason, err);
    }

    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return dnr_finish_unverified(out, &metrics, fail_reason, err);
    }

    if (manifest->frame_count < 2u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "insufficient_frames:frame_count=%lu<2",
                       (unsigned long)manifest->frame_count);
        return dnr_finish_unverified(out, &metrics, fail_reason, err);
    }

    if (!dnr_build_layout(manifest, &layout) || layout.primary_pixels == 0) {
        return dnr_hard_fail(out, &metrics, "roi_layout_invalid_or_overflow", err, ISP_EVAL_ERR_NO_MEMORY);
    }

    primary_acc_a = (dnr_pixel_accum *)calloc(layout.primary_pixels, sizeof(*primary_acc_a));
    primary_acc_b = (dnr_pixel_accum *)calloc(layout.primary_pixels, sizeof(*primary_acc_b));
    if (layout.guard_pixels > 0) {
        guard_acc_a = (dnr_pixel_accum *)calloc(layout.guard_pixels, sizeof(*guard_acc_a));
        guard_acc_b = (dnr_pixel_accum *)calloc(layout.guard_pixels, sizeof(*guard_acc_b));
        prev_a = (uint8_t *)calloc(layout.guard_pixels, sizeof(*prev_a));
    }
    if (primary_acc_a == NULL || primary_acc_b == NULL ||
        (layout.guard_pixels > 0 &&
         (guard_acc_a == NULL || guard_acc_b == NULL || prev_a == NULL))) {
        free(primary_acc_a);
        free(primary_acc_b);
        free(guard_acc_a);
        free(guard_acc_b);
        free(prev_a);
        return dnr_hard_fail(out, &metrics, "no_memory:failed to allocate pixel accumulators", err,
                             ISP_EVAL_ERR_NO_MEMORY);
    }

    fail_reason[0] = '\0';
    for (;;) {
        isp_eval_pair_frame frame;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            dnr_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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
                               (unsigned long)frame.frame_index, (unsigned long)expected, (unsigned long)warmup_seen,
                               (unsigned long)manifest->warmup_frames);
                failed = true;
                break;
            }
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

        dnr_accumulate_primary_frame(&frame, manifest, &layout, primary_acc_a, primary_acc_b);
        if (layout.guard_pixels > 0) {
            dnr_accumulate_guard_frame(&frame, manifest, &layout, guard_acc_a, guard_acc_b, prev_a, have_prev,
                                       &ghost_sum_num, &ghost_sum_den, &detail_sum_a, &detail_sum_b,
                                       &detail_edge_count);
            if (have_prev) {
                dnr_process_guard_transition(&frame, manifest, &layout, prev_a, &lag_ctrl_missing, &lag_s_dd,
                                             &lag_s_ds, &lag_s_ss, &lag_s_ed, &lag_s_es, &lag_vacated_count);
            } else {
                dnr_init_guard_prev(&frame, manifest, &layout, prev_a);
            }
            have_prev = true;
        }
        ++scoring_seen;
    }

    if (!failed && (scoring_seen != manifest->frame_count || warmup_seen != manifest->warmup_frames)) {
        (void)snprintf(fail_reason, sizeof(fail_reason),
                       "insufficient_scoring_frames:got=%lu expected=%lu warmup_got=%lu expected=%lu",
                       (unsigned long)scoring_seen, (unsigned long)manifest->frame_count,
                       (unsigned long)warmup_seen, (unsigned long)manifest->warmup_frames);
        failed = true;
    }

    if (failed) {
        free(primary_acc_a);
        free(primary_acc_b);
        free(guard_acc_a);
        free(guard_acc_b);
        free(prev_a);
        return dnr_finish_unverified(out, &metrics, fail_reason, err);
    }

    frames = (double)scoring_seen;

    /* Primary flat-region temporal fluctuation and scene characterisation. */
    {
        double std_sum_a = 0.0;
        double std_sum_b = 0.0;
        double luma_sum_a = 0.0;
        double luma_sum_b = 0.0;
        size_t p;

        for (p = 0; p < layout.primary_pixels; ++p) {
            double var_a;
            double var_b;
            std_sum_a += dnr_accum_std(&primary_acc_a[p], frames, &var_a);
            std_sum_b += dnr_accum_std(&primary_acc_b[p], frames, &var_b);
            luma_sum_a += dnr_accum_mean(&primary_acc_a[p], frames);
            luma_sum_b += dnr_accum_mean(&primary_acc_b[p], frames);
        }
        primary_std_a = std_sum_a / (double)layout.primary_pixels;
        primary_std_b = std_sum_b / (double)layout.primary_pixels;
        primary_mean_a = luma_sum_a / (double)layout.primary_pixels;
        primary_mean_b = luma_sum_b / (double)layout.primary_pixels;
    }
    primary_tex_a = dnr_spatial_texture(manifest, &layout, primary_acc_a, frames);
    primary_tex_b = dnr_spatial_texture(manifest, &layout, primary_acc_b, frames);

    /* Guard moving-region statistics. */
    guard_present = layout.guard_pixels > 0;
    if (guard_present) {
        double std_sum_a = 0.0;
        double std_sum_b = 0.0;
        size_t p;

        for (p = 0; p < layout.guard_pixels; ++p) {
            double var_a;
            double var_b;
            std_sum_a += dnr_accum_std(&guard_acc_a[p], frames, &var_a);
            std_sum_b += dnr_accum_std(&guard_acc_b[p], frames, &var_b);
            if (var_a <= DNR_CONST_VAR_EPS) {
                guard_freezes_a += 1.0;
            }
            if (var_b <= DNR_CONST_VAR_EPS) {
                guard_freezes_b += 1.0;
            }
        }
        guard_std_a = std_sum_a / (double)layout.guard_pixels;
        guard_std_b = std_sum_b / (double)layout.guard_pixels;
        guard_freezes_a /= (double)layout.guard_pixels;
        guard_freezes_b /= (double)layout.guard_pixels;
        guard_detail_a = detail_edge_count > 0.0 ? sqrt(detail_sum_a / detail_edge_count) : 0.0;
        guard_detail_b = detail_edge_count > 0.0 ? sqrt(detail_sum_b / detail_edge_count) : 0.0;
        guard_ghost_ratio = ghost_sum_den > 0.0 ? ghost_sum_num / ghost_sum_den : 0.0;
    }

    free(primary_acc_a);
    free(primary_acc_b);
    free(guard_acc_a);
    free(guard_acc_b);
    free(prev_a);

    motion_evidence = guard_present && guard_std_a >= DNR_MOTION_MIN_STD &&
                      (primary_std_a <= DNR_ZERO_BASELINE_STD ||
                       guard_std_a >= DNR_MOTION_VS_PRIMARY_RATIO * primary_std_a);
    ghost_measurable = motion_evidence && ghost_sum_den > 0.0;

    if (!guard_present) {
        lag_invalid_reason = "missing_roi:guard";
    } else if (!motion_evidence) {
        lag_invalid_reason = "no_motion_evidence";
    } else if (lag_ctrl_missing) {
        lag_invalid_reason = "insufficient_static_control";
    } else if (lag_vacated_count < 1.0 || lag_s_dd <= 0.0) {
        lag_invalid_reason = "insufficient_vacated_motion_evidence";
    } else {
        double det = lag_s_dd * lag_s_ss - lag_s_ds * lag_s_ds;
        double scale = lag_s_dd * lag_s_ss;
        double coeff;

        if (scale > 1.0e-12 && det > 1.0e-12 * scale) {
            coeff = (lag_s_ed * lag_s_ss - lag_s_es * lag_s_ds) / det;
        } else {
            coeff = lag_s_ed / lag_s_dd;
        }
        if (coeff == coeff && coeff <= 1.0e300 && coeff >= -1.0e300) {
            guard_lag_coeff = coeff;
            lag_measurable = true;
        } else {
            lag_invalid_reason = "invalid_lag_solution";
        }
    }

    primary_mean_delta = primary_mean_b - primary_mean_a;
    mean_shift = dnr_abs_double(primary_mean_delta) > DNR_PRIMARY_MEAN_SHIFT_MAX;

    freeze = motion_evidence &&
             (guard_std_b <= DNR_FREEZE_COLLAPSE_RATIO * guard_std_a ||
              (guard_freezes_b >= DNR_FREEZE_FRACTION_LEVEL && guard_freezes_a < 0.5));

    if (guard_present && guard_detail_a >= DNR_DETAIL_MIN_BASE) {
        double loss = guard_detail_a - guard_detail_b;
        if (loss > 0.0) {
            detail_loss_rel = loss / guard_detail_a;
            if (loss >= DNR_DETAIL_LOSS_ABS && detail_loss_rel >= DNR_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }

    lag_cost = lag_measurable && guard_lag_coeff >= DNR_LAG_COEFF_COST;
    any_cost = lag_cost || detail_cost || freeze || mean_shift;

    /* Target outcome: zero-baseline guard and two-sided significance band. */
    if (primary_std_a <= DNR_ZERO_BASELINE_STD) {
        if (primary_std_b - primary_std_a >= DNR_TARGET_MIN_ABS_DELTA) {
            base_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    } else if (primary_std_a - primary_std_b >= DNR_TARGET_MIN_ABS_DELTA &&
               (primary_std_a - primary_std_b) / primary_std_a >= DNR_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (primary_std_b - primary_std_a >= DNR_TARGET_MIN_ABS_DELTA &&
               (primary_std_b - primary_std_a) / primary_std_a >= DNR_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    /* Set all metrics. */
    isp_eval_metric_set_valid(metrics.temporal_std, primary_std_a, primary_std_b);
    isp_eval_metric_set_valid(metrics.primary_texture, primary_tex_a, primary_tex_b);
    isp_eval_metric_set_valid(metrics.primary_mean, primary_mean_a, primary_mean_b);

    if (!guard_present) {
        const char *reason = "missing_roi:guard";
        isp_eval_metric_set_invalid(metrics.guard_temporal_std, reason);
        isp_eval_metric_set_invalid(metrics.guard_ghost, reason);
        isp_eval_metric_set_invalid(metrics.guard_detail, reason);
        isp_eval_metric_set_invalid(metrics.guard_freeze, reason);
        isp_eval_metric_set_invalid(metrics.guard_lag, reason);
    } else {
        isp_eval_metric_set_valid(metrics.guard_temporal_std, guard_std_a, guard_std_b);
        isp_eval_metric_set_valid(metrics.guard_detail, guard_detail_a, guard_detail_b);
        isp_eval_metric_set_valid(metrics.guard_freeze, guard_freezes_a, guard_freezes_b);
        if (!motion_evidence) {
            isp_eval_metric_set_invalid(metrics.guard_ghost, "no_motion_evidence");
        } else if (!ghost_measurable) {
            isp_eval_metric_set_invalid(metrics.guard_ghost, "insufficient_motion_edge_contrast");
        } else {
            /* A is the OFF reference: its deviation from itself is 0 by definition. */
            isp_eval_metric_set_valid(metrics.guard_ghost, 0.0, guard_ghost_ratio);
        }
        if (lag_measurable) {
            /* A is the OFF reference: its residual against itself is 0 by definition. */
            isp_eval_metric_set_valid(metrics.guard_lag, 0.0, guard_lag_coeff);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_lag,
                                        lag_invalid_reason != NULL ? lag_invalid_reason : "insufficient_lag_evidence");
        }
    }

    /* Prominent side-effect status + note. */
    note[0] = '\0';
    note_used = 0;
    if (any_cost) {
        dnr_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (lag_cost) {
            dnr_note_appendf(note, sizeof(note), &note_used, " guard_lag_residual_coeff=%.3f>=%.2f;",
                             guard_lag_coeff, DNR_LAG_COEFF_COST);
        }
        if (detail_cost) {
            dnr_note_appendf(note, sizeof(note), &note_used, " guard_detail_loss=%.1f%%(A=%.2f B=%.2f);",
                             detail_loss_rel * 100.0, guard_detail_a, guard_detail_b);
        }
        if (freeze) {
            dnr_note_appendf(note, sizeof(note), &note_used, " b_guard_frozen(std_B=%.3f,std_A=%.3f);", guard_std_b,
                             guard_std_a);
        }
        if (mean_shift) {
            dnr_note_appendf(note, sizeof(note), &note_used, " primary_mean_shift=%.2f Y code (%s);",
                             primary_mean_delta, primary_mean_delta < 0.0 ? "darkened" : "brightened");
        }
        if (!motion_evidence) {
            dnr_note_appendf(note, sizeof(note), &note_used, " motion_not_observed:ghosting_unassessed;");
        }
        if (!guard_present) {
            dnr_note_appendf(note, sizeof(note), &note_used, " missing_guard_roi:guard_statistics_unmeasured;");
        } else if (motion_evidence && !lag_measurable) {
            dnr_note_appendf(note, sizeof(note), &note_used, " lag_not_assessed:%s;",
                             lag_invalid_reason != NULL ? lag_invalid_reason : "insufficient_lag_evidence");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                                               "missing_roi:guard; ghosting/detail not assessed");
    } else if (!motion_evidence) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "no_motion_evidence: guard temporal activity below empirical threshold; ghosting not assessed (not clean)");
    } else if (!ghost_measurable) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "insufficient_motion_edge_contrast: ghosting not assessed (not clean); detail checked");
    } else if (!lag_measurable) {
        char note2[ISP_EVAL_REASON_MAX];
        (void)snprintf(note2, sizeof(note2),
                       "%s: lag/ghost evidence incomplete; ghosting not fully assessed (not clean); detail checked",
                       lag_invalid_reason != NULL ? lag_invalid_reason : "insufficient_lag_evidence");
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note2);
    } else {
        dnr_note_appendf(note, sizeof(note), &note_used,
                         "motion_present: ghost_diff_proxy=%.3f; lag_coeff=%.3f(<%.2f); "
                         "detail_loss=%.1f%%(<%.0f%%); no freeze; primary_mean_shift=%.2f(<=%.1f Y code)",
                         guard_ghost_ratio, guard_lag_coeff, DNR_LAG_COEFF_COST, detail_loss_rel * 100.0,
                         DNR_DETAIL_LOSS_REL * 100.0, primary_mean_delta, DNR_PRIMARY_MEAN_SHIFT_MAX);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    /* Target outcome and anti-misjudgment (mean darkening / frozen B). */
    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && (mean_shift || freeze)) {
        char reason[ISP_EVAL_REASON_MAX];
        size_t used = 0;
        reason[0] = '\0';
        dnr_note_appendf(reason, sizeof(reason), &used, "anti_misjudgment:");
        if (mean_shift) {
            dnr_note_appendf(reason, sizeof(reason), &used, "%sprimary_mean_shift", freeze ? "+" : "");
        }
        if (freeze) {
            dnr_note_appendf(reason, sizeof(reason), &used, "%sb_frozen_guard", mean_shift ? "+" : "");
        }
        isp_eval_module_result_set_unverified(out, reason);
    }

    return isp_eval_module_result_finalize(out, err);
}
