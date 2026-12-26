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
 * Sharpness analyzer (definitions, units and empirical thresholds are frozen
 * in docs/sharpness.md). Pure C11, standard library only.
 *
 * Analysis domain: single-frame NV12 8-bit Y luma raw codes (0..255, no
 * range expansion). Frames are streamed through isp_eval_pair_reader;
 * warmup pairs are skipped and the first is_warmup == false pair is scored.
 *
 * Target: 10-90% transition width (px) of black/white edges in primary ROIs,
 * normalized by each arm's local plateau levels so a pure contrast stretch
 * does not change the width. Side effects: edge contrast, overshoot,
 * undershoot, clipping fraction in primary ROIs, and noise sigma in flat
 * guard ROIs.
 */

/* Metric ids (frozen). */
#define SHARP_ID_WIDTH "edge_width_10_90"
#define SHARP_ID_CONTRAST "edge_contrast"
#define SHARP_ID_OVERSHOOT "edge_overshoot"
#define SHARP_ID_UNDERSHOOT "edge_undershoot"
#define SHARP_ID_CLIP "primary_clip_fraction"
#define SHARP_ID_NOISE "guard_noise_sigma"

/*
 * Project-empirical thresholds (NOT standards). Quantities are raw 8-bit Y
 * code values unless stated otherwise. See docs/sharpness.md.
 */
#define SHARP_GRAD_EPS 0.5               /* Y code/px: gradient magnitude considered active */
#define SHARP_RUN_MERGE_GAP 2u           /* max zero-gradient indices merged inside one transition */
#define SHARP_MIN_EDGE_CONTRAST 32.0     /* Y code: minimum plateau gap for a valid edge */
#define SHARP_MIN_EDGES 4u               /* minimum paired valid edges (scanlines) */
#define SHARP_PLATEAU_TAIL 12u           /* max plateau pixels sampled per side */
#define SHARP_EDGE_MATCH_TOL 2.0         /* px: max A/B edge-centre distance for pairing */
#define SHARP_WIDTH_ABS_MIN 0.20         /* px: minimum significant width change */
#define SHARP_WIDTH_REL_MIN 0.10         /* ratio: minimum relative width change */
#define SHARP_WIDTH_ZERO_EPS 0.05        /* px: degenerate zero-width baseline guard */
#define SHARP_CONTRAST_INFLATE_ABS 12.0  /* Y code: minimum edge contrast increase to flag inflation */
#define SHARP_CONTRAST_INFLATE_RATIO 0.25 /* ratio: minimum relative edge contrast increase to flag inflation */
#define SHARP_RING_RATIO_MAX 0.08        /* ratio of local edge contrast: overshoot/undershoot cost threshold */
#define SHARP_RING_DELTA_MIN 0.02        /* ratio: B minus A ring increase requirement */
#define SHARP_NOISE_ZERO_BASE 0.5        /* Y code: A noise below this is treated as zero baseline */
#define SHARP_NOISE_ZERO_ABS 1.5         /* Y code: B - A noise increase when A is near zero */
#define SHARP_NOISE_ABS_MIN 1.0          /* Y code: minimum noise increase when A is not near zero */
#define SHARP_NOISE_REL_MAX 0.25         /* ratio: minimum relative noise increase when A is not near zero */
#define SHARP_CLIP_FRAC_MAX 0.001        /* fraction of primary ROI pixels at 0 or 255 */
#define SHARP_CLIP_DELTA_MIN 0.0005      /* fraction: minimum B - A clipping increase */

typedef struct sharp_metric_ptrs {
    isp_eval_metric_result *width;
    isp_eval_metric_result *contrast;
    isp_eval_metric_result *overshoot;
    isp_eval_metric_result *undershoot;
    isp_eval_metric_result *clip;
    isp_eval_metric_result *noise;
} sharp_metric_ptrs;

typedef struct sharp_run {
    uint32_t s;
    uint32_t e;
} sharp_run;

typedef struct sharp_edge {
    uint32_t s;
    uint32_t e;
    double center;
    double width;
    double contrast;
    double overshoot;
    double undershoot;
    int sign; /* +1 dark->bright, -1 bright->dark */
    bool paired;
} sharp_edge;

typedef struct sharp_primary_stats {
    uint64_t a_edges;
    uint64_t b_failed;
    uint64_t paired_edges;
    double width_sum_a;
    double width_sum_b;
    double contrast_sum_a;
    double contrast_sum_b;
    double overshoot_sum_a;
    double overshoot_sum_b;
    double undershoot_sum_a;
    double undershoot_sum_b;
    uint64_t clip_a;
    uint64_t clip_b;
    uint64_t clip_pixels;
} sharp_primary_stats;

typedef struct sharp_guard_stats {
    bool present;
    uint64_t pairs;
    uint64_t diff_sq_a;
    uint64_t diff_sq_b;
} sharp_guard_stats;

static double sharp_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static void sharp_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static void sharp_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool sharp_add_metrics(isp_eval_module_result *out, sharp_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->width = isp_eval_module_result_add_metric(
        out, SHARP_ID_WIDTH, "Primary edge 10-90 transition width (contrast-normalized)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "px");
    m->contrast = isp_eval_module_result_add_metric(
        out, SHARP_ID_CONTRAST, "Primary edge plateau contrast", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_NONE, "Y code");
    m->overshoot = isp_eval_module_result_add_metric(
        out, SHARP_ID_OVERSHOOT, "Primary edge bright overshoot (fraction of contrast)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    m->undershoot = isp_eval_module_result_add_metric(
        out, SHARP_ID_UNDERSHOOT, "Primary edge dark undershoot (fraction of contrast)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    m->clip = isp_eval_module_result_add_metric(
        out, SHARP_ID_CLIP, "Primary clipped-pixel fraction (raw Y 0 or 255)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "fraction");
    m->noise = isp_eval_module_result_add_metric(
        out, SHARP_ID_NOISE, "Guard flat-region noise sigma estimate", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    return m->width != NULL && m->contrast != NULL && m->overshoot != NULL && m->undershoot != NULL &&
           m->clip != NULL && m->noise != NULL;
}

static void sharp_invalidate_edge_metrics(const sharp_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    isp_eval_metric_set_invalid(m->width, r);
    isp_eval_metric_set_invalid(m->contrast, r);
    isp_eval_metric_set_invalid(m->overshoot, r);
    isp_eval_metric_set_invalid(m->undershoot, r);
}

static void sharp_invalidate_all(const sharp_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    isp_eval_metric_set_invalid(m->width, r);
    isp_eval_metric_set_invalid(m->contrast, r);
    isp_eval_metric_set_invalid(m->overshoot, r);
    isp_eval_metric_set_invalid(m->undershoot, r);
    isp_eval_metric_set_invalid(m->clip, r);
    isp_eval_metric_set_invalid(m->noise, r);
}

/* Convert a pair-reader failure (or missing evidence) into UNVERIFIED. */
static isp_eval_status sharp_finish_unverified(isp_eval_module_result *out, const sharp_metric_ptrs *m,
                                               const char *reason, isp_eval_error *err)
{
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;
    isp_eval_status status;

    sharp_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    note[0] = '\0';
    sharp_note_appendf(note, sizeof(note), &used, "not_measured: %s",
                       (reason != NULL && reason[0] != '\0') ? reason : "unverified");
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    status = isp_eval_module_result_finalize(out, err);
    return status;
}

static isp_eval_status sharp_hard_fail(isp_eval_module_result *out, const sharp_metric_ptrs *m, const char *reason,
                                       isp_eval_error *err, isp_eval_status status)
{
    isp_eval_error local_err;
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0;

    sharp_invalidate_all(m, reason);
    isp_eval_module_result_set_unverified(out, reason);
    note[0] = '\0';
    sharp_note_appendf(note, sizeof(note), &used, "not_measured: %s", reason);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note[0] != '\0' ? note : "not_measured");
    isp_eval_error_clear(&local_err);
    (void)isp_eval_module_result_finalize(out, &local_err);
    return isp_eval_error_set(err, status, reason);
}

static double sharp_median_range(const uint8_t *line, uint32_t start, uint32_t end)
{
    uint8_t tmp[SHARP_PLATEAU_TAIL];
    uint32_t n;
    uint32_t i;
    uint32_t j;

    if (start > end) {
        return 0.0;
    }
    n = end - start + 1u;
    if (n > SHARP_PLATEAU_TAIL) {
        start = end + 1u - SHARP_PLATEAU_TAIL;
        n = SHARP_PLATEAU_TAIL;
    }
    for (i = 0; i < n; ++i) {
        tmp[i] = line[start + i];
    }
    for (i = 1; i < n; ++i) {
        uint8_t v = tmp[i];
        j = i;
        while (j > 0u && tmp[j - 1u] > v) {
            tmp[j] = tmp[j - 1u];
            --j;
        }
        tmp[j] = v;
    }
    if ((n % 2u) == 1u) {
        return (double)tmp[n / 2u];
    }
    return 0.5 * ((double)tmp[n / 2u - 1u] + (double)tmp[n / 2u]);
}

/*
 * Find the sub-pixel position (0-based along the scan direction) where the
 * normalized profile crosses `level` upward. If `reverse` is true the
 * scanline is traversed from hi down to lo, which turns a bright->dark edge
 * into the same low-to-high profile as a dark->bright edge.
 */
static bool sharp_crossing_pos(const uint8_t *line, uint32_t lo, uint32_t hi, bool reverse, double low, double high,
                               double level, double *pos_out)
{
    uint32_t n;
    uint32_t j;
    double denom;
    double prev;

    if (hi <= lo) {
        return false;
    }
    denom = high - low;
    if (denom <= 0.0) {
        return false;
    }
    n = hi - lo + 1u;
    prev = ((double)line[reverse ? hi : lo] - low) / denom;
    for (j = 1u; j < n; ++j) {
        uint32_t idx = reverse ? hi - j : lo + j;
        double cur = ((double)line[idx] - low) / denom;
        if (prev <= level && cur >= level && cur > prev) {
            double t = (level - prev) / (cur - prev);
            if (t < 0.0) {
                t = 0.0;
            }
            if (t > 1.0) {
                t = 1.0;
            }
            *pos_out = (double)(j - 1u) + t;
            return true;
        }
        prev = cur;
    }
    return false;
}

static bool sharp_measure_width(const uint8_t *line, uint32_t lo, uint32_t hi, bool reverse, double low, double high,
                               double *width_out, double *center_out)
{
    double x10;
    double x90;
    double x50;

    if (!sharp_crossing_pos(line, lo, hi, reverse, low, high, 0.10, &x10)) {
        return false;
    }
    if (!sharp_crossing_pos(line, lo, hi, reverse, low, high, 0.50, &x50)) {
        return false;
    }
    if (!sharp_crossing_pos(line, lo, hi, reverse, low, high, 0.90, &x90)) {
        return false;
    }
    if (x90 < x10 || x50 < x10 || x50 > x90) {
        return false;
    }
    *width_out = x90 - x10;
    if (center_out != NULL) {
        *center_out = reverse ? (double)hi - x50 : (double)lo + x50;
    }
    return true;
}

/* Bright overshoot / dark undershoot ratios within [lo, hi]. */
static void sharp_ring_extremes(const uint8_t *line, uint32_t lo, uint32_t hi, double low, double high,
                                double *overshoot_out, double *undershoot_out)
{
    uint32_t i;
    double minv = 255.0;
    double maxv = 0.0;
    double contrast = high - low;

    *overshoot_out = 0.0;
    *undershoot_out = 0.0;
    if (contrast <= 0.0 || lo > hi) {
        return;
    }
    for (i = lo; i <= hi; ++i) {
        double v = (double)line[i];
        if (v < minv) {
            minv = v;
        }
        if (v > maxv) {
            maxv = v;
        }
    }
    if (maxv > high) {
        *overshoot_out = (maxv - high) / contrast;
    }
    if (minv < low) {
        *undershoot_out = (low - minv) / contrast;
    }
}

/*
 * Detect and measure all valid horizontal transitions in one scanline.
 * Active gradients separated by at most SHARP_RUN_MERGE_GAP zero gradients
 * are merged into one transition event (robust to integer rounding of
 * shallow blurred slopes and to overshoot/undershoot ringing immediately
 * around an edge). Plateau levels are the medians of up to
 * SHARP_PLATEAU_TAIL pixels adjacent to the transition on each side.
 */
static uint32_t sharp_detect_edges(const uint8_t *line, uint32_t len, sharp_run *runs, sharp_run *runs_valid,
                                   uint32_t runs_cap, sharp_edge *edges, uint32_t edges_cap)
{
    uint32_t run_count = 0;
    uint32_t valid_count = 0;
    uint32_t edge_count = 0;
    uint32_t i;
    uint32_t k;

    if (len < 2u || runs_cap == 0u || edges_cap == 0u) {
        return 0;
    }
    for (i = 0; i + 1u < len; ++i) {
        int g = (int)line[i + 1u] - (int)line[i];
        double mag;

        if (g == 0) {
            continue;
        }
        mag = (double)(g < 0 ? -g : g);
        if (mag <= SHARP_GRAD_EPS) {
            continue;
        }
        if (run_count > 0u) {
            sharp_run *last = &runs[run_count - 1u];
            /* Merge across short zero-gradient gaps and sign flips (ringing
             * excursions around one transition) into one composite event. */
            if (i - last->e - 1u <= SHARP_RUN_MERGE_GAP) {
                last->e = i;
                continue;
            }
        }
        if (run_count >= runs_cap) {
            break;
        }
        runs[run_count].s = i;
        runs[run_count].e = i;
        ++run_count;
    }

    /* First pass: drop low-contrast noise/ringing candidates so they do not
     * truncate the plateau windows of real edges. */
    for (k = 0; k < run_count; ++k) {
        uint32_t s = runs[k].s;
        uint32_t e = runs[k].e;
        uint32_t gap_left = (k == 0u) ? 0u : (runs[k - 1u].e + 1u);
        uint32_t gap_right = (k + 1u == run_count) ? (len - 1u) : runs[k + 1u].s;
        uint32_t left_avail;
        uint32_t right_avail;
        uint32_t left_sample_start;
        uint32_t right_sample_end;
        double left_med;
        double right_med;
        double contrast;

        if (gap_left > s || gap_right < e + 1u) {
            continue;
        }
        left_avail = s - gap_left + 1u;
        left_sample_start = (left_avail > SHARP_PLATEAU_TAIL) ? (s + 1u - SHARP_PLATEAU_TAIL) : gap_left;
        right_avail = gap_right - (e + 1u) + 1u;
        right_sample_end = (right_avail > SHARP_PLATEAU_TAIL) ? (e + SHARP_PLATEAU_TAIL) : gap_right;
        left_med = sharp_median_range(line, left_sample_start, s);
        right_med = sharp_median_range(line, e + 1u, right_sample_end);
        contrast = sharp_abs_double(right_med - left_med);
        if (contrast < SHARP_MIN_EDGE_CONTRAST) {
            continue;
        }
        if (valid_count >= runs_cap) {
            break;
        }
        runs_valid[valid_count].s = s;
        runs_valid[valid_count].e = e;
        ++valid_count;
    }

    for (k = 0; k < valid_count; ++k) {
        uint32_t s = runs_valid[k].s;
        uint32_t e = runs_valid[k].e;
        uint32_t gap_left = (k == 0u) ? 0u : (runs_valid[k - 1u].e + 1u);
        uint32_t gap_right = (k + 1u == valid_count) ? (len - 1u) : runs_valid[k + 1u].s;
        uint32_t left_avail;
        uint32_t right_avail;
        uint32_t left_sample_start;
        uint32_t right_sample_end;
        double left_med;
        double right_med;
        double level_low;
        double level_high;
        double contrast;
        bool rising;
        bool reverse;
        double width;
        double center;
        double overshoot;
        double undershoot;
        sharp_edge *edge;

        if (gap_left > s || gap_right < e + 1u) {
            continue;
        }
        left_avail = s - gap_left + 1u;
        left_sample_start = (left_avail > SHARP_PLATEAU_TAIL) ? (s + 1u - SHARP_PLATEAU_TAIL) : gap_left;
        right_avail = gap_right - (e + 1u) + 1u;
        right_sample_end = (right_avail > SHARP_PLATEAU_TAIL) ? (e + SHARP_PLATEAU_TAIL) : gap_right;

        left_med = sharp_median_range(line, left_sample_start, s);
        right_med = sharp_median_range(line, e + 1u, right_sample_end);
        rising = right_med > left_med;
        if (rising) {
            level_low = left_med;
            level_high = right_med;
        } else {
            level_low = right_med;
            level_high = left_med;
        }
        contrast = level_high - level_low;
        if (contrast < SHARP_MIN_EDGE_CONTRAST) {
            continue;
        }
        reverse = !rising;
        if (!sharp_measure_width(line, gap_left, gap_right, reverse, level_low, level_high, &width, &center)) {
            continue;
        }
        sharp_ring_extremes(line, left_sample_start, right_sample_end, level_low, level_high, &overshoot,
                            &undershoot);
        if (edge_count >= edges_cap) {
            break;
        }
        edge = &edges[edge_count];
        edge->s = s;
        edge->e = e;
        edge->center = center;
        edge->width = width;
        edge->contrast = contrast;
        edge->overshoot = overshoot;
        edge->undershoot = undershoot;
        edge->sign = rising ? 1 : -1;
        edge->paired = false;
        ++edge_count;
    }
    return edge_count;
}

static void sharp_add_paired_edge(const sharp_edge *ea, const sharp_edge *eb, sharp_primary_stats *ps)
{
    ++ps->paired_edges;
    ps->width_sum_a += ea->width;
    ps->width_sum_b += eb->width;
    ps->contrast_sum_a += ea->contrast;
    ps->contrast_sum_b += eb->contrast;
    ps->overshoot_sum_a += ea->overshoot;
    ps->overshoot_sum_b += eb->overshoot;
    ps->undershoot_sum_a += ea->undershoot;
    ps->undershoot_sum_b += eb->undershoot;
}

/*
 * Compare one scanline: detect edges independently on A and B, then pair
 * each A edge with the nearest unmatched B edge of the same polarity within
 * SHARP_EDGE_MATCH_TOL pixels of the centre. The A arm anchors the edge set
 * (B-only edges are ignored, so contrast-created edges cannot enter); an A
 * edge without any valid B counterpart is counted as b_failed.
 */
static void sharp_process_scanline(const uint8_t *line_a, const uint8_t *line_b, uint32_t len, sharp_run *runs,
                                   sharp_run *runs_valid, uint32_t runs_cap, sharp_edge *edges_a, sharp_edge *edges_b,
                                   uint32_t edges_cap, sharp_primary_stats *ps)
{
    uint32_t na = sharp_detect_edges(line_a, len, runs, runs_valid, runs_cap, edges_a, edges_cap);
    uint32_t nb;
    uint32_t i;
    uint32_t j;

    ps->a_edges += (uint64_t)na;
    if (na == 0u) {
        return;
    }
    nb = sharp_detect_edges(line_b, len, runs, runs_valid, runs_cap, edges_b, edges_cap);
    for (i = 0; i < na; ++i) {
        int best = -1;
        double best_dist = SHARP_EDGE_MATCH_TOL;

        for (j = 0; j < nb; ++j) {
            double dist;
            if (edges_b[j].paired || edges_b[j].sign != edges_a[i].sign) {
                continue;
            }
            dist = sharp_abs_double(edges_b[j].center - edges_a[i].center);
            if (dist <= best_dist && (best < 0 || dist < best_dist)) {
                best_dist = dist;
                best = (int)j;
            }
        }
        if (best < 0) {
            ++ps->b_failed;
        } else {
            edges_b[best].paired = true;
            sharp_add_paired_edge(&edges_a[i], &edges_b[best], ps);
        }
    }
}

static void sharp_accumulate_primary_roi(const isp_eval_pair_frame *frame, const isp_eval_roi *roi,
                                         uint8_t *line_a, uint8_t *line_b, sharp_run *runs, sharp_run *runs_valid,
                                         uint32_t runs_cap, sharp_edge *edges_a, sharp_edge *edges_b,
                                         uint32_t edges_cap, sharp_primary_stats *ps)
{
    const uint8_t *a_y = frame->a.data[0];
    const uint8_t *b_y = frame->b.data[0];
    size_t a_stride = (size_t)frame->a.stride[0];
    size_t b_stride = (size_t)frame->b.stride[0];
    uint32_t dy;
    uint32_t dx;

    /* Clipping fraction over all primary ROI pixels (raw Y 0 or 255). */
    for (dy = 0; dy < roi->height; ++dy) {
        size_t y = (size_t)roi->y + (size_t)dy;
        const uint8_t *row_a = a_y + y * a_stride + (size_t)roi->x;
        const uint8_t *row_b = b_y + y * b_stride + (size_t)roi->x;
        for (dx = 0; dx < roi->width; ++dx) {
            uint8_t ya = row_a[dx];
            uint8_t yb = row_b[dx];
            ++ps->clip_pixels;
            if (ya == 0u || ya == 255u) {
                ++ps->clip_a;
            }
            if (yb == 0u || yb == 255u) {
                ++ps->clip_b;
            }
        }
    }

    /* Horizontal transitions: scan each ROI row left to right. */
    if (roi->width >= 2u) {
        for (dy = 0; dy < roi->height; ++dy) {
            size_t y = (size_t)roi->y + (size_t)dy;
            memcpy(line_a, a_y + y * a_stride + (size_t)roi->x, (size_t)roi->width);
            memcpy(line_b, b_y + y * b_stride + (size_t)roi->x, (size_t)roi->width);
            sharp_process_scanline(line_a, line_b, roi->width, runs, runs_valid, runs_cap, edges_a, edges_b, edges_cap,
                                   ps);
        }
    }

    /* Vertical transitions: scan each ROI column top to bottom. */
    if (roi->height >= 2u) {
        for (dx = 0; dx < roi->width; ++dx) {
            size_t x = (size_t)roi->x + (size_t)dx;
            for (dy = 0; dy < roi->height; ++dy) {
                size_t y = (size_t)roi->y + (size_t)dy;
                line_a[dy] = a_y[y * a_stride + x];
                line_b[dy] = b_y[y * b_stride + x];
            }
            sharp_process_scanline(line_a, line_b, roi->height, runs, runs_valid, runs_cap, edges_a, edges_b,
                                   edges_cap, ps);
        }
    }
}

static void sharp_accumulate_guard_roi(const isp_eval_pair_frame *frame, const isp_eval_roi *roi,
                                       sharp_guard_stats *gs)
{
    const uint8_t *a_y = frame->a.data[0];
    const uint8_t *b_y = frame->b.data[0];
    size_t a_stride = (size_t)frame->a.stride[0];
    size_t b_stride = (size_t)frame->b.stride[0];
    uint32_t dy;
    uint32_t dx;

    /* Horizontal neighbour pairs. */
    if (roi->width >= 2u) {
        for (dy = 0; dy < roi->height; ++dy) {
            size_t y = (size_t)roi->y + (size_t)dy;
            const uint8_t *row_a = a_y + y * a_stride + (size_t)roi->x;
            const uint8_t *row_b = b_y + y * b_stride + (size_t)roi->x;
            for (dx = 0; dx + 1u < roi->width; ++dx) {
                double da = (double)row_a[dx + 1u] - (double)row_a[dx];
                double db = (double)row_b[dx + 1u] - (double)row_b[dx];
                gs->diff_sq_a += (uint64_t)(da * da);
                gs->diff_sq_b += (uint64_t)(db * db);
                ++gs->pairs;
            }
        }
    }

    /* Vertical neighbour pairs. */
    if (roi->height >= 2u) {
        for (dy = 0; dy + 1u < roi->height; ++dy) {
            size_t y0 = (size_t)roi->y + (size_t)dy;
            const uint8_t *row_a0 = a_y + y0 * a_stride + (size_t)roi->x;
            const uint8_t *row_a1 = a_y + (y0 + 1u) * a_stride + (size_t)roi->x;
            const uint8_t *row_b0 = b_y + y0 * b_stride + (size_t)roi->x;
            const uint8_t *row_b1 = b_y + (y0 + 1u) * b_stride + (size_t)roi->x;
            for (dx = 0; dx < roi->width; ++dx) {
                double da = (double)row_a1[dx] - (double)row_a0[dx];
                double db = (double)row_b1[dx] - (double)row_b0[dx];
                gs->diff_sq_a += (uint64_t)(da * da);
                gs->diff_sq_b += (uint64_t)(db * db);
                ++gs->pairs;
            }
        }
    }
}

isp_eval_status isp_eval_eval_sharpness(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err)
{
    sharp_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    isp_eval_pair_frame pair;
    sharp_primary_stats ps;
    sharp_guard_stats gs;
    uint32_t max_dim = 0;
    uint8_t *line_a = NULL;
    uint8_t *line_b = NULL;
    sharp_run *runs = NULL;
    sharp_run *runs_valid = NULL;
    sharp_edge *edges_a = NULL;
    sharp_edge *edges_b = NULL;
    uint32_t runs_cap = 0;
    uint32_t edges_cap = 0;
    size_t i;
    bool scoring_found = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    char edge_reason[ISP_EVAL_REASON_MAX];
    char noise_reason[ISP_EVAL_REASON_MAX];
    bool edge_ok = false;
    bool noise_valid = false;
    double width_a = 0.0;
    double width_b = 0.0;
    double contrast_a = 0.0;
    double contrast_b = 0.0;
    double overshoot_a = 0.0;
    double overshoot_b = 0.0;
    double undershoot_a = 0.0;
    double undershoot_b = 0.0;
    double clip_a = 0.0;
    double clip_b = 0.0;
    double noise_a = 0.0;
    double noise_b = 0.0;
    bool overshoot_cost = false;
    bool undershoot_cost = false;
    bool noise_cost = false;
    bool clip_cost = false;
    bool any_cost = false;
    isp_eval_outcome base_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_SHARPNESS);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!sharp_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add sharpness metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        sharp_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return sharp_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        sharp_invalidate_all(&metrics, "missing_manifest");
        isp_eval_module_result_set_unverified(out, "missing_manifest");
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "not_measured: missing_manifest");
        return isp_eval_module_result_finalize(out, err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        sharp_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return sharp_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return sharp_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:%lu",
                       (unsigned long)manifest->frame_count);
        return sharp_finish_unverified(out, &metrics, fail_reason, err);
    }

    memset(&ps, 0, sizeof(ps));
    memset(&gs, 0, sizeof(gs));
    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            uint32_t dim = roi->width > roi->height ? roi->width : roi->height;
            if (dim > max_dim) {
                max_dim = dim;
            }
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            gs.present = true;
        }
    }
    if (max_dim == 0u) {
        return sharp_finish_unverified(out, &metrics, "missing_primary_roi", err);
    }

#if SIZE_MAX < UINT64_MAX
    if ((uint64_t)max_dim > (uint64_t)SIZE_MAX / (2u * (uint64_t)sizeof(sharp_run)) ||
        (uint64_t)max_dim > (uint64_t)SIZE_MAX / (uint64_t)sizeof(sharp_edge)) {
        return sharp_hard_fail(out, &metrics, "no_memory:scratch_size_overflow", err, ISP_EVAL_ERR_NO_MEMORY);
    }
#endif
    runs_cap = max_dim;
    edges_cap = max_dim;
    line_a = (uint8_t *)malloc((size_t)max_dim);
    line_b = (uint8_t *)malloc((size_t)max_dim);
    runs = (sharp_run *)malloc((size_t)runs_cap * 2u * sizeof(*runs));
    runs_valid = runs != NULL ? runs + runs_cap : NULL;
    edges_a = (sharp_edge *)malloc((size_t)edges_cap * sizeof(*edges_a));
    edges_b = (sharp_edge *)malloc((size_t)edges_cap * sizeof(*edges_b));
    if (line_a == NULL || line_b == NULL || runs == NULL || runs_valid == NULL || edges_a == NULL || edges_b == NULL) {
        free(line_a);
        free(line_b);
        free(runs);
        free(edges_a);
        free(edges_b);
        return sharp_hard_fail(out, &metrics, "no_memory:failed to allocate sharpness scratch buffers", err,
                               ISP_EVAL_ERR_NO_MEMORY);
    }

    fail_reason[0] = '\0';
    for (;;) {
        isp_eval_error_clear(&local_err);
        status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
        if (status == ISP_EVAL_EOF) {
            break;
        }
        if (status != ISP_EVAL_OK) {
            sharp_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
            failed = true;
            break;
        }
        if (pair.is_warmup) {
            continue;
        }
        if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12 ||
            pair.a.width != info.width || pair.a.height != info.height || pair.b.width != info.width ||
            pair.b.height != info.height) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "frame_view_mismatch:frame=%lu expected=%ux%u nv12 got_a=%s %ux%u got_b=%s %ux%u",
                           (unsigned long)pair.frame_index, (unsigned)info.width, (unsigned)info.height,
                           isp_eval_pixel_format_name(pair.a.format), (unsigned)pair.a.width,
                           (unsigned)pair.a.height, isp_eval_pixel_format_name(pair.b.format),
                           (unsigned)pair.b.width, (unsigned)pair.b.height);
            failed = true;
            break;
        }
        if (pair.frame_index != manifest->start_frame) {
            (void)snprintf(fail_reason, sizeof(fail_reason),
                           "sequence_order_invalid:scoring frame_index=%lu expected=%lu",
                           (unsigned long)pair.frame_index, (unsigned long)manifest->start_frame);
            failed = true;
            break;
        }

        for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
            const isp_eval_roi *roi = &manifest->rois[i];
            if (roi->role == ISP_EVAL_ROI_PRIMARY) {
                sharp_accumulate_primary_roi(&pair, roi, line_a, line_b, runs, runs_valid, runs_cap, edges_a, edges_b,
                                             edges_cap, &ps);
            } else if (roi->role == ISP_EVAL_ROI_GUARD) {
                sharp_accumulate_guard_roi(&pair, roi, &gs);
            }
        }
        scoring_found = true;
        break;
    }

    free(line_a);
    free(line_b);
    free(runs);
    free(edges_a);
    free(edges_b);

    if (failed) {
        return sharp_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (!scoring_found) {
        return sharp_finish_unverified(out, &metrics, "no_compared_frame", err);
    }

    /* ---- Target + edge side-effect metric values ---- */
    edge_reason[0] = '\0';
    if (ps.a_edges == 0u) {
        edge_ok = false;
        (void)snprintf(edge_reason, sizeof(edge_reason), "no_valid_edges");
    } else if (ps.b_failed > 0u) {
        edge_ok = false;
        (void)snprintf(edge_reason, sizeof(edge_reason), "b_edge_transition_lost");
    } else if (ps.paired_edges < (uint64_t)SHARP_MIN_EDGES) {
        edge_ok = false;
        (void)snprintf(edge_reason, sizeof(edge_reason), "insufficient_valid_edges");
    } else {
        edge_ok = true;
    }

    if (edge_ok) {
        double count = (double)ps.paired_edges;
        width_a = ps.width_sum_a / count;
        width_b = ps.width_sum_b / count;
        contrast_a = ps.contrast_sum_a / count;
        contrast_b = ps.contrast_sum_b / count;
        overshoot_a = ps.overshoot_sum_a / count;
        overshoot_b = ps.overshoot_sum_b / count;
        undershoot_a = ps.undershoot_sum_a / count;
        undershoot_b = ps.undershoot_sum_b / count;

        isp_eval_metric_set_valid(metrics.width, width_a, width_b);
        isp_eval_metric_set_valid(metrics.contrast, contrast_a, contrast_b);
        isp_eval_metric_set_valid(metrics.overshoot, overshoot_a, overshoot_b);
        isp_eval_metric_set_valid(metrics.undershoot, undershoot_a, undershoot_b);
    } else {
        sharp_invalidate_edge_metrics(&metrics, edge_reason);
        isp_eval_module_result_set_unverified(out, edge_reason);
    }

    /* ---- Clipping fraction (raw 0/255 over primary ROIs) ---- */
    if (ps.clip_pixels > 0u) {
        clip_a = (double)ps.clip_a / (double)ps.clip_pixels;
        clip_b = (double)ps.clip_b / (double)ps.clip_pixels;
        isp_eval_metric_set_valid(metrics.clip, clip_a, clip_b);
    } else {
        isp_eval_metric_set_invalid(metrics.clip, "no_primary_pixels");
    }

    /* ---- Guard noise sigma estimate ---- */
    if (!gs.present) {
        noise_valid = false;
        (void)snprintf(noise_reason, sizeof(noise_reason), "missing_roi:guard");
        isp_eval_metric_set_invalid(metrics.noise, noise_reason);
    } else if (gs.pairs == 0u) {
        noise_valid = false;
        (void)snprintf(noise_reason, sizeof(noise_reason), "no_guard_noise_samples");
        isp_eval_metric_set_invalid(metrics.noise, noise_reason);
    } else {
        noise_valid = true;
        noise_reason[0] = '\0';
        noise_a = sqrt((double)gs.diff_sq_a / (2.0 * (double)gs.pairs));
        noise_b = sqrt((double)gs.diff_sq_b / (2.0 * (double)gs.pairs));
        isp_eval_metric_set_valid(metrics.noise, noise_a, noise_b);
    }

    /* ---- Target outcome from 10-90 width (contrast-normalized) ---- */
    if (edge_ok) {
        if (width_a <= SHARP_WIDTH_ZERO_EPS) {
            if (width_b - width_a >= SHARP_WIDTH_ABS_MIN) {
                base_outcome = ISP_EVAL_OUTCOME_WORSE;
            } else {
                base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
            }
        } else {
            double gain = width_a - width_b;
            double loss = width_b - width_a;
            if (gain >= SHARP_WIDTH_ABS_MIN && gain / width_a >= SHARP_WIDTH_REL_MIN) {
                base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
            } else if (loss >= SHARP_WIDTH_ABS_MIN && loss / width_a >= SHARP_WIDTH_REL_MIN) {
                base_outcome = ISP_EVAL_OUTCOME_WORSE;
            } else {
                base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
            }
        }
        out->target_outcome = base_outcome;
        /* Anti-misjudgment: do not attribute a large edge-contrast increase
         * to sharpening. Pure contrast stretch (or clipping that shifts the
         * measured plateaus) must not be reported as an improvement. */
        if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && contrast_a > 0.0) {
            double cd = contrast_b - contrast_a;
            if (cd >= SHARP_CONTRAST_INFLATE_ABS && cd / contrast_a >= SHARP_CONTRAST_INFLATE_RATIO) {
                isp_eval_module_result_set_unverified(out, "anti_misjudgment:contrast_inflation");
            }
        }
    }

    /* ---- Side-effect cost checks ---- */
    overshoot_cost = edge_ok && overshoot_b >= SHARP_RING_RATIO_MAX &&
                     (overshoot_b - overshoot_a) >= SHARP_RING_DELTA_MIN;
    undershoot_cost = edge_ok && undershoot_b >= SHARP_RING_RATIO_MAX &&
                      (undershoot_b - undershoot_a) >= SHARP_RING_DELTA_MIN;
    if (noise_valid) {
        if (noise_a <= SHARP_NOISE_ZERO_BASE) {
            noise_cost = (noise_b - noise_a) >= SHARP_NOISE_ZERO_ABS;
        } else {
            double diff = noise_b - noise_a;
            noise_cost = diff >= SHARP_NOISE_ABS_MIN && diff / noise_a >= SHARP_NOISE_REL_MAX;
        }
    }
    clip_cost = ps.clip_pixels > 0u && clip_b >= SHARP_CLIP_FRAC_MAX && (clip_b - clip_a) >= SHARP_CLIP_DELTA_MIN;
    any_cost = overshoot_cost || undershoot_cost || noise_cost || clip_cost;

    note[0] = '\0';
    note_used = 0;
    if (any_cost) {
        sharp_note_appendf(note, sizeof(note), &note_used, "cost:");
        if (overshoot_cost) {
            sharp_note_appendf(note, sizeof(note), &note_used, " overshoot=%.3f(A=%.3f)>=%.2f", overshoot_b,
                               overshoot_a, SHARP_RING_RATIO_MAX);
        }
        if (undershoot_cost) {
            sharp_note_appendf(note, sizeof(note), &note_used, " undershoot=%.3f(A=%.3f)>=%.2f", undershoot_b,
                               undershoot_a, SHARP_RING_RATIO_MAX);
        }
        if (noise_cost) {
            sharp_note_appendf(note, sizeof(note), &note_used, " noise=%.2f->%.2f", noise_a, noise_b);
        }
        if (clip_cost) {
            sharp_note_appendf(note, sizeof(note), &note_used, " clip=%.4f(A=%.4f)>=%.4f", clip_b, clip_a,
                               SHARP_CLIP_FRAC_MAX);
        }
        if (!edge_ok) {
            sharp_note_appendf(note, sizeof(note), &note_used, " edges_unmeasured:%s", edge_reason);
        }
        if (!noise_valid) {
            sharp_note_appendf(note, sizeof(note), &note_used, " noise_unmeasured:%s", noise_reason);
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!gs.present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "unmeasured: missing_roi:guard; noise amplification not assessed");
    } else if (!noise_valid) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "unmeasured: guard ROI has no adjacent pixel pairs; noise amplification not assessed");
    } else if (!edge_ok) {
        char unmeasured[ISP_EVAL_REASON_MAX];
        size_t used = 0;
        unmeasured[0] = '\0';
        sharp_note_appendf(unmeasured, sizeof(unmeasured), &used,
                           "unmeasured: edge ringing/clipping not assessed (%s); guard noise checked", edge_reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, unmeasured);
    } else {
        sharp_note_appendf(
            note, sizeof(note), &note_used,
            "clean: edges=%lu width=%.3f->%.3fpx; contrast=%.1f->%.1f; overshoot=%.3f->%.3f(<%.2f); "
            "undershoot=%.3f->%.3f(<%.2f); noise=%.2f->%.2f(<+25%%); clip=%.4f->%.4f(<0.1%%)",
            (unsigned long)ps.paired_edges, width_a, width_b, contrast_a, contrast_b, overshoot_a, overshoot_b,
            SHARP_RING_RATIO_MAX, undershoot_a, undershoot_b, SHARP_RING_RATIO_MAX, noise_a, noise_b, clip_a, clip_b);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    return isp_eval_module_result_finalize(out, err);
}
