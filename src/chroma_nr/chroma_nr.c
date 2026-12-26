#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*
 * Frozen chroma spatial-NR analyzer (definitions and empirical thresholds
 * are documented in docs/chroma_nr.md). Pure C11, standard library only.
 *
 * Analysis domain: NV12 8-bit single frame, native UV sample grid (half
 * resolution in each dimension, no chroma upsampling/interpolation). U and
 * V code values are analyzed in raw 0..255 code space (no range expansion).
 * The primary ROI is a flat chroma region; its high-frequency UV fluctuation
 * is measured after blockwise plane detrending. The guard ROI must contain a
 * real color edge; it is used to detect chroma-edge spreading (over-blur)
 * and real saturation loss (desaturation must not count as improvement).
 *
 * Public enum, manifest token and CLI dispatch are frozen by public baseline
 * 9dfd40c (ISP_EVAL_MODULE_CHROMA_NR / "chroma_nr").
 */
/* Metric ids (frozen). */
#define CHROMA_ID_PRIMARY_NOISE "primary_chroma_noise"
#define CHROMA_ID_PRIMARY_TEXTURE "primary_chroma_texture"
#define CHROMA_ID_PRIMARY_SATURATION "primary_chroma_saturation"
#define CHROMA_ID_PRIMARY_SAT_FLOOR "primary_chroma_saturation_floor"
#define CHROMA_ID_PRIMARY_CLIPPED "primary_chroma_clipped_fraction"
#define CHROMA_ID_GUARD_EDGE "guard_chroma_edge_gradient"
#define CHROMA_ID_GUARD_SATURATION "guard_chroma_saturation"
#define CHROMA_ID_GUARD_SAT_FLOOR "guard_chroma_saturation_floor"

/*
 * Project-empirical thresholds (NOT standards). Purely empirical values for
 * project self-checks, documented in docs/chroma_nr.md.
 */
#define CHROMA_BLOCK_SIZE 8u
#define CHROMA_MIN_ROI_SIDE 3u
#define CHROMA_ZERO_BASELINE_NOISE 0.05
#define CHROMA_TARGET_MIN_ABS_DELTA 0.25
#define CHROMA_TARGET_MIN_REL_DELTA 0.10
#define CHROMA_FLAT_TEXTURE_MAX 20.0
#define CHROMA_CLIP_FRACTION_MAX 0.50
#define CHROMA_GUARD_EDGE_MIN_BASE 1.0
#define CHROMA_GUARD_EDGE_VS_PRIMARY_NOISE 1.5
#define CHROMA_GUARD_SAT_MIN_BASE 4.0
#define CHROMA_EDGE_LOSS_ABS 0.5
#define CHROMA_EDGE_LOSS_REL 0.12
#define CHROMA_SAT_MIN_BASE 4.0
#define CHROMA_SAT_LOSS_ABS 1.0
#define CHROMA_SAT_LOSS_REL 0.15
#define CHROMA_SAT_BLOCK_SIZE 4u
#define CHROMA_SAT_CONF_K 3.0
#define CHROMA_DIFF_MEDIAN_TO_SIGMA 0.95

typedef struct chroma_metric_ptrs {
    isp_eval_metric_result *primary_noise;
    isp_eval_metric_result *primary_texture;
    isp_eval_metric_result *primary_saturation;
    isp_eval_metric_result *primary_sat_floor;
    isp_eval_metric_result *primary_clipped;
    isp_eval_metric_result *guard_edge;
    isp_eval_metric_result *guard_saturation;
    isp_eval_metric_result *guard_sat_floor;
} chroma_metric_ptrs;

typedef struct chroma_roi_box {
    size_t roi_index;
    uint32_t cx;
    uint32_t cy;
    uint32_t cw;
    uint32_t ch;
} chroma_roi_box;

typedef struct chroma_roi_layout {
    size_t primary_count;
    chroma_roi_box primary[ISP_EVAL_MAX_ROIS];
    size_t primary_samples;

    size_t guard_count;
    chroma_roi_box guard[ISP_EVAL_MAX_ROIS];
    size_t guard_samples;
} chroma_roi_layout;

typedef struct chroma_arm_stats {
    double primary_sse;
    double primary_denom;
    double primary_tex_sum;
    double primary_tex_channels;
    double primary_sat_sum;
    double primary_sat_floor_sum;
    double primary_samples;
    double primary_clipped;
    double guard_sat_sum;
    double guard_sat_floor_sum;
    double guard_samples;
    double guard_edge_sq;
    double guard_edge_count;
} chroma_arm_stats;

static double chroma_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static bool chroma_is_clipped(uint8_t c, isp_eval_yuv_range range)
{
    if (range == ISP_EVAL_RANGE_LIMITED) {
        return c <= 16u || c >= 240u;
    }
    return c == 0u || c == 255u;
}

static void chroma_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
{
    if (cap == 0u) {
        return;
    }
    if (err != NULL && err->message[0] != '\0') {
        (void)snprintf(dst, cap, "%s", err->message);
        dst[cap - 1u] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", (fallback != NULL && fallback[0] != '\0') ? fallback : "unverified");
    dst[cap - 1u] = '\0';
}

static void chroma_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (*used + 1u >= cap) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(note + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n > 0) {
        *used += (size_t)n;
        if (*used >= cap) {
            *used = cap - 1u;
        }
    }
}

static bool chroma_add_metrics(isp_eval_module_result *out, chroma_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->primary_noise = isp_eval_module_result_add_metric(
        out, CHROMA_ID_PRIMARY_NOISE, "Primary flat-region native UV noise (detrended RMS)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "C code");
    m->primary_texture = isp_eval_module_result_add_metric(
        out, CHROMA_ID_PRIMARY_TEXTURE, "Primary native UV spatial texture (mean abs diff)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "C code");
    m->primary_saturation = isp_eval_module_result_add_metric(
        out, CHROMA_ID_PRIMARY_SATURATION, "Primary deterministic chroma saturation (block mean vector modulus)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->primary_sat_floor = isp_eval_module_result_add_metric(
        out, CHROMA_ID_PRIMARY_SAT_FLOOR, "Primary saturation confidence noise floor",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "C code");
    m->primary_clipped = isp_eval_module_result_add_metric(
        out, CHROMA_ID_PRIMARY_CLIPPED, "Primary native UV clipped-code fraction (range aware)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "fraction");
    m->guard_edge = isp_eval_module_result_add_metric(
        out, CHROMA_ID_GUARD_EDGE, "Guard native UV color-edge RMS gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->guard_saturation = isp_eval_module_result_add_metric(
        out, CHROMA_ID_GUARD_SATURATION, "Guard deterministic chroma saturation (block mean vector modulus)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->guard_sat_floor = isp_eval_module_result_add_metric(
        out, CHROMA_ID_GUARD_SAT_FLOOR, "Guard saturation confidence noise floor",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "C code");
    return m->primary_noise != NULL && m->primary_texture != NULL && m->primary_saturation != NULL &&
           m->primary_sat_floor != NULL && m->primary_clipped != NULL && m->guard_edge != NULL &&
           m->guard_saturation != NULL && m->guard_sat_floor != NULL;
}

static void chroma_invalidate_all(chroma_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->primary_noise, r);
    isp_eval_metric_set_invalid(m->primary_texture, r);
    isp_eval_metric_set_invalid(m->primary_saturation, r);
    isp_eval_metric_set_invalid(m->primary_sat_floor, r);
    isp_eval_metric_set_invalid(m->primary_clipped, r);
    isp_eval_metric_set_invalid(m->guard_edge, r);
    isp_eval_metric_set_invalid(m->guard_saturation, r);
    isp_eval_metric_set_invalid(m->guard_sat_floor, r);
}

static isp_eval_status chroma_finish_unverified(isp_eval_module_result *out, chroma_metric_ptrs *m,
                                                const char *reason, isp_eval_error *err)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    chroma_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    chroma_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static bool chroma_make_box(const isp_eval_roi *roi, uint32_t frame_w, uint32_t frame_h, size_t roi_index,
                            chroma_roi_box *box)
{
    uint64_t x1;
    uint64_t y1;
    uint32_t cx1;
    uint32_t cy1;

    if (roi->width == 0u || roi->height == 0u) {
        return false;
    }
    x1 = (uint64_t)roi->x + (uint64_t)roi->width - 1u;
    y1 = (uint64_t)roi->y + (uint64_t)roi->height - 1u;
    if (x1 >= (uint64_t)frame_w || y1 >= (uint64_t)frame_h) {
        return false;
    }
    box->roi_index = roi_index;
    box->cx = roi->x / 2u;
    box->cy = roi->y / 2u;
    cx1 = (uint32_t)(x1 / 2u);
    cy1 = (uint32_t)(y1 / 2u);
    if (cx1 < box->cx || cy1 < box->cy || cx1 >= frame_w / 2u || cy1 >= frame_h / 2u) {
        return false;
    }
    box->cw = cx1 - box->cx + 1u;
    box->ch = cy1 - box->cy + 1u;
    return box->cw > 0u && box->ch > 0u;
}

static bool chroma_build_layout(const isp_eval_manifest *manifest, const isp_eval_source_info *info,
                                chroma_roi_layout *layout)
{
    size_t i;

    memset(layout, 0, sizeof(*layout));
    if (manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        return false;
    }
    for (i = 0u; i < manifest->roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        chroma_roi_box box;
        size_t area;
        size_t *count;
        chroma_roi_box *list;
        size_t *total;

        if (!chroma_make_box(roi, info->width, info->height, i, &box)) {
            return false;
        }
        if (box.cw == 0u || box.ch == 0u || (size_t)box.cw > ((size_t)-1) / (size_t)box.ch) {
            return false;
        }
        area = (size_t)box.cw * (size_t)box.ch;
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            count = &layout->primary_count;
            list = layout->primary;
            total = &layout->primary_samples;
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            count = &layout->guard_count;
            list = layout->guard;
            total = &layout->guard_samples;
        } else {
            return false;
        }
        if (*count >= ISP_EVAL_MAX_ROIS || *total > ((size_t)-1) - area) {
            return false;
        }
        list[*count] = box;
        ++(*count);
        *total += area;
    }
    return layout->primary_count > 0u && layout->primary_samples > 0u;
}

static const isp_eval_roi *chroma_box_roi(const isp_eval_manifest *manifest, const chroma_roi_box *box)
{
    return &manifest->rois[box->roi_index];
}

/*
 * Robust per-channel noise scale from native UV neighbour differences.
 * The median absolute horizontal/vertical difference is insensitive to
 * localized color edges (most neighbour pairs lie inside solid regions) and
 * estimates the random chroma noise sigma without being inflated by the
 * mean chroma offset. The 0.95 factor maps the median |difference| of
 * Gaussian noise to sigma (uniform noise is slightly over-estimated, which
 * is conservative for the confidence floor).
 */
static void chroma_diff_medians(const isp_eval_frame_view *frame, const chroma_roi_box *box, double *u_sigma,
                                double *v_sigma)
{
    uint32_t hist_u[256];
    uint32_t hist_v[256];
    uint32_t total = 0u;
    uint32_t dy;
    uint32_t dx;
    double median_u = 0.0;
    double median_v = 0.0;

    memset(hist_u, 0, sizeof(hist_u));
    memset(hist_v, 0, sizeof(hist_v));
    for (dy = 0u; dy < box->ch; ++dy) {
        const uint8_t *row = frame->data[1] +
                             (size_t)(box->cy + dy) * (size_t)frame->stride[1] + (size_t)box->cx * 2u;
        const uint8_t *next = NULL;

        if (dy + 1u < box->ch) {
            next = frame->data[1] + (size_t)(box->cy + dy + 1u) * (size_t)frame->stride[1] +
                   (size_t)box->cx * 2u;
        }
        for (dx = 0u; dx < box->cw; ++dx) {
            uint8_t u = row[dx * 2u];
            uint8_t v = row[dx * 2u + 1u];

            if (dx + 1u < box->cw) {
                const uint8_t *right = row + (dx + 1u) * 2u;
                unsigned int du = u >= right[0] ? (unsigned int)(u - right[0])
                                                : (unsigned int)(right[0] - u);
                unsigned int dv = v >= right[1] ? (unsigned int)(v - right[1])
                                                : (unsigned int)(right[1] - v);
                ++hist_u[du];
                ++hist_v[dv];
                ++total;
            }
            if (next != NULL) {
                unsigned int du = u >= next[dx * 2u] ? (unsigned int)(u - next[dx * 2u])
                                                     : (unsigned int)(next[dx * 2u] - u);
                unsigned int dv = v >= next[dx * 2u + 1u] ? (unsigned int)(v - next[dx * 2u + 1u])
                                                          : (unsigned int)(next[dx * 2u + 1u] - v);
                ++hist_u[du];
                ++hist_v[dv];
                ++total;
            }
        }
    }

    if (total > 0u) {
        uint32_t r1 = (total + 1u) / 2u;
        uint32_t r2 = (total + 2u) / 2u;
        uint32_t cum_u = 0u;
        uint32_t cum_v = 0u;
        int found_u1 = 0;
        int found_u2 = 0;
        int found_v1 = 0;
        int found_v2 = 0;
        uint32_t u1 = 0u;
        uint32_t u2 = 0u;
        uint32_t v1 = 0u;
        uint32_t v2 = 0u;
        uint32_t idx;

        for (idx = 0u; idx < 256u; ++idx) {
            cum_u += hist_u[idx];
            cum_v += hist_v[idx];
            if (!found_u1 && cum_u >= r1) {
                u1 = idx;
                found_u1 = 1;
            }
            if (!found_u2 && cum_u >= r2) {
                u2 = idx;
                found_u2 = 1;
            }
            if (!found_v1 && cum_v >= r1) {
                v1 = idx;
                found_v1 = 1;
            }
            if (!found_v2 && cum_v >= r2) {
                v2 = idx;
                found_v2 = 1;
            }
        }
        median_u = ((double)u1 + (double)u2) / 2.0;
        median_v = ((double)v1 + (double)v2) / 2.0;
    }
    *u_sigma = median_u / CHROMA_DIFF_MEDIAN_TO_SIGMA;
    *v_sigma = median_v / CHROMA_DIFF_MEDIAN_TO_SIGMA;
}

/*
 * Deterministic chroma saturation estimator: partition the ROI into native
 * UV blocks (<= 4x4 samples), take each block's robust spatial mean vector
 * m = (mean_U - 128, mean_V - 128), and keep its modulus only when it rises
 * above the block's confidence noise floor. The noise floor is K times the
 * block-mean noise RMS radius derived from the ROI's robust neighbour-diff
 * sigma; accepted blocks are squared-noise-bias corrected so pure random
 * chroma noise on a neutral wall collapses to ~0 while real saturated planes
 * and spatially cancelling opposite colors keep their deterministic chroma.
 * Accumulated values are sample-count weighted into the ROI metrics.
 */
static void chroma_saturation_blocks_arm(const isp_eval_frame_view *frame, const chroma_roi_box *box,
                                         double *sat_weighted, double *floor_weighted)
{
    double sigma_u;
    double sigma_v;
    double var_u;
    double var_v;
    uint32_t nbx;
    uint32_t nby;
    uint32_t bx;
    uint32_t by;

    chroma_diff_medians(frame, box, &sigma_u, &sigma_v);
    var_u = sigma_u * sigma_u;
    var_v = sigma_v * sigma_v;
    nbx = (box->cw + CHROMA_SAT_BLOCK_SIZE - 1u) / CHROMA_SAT_BLOCK_SIZE;
    nby = (box->ch + CHROMA_SAT_BLOCK_SIZE - 1u) / CHROMA_SAT_BLOCK_SIZE;

    for (by = 0u; by < nby; ++by) {
        uint32_t y0 = (uint32_t)(((uint64_t)by * (uint64_t)box->ch) / (uint64_t)nby);
        uint32_t y1 = (uint32_t)(((uint64_t)(by + 1u) * (uint64_t)box->ch) / (uint64_t)nby);
        uint32_t bh = y1 - y0;

        for (bx = 0u; bx < nbx; ++bx) {
            uint32_t x0 = (uint32_t)(((uint64_t)bx * (uint64_t)box->cw) / (uint64_t)nbx);
            uint32_t x1 = (uint32_t)(((uint64_t)(bx + 1u) * (uint64_t)box->cw) / (uint64_t)nbx);
            uint32_t bw = x1 - x0;
            uint32_t dy;
            uint32_t dx;
            double sum_u = 0.0;
            double sum_v = 0.0;
            double n = (double)bw * (double)bh;
            double mu;
            double mv;
            double r2;
            double noise_var_mean;
            double floor_b;
            double g = 0.0;

            for (dy = 0u; dy < bh; ++dy) {
                const uint8_t *row = frame->data[1] +
                                     (size_t)(box->cy + y0 + dy) * (size_t)frame->stride[1] +
                                     (size_t)(box->cx + x0) * 2u;
                for (dx = 0u; dx < bw; ++dx) {
                    sum_u += (double)row[dx * 2u];
                    sum_v += (double)row[dx * 2u + 1u];
                }
            }
            mu = sum_u / n - 128.0;
            mv = sum_v / n - 128.0;
            r2 = mu * mu + mv * mv;
            noise_var_mean = (var_u + var_v) / n;
            floor_b = CHROMA_SAT_CONF_K * sqrt(noise_var_mean);
            if (r2 > floor_b * floor_b) {
                double g2 = r2 - noise_var_mean;
                if (g2 < 0.0) {
                    g2 = 0.0;
                }
                g = sqrt(g2);
            }
            *sat_weighted += g * n;
            *floor_weighted += floor_b * n;
        }
    }
}

static void chroma_primary_stats_arm(const isp_eval_frame_view *frame, const chroma_roi_layout *layout,
                                     chroma_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const chroma_roi_box *box = &layout->primary[r];
        uint32_t w = box->cw;
        uint32_t h = box->ch;
        uint32_t nbx = (w + CHROMA_BLOCK_SIZE - 1u) / CHROMA_BLOCK_SIZE;
        uint32_t nby = (h + CHROMA_BLOCK_SIZE - 1u) / CHROMA_BLOCK_SIZE;
        uint32_t bx;
        uint32_t by;
        uint32_t dy;
        uint32_t dx;

        /* Native UV sample mean for this ROI is across the two channels. */
        for (by = 0u; by < nby; ++by) {
            uint32_t y0 = (uint32_t)(((uint64_t)by * (uint64_t)h) / (uint64_t)nby);
            uint32_t y1 = (uint32_t)(((uint64_t)(by + 1u) * (uint64_t)h) / (uint64_t)nby);
            uint32_t bh = y1 - y0;

            for (bx = 0u; bx < nbx; ++bx) {
                uint32_t x0 = (uint32_t)(((uint64_t)bx * (uint64_t)w) / (uint64_t)nbx);
                uint32_t x1 = (uint32_t)(((uint64_t)(bx + 1u) * (uint64_t)w) / (uint64_t)nbx);
                uint32_t bw = x1 - x0;
                double xc = (double)(bw - 1u) / 2.0;
                double yc = (double)(bh - 1u) / 2.0;
                double sum_u = 0.0;
                double sum_ux = 0.0;
                double sum_uy = 0.0;
                double sum_v = 0.0;
                double sum_vx = 0.0;
                double sum_vy = 0.0;
                double sum_x2 = 0.0;
                double sum_y2 = 0.0;
                double n = (double)bw * (double)bh;
                double au;
                double bu;
                double cu;
                double av;
                double bv;
                double cv;
                double sse_u = 0.0;
                double sse_v = 0.0;

                for (dy = 0u; dy < bh; ++dy) {
                    const uint8_t *row = frame->data[1] +
                                         (size_t)(box->cy + y0 + dy) * (size_t)frame->stride[1] +
                                         (size_t)(box->cx + x0) * 2u;
                    double yy = (double)dy - yc;
                    for (dx = 0u; dx < bw; ++dx) {
                        double u = (double)row[dx * 2u];
                        double v = (double)row[dx * 2u + 1u];
                        double xx = (double)dx - xc;
                        sum_u += u;
                        sum_ux += u * xx;
                        sum_uy += u * yy;
                        sum_v += v;
                        sum_vx += v * xx;
                        sum_vy += v * yy;
                        sum_x2 += xx * xx;
                        sum_y2 += yy * yy;
                    }
                }
                au = sum_u / n;
                bu = sum_x2 > 0.0 ? sum_ux / sum_x2 : 0.0;
                cu = sum_y2 > 0.0 ? sum_uy / sum_y2 : 0.0;
                av = sum_v / n;
                bv = sum_x2 > 0.0 ? sum_vx / sum_x2 : 0.0;
                cv = sum_y2 > 0.0 ? sum_vy / sum_y2 : 0.0;
                for (dy = 0u; dy < bh; ++dy) {
                    const uint8_t *row = frame->data[1] +
                                         (size_t)(box->cy + y0 + dy) * (size_t)frame->stride[1] +
                                         (size_t)(box->cx + x0) * 2u;
                    double yy = (double)dy - yc;
                    for (dx = 0u; dx < bw; ++dx) {
                        double u = (double)row[dx * 2u];
                        double v = (double)row[dx * 2u + 1u];
                        double xx = (double)dx - xc;
                        double ru = u - (au + bu * xx + cu * yy);
                        double rv = v - (av + bv * xx + cv * yy);
                        sse_u += ru * ru;
                        sse_v += rv * rv;
                    }
                }
                st->primary_sse += sse_u + sse_v;
                st->primary_denom += 2.0 * (n - 3.0);
            }
        }

        /* Texture, saturation, clipped fraction over native UV samples. */
        for (dy = 0u; dy < h; ++dy) {
            const uint8_t *row = frame->data[1] +
                                 (size_t)(box->cy + dy) * (size_t)frame->stride[1] + (size_t)box->cx * 2u;
            const uint8_t *next = NULL;

            if (dy + 1u < h) {
                next = frame->data[1] + (size_t)(box->cy + dy + 1u) * (size_t)frame->stride[1] +
                       (size_t)box->cx * 2u;
            }
            for (dx = 0u; dx < w; ++dx) {
                uint8_t u = row[dx * 2u];
                uint8_t v = row[dx * 2u + 1u];

                st->primary_samples += 1.0;
                if (chroma_is_clipped(u, frame->range)) {
                    st->primary_clipped += 1.0;
                }
                if (chroma_is_clipped(v, frame->range)) {
                    st->primary_clipped += 1.0;
                }
                if (dx + 1u < w) {
                    const uint8_t *right = row + (dx + 1u) * 2u;
                    st->primary_tex_sum += chroma_abs_diff_u8(u, right[0]) + chroma_abs_diff_u8(v, right[1]);
                    st->primary_tex_channels += 2.0;
                }
                if (next != NULL) {
                    st->primary_tex_sum += chroma_abs_diff_u8(u, next[dx * 2u]) +
                                           chroma_abs_diff_u8(v, next[dx * 2u + 1u]);
                    st->primary_tex_channels += 2.0;
                }
            }
        }
        chroma_saturation_blocks_arm(frame, box, &st->primary_sat_sum, &st->primary_sat_floor_sum);
    }
}

static void chroma_local_mean(const isp_eval_frame_view *frame, const chroma_roi_box *box, uint32_t dx, uint32_t dy,
                              double *u_out, double *v_out)
{
    uint32_t y0 = dy > 0u ? dy - 1u : 0u;
    uint32_t y1 = dy + 1u < box->ch ? dy + 1u : box->ch - 1u;
    uint32_t x0 = dx > 0u ? dx - 1u : 0u;
    uint32_t x1 = dx + 1u < box->cw ? dx + 1u : box->cw - 1u;
    double sum_u = 0.0;
    double sum_v = 0.0;
    uint32_t count = 0u;
    uint32_t yy;
    uint32_t xx;

    for (yy = y0; yy <= y1; ++yy) {
        const uint8_t *row = frame->data[1] +
                             (size_t)(box->cy + yy) * (size_t)frame->stride[1] + (size_t)box->cx * 2u;
        for (xx = x0; xx <= x1; ++xx) {
            sum_u += (double)row[xx * 2u];
            sum_v += (double)row[xx * 2u + 1u];
            ++count;
        }
    }
    if (count > 0u) {
        *u_out = sum_u / (double)count;
        *v_out = sum_v / (double)count;
    } else {
        *u_out = 0.0;
        *v_out = 0.0;
    }
}

/*
 * Guard color-edge sharpness uses a fixed 3x3 box smoothing inside each
 * guard ROI applied identically to both arms before differencing. This
 * suppresses single-pixel noise so denoising alone does not look like edge
 * spreading, while spatial chroma blur still lowers the smoothed gradient.
 */
static void chroma_guard_stats_arm(const isp_eval_frame_view *frame, const chroma_roi_layout *layout,
                                   chroma_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->guard_count; ++r) {
        const chroma_roi_box *box = &layout->guard[r];
        uint32_t dy;
        uint32_t dx;

        st->guard_samples += (double)box->cw * (double)box->ch;
        chroma_saturation_blocks_arm(frame, box, &st->guard_sat_sum, &st->guard_sat_floor_sum);

        for (dy = 0u; dy < box->ch; ++dy) {
            for (dx = 0u; dx < box->cw; ++dx) {
                double u0;
                double v0;

                chroma_local_mean(frame, box, dx, dy, &u0, &v0);
                if (dx + 1u < box->cw) {
                    double u1;
                    double v1;
                    double du;
                    double dv;

                    chroma_local_mean(frame, box, dx + 1u, dy, &u1, &v1);
                    du = u1 - u0;
                    dv = v1 - v0;
                    st->guard_edge_sq += du * du + dv * dv;
                    st->guard_edge_count += 1.0;
                }
                if (dy + 1u < box->ch) {
                    double u1;
                    double v1;
                    double du;
                    double dv;

                    chroma_local_mean(frame, box, dx, dy + 1u, &u1, &v1);
                    du = u1 - u0;
                    dv = v1 - v0;
                    st->guard_edge_sq += du * du + dv * dv;
                    st->guard_edge_count += 1.0;
                }
            }
        }
    }
}

static bool chroma_primary_too_small(const isp_eval_manifest *manifest, const chroma_roi_layout *layout,
                                     char *reason, size_t cap)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const chroma_roi_box *box = &layout->primary[r];
        const isp_eval_roi *roi = chroma_box_roi(manifest, box);
        if (box->cw < CHROMA_MIN_ROI_SIDE || box->ch < CHROMA_MIN_ROI_SIDE) {
            (void)snprintf(reason, cap, "primary_too_small:roi=%s:chroma_min_3x3", roi->name);
            reason[cap - 1u] = '\0';
            return true;
        }
    }
    return false;
}

isp_eval_status isp_eval_eval_chroma_nr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err)
{
    chroma_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    chroma_roi_layout layout;
    chroma_arm_stats stats_a;
    chroma_arm_stats stats_b;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    double primary_noise_a;
    double primary_noise_b;
    double primary_tex_a;
    double primary_tex_b;
    double primary_sat_a;
    double primary_sat_b;
    double primary_sat_floor_a;
    double primary_sat_floor_b;
    double primary_clipped_a;
    double primary_clipped_b;
    double guard_edge_a = 0.0;
    double guard_edge_b = 0.0;
    double guard_sat_a = 0.0;
    double guard_sat_b = 0.0;
    double guard_sat_floor_a = 0.0;
    double guard_sat_floor_b = 0.0;
    double guard_edge_count;
    bool guard_present;
    bool guard_edge_valid;
    bool primary_sat_evidence;
    bool guard_sat_evidence;
    bool primary_sat_loss = false;
    bool guard_sat_loss = false;
    bool saturation_loss;
    bool edge_cost = false;
    bool any_cost;
    double primary_sat_loss_rel = 0.0;
    double guard_sat_loss_rel = 0.0;
    double edge_loss_rel = 0.0;
    double sat_loss_rel_max;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_CHROMA_NR);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!chroma_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add chroma_nr metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        chroma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return chroma_finish_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        chroma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (!chroma_build_layout(manifest, &info, &layout)) {
        return chroma_finish_unverified(out, &metrics, "roi_layout_invalid", err);
    }
    if (chroma_primary_too_small(manifest, &layout, fail_reason, sizeof(fail_reason))) {
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }

    memset(&stats_a, 0, sizeof(stats_a));
    memset(&stats_b, 0, sizeof(stats_b));
    fail_reason[0] = '\0';

    for (;;) {
        isp_eval_pair_frame frame;

        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &frame, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            chroma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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

        chroma_primary_stats_arm(&frame.a, &layout, &stats_a);
        chroma_primary_stats_arm(&frame.b, &layout, &stats_b);
        chroma_guard_stats_arm(&frame.a, &layout, &stats_a);
        chroma_guard_stats_arm(&frame.b, &layout, &stats_b);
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
    if (failed) {
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }

    primary_noise_a = stats_a.primary_denom > 0.0 ? sqrt(stats_a.primary_sse / stats_a.primary_denom) : 0.0;
    primary_noise_b = stats_b.primary_denom > 0.0 ? sqrt(stats_b.primary_sse / stats_b.primary_denom) : 0.0;
    primary_tex_a = stats_a.primary_tex_channels > 0.0 ? stats_a.primary_tex_sum / stats_a.primary_tex_channels
                                                       : 0.0;
    primary_tex_b = stats_b.primary_tex_channels > 0.0 ? stats_b.primary_tex_sum / stats_b.primary_tex_channels
                                                       : 0.0;
    primary_sat_a = stats_a.primary_samples > 0.0 ? stats_a.primary_sat_sum / stats_a.primary_samples : 0.0;
    primary_sat_b = stats_b.primary_samples > 0.0 ? stats_b.primary_sat_sum / stats_b.primary_samples : 0.0;
    primary_sat_floor_a = stats_a.primary_samples > 0.0
                              ? stats_a.primary_sat_floor_sum / stats_a.primary_samples
                              : 0.0;
    primary_sat_floor_b = stats_b.primary_samples > 0.0
                              ? stats_b.primary_sat_floor_sum / stats_b.primary_samples
                              : 0.0;
    primary_clipped_a = stats_a.primary_samples > 0.0
                            ? stats_a.primary_clipped / (2.0 * stats_a.primary_samples)
                            : 0.0;
    primary_clipped_b = stats_b.primary_samples > 0.0
                            ? stats_b.primary_clipped / (2.0 * stats_b.primary_samples)
                            : 0.0;

    guard_present = layout.guard_count > 0u && layout.guard_samples > 0u;
    guard_edge_count = stats_a.guard_edge_count;
    if (guard_edge_count > 0.0) {
        guard_edge_a = sqrt(stats_a.guard_edge_sq / guard_edge_count);
        guard_edge_b = sqrt(stats_b.guard_edge_sq / guard_edge_count);
    }
    if (guard_present) {
        guard_sat_a = stats_a.guard_samples > 0.0 ? stats_a.guard_sat_sum / stats_a.guard_samples : 0.0;
        guard_sat_b = stats_b.guard_samples > 0.0 ? stats_b.guard_sat_sum / stats_b.guard_samples : 0.0;
        guard_sat_floor_a = stats_a.guard_samples > 0.0
                                ? stats_a.guard_sat_floor_sum / stats_a.guard_samples
                                : 0.0;
        guard_sat_floor_b = stats_b.guard_samples > 0.0
                                ? stats_b.guard_sat_floor_sum / stats_b.guard_samples
                                : 0.0;
    }

    /* Flat-region anomaly checks (before any score is computed). */
    if (primary_clipped_a > CHROMA_CLIP_FRACTION_MAX || primary_clipped_b > CHROMA_CLIP_FRACTION_MAX) {
        double worst = primary_clipped_a > primary_clipped_b ? primary_clipped_a : primary_clipped_b;
        (void)snprintf(fail_reason, sizeof(fail_reason), "primary_clipped:clipped_fraction=%.3f>0.50", worst);
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (primary_tex_a > CHROMA_FLAT_TEXTURE_MAX || primary_tex_b > CHROMA_FLAT_TEXTURE_MAX) {
        double worst = primary_tex_a > primary_tex_b ? primary_tex_a : primary_tex_b;
        (void)snprintf(fail_reason, sizeof(fail_reason), "primary_not_flat:spatial_texture=%.2f>%.1f C code",
                       worst, CHROMA_FLAT_TEXTURE_MAX);
        return chroma_finish_unverified(out, &metrics, fail_reason, err);
    }

    primary_sat_evidence = primary_sat_a >= CHROMA_SAT_MIN_BASE && primary_sat_a >= primary_sat_floor_a;
    guard_sat_evidence = guard_present && guard_sat_a >= CHROMA_GUARD_SAT_MIN_BASE &&
                         guard_sat_a >= guard_sat_floor_a;
    guard_edge_valid = guard_present && guard_edge_count > 0.0 && guard_edge_a >= CHROMA_GUARD_EDGE_MIN_BASE &&
                       guard_edge_a >= CHROMA_GUARD_EDGE_VS_PRIMARY_NOISE * primary_noise_a && guard_sat_evidence;

    if (primary_sat_evidence && primary_sat_a > 0.0) {
        double loss = primary_sat_a - primary_sat_b;
        if (loss > 0.0) {
            primary_sat_loss_rel = loss / primary_sat_a;
            if (loss >= CHROMA_SAT_LOSS_ABS && primary_sat_loss_rel >= CHROMA_SAT_LOSS_REL) {
                primary_sat_loss = true;
            }
        }
    }
    if (guard_sat_evidence && guard_sat_a > 0.0) {
        double loss = guard_sat_a - guard_sat_b;
        if (loss > 0.0) {
            guard_sat_loss_rel = loss / guard_sat_a;
            if (loss >= CHROMA_SAT_LOSS_ABS && guard_sat_loss_rel >= CHROMA_SAT_LOSS_REL) {
                guard_sat_loss = true;
            }
        }
    }
    saturation_loss = primary_sat_loss || guard_sat_loss;

    if (guard_present && guard_edge_count > 0.0 && guard_edge_a > 0.0) {
        double loss = guard_edge_a - guard_edge_b;
        if (loss > 0.0) {
            edge_loss_rel = loss / guard_edge_a;
            if (guard_edge_valid && loss >= CHROMA_EDGE_LOSS_ABS && edge_loss_rel >= CHROMA_EDGE_LOSS_REL) {
                edge_cost = true;
            }
        }
    }
    any_cost = saturation_loss || edge_cost;
    sat_loss_rel_max = primary_sat_loss_rel > guard_sat_loss_rel ? primary_sat_loss_rel : guard_sat_loss_rel;

    if (primary_noise_a <= CHROMA_ZERO_BASELINE_NOISE) {
        if (primary_noise_b - primary_noise_a >= CHROMA_TARGET_MIN_ABS_DELTA) {
            base_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    } else if (primary_noise_a - primary_noise_b >= CHROMA_TARGET_MIN_ABS_DELTA &&
               (primary_noise_a - primary_noise_b) / primary_noise_a >= CHROMA_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (primary_noise_b - primary_noise_a >= CHROMA_TARGET_MIN_ABS_DELTA &&
               (primary_noise_b - primary_noise_a) / primary_noise_a >= CHROMA_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    isp_eval_metric_set_valid(metrics.primary_noise, primary_noise_a, primary_noise_b);
    isp_eval_metric_set_valid(metrics.primary_texture, primary_tex_a, primary_tex_b);
    isp_eval_metric_set_valid(metrics.primary_saturation, primary_sat_a, primary_sat_b);
    isp_eval_metric_set_valid(metrics.primary_sat_floor, primary_sat_floor_a, primary_sat_floor_b);
    isp_eval_metric_set_valid(metrics.primary_clipped, primary_clipped_a, primary_clipped_b);
    if (!guard_present) {
        isp_eval_metric_set_invalid(metrics.guard_edge, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_saturation, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_sat_floor, "missing_roi:guard");
    } else {
        if (!guard_edge_valid) {
            isp_eval_metric_set_invalid(metrics.guard_edge, "no_chroma_guard_evidence");
        } else {
            isp_eval_metric_set_valid(metrics.guard_edge, guard_edge_a, guard_edge_b);
        }
        isp_eval_metric_set_valid(metrics.guard_saturation, guard_sat_a, guard_sat_b);
        isp_eval_metric_set_valid(metrics.guard_sat_floor, guard_sat_floor_a, guard_sat_floor_b);
    }

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        chroma_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (primary_sat_loss) {
            chroma_note_appendf(note, sizeof(note), &note_used, " primary_chroma_saturation_loss=%.1f%%;",
                                primary_sat_loss_rel * 100.0);
        }
        if (guard_sat_loss) {
            chroma_note_appendf(note, sizeof(note), &note_used, " guard_chroma_saturation_loss=%.1f%%;",
                                guard_sat_loss_rel * 100.0);
        }
        if (edge_cost) {
            chroma_note_appendf(note, sizeof(note), &note_used, " guard_chroma_edge_loss=%.1f%%(A=%.2f B=%.2f);",
                                edge_loss_rel * 100.0, guard_edge_a, guard_edge_b);
        }
        if (!guard_present) {
            chroma_note_appendf(note, sizeof(note), &note_used, " missing_guard_roi:chroma_edge_unmeasured;");
        } else if (!guard_edge_valid) {
            chroma_note_appendf(note, sizeof(note), &note_used, " guard_edge_unmeasured:no_chroma_guard_evidence;");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "missing_roi:guard; chroma edge/saturation side effects not assessed (not clean)");
    } else if (!guard_edge_valid) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "no_chroma_guard_evidence: guard lacks saturated color edge; edge-spread/saturation side effects not "
            "assessed (not clean)");
    } else {
        chroma_note_appendf(note, sizeof(note), &note_used,
                            "color_edge_present: edge_loss=%.1f%%(<%.0f%%); saturation_loss=%.1f%%(<%.0f%%); "
                            "guard_sat=%.1f C code",
                            edge_loss_rel * 100.0, CHROMA_EDGE_LOSS_REL * 100.0, sat_loss_rel_max * 100.0,
                            CHROMA_SAT_LOSS_REL * 100.0, guard_sat_a);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && primary_sat_loss) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:chroma_saturation_loss");
    }
    return isp_eval_module_result_finalize(out, err);
}
