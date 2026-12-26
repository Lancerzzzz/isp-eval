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
 * Optical crosstalk output-symptom analyzer (definitions, empirical
 * thresholds and limits are frozen in docs/crosstalk.md). Pure C11, standard
 * library only.
 *
 * Scope: single-frame, same-source NV12 8-bit A/B outputs. This module only
 * measures output symptoms on the shared frame; it does NOT read RAW/Bayer
 * data and cannot prove a sensor/Bayer root cause from 4:2:0 output.
 *
 * Convention: primary ROI named "maze" (flat background carrying a localized
 * alternating luma crosstalk pattern); guard ROI named "texture" (real
 * texture whose detail must survive). The target metric is a 2x2 alternating
 * luma proxy in primary. Side effects check guard luma detail, guard chroma
 * saturation and primary/guard mean-luma shift so whole-image darkening,
 * blurring or desaturation cannot be reported as a clean improvement.
 */
#define CROSSTALK_ID_MAZE "primary_maze_alternation"
#define CROSSTALK_ID_PRIMARY_TEX "primary_luma_texture"
#define CROSSTALK_ID_PRIMARY_MEAN "primary_mean_luma"
#define CROSSTALK_ID_PRIMARY_CLIP "primary_clipped_fraction"
#define CROSSTALK_ID_GUARD_DETAIL "guard_texture_detail"
#define CROSSTALK_ID_GUARD_MEAN "guard_mean_luma"
#define CROSSTALK_ID_GUARD_SAT "guard_chroma_saturation"
#define CROSSTALK_ID_GUARD_SAT_FLOOR "guard_chroma_saturation_floor"

/* Project-empirical thresholds (NOT standards); see docs/crosstalk.md. */
#define CROSSTALK_MIN_PRIMARY_SIDE 4u
#define CROSSTALK_MAZE_MIN_EVIDENCE 1.0
#define CROSSTALK_TARGET_ABS_MIN 0.25
#define CROSSTALK_TARGET_REL_MIN 0.10
#define CROSSTALK_CLIP_FRACTION_MAX 0.50
#define CROSSTALK_GUARD_DETAIL_MIN 2.0
#define CROSSTALK_DETAIL_LOSS_ABS 0.5
#define CROSSTALK_DETAIL_LOSS_REL 0.12
#define CROSSTALK_MEAN_SHIFT_MAX 2.0
#define CROSSTALK_SAT_MIN 4.0
#define CROSSTALK_SAT_LOSS_ABS 1.0
#define CROSSTALK_SAT_LOSS_REL 0.15
#define CROSSTALK_SAT_BLOCK 4u
#define CROSSTALK_SAT_CONF_K 3.0
#define CROSSTALK_DIFF_MEDIAN_TO_SIGMA 0.95

typedef struct crosstalk_metric_ptrs {
    isp_eval_metric_result *maze;
    isp_eval_metric_result *primary_tex;
    isp_eval_metric_result *primary_mean;
    isp_eval_metric_result *primary_clip;
    isp_eval_metric_result *guard_detail;
    isp_eval_metric_result *guard_mean;
    isp_eval_metric_result *guard_sat;
    isp_eval_metric_result *guard_sat_floor;
} crosstalk_metric_ptrs;

typedef struct crosstalk_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} crosstalk_roi_layout;

typedef struct crosstalk_arm_stats {
    double maze_energy;
    double maze_blocks;
    double texture_sq;
    double texture_edges;
    double mean_sum;
    double pixels;
    double clipped;

    double guard_detail_sq;
    double guard_detail_edges;
    double guard_mean_sum;
    double guard_pixels;
    double guard_sat_weighted;
    double guard_sat_floor_weighted;
    double guard_sat_samples;
} crosstalk_arm_stats;

static double crosstalk_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static double crosstalk_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static bool crosstalk_is_clipped(uint8_t y, isp_eval_yuv_range range)
{
    if (range == ISP_EVAL_RANGE_LIMITED) {
        return y <= 16u || y >= 235u;
    }
    return y == 0u || y == 255u;
}

static void crosstalk_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static void crosstalk_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool crosstalk_add_metrics(isp_eval_module_result *out, crosstalk_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->maze = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_MAZE, "Primary 2x2 alternating luma crosstalk maze proxy (RMS)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->primary_tex = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_PRIMARY_TEX, "Primary luma spatial texture (RMS neighbour gradient)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code");
    m->primary_mean = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_PRIMARY_MEAN, "Primary mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    m->primary_clip = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_PRIMARY_CLIP, "Primary clipped luma fraction (range aware)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "fraction");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_GUARD_DETAIL, "Guard real-texture luma detail (RMS neighbour gradient)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_mean = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_GUARD_MEAN, "Guard mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    m->guard_sat = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_GUARD_SAT, "Guard deterministic chroma saturation (block mean vector modulus)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->guard_sat_floor = isp_eval_module_result_add_metric(
        out, CROSSTALK_ID_GUARD_SAT_FLOOR, "Guard chroma saturation confidence noise floor",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "C code");
    return m->maze != NULL && m->primary_tex != NULL && m->primary_mean != NULL && m->primary_clip != NULL &&
           m->guard_detail != NULL && m->guard_mean != NULL && m->guard_sat != NULL && m->guard_sat_floor != NULL;
}

static void crosstalk_invalidate_all(crosstalk_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->maze, r);
    isp_eval_metric_set_invalid(m->primary_tex, r);
    isp_eval_metric_set_invalid(m->primary_mean, r);
    isp_eval_metric_set_invalid(m->primary_clip, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
    isp_eval_metric_set_invalid(m->guard_mean, r);
    isp_eval_metric_set_invalid(m->guard_sat, r);
    isp_eval_metric_set_invalid(m->guard_sat_floor, r);
}

static isp_eval_status crosstalk_finish_unverified(isp_eval_module_result *out, crosstalk_metric_ptrs *m,
                                                   const char *reason, isp_eval_error *err)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    crosstalk_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    crosstalk_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static bool crosstalk_build_layout(const isp_eval_manifest *manifest, crosstalk_roi_layout *layout, char *reason,
                                   size_t cap)
{
    size_t i;

    memset(layout, 0, sizeof(*layout));
    reason[0] = '\0';
    if (manifest->roi_count == 0u || manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        (void)snprintf(reason, cap, "roi_layout_invalid");
        return false;
    }
    for (i = 0u; i < manifest->roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        size_t w = (size_t)roi->width;
        size_t h = (size_t)roi->height;
        size_t area;
        size_t *count;
        size_t *list;
        size_t *total;

        if (w == 0u || h == 0u || w > ((size_t)-1) / h) {
            (void)snprintf(reason, cap, "roi_layout_invalid");
            return false;
        }
        area = w * h;
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            if (roi->width < CROSSTALK_MIN_PRIMARY_SIDE || roi->height < CROSSTALK_MIN_PRIMARY_SIDE) {
                (void)snprintf(reason, cap, "primary_too_small:roi=%s:min_4x4_luma", roi->name);
                reason[cap - 1u] = '\0';
                return false;
            }
            count = &layout->primary_count;
            list = layout->primary_roi;
            total = &layout->primary_pixels;
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            count = &layout->guard_count;
            list = layout->guard_roi;
            total = &layout->guard_pixels;
        } else {
            (void)snprintf(reason, cap, "roi_layout_invalid");
            return false;
        }
        if (*count >= ISP_EVAL_MAX_ROIS || *total > ((size_t)-1) - area) {
            (void)snprintf(reason, cap, "roi_layout_invalid");
            return false;
        }
        list[*count] = i;
        ++(*count);
        *total += area;
    }
    if (layout->primary_count == 0u || layout->primary_pixels == 0u) {
        (void)snprintf(reason, cap, "missing_primary_roi");
        return false;
    }
    return true;
}

static void crosstalk_primary_stats_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                        const crosstalk_roi_layout *layout, crosstalk_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        uint32_t w = roi->width;
        uint32_t h = roi->height;
        uint32_t dy;
        uint32_t dx;

        for (dy = 0u; dy < h; ++dy) {
            const uint8_t *row = frame->data[0] +
                                 (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
            for (dx = 0u; dx < w; ++dx) {
                uint8_t yv = row[dx];
                st->mean_sum += (double)yv;
                st->pixels += 1.0;
                if (crosstalk_is_clipped(yv, frame->range)) {
                    st->clipped += 1.0;
                }
                if (dx + 1u < w) {
                    double d = crosstalk_abs_diff_u8(yv, row[dx + 1u]);
                    st->texture_sq += d * d;
                    st->texture_edges += 1.0;
                }
            }
            if (dy + 1u < h) {
                const uint8_t *next = frame->data[0] +
                                      (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
                for (dx = 0u; dx < w; ++dx) {
                    double d = crosstalk_abs_diff_u8(row[dx], next[dx]);
                    st->texture_sq += d * d;
                    st->texture_edges += 1.0;
                }
            }
        }

        /*
         * 2x2 alternating decomposition: for block (a b / c d), the three
         * parity components are h=(a-b+c-d)/4, v=(a+b-c-d)/4 and
         * k=(a-b-c+d)/4; sqrt(h^2+v^2+k^2) is the RMS within-block
         * deviation, covering horizontal, vertical and checker alternation.
         */
        for (dy = 0u; dy + 1u < h; dy += 2u) {
            const uint8_t *top = frame->data[0] +
                                 (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
            const uint8_t *bot = frame->data[0] +
                                 (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
            for (dx = 0u; dx + 1u < w; dx += 2u) {
                double a = (double)top[dx];
                double b = (double)top[dx + 1u];
                double c = (double)bot[dx];
                double d = (double)bot[dx + 1u];
                double hc = (a - b + c - d) * 0.25;
                double vc = (a + b - c - d) * 0.25;
                double kc = (a - b - c + d) * 0.25;
                st->maze_energy += hc * hc + vc * vc + kc * kc;
                st->maze_blocks += 1.0;
            }
        }
    }
}

static void crosstalk_uv_medians(const isp_eval_frame_view *frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
                                 uint32_t ch, double *sigma_u, double *sigma_v)
{
    uint64_t hist_u[256];
    uint64_t hist_v[256];
    uint64_t total = 0u;
    uint32_t dy;
    uint32_t dx;
    double median_u = 0.0;
    double median_v = 0.0;

    memset(hist_u, 0, sizeof(hist_u));
    memset(hist_v, 0, sizeof(hist_v));
    for (dy = 0u; dy < ch; ++dy) {
        const uint8_t *row = frame->data[1] + (size_t)(cy0 + dy) * (size_t)frame->stride[1] + (size_t)cx0 * 2u;
        for (dx = 0u; dx < cw; ++dx) {
            uint8_t u = row[dx * 2u];
            uint8_t v = row[dx * 2u + 1u];
            if (dx + 1u < cw) {
                const uint8_t *right = row + (dx + 1u) * 2u;
                unsigned int du = u >= right[0] ? (unsigned int)(u - right[0]) : (unsigned int)(right[0] - u);
                unsigned int dv = v >= right[1] ? (unsigned int)(v - right[1]) : (unsigned int)(right[1] - v);
                ++hist_u[du];
                ++hist_v[dv];
                ++total;
            }
            if (dy + 1u < ch) {
                const uint8_t *next = frame->data[1] + (size_t)(cy0 + dy + 1u) * (size_t)frame->stride[1] +
                                      (size_t)cx0 * 2u;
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
        uint64_t r1 = (total + 1u) / 2u;
        uint64_t r2 = (total + 2u) / 2u;
        uint64_t cum_u = 0u;
        uint64_t cum_v = 0u;
        int fu1 = 0;
        int fu2 = 0;
        int fv1 = 0;
        int fv2 = 0;
        uint32_t u1 = 0u;
        uint32_t u2 = 0u;
        uint32_t v1 = 0u;
        uint32_t v2 = 0u;
        uint32_t idx;

        for (idx = 0u; idx < 256u; ++idx) {
            cum_u += hist_u[idx];
            cum_v += hist_v[idx];
            if (!fu1 && cum_u >= r1) {
                u1 = idx;
                fu1 = 1;
            }
            if (!fu2 && cum_u >= r2) {
                u2 = idx;
                fu2 = 1;
            }
            if (!fv1 && cum_v >= r1) {
                v1 = idx;
                fv1 = 1;
            }
            if (!fv2 && cum_v >= r2) {
                v2 = idx;
                fv2 = 1;
            }
        }
        median_u = ((double)u1 + (double)u2) * 0.5;
        median_v = ((double)v1 + (double)v2) * 0.5;
    }
    *sigma_u = median_u / CROSSTALK_DIFF_MEDIAN_TO_SIGMA;
    *sigma_v = median_v / CROSSTALK_DIFF_MEDIAN_TO_SIGMA;
}

static void crosstalk_guard_stats_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                      const crosstalk_roi_layout *layout, crosstalk_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        uint32_t w = roi->width;
        uint32_t h = roi->height;
        uint32_t dy;
        uint32_t dx;
        uint32_t cx0;
        uint32_t cy0;
        uint32_t cx1;
        uint32_t cy1;
        uint32_t cw;
        uint32_t ch;
        double sigma_u;
        double sigma_v;
        double var_u;
        double var_v;
        uint32_t nbx;
        uint32_t nby;
        uint32_t bx;
        uint32_t by;

        for (dy = 0u; dy < h; ++dy) {
            const uint8_t *row = frame->data[0] +
                                 (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
            for (dx = 0u; dx < w; ++dx) {
                st->guard_mean_sum += (double)row[dx];
                st->guard_pixels += 1.0;
                if (dx + 1u < w) {
                    double d = crosstalk_abs_diff_u8(row[dx], row[dx + 1u]);
                    st->guard_detail_sq += d * d;
                    st->guard_detail_edges += 1.0;
                }
            }
            if (dy + 1u < h) {
                const uint8_t *next = frame->data[0] +
                                      (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
                for (dx = 0u; dx < w; ++dx) {
                    double d = crosstalk_abs_diff_u8(row[dx], next[dx]);
                    st->guard_detail_sq += d * d;
                    st->guard_detail_edges += 1.0;
                }
            }
        }

        cx0 = roi->x / 2u;
        cy0 = roi->y / 2u;
        cx1 = (uint32_t)(((uint64_t)roi->x + (uint64_t)roi->width - 1u) / 2u);
        cy1 = (uint32_t)(((uint64_t)roi->y + (uint64_t)roi->height - 1u) / 2u);
        cw = cx1 - cx0 + 1u;
        ch = cy1 - cy0 + 1u;
        crosstalk_uv_medians(frame, cx0, cy0, cw, ch, &sigma_u, &sigma_v);
        var_u = sigma_u * sigma_u;
        var_v = sigma_v * sigma_v;
        nbx = (cw + CROSSTALK_SAT_BLOCK - 1u) / CROSSTALK_SAT_BLOCK;
        nby = (ch + CROSSTALK_SAT_BLOCK - 1u) / CROSSTALK_SAT_BLOCK;
        for (by = 0u; by < nby; ++by) {
            uint32_t y0 = (uint32_t)(((uint64_t)by * (uint64_t)ch) / (uint64_t)nby);
            uint32_t y1 = (uint32_t)(((uint64_t)(by + 1u) * (uint64_t)ch) / (uint64_t)nby);
            uint32_t bh = y1 - y0;
            for (bx = 0u; bx < nbx; ++bx) {
                uint32_t x0 = (uint32_t)(((uint64_t)bx * (uint64_t)cw) / (uint64_t)nbx);
                uint32_t x1 = (uint32_t)(((uint64_t)(bx + 1u) * (uint64_t)cw) / (uint64_t)nbx);
                uint32_t bw = x1 - x0;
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
                                         (size_t)(cy0 + y0 + dy) * (size_t)frame->stride[1] +
                                         (size_t)(cx0 + x0) * 2u;
                    for (dx = 0u; dx < bw; ++dx) {
                        sum_u += (double)row[dx * 2u];
                        sum_v += (double)row[dx * 2u + 1u];
                    }
                }
                mu = sum_u / n - 128.0;
                mv = sum_v / n - 128.0;
                r2 = mu * mu + mv * mv;
                noise_var_mean = (var_u + var_v) / n;
                floor_b = CROSSTALK_SAT_CONF_K * sqrt(noise_var_mean);
                if (r2 > floor_b * floor_b) {
                    double g2 = r2 - noise_var_mean;
                    if (g2 < 0.0) {
                        g2 = 0.0;
                    }
                    g = sqrt(g2);
                }
                st->guard_sat_weighted += g * n;
                st->guard_sat_floor_weighted += floor_b * n;
                st->guard_sat_samples += n;
            }
        }
    }
}

isp_eval_status isp_eval_eval_crosstalk(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err)
{
    crosstalk_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    crosstalk_roi_layout layout;
    crosstalk_arm_stats stats_a;
    crosstalk_arm_stats stats_b;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    double maze_a;
    double maze_b;
    double primary_tex_a;
    double primary_tex_b;
    double primary_mean_a;
    double primary_mean_b;
    double primary_clip_a;
    double primary_clip_b;
    double guard_detail_a = 0.0;
    double guard_detail_b = 0.0;
    double guard_mean_a = 0.0;
    double guard_mean_b = 0.0;
    double guard_sat_a = 0.0;
    double guard_sat_b = 0.0;
    double guard_floor_a = 0.0;
    double guard_floor_b = 0.0;
    double primary_shift;
    double guard_shift = 0.0;
    double detail_loss_rel = 0.0;
    double sat_loss_rel = 0.0;
    bool guard_present;
    bool guard_evidence_valid;
    bool guard_sat_evidence;
    bool mean_shift;
    bool detail_cost = false;
    bool color_cost = false;
    bool any_cost;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_CROSSTALK);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!crosstalk_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add crosstalk metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        crosstalk_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return crosstalk_finish_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        crosstalk_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (!crosstalk_build_layout(manifest, &layout, fail_reason, sizeof(fail_reason))) {
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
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
            crosstalk_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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

        crosstalk_primary_stats_arm(&frame.a, manifest, &layout, &stats_a);
        crosstalk_primary_stats_arm(&frame.b, manifest, &layout, &stats_b);
        crosstalk_guard_stats_arm(&frame.a, manifest, &layout, &stats_a);
        crosstalk_guard_stats_arm(&frame.b, manifest, &layout, &stats_b);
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
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }

    maze_a = stats_a.maze_blocks > 0.0 ? sqrt(stats_a.maze_energy / stats_a.maze_blocks) : 0.0;
    maze_b = stats_b.maze_blocks > 0.0 ? sqrt(stats_b.maze_energy / stats_b.maze_blocks) : 0.0;
    primary_tex_a = stats_a.texture_edges > 0.0 ? sqrt(stats_a.texture_sq / stats_a.texture_edges) : 0.0;
    primary_tex_b = stats_b.texture_edges > 0.0 ? sqrt(stats_b.texture_sq / stats_b.texture_edges) : 0.0;
    primary_mean_a = stats_a.pixels > 0.0 ? stats_a.mean_sum / stats_a.pixels : 0.0;
    primary_mean_b = stats_b.pixels > 0.0 ? stats_b.mean_sum / stats_b.pixels : 0.0;
    primary_clip_a = stats_a.pixels > 0.0 ? stats_a.clipped / stats_a.pixels : 0.0;
    primary_clip_b = stats_b.pixels > 0.0 ? stats_b.clipped / stats_b.pixels : 0.0;

    guard_present = layout.guard_count > 0u && layout.guard_pixels > 0u;
    if (guard_present) {
        guard_detail_a = stats_a.guard_detail_edges > 0.0
                             ? sqrt(stats_a.guard_detail_sq / stats_a.guard_detail_edges)
                             : 0.0;
        guard_detail_b = stats_b.guard_detail_edges > 0.0
                             ? sqrt(stats_b.guard_detail_sq / stats_b.guard_detail_edges)
                             : 0.0;
        guard_mean_a = stats_a.guard_pixels > 0.0 ? stats_a.guard_mean_sum / stats_a.guard_pixels : 0.0;
        guard_mean_b = stats_b.guard_pixels > 0.0 ? stats_b.guard_mean_sum / stats_b.guard_pixels : 0.0;
        guard_sat_a = stats_a.guard_sat_samples > 0.0
                          ? stats_a.guard_sat_weighted / stats_a.guard_sat_samples
                          : 0.0;
        guard_sat_b = stats_b.guard_sat_samples > 0.0
                          ? stats_b.guard_sat_weighted / stats_b.guard_sat_samples
                          : 0.0;
        guard_floor_a = stats_a.guard_sat_samples > 0.0
                            ? stats_a.guard_sat_floor_weighted / stats_a.guard_sat_samples
                            : 0.0;
        guard_floor_b = stats_b.guard_sat_samples > 0.0
                            ? stats_b.guard_sat_floor_weighted / stats_b.guard_sat_samples
                            : 0.0;
    }

    if (primary_clip_a > CROSSTALK_CLIP_FRACTION_MAX || primary_clip_b > CROSSTALK_CLIP_FRACTION_MAX) {
        double worst = primary_clip_a > primary_clip_b ? primary_clip_a : primary_clip_b;
        (void)snprintf(fail_reason, sizeof(fail_reason), "primary_clipped:clipped_fraction=%.3f>0.50", worst);
        return crosstalk_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (maze_a < CROSSTALK_MAZE_MIN_EVIDENCE) {
        return crosstalk_finish_unverified(out, &metrics, "scene_not_triggered:no_maze_pattern", err);
    }

    guard_evidence_valid = guard_present && stats_a.guard_detail_edges > 0.0 &&
                           guard_detail_a >= CROSSTALK_GUARD_DETAIL_MIN;
    guard_sat_evidence = guard_present && stats_a.guard_sat_samples > 0.0 &&
                         guard_sat_a >= CROSSTALK_SAT_MIN && guard_sat_a >= guard_floor_a;

    primary_shift = crosstalk_abs_double(primary_mean_b - primary_mean_a);
    if (guard_present) {
        guard_shift = crosstalk_abs_double(guard_mean_b - guard_mean_a);
    }
    mean_shift = primary_shift > CROSSTALK_MEAN_SHIFT_MAX || guard_shift > CROSSTALK_MEAN_SHIFT_MAX;

    if (guard_evidence_valid && guard_detail_a > 0.0) {
        double loss = guard_detail_a - guard_detail_b;
        if (loss > 0.0) {
            detail_loss_rel = loss / guard_detail_a;
            if (loss >= CROSSTALK_DETAIL_LOSS_ABS && detail_loss_rel >= CROSSTALK_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }
    if (guard_sat_evidence && guard_sat_a > 0.0) {
        double loss = guard_sat_a - guard_sat_b;
        if (loss > 0.0) {
            sat_loss_rel = loss / guard_sat_a;
            if (loss >= CROSSTALK_SAT_LOSS_ABS && sat_loss_rel >= CROSSTALK_SAT_LOSS_REL) {
                color_cost = true;
            }
        }
    }
    any_cost = mean_shift || detail_cost || color_cost;

    {
        double gain = maze_a - maze_b;
        double loss = maze_b - maze_a;
        if (gain >= CROSSTALK_TARGET_ABS_MIN && gain / maze_a >= CROSSTALK_TARGET_REL_MIN) {
            base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else if (loss >= CROSSTALK_TARGET_ABS_MIN && loss / maze_a >= CROSSTALK_TARGET_REL_MIN) {
            base_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    }

    isp_eval_metric_set_valid(metrics.maze, maze_a, maze_b);
    isp_eval_metric_set_valid(metrics.primary_tex, primary_tex_a, primary_tex_b);
    isp_eval_metric_set_valid(metrics.primary_mean, primary_mean_a, primary_mean_b);
    isp_eval_metric_set_valid(metrics.primary_clip, primary_clip_a, primary_clip_b);
    if (!guard_present) {
        isp_eval_metric_set_invalid(metrics.guard_detail, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_mean, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_sat, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_sat_floor, "missing_roi:guard");
    } else {
        isp_eval_metric_set_valid(metrics.guard_mean, guard_mean_a, guard_mean_b);
        if (!guard_evidence_valid) {
            isp_eval_metric_set_invalid(metrics.guard_detail, "no_texture_evidence");
        } else {
            isp_eval_metric_set_valid(metrics.guard_detail, guard_detail_a, guard_detail_b);
        }
        if (stats_a.guard_sat_samples > 0.0) {
            isp_eval_metric_set_valid(metrics.guard_sat, guard_sat_a, guard_sat_b);
            isp_eval_metric_set_valid(metrics.guard_sat_floor, guard_floor_a, guard_floor_b);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_sat, "no_guard_chroma_samples");
            isp_eval_metric_set_invalid(metrics.guard_sat_floor, "no_guard_chroma_samples");
        }
    }

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        crosstalk_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (mean_shift) {
            crosstalk_note_appendf(note, sizeof(note), &note_used,
                                   " luma_level_shift=primary:%.2f,guard:%.2f;", primary_shift, guard_shift);
        }
        if (detail_cost) {
            crosstalk_note_appendf(note, sizeof(note), &note_used,
                                   " guard_texture_loss=%.1f%%(A=%.2f B=%.2f);", detail_loss_rel * 100.0,
                                   guard_detail_a, guard_detail_b);
        }
        if (color_cost) {
            crosstalk_note_appendf(note, sizeof(note), &note_used,
                                   " guard_chroma_saturation_loss=%.1f%%(A=%.1f B=%.1f);", sat_loss_rel * 100.0,
                                   guard_sat_a, guard_sat_b);
        }
        if (!guard_present) {
            crosstalk_note_appendf(note, sizeof(note), &note_used, " missing_roi:guard;");
        } else if (!guard_evidence_valid) {
            crosstalk_note_appendf(note, sizeof(note), &note_used, " no_texture_evidence;");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "missing_roi:guard; texture detail side effect not assessed (not clean)");
    } else if (!guard_evidence_valid) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "no_texture_evidence: guard texture detail below empirical threshold; not assessed (not clean)");
    } else {
        crosstalk_note_appendf(note, sizeof(note), &note_used,
                               "texture_present: detail_loss=%.1f%%(<12%%); luma_level_shift=%.2f(<=2.0); ",
                               detail_loss_rel * 100.0, primary_shift > guard_shift ? primary_shift : guard_shift);
        if (guard_sat_evidence) {
            crosstalk_note_appendf(note, sizeof(note), &note_used,
                                   "chroma_saturation_loss=%.1f%%(<15%%)", sat_loss_rel * 100.0);
        } else {
            crosstalk_note_appendf(note, sizeof(note), &note_used, "chroma_saturation_unmeasured:no_color_evidence");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && mean_shift) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:luma_level_shift");
    }
    return isp_eval_module_result_finalize(out, err);
}
