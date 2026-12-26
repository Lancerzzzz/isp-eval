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
 * Optical false-color output-symptom analyzer (definitions, empirical
 * thresholds and limits are frozen in docs/false_color.md). Pure C11,
 * standard library only.
 *
 * Scope: single-frame, same-source NV12 8-bit A/B outputs. Only output
 * symptoms on the shared frame are measured; this module does NOT read
 * RAW/Bayer data and cannot prove a demosaic/Bayer root cause from 4:2:0
 * output.
 *
 * Convention: primary ROI named "neutral_edges" (black/white neutral grid
 * carrying false color); guard ROI named "color_detail" (real colored detail
 * that must retain saturation and chroma detail). For each native chroma
 * sample associated with a strong luma edge in A (local luma window around
 * the co-sited 2x2 cell plus one-chroma-sample support for 4:2:0), the target
 * measures chroma deviation from neutral in A and B on that fixed mask.
 * Side effects check primary luma-edge strength, primary/guard mean
 * luma, guard deterministic chroma saturation and guard chroma/luma detail so
 * whole-image desaturation, blurring or darkening cannot be reported as a
 * clean improvement.
 */
#define FALSE_COLOR_ID_TARGET "primary_false_color"
#define FALSE_COLOR_ID_EDGE "primary_luma_edge_strength"
#define FALSE_COLOR_ID_PRIMARY_MEAN "primary_mean_luma"
#define FALSE_COLOR_ID_EDGE_FRAC "primary_edge_sample_fraction"
#define FALSE_COLOR_ID_GUARD_DETAIL "guard_color_detail"
#define FALSE_COLOR_ID_GUARD_SAT "guard_chroma_saturation"
#define FALSE_COLOR_ID_GUARD_SAT_FLOOR "guard_chroma_saturation_floor"
#define FALSE_COLOR_ID_GUARD_LUMA "guard_luma_detail"
#define FALSE_COLOR_ID_GUARD_MEAN "guard_mean_luma"

/* Project-empirical thresholds (NOT standards); see docs/false_color.md. */
#define FALSE_COLOR_MIN_PRIMARY_SIDE 4u
#define FALSE_COLOR_EDGE_MIN 24.0
#define FALSE_COLOR_MIN_EDGE_SAMPLES 4u
#define FALSE_COLOR_MIN_EVIDENCE 1.0
#define FALSE_COLOR_EDGE_LOCAL_RATIO 1.5
#define FALSE_COLOR_ALT_CORR_MAX (-0.5)
#define FALSE_COLOR_PHASE_IMBALANCE_MIN 0.5
#define FALSE_COLOR_TARGET_ABS_MIN 0.25
#define FALSE_COLOR_TARGET_REL_MIN 0.10
#define FALSE_COLOR_MEAN_SHIFT_MAX 2.0
#define FALSE_COLOR_EDGE_LOSS_ABS 1.0
#define FALSE_COLOR_EDGE_LOSS_REL 0.10
#define FALSE_COLOR_DETAIL_MIN 1.0
#define FALSE_COLOR_DETAIL_LOSS_ABS 0.5
#define FALSE_COLOR_DETAIL_LOSS_REL 0.12
#define FALSE_COLOR_LUMA_DETAIL_MIN 2.0
#define FALSE_COLOR_SAT_MIN 4.0
#define FALSE_COLOR_SAT_LOSS_ABS 1.0
#define FALSE_COLOR_SAT_LOSS_REL 0.15
#define FALSE_COLOR_SAT_BLOCK 4u
#define FALSE_COLOR_SAT_CONF_K 3.0
#define FALSE_COLOR_DIFF_MEDIAN_TO_SIGMA 0.95

typedef struct false_color_metric_ptrs {
    isp_eval_metric_result *target;
    isp_eval_metric_result *edge;
    isp_eval_metric_result *primary_mean;
    isp_eval_metric_result *edge_frac;
    isp_eval_metric_result *guard_detail;
    isp_eval_metric_result *guard_sat;
    isp_eval_metric_result *guard_sat_floor;
    isp_eval_metric_result *guard_luma;
    isp_eval_metric_result *guard_mean;
} false_color_metric_ptrs;

typedef struct false_color_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} false_color_roi_layout;

typedef struct false_color_primary_stats {
    double mean_sum;
    double pixels;
    double total_cells;
    double edge_cells;
    double luma_grad_sq;
    double luma_grad_edges;
    double fc_sq;
} false_color_primary_stats;

typedef struct false_color_primary_evidence {
    double total_cells;
    double total_chroma_sq;
    double nonmask_cells;
    double nonmask_chroma_sq;
    double parity_sq[2];
    double parity_cells[2];
    double pair_dot;
    double pair_count;
} false_color_primary_evidence;

typedef struct false_color_guard_stats {
    double mean_sum;
    double pixels;
    double luma_sq;
    double luma_edges;
    double chroma_sq;
    double chroma_edges;
    double sat_weighted;
    double sat_floor_weighted;
    double sat_samples;
} false_color_guard_stats;

static double false_color_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static double false_color_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static double false_color_sq_diff_u8(uint8_t a, uint8_t b)
{
    double d = false_color_abs_diff_u8(a, b);
    return d * d;
}

static void false_color_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static void false_color_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool false_color_add_metrics(isp_eval_module_result *out, false_color_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->target = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_TARGET, "Primary neutral-edge false-color chroma magnitude (RMS, native UV on luma edges)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "C code");
    m->edge = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_EDGE, "Primary luma edge strength (RMS neighbour gradient over primary ROI)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->primary_mean = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_PRIMARY_MEAN, "Primary mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    m->edge_frac = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_EDGE_FRAC, "Primary luma-edge sample fraction (A edge mask)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "fraction");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_GUARD_DETAIL, "Guard real color-detail chroma gradient (RMS neighbour difference)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->guard_sat = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_GUARD_SAT, "Guard deterministic chroma saturation (block mean vector modulus)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "C code");
    m->guard_sat_floor = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_GUARD_SAT_FLOOR, "Guard chroma saturation confidence noise floor",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "C code");
    m->guard_luma = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_GUARD_LUMA, "Guard luma detail (RMS neighbour gradient)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    m->guard_mean = isp_eval_module_result_add_metric(
        out, FALSE_COLOR_ID_GUARD_MEAN, "Guard mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    return m->target != NULL && m->edge != NULL && m->primary_mean != NULL && m->edge_frac != NULL &&
           m->guard_detail != NULL && m->guard_sat != NULL && m->guard_sat_floor != NULL &&
           m->guard_luma != NULL && m->guard_mean != NULL;
}

static void false_color_invalidate_all(false_color_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->target, r);
    isp_eval_metric_set_invalid(m->edge, r);
    isp_eval_metric_set_invalid(m->primary_mean, r);
    isp_eval_metric_set_invalid(m->edge_frac, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
    isp_eval_metric_set_invalid(m->guard_sat, r);
    isp_eval_metric_set_invalid(m->guard_sat_floor, r);
    isp_eval_metric_set_invalid(m->guard_luma, r);
    isp_eval_metric_set_invalid(m->guard_mean, r);
}

static isp_eval_status false_color_finish_unverified(isp_eval_module_result *out, false_color_metric_ptrs *m,
                                                     const char *reason, isp_eval_error *err)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    false_color_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    false_color_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static bool false_color_build_layout(const isp_eval_manifest *manifest, false_color_roi_layout *layout, char *reason,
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
            if (roi->width < FALSE_COLOR_MIN_PRIMARY_SIDE || roi->height < FALSE_COLOR_MIN_PRIMARY_SIDE) {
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

/*
 * Local luma edge strength around one native chroma cell. The chroma sample
 * (cx,cy) is co-sited with the luma 2x2 cell [2cx,2cx+1] x [2cy,2cy+1]; a
 * luma edge can lie inside that cell OR across its boundary with an adjacent
 * luma cell, so inspect every horizontal/vertical adjacent luma pair in the
 * cell plus a 1-pixel border clipped to the ROI. Returning the maximum
 * adjacent gradient makes the detector independent of edge phase (aligned
 * with the chroma grid or shifted by 1 pixel) and of edge orientation.
 */
static double false_color_cell_edge_strength(const isp_eval_frame_view *frame, const isp_eval_roi *roi,
                                             uint32_t cx, uint32_t cy)
{
    uint32_t lx = cx * 2u;
    uint32_t ly = cy * 2u;
    uint32_t rx1 = roi->x + roi->width - 1u;
    uint32_t ry1 = roi->y + roi->height - 1u;
    uint32_t x0 = lx > roi->x ? lx - 1u : roi->x;
    uint32_t y0 = ly > roi->y ? ly - 1u : roi->y;
    uint32_t x1 = lx + 2u < roi->x + roi->width ? lx + 2u : rx1;
    uint32_t y1 = ly + 2u < roi->y + roi->height ? ly + 2u : ry1;
    double max_diff = 0.0;
    uint32_t y;
    uint32_t x;

    for (y = y0; y <= y1; ++y) {
        const uint8_t *row = frame->data[0] + (size_t)y * (size_t)frame->stride[0];
        const uint8_t *next = row + (size_t)frame->stride[0];
        for (x = x0; x <= x1; ++x) {
            if (x + 1u <= x1) {
                double d = false_color_abs_diff_u8(row[x], row[x + 1u]);
                if (d > max_diff) {
                    max_diff = d;
                }
            }
            if (y + 1u <= y1) {
                double d = false_color_abs_diff_u8(row[x], next[x]);
                if (d > max_diff) {
                    max_diff = d;
                }
            }
        }
    }
    return max_diff;
}

static bool false_color_cell_raw_edge(const isp_eval_frame_view *frame_a, const isp_eval_roi *roi, uint32_t cx,
                                      uint32_t cy)
{
    return false_color_cell_edge_strength(frame_a, roi, cx, cy) >= FALSE_COLOR_EDGE_MIN;
}

/*
 * Edge-associated native chroma sample mask (fixed from A only): a chroma
 * sample is selected when its own cell or any 8-neighbour chroma cell has a
 * luma edge. The one-chroma-sample dilation reflects 4:2:0 chroma
 * subsampling: a chroma sample covers a 2x2 luma footprint and edge-related
 * chroma artifacts/fringes can bleed to the immediately adjacent native
 * chroma sample. Far-flat chroma samples stay excluded.
 */
static bool false_color_cell_edge_associated(const isp_eval_frame_view *frame_a, const isp_eval_roi *roi,
                                             uint32_t cx_min, uint32_t cx_max, uint32_t cy_min, uint32_t cy_max,
                                             uint32_t cx, uint32_t cy)
{
    uint32_t ncx0 = cx > cx_min ? cx - 1u : cx_min;
    uint32_t ncx1 = cx < cx_max ? cx + 1u : cx_max;
    uint32_t ncy0 = cy > cy_min ? cy - 1u : cy_min;
    uint32_t ncy1 = cy < cy_max ? cy + 1u : cy_max;
    uint32_t ncy;
    uint32_t ncx;

    for (ncy = ncy0; ncy <= ncy1; ++ncy) {
        for (ncx = ncx0; ncx <= ncx1; ++ncx) {
            if (false_color_cell_raw_edge(frame_a, roi, ncx, ncy)) {
                return true;
            }
        }
    }
    return false;
}

static void false_color_primary_stats_pair(const isp_eval_pair_frame *pair, const isp_eval_manifest *manifest,
                                           const false_color_roi_layout *layout, false_color_primary_stats *sa,
                                           false_color_primary_stats *sb)
{
    const isp_eval_frame_view *fa = &pair->a;
    const isp_eval_frame_view *fb = &pair->b;
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        uint32_t w = roi->width;
        uint32_t h = roi->height;
        uint32_t cx_min;
        uint32_t cx_max;
        uint32_t cy_min;
        uint32_t cy_max;
        uint32_t cy;
        uint32_t cx;
        uint32_t dy;
        uint32_t dx;

        for (dy = 0u; dy < h; ++dy) {
            const uint8_t *row_a = fa->data[0] + (size_t)(roi->y + dy) * (size_t)fa->stride[0] + (size_t)roi->x;
            const uint8_t *row_b = fb->data[0] + (size_t)(roi->y + dy) * (size_t)fb->stride[0] + (size_t)roi->x;
            for (dx = 0u; dx < w; ++dx) {
                sa->mean_sum += (double)row_a[dx];
                sa->pixels += 1.0;
                sb->mean_sum += (double)row_b[dx];
                sb->pixels += 1.0;
                if (dx + 1u < w) {
                    sa->luma_grad_sq += false_color_sq_diff_u8(row_a[dx], row_a[dx + 1u]);
                    sa->luma_grad_edges += 1.0;
                    sb->luma_grad_sq += false_color_sq_diff_u8(row_b[dx], row_b[dx + 1u]);
                    sb->luma_grad_edges += 1.0;
                }
            }
            if (dy + 1u < h) {
                const uint8_t *next_a = fa->data[0] + (size_t)(roi->y + dy + 1u) * (size_t)fa->stride[0] +
                                        (size_t)roi->x;
                const uint8_t *next_b = fb->data[0] + (size_t)(roi->y + dy + 1u) * (size_t)fb->stride[0] +
                                        (size_t)roi->x;
                for (dx = 0u; dx < w; ++dx) {
                    sa->luma_grad_sq += false_color_sq_diff_u8(row_a[dx], next_a[dx]);
                    sa->luma_grad_edges += 1.0;
                    sb->luma_grad_sq += false_color_sq_diff_u8(row_b[dx], next_b[dx]);
                    sb->luma_grad_edges += 1.0;
                }
            }
        }

        cx_min = (uint32_t)(((uint64_t)roi->x + 1u) / 2u);
        cx_max = (uint32_t)(((uint64_t)roi->x + (uint64_t)roi->width - 2u) / 2u);
        cy_min = (uint32_t)(((uint64_t)roi->y + 1u) / 2u);
        cy_max = (uint32_t)(((uint64_t)roi->y + (uint64_t)roi->height - 2u) / 2u);
        if (cx_min > cx_max || cy_min > cy_max) {
            continue;
        }
        for (cy = cy_min; cy <= cy_max; ++cy) {
            for (cx = cx_min; cx <= cx_max; ++cx) {
                sa->total_cells += 1.0;
                sb->total_cells += 1.0;
                if (!false_color_cell_edge_associated(fa, roi, cx_min, cx_max, cy_min, cy_max, cx, cy)) {
                    continue;
                }

                sa->edge_cells += 1.0;
                sb->edge_cells += 1.0;
                {
                    const uint8_t *uv_a = fa->data[1] + (size_t)cy * (size_t)fa->stride[1] + (size_t)cx * 2u;
                    const uint8_t *uv_b = fb->data[1] + (size_t)cy * (size_t)fb->stride[1] + (size_t)cx * 2u;
                    double du_a = (double)uv_a[0] - 128.0;
                    double dv_a = (double)uv_a[1] - 128.0;
                    double du_b = (double)uv_b[0] - 128.0;
                    double dv_b = (double)uv_b[1] - 128.0;
                    sa->fc_sq += du_a * du_a + dv_a * dv_a;
                    sb->fc_sq += du_b * du_b + dv_b * dv_b;
                }
            }
        }
    }
}

/*
 * A-side primary chroma structure evidence. The metric value definition
 * (edge-mask RMS) is unchanged; this helper only collects evidence about
 * whether A's primary chroma looks like edge-local / alternating / single-
 * phase false color rather than a coherent real low-saturation cast or
 * unlocalized chroma noise. It reads only complete 2x2 cells inside primary
 * ROIs and uses the same A-fixed edge-association mask as the metric.
 */
static void false_color_primary_evidence_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                             const false_color_roi_layout *layout,
                                             false_color_primary_evidence *ev)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        uint32_t cx_min = (uint32_t)(((uint64_t)roi->x + 1u) / 2u);
        uint32_t cx_max = (uint32_t)(((uint64_t)roi->x + (uint64_t)roi->width - 2u) / 2u);
        uint32_t cy_min = (uint32_t)(((uint64_t)roi->y + 1u) / 2u);
        uint32_t cy_max = (uint32_t)(((uint64_t)roi->y + (uint64_t)roi->height - 2u) / 2u);
        uint32_t cx;
        uint32_t cy;

        if (cx_min > cx_max || cy_min > cy_max) {
            continue;
        }
        for (cy = cy_min; cy <= cy_max; ++cy) {
            for (cx = cx_min; cx <= cx_max; ++cx) {
                const uint8_t *uv = frame->data[1] + (size_t)cy * (size_t)frame->stride[1] + (size_t)cx * 2u;
                double du = (double)uv[0] - 128.0;
                double dv = (double)uv[1] - 128.0;
                double sq = du * du + dv * dv;
                uint32_t parity = (cx + cy) & 1u;

                ev->total_cells += 1.0;
                ev->total_chroma_sq += sq;
                ev->parity_sq[parity] += sq;
                ev->parity_cells[parity] += 1.0;
                if (!false_color_cell_edge_associated(frame, roi, cx_min, cx_max, cy_min, cy_max, cx, cy)) {
                    ev->nonmask_cells += 1.0;
                    ev->nonmask_chroma_sq += sq;
                }
            }
        }
        for (cy = cy_min; cy <= cy_max; ++cy) {
            for (cx = cx_min; cx <= cx_max; ++cx) {
                const uint8_t *uv = frame->data[1] + (size_t)cy * (size_t)frame->stride[1] + (size_t)cx * 2u;
                double du = (double)uv[0] - 128.0;
                double dv = (double)uv[1] - 128.0;
                if (cx < cx_max) {
                    const uint8_t *uvr = uv + 2u;
                    ev->pair_dot += du * ((double)uvr[0] - 128.0) + dv * ((double)uvr[1] - 128.0);
                    ev->pair_count += 1.0;
                }
                if (cy < cy_max) {
                    const uint8_t *uvd = uv + (size_t)frame->stride[1];
                    ev->pair_dot += du * ((double)uvd[0] - 128.0) + dv * ((double)uvd[1] - 128.0);
                    ev->pair_count += 1.0;
                }
            }
        }
    }
}

static void false_color_uv_medians(const isp_eval_frame_view *frame, uint32_t cx0, uint32_t cy0, uint32_t cw,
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
    *sigma_u = median_u / FALSE_COLOR_DIFF_MEDIAN_TO_SIGMA;
    *sigma_v = median_v / FALSE_COLOR_DIFF_MEDIAN_TO_SIGMA;
}

static void false_color_guard_stats_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                        const false_color_roi_layout *layout, false_color_guard_stats *st)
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
                st->mean_sum += (double)row[dx];
                st->pixels += 1.0;
                if (dx + 1u < w) {
                    st->luma_sq += false_color_sq_diff_u8(row[dx], row[dx + 1u]);
                    st->luma_edges += 1.0;
                }
            }
            if (dy + 1u < h) {
                const uint8_t *next = frame->data[0] +
                                      (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
                for (dx = 0u; dx < w; ++dx) {
                    st->luma_sq += false_color_sq_diff_u8(row[dx], next[dx]);
                    st->luma_edges += 1.0;
                }
            }
        }

        cx0 = roi->x / 2u;
        cy0 = roi->y / 2u;
        cx1 = (uint32_t)(((uint64_t)roi->x + (uint64_t)roi->width - 1u) / 2u);
        cy1 = (uint32_t)(((uint64_t)roi->y + (uint64_t)roi->height - 1u) / 2u);
        cw = cx1 - cx0 + 1u;
        ch = cy1 - cy0 + 1u;

        for (dy = 0u; dy < ch; ++dy) {
            const uint8_t *row = frame->data[1] + (size_t)(cy0 + dy) * (size_t)frame->stride[1] +
                                 (size_t)cx0 * 2u;
            for (dx = 0u; dx < cw; ++dx) {
                double u0 = (double)row[dx * 2u];
                double v0 = (double)row[dx * 2u + 1u];
                if (dx + 1u < cw) {
                    double u1 = (double)row[(dx + 1u) * 2u];
                    double v1 = (double)row[(dx + 1u) * 2u + 1u];
                    double du = u1 - u0;
                    double dv = v1 - v0;
                    st->chroma_sq += du * du + dv * dv;
                    st->chroma_edges += 1.0;
                }
                if (dy + 1u < ch) {
                    const uint8_t *next = frame->data[1] + (size_t)(cy0 + dy + 1u) * (size_t)frame->stride[1] +
                                          (size_t)cx0 * 2u;
                    double u1 = (double)next[dx * 2u];
                    double v1 = (double)next[dx * 2u + 1u];
                    double du = u1 - u0;
                    double dv = v1 - v0;
                    st->chroma_sq += du * du + dv * dv;
                    st->chroma_edges += 1.0;
                }
            }
        }

        false_color_uv_medians(frame, cx0, cy0, cw, ch, &sigma_u, &sigma_v);
        var_u = sigma_u * sigma_u;
        var_v = sigma_v * sigma_v;
        nbx = (cw + FALSE_COLOR_SAT_BLOCK - 1u) / FALSE_COLOR_SAT_BLOCK;
        nby = (ch + FALSE_COLOR_SAT_BLOCK - 1u) / FALSE_COLOR_SAT_BLOCK;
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
                floor_b = FALSE_COLOR_SAT_CONF_K * sqrt(noise_var_mean);
                if (r2 > floor_b * floor_b) {
                    double g2 = r2 - noise_var_mean;
                    if (g2 < 0.0) {
                        g2 = 0.0;
                    }
                    g = sqrt(g2);
                }
                st->sat_weighted += g * n;
                st->sat_floor_weighted += floor_b * n;
                st->sat_samples += n;
            }
        }
    }
}

isp_eval_status isp_eval_eval_false_color(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                          isp_eval_error *err)
{
    false_color_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    false_color_roi_layout layout;
    false_color_primary_stats primary_a;
    false_color_primary_stats primary_b;
    false_color_primary_evidence primary_evidence;
    false_color_guard_stats guard_a;
    false_color_guard_stats guard_b;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    double false_color_a;
    double false_color_b;
    double edge_strength_a;
    double edge_strength_b;
    double primary_mean_a;
    double primary_mean_b;
    double edge_fraction_a;
    double guard_detail_a = 0.0;
    double guard_detail_b = 0.0;
    double guard_luma_a = 0.0;
    double guard_luma_b = 0.0;
    double guard_mean_a = 0.0;
    double guard_mean_b = 0.0;
    double guard_sat_a = 0.0;
    double guard_sat_b = 0.0;
    double guard_floor_a = 0.0;
    double guard_floor_b = 0.0;
    double primary_shift;
    double guard_shift = 0.0;
    double edge_loss_rel = 0.0;
    double detail_loss_rel = 0.0;
    double luma_detail_loss_rel = 0.0;
    double sat_loss_rel = 0.0;
    bool guard_present;
    bool guard_sat_evidence;
    bool guard_detail_evidence;
    bool guard_evidence_valid;
    bool mean_shift;
    bool primary_chroma_ambiguous = false;
    bool edge_cost = false;
    bool detail_cost = false;
    bool luma_detail_cost = false;
    bool sat_cost = false;
    bool any_cost;
    isp_eval_outcome base_outcome;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_FALSE_COLOR);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!false_color_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add false_color metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        false_color_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return false_color_finish_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        false_color_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (!false_color_build_layout(manifest, &layout, fail_reason, sizeof(fail_reason))) {
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }

    memset(&primary_a, 0, sizeof(primary_a));
    memset(&primary_b, 0, sizeof(primary_b));
    memset(&primary_evidence, 0, sizeof(primary_evidence));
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
            false_color_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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

        false_color_primary_stats_pair(&frame, manifest, &layout, &primary_a, &primary_b);
        false_color_primary_evidence_arm(&frame.a, manifest, &layout, &primary_evidence);
        false_color_guard_stats_arm(&frame.a, manifest, &layout, &guard_a);
        false_color_guard_stats_arm(&frame.b, manifest, &layout, &guard_b);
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
        return false_color_finish_unverified(out, &metrics, fail_reason, err);
    }

    if (primary_a.total_cells <= 0.0 || primary_a.edge_cells < (double)FALSE_COLOR_MIN_EDGE_SAMPLES) {
        return false_color_finish_unverified(out, &metrics, "scene_not_triggered:insufficient_neutral_edges", err);
    }
    false_color_a = sqrt(primary_a.fc_sq / primary_a.edge_cells);
    false_color_b = sqrt(primary_b.fc_sq / primary_b.edge_cells);
    edge_strength_a = primary_a.luma_grad_edges > 0.0
                          ? sqrt(primary_a.luma_grad_sq / primary_a.luma_grad_edges)
                          : 0.0;
    edge_strength_b = primary_b.luma_grad_edges > 0.0
                          ? sqrt(primary_b.luma_grad_sq / primary_b.luma_grad_edges)
                          : 0.0;
    primary_mean_a = primary_a.pixels > 0.0 ? primary_a.mean_sum / primary_a.pixels : 0.0;
    primary_mean_b = primary_b.pixels > 0.0 ? primary_b.mean_sum / primary_b.pixels : 0.0;
    edge_fraction_a = primary_a.total_cells > 0.0 ? primary_a.edge_cells / primary_a.total_cells : 0.0;

    if (false_color_a < FALSE_COLOR_MIN_EVIDENCE) {
        return false_color_finish_unverified(out, &metrics, "scene_not_triggered:no_false_color_evidence", err);
    }
    {
        bool edge_local = false;
        bool alternating = false;
        bool single_phase = false;

        if (primary_evidence.nonmask_cells > 0.0) {
            double nonmask_rms = sqrt(primary_evidence.nonmask_chroma_sq / primary_evidence.nonmask_cells);
            edge_local = false_color_a >= FALSE_COLOR_EDGE_LOCAL_RATIO * nonmask_rms;
        }
        if (primary_evidence.pair_count > 0.0 && primary_evidence.total_cells > 0.0 &&
            primary_evidence.total_chroma_sq > 0.0) {
            double mean_cell_sq = primary_evidence.total_chroma_sq / primary_evidence.total_cells;
            double mean_dot = primary_evidence.pair_dot / primary_evidence.pair_count;
            double rho = mean_dot / mean_cell_sq;
            alternating = rho <= FALSE_COLOR_ALT_CORR_MAX;
        }
        if (primary_evidence.parity_cells[0] > 0.0 && primary_evidence.parity_cells[1] > 0.0) {
            double rms0 = sqrt(primary_evidence.parity_sq[0] / primary_evidence.parity_cells[0]);
            double rms1 = sqrt(primary_evidence.parity_sq[1] / primary_evidence.parity_cells[1]);
            double max_rms = rms0 > rms1 ? rms0 : rms1;
            double min_rms = rms0 < rms1 ? rms0 : rms1;
            if (max_rms > 0.0) {
                single_phase = (max_rms - min_rms) / max_rms >= FALSE_COLOR_PHASE_IMBALANCE_MIN;
            }
        }
        primary_chroma_ambiguous = !edge_local && !alternating && !single_phase;
    }

    guard_present = layout.guard_count > 0u && layout.guard_pixels > 0u;
    if (guard_present) {
        guard_detail_a = guard_a.chroma_edges > 0.0 ? sqrt(guard_a.chroma_sq / guard_a.chroma_edges) : 0.0;
        guard_detail_b = guard_b.chroma_edges > 0.0 ? sqrt(guard_b.chroma_sq / guard_b.chroma_edges) : 0.0;
        guard_luma_a = guard_a.luma_edges > 0.0 ? sqrt(guard_a.luma_sq / guard_a.luma_edges) : 0.0;
        guard_luma_b = guard_b.luma_edges > 0.0 ? sqrt(guard_b.luma_sq / guard_b.luma_edges) : 0.0;
        guard_mean_a = guard_a.pixels > 0.0 ? guard_a.mean_sum / guard_a.pixels : 0.0;
        guard_mean_b = guard_b.pixels > 0.0 ? guard_b.mean_sum / guard_b.pixels : 0.0;
        guard_sat_a = guard_a.sat_samples > 0.0 ? guard_a.sat_weighted / guard_a.sat_samples : 0.0;
        guard_sat_b = guard_b.sat_samples > 0.0 ? guard_b.sat_weighted / guard_b.sat_samples : 0.0;
        guard_floor_a = guard_a.sat_samples > 0.0 ? guard_a.sat_floor_weighted / guard_a.sat_samples : 0.0;
        guard_floor_b = guard_b.sat_samples > 0.0 ? guard_b.sat_floor_weighted / guard_b.sat_samples : 0.0;
    }

    guard_sat_evidence = guard_present && guard_a.sat_samples > 0.0 && guard_sat_a >= FALSE_COLOR_SAT_MIN &&
                         guard_sat_a >= guard_floor_a;
    guard_detail_evidence = guard_present && guard_a.chroma_edges > 0.0 &&
                            guard_detail_a >= FALSE_COLOR_DETAIL_MIN;
    guard_evidence_valid = guard_sat_evidence && guard_detail_evidence;

    primary_shift = false_color_abs_double(primary_mean_b - primary_mean_a);
    if (guard_present) {
        guard_shift = false_color_abs_double(guard_mean_b - guard_mean_a);
    }
    mean_shift = primary_shift > FALSE_COLOR_MEAN_SHIFT_MAX || guard_shift > FALSE_COLOR_MEAN_SHIFT_MAX;

    {
        double loss = edge_strength_a - edge_strength_b;
        if (loss > 0.0) {
            edge_loss_rel = loss / edge_strength_a;
            if (loss >= FALSE_COLOR_EDGE_LOSS_ABS && edge_loss_rel >= FALSE_COLOR_EDGE_LOSS_REL) {
                edge_cost = true;
            }
        }
    }
    if (guard_evidence_valid && guard_detail_a > 0.0) {
        double loss = guard_detail_a - guard_detail_b;
        if (loss > 0.0) {
            detail_loss_rel = loss / guard_detail_a;
            if (loss >= FALSE_COLOR_DETAIL_LOSS_ABS && detail_loss_rel >= FALSE_COLOR_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }
    if (guard_present && guard_a.luma_edges > 0.0 && guard_luma_a >= FALSE_COLOR_LUMA_DETAIL_MIN) {
        double loss = guard_luma_a - guard_luma_b;
        if (loss > 0.0) {
            luma_detail_loss_rel = loss / guard_luma_a;
            if (loss >= FALSE_COLOR_DETAIL_LOSS_ABS && luma_detail_loss_rel >= FALSE_COLOR_DETAIL_LOSS_REL) {
                luma_detail_cost = true;
            }
        }
    }
    if (guard_sat_evidence && guard_sat_a > 0.0) {
        double loss = guard_sat_a - guard_sat_b;
        if (loss > 0.0) {
            sat_loss_rel = loss / guard_sat_a;
            if (loss >= FALSE_COLOR_SAT_LOSS_ABS && sat_loss_rel >= FALSE_COLOR_SAT_LOSS_REL) {
                sat_cost = true;
            }
        }
    }
    any_cost = mean_shift || edge_cost || detail_cost || luma_detail_cost || sat_cost;

    {
        double gain = false_color_a - false_color_b;
        double loss = false_color_b - false_color_a;
        if (gain >= FALSE_COLOR_TARGET_ABS_MIN && gain / false_color_a >= FALSE_COLOR_TARGET_REL_MIN) {
            base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else if (loss >= FALSE_COLOR_TARGET_ABS_MIN && loss / false_color_a >= FALSE_COLOR_TARGET_REL_MIN) {
            base_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    }

    isp_eval_metric_set_valid(metrics.target, false_color_a, false_color_b);
    isp_eval_metric_set_valid(metrics.edge, edge_strength_a, edge_strength_b);
    isp_eval_metric_set_valid(metrics.primary_mean, primary_mean_a, primary_mean_b);
    isp_eval_metric_set_valid(metrics.edge_frac, edge_fraction_a, edge_fraction_a);
    if (!guard_present) {
        isp_eval_metric_set_invalid(metrics.guard_detail, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_sat, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_sat_floor, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_luma, "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.guard_mean, "missing_roi:guard");
    } else {
        isp_eval_metric_set_valid(metrics.guard_mean, guard_mean_a, guard_mean_b);
        if (guard_a.luma_edges > 0.0) {
            isp_eval_metric_set_valid(metrics.guard_luma, guard_luma_a, guard_luma_b);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_luma, "no_luma_detail_samples");
        }
        if (guard_a.sat_samples > 0.0) {
            isp_eval_metric_set_valid(metrics.guard_sat, guard_sat_a, guard_sat_b);
            isp_eval_metric_set_valid(metrics.guard_sat_floor, guard_floor_a, guard_floor_b);
        } else {
            isp_eval_metric_set_invalid(metrics.guard_sat, "no_guard_chroma_samples");
            isp_eval_metric_set_invalid(metrics.guard_sat_floor, "no_guard_chroma_samples");
        }
        if (!guard_evidence_valid) {
            isp_eval_metric_set_invalid(metrics.guard_detail, "no_color_detail_evidence");
        } else {
            isp_eval_metric_set_valid(metrics.guard_detail, guard_detail_a, guard_detail_b);
        }
    }

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        false_color_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (mean_shift) {
            false_color_note_appendf(note, sizeof(note), &note_used,
                                     " luma_level_shift=primary:%.2f,guard:%.2f;", primary_shift, guard_shift);
        }
        if (edge_cost) {
            false_color_note_appendf(note, sizeof(note), &note_used,
                                     " primary_luma_edge_loss=%.1f%%(A=%.2f B=%.2f);", edge_loss_rel * 100.0,
                                     edge_strength_a, edge_strength_b);
        }
        if (detail_cost) {
            false_color_note_appendf(note, sizeof(note), &note_used,
                                     " guard_color_detail_loss=%.1f%%(A=%.2f B=%.2f);", detail_loss_rel * 100.0,
                                     guard_detail_a, guard_detail_b);
        }
        if (luma_detail_cost) {
            false_color_note_appendf(note, sizeof(note), &note_used,
                                     " guard_luma_detail_loss=%.1f%%(A=%.2f B=%.2f);", luma_detail_loss_rel * 100.0,
                                     guard_luma_a, guard_luma_b);
        }
        if (sat_cost) {
            false_color_note_appendf(note, sizeof(note), &note_used,
                                     " guard_chroma_saturation_loss=%.1f%%(A=%.1f B=%.1f);", sat_loss_rel * 100.0,
                                     guard_sat_a, guard_sat_b);
        }
        if (!guard_present) {
            false_color_note_appendf(note, sizeof(note), &note_used, " missing_roi:guard;");
        } else if (!guard_evidence_valid) {
            false_color_note_appendf(note, sizeof(note), &note_used, " no_color_detail_evidence;");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "missing_roi:guard; color detail retention side effect not assessed (not clean)");
    } else if (!guard_evidence_valid) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "no_color_detail_evidence: guard lacks deterministic color detail; not assessed (not clean)");
    } else {
        false_color_note_appendf(note, sizeof(note), &note_used,
                                 "color_detail_present: edge_loss=%.1f%%(<10%%); color_detail_loss=%.1f%%(<12%%); "
                                 "saturation_loss=%.1f%%(<15%%); luma_shift=%.2f(<=2.0)",
                                 edge_loss_rel * 100.0, detail_loss_rel * 100.0, sat_loss_rel * 100.0,
                                 primary_shift > guard_shift ? primary_shift : guard_shift);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    /*
     * Source-attribution ambiguity must not discard the measurements and
     * independently measured guard side effects already collected above.
     * It only suppresses a conclusion that would otherwise claim an
     * improvement: leave every metric value/validity and the measured
     * clean/cost/unmeasured side-effect status and note intact, and mark
     * the result unverified. A=A / no-change and measured worsening keep
     * their original diagnostics.
     */
    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && mean_shift) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:luma_level_shift");
    } else if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && primary_chroma_ambiguous) {
        out->target_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
        isp_eval_module_result_set_unverified(out, "scene_not_triggered:ambiguous_primary_chroma");
    }
    return isp_eval_module_result_finalize(out, err);
}
