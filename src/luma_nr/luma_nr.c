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
 * Frozen luma spatial-NR analyzer (definitions and empirical thresholds are
 * documented in docs/luma_nr.md). Pure C11, standard library only.
 *
 * Analysis domain: NV12 8-bit single frame, raw Y code values (0..255, no
 * range expansion). The primary ROI is expected to be a flat region; its
 * high-frequency fluctuation is measured after blockwise plane detrending
 * (removes local offset and linear illumination trend). The guard ROI is a
 * real-texture region used to detect over-blurring / detail loss.
 *
 * Public enum, manifest token and CLI dispatch are frozen by public baseline
 * 9dfd40c (ISP_EVAL_MODULE_LUMA_NR / "luma_nr").
 */
/* Metric ids (frozen). */
#define LUMA_ID_PRIMARY_NOISE "primary_detrended_noise"
#define LUMA_ID_PRIMARY_TEXTURE "primary_spatial_texture"
#define LUMA_ID_PRIMARY_MEAN "primary_mean_luma"
#define LUMA_ID_PRIMARY_CLIPPED "primary_clipped_fraction"
#define LUMA_ID_GUARD_DETAIL "guard_detail_gradient"

/*
 * Project-empirical thresholds (NOT standards). All Y quantities are raw
 * 8-bit code values unless stated otherwise. See docs/luma_nr.md.
 */
#define LUMA_BLOCK_SIZE 8u
#define LUMA_MIN_ROI_SIDE 3u
#define LUMA_ZERO_BASELINE_NOISE 0.05
#define LUMA_TARGET_MIN_ABS_DELTA 0.25
#define LUMA_TARGET_MIN_REL_DELTA 0.10
#define LUMA_PRIMARY_MEAN_SHIFT_MAX 2.0
#define LUMA_FLAT_TEXTURE_MAX 24.0
#define LUMA_CLIP_FRACTION_MAX 0.50
#define LUMA_GUARD_DETAIL_MIN_BASE 1.0
#define LUMA_GUARD_DETAIL_LOSS_ABS 0.5
#define LUMA_GUARD_DETAIL_LOSS_REL 0.20

typedef struct luma_metric_ptrs {
    isp_eval_metric_result *primary_noise;
    isp_eval_metric_result *primary_texture;
    isp_eval_metric_result *primary_mean;
    isp_eval_metric_result *primary_clipped;
    isp_eval_metric_result *guard_detail;
} luma_metric_ptrs;

typedef struct luma_roi_layout {
    size_t primary_count;
    size_t primary_roi[ISP_EVAL_MAX_ROIS];
    size_t primary_pixels;

    size_t guard_count;
    size_t guard_roi[ISP_EVAL_MAX_ROIS];
    size_t guard_pixels;
} luma_roi_layout;

typedef struct luma_arm_stats {
    double primary_sse;
    double primary_denom;
    double primary_tex_sum;
    double primary_tex_edges;
    double primary_mean_sum;
    double primary_pixels;
    double primary_clipped;
    double guard_detail_sq;
} luma_arm_stats;

static double luma_abs_double(double v)
{
    return v >= 0.0 ? v : -v;
}

static double luma_abs_diff_u8(uint8_t a, uint8_t b)
{
    return a >= b ? (double)(a - b) : (double)(b - a);
}

static double luma_sq_diff_u8(uint8_t a, uint8_t b)
{
    double d = luma_abs_diff_u8(a, b);
    return d * d;
}

static bool luma_is_clipped(uint8_t y, isp_eval_yuv_range range)
{
    if (range == ISP_EVAL_RANGE_LIMITED) {
        return y <= 16u || y >= 235u;
    }
    return y == 0u || y == 255u;
}

static void luma_copy_reason(char *dst, size_t cap, const isp_eval_error *err, const char *fallback)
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

static void luma_note_appendf(char *note, size_t cap, size_t *used, const char *fmt, ...)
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

static bool luma_add_metrics(isp_eval_module_result *out, luma_metric_ptrs *m)
{
    memset(m, 0, sizeof(*m));
    m->primary_noise = isp_eval_module_result_add_metric(
        out, LUMA_ID_PRIMARY_NOISE, "Primary flat-region detrended luma noise (RMS)",
        ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "Y code");
    m->primary_texture = isp_eval_module_result_add_metric(
        out, LUMA_ID_PRIMARY_TEXTURE, "Primary spatial texture (mean abs neighbour gradient)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "Y code");
    m->primary_mean = isp_eval_module_result_add_metric(
        out, LUMA_ID_PRIMARY_MEAN, "Primary mean luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
        "Y code");
    m->primary_clipped = isp_eval_module_result_add_metric(
        out, LUMA_ID_PRIMARY_CLIPPED, "Primary clipped-code fraction (range aware)",
        ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "fraction");
    m->guard_detail = isp_eval_module_result_add_metric(
        out, LUMA_ID_GUARD_DETAIL, "Guard detail RMS neighbour gradient", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
        ISP_EVAL_DIR_HIGHER_IS_BETTER, "Y code");
    return m->primary_noise != NULL && m->primary_texture != NULL && m->primary_mean != NULL &&
           m->primary_clipped != NULL && m->guard_detail != NULL;
}

static void luma_invalidate_all(luma_metric_ptrs *m, const char *reason)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    isp_eval_metric_set_invalid(m->primary_noise, r);
    isp_eval_metric_set_invalid(m->primary_texture, r);
    isp_eval_metric_set_invalid(m->primary_mean, r);
    isp_eval_metric_set_invalid(m->primary_clipped, r);
    isp_eval_metric_set_invalid(m->guard_detail, r);
}

static isp_eval_status luma_finish_unverified(isp_eval_module_result *out, luma_metric_ptrs *m, const char *reason,
                                              isp_eval_error *err)
{
    const char *r = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t used = 0u;

    luma_invalidate_all(m, r);
    isp_eval_module_result_set_unverified(out, r);
    note[0] = '\0';
    luma_note_appendf(note, sizeof(note), &used, "not_measured: %s", r);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static bool luma_build_layout(const isp_eval_manifest *manifest, luma_roi_layout *layout)
{
    size_t i;

    memset(layout, 0, sizeof(*layout));
    if (manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        return false;
    }
    for (i = 0u; i < manifest->roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        size_t w = (size_t)roi->width;
        size_t h = (size_t)roi->height;
        size_t area;
        size_t *count;
        size_t *roi_list;
        size_t *total;

        if (w == 0u || h == 0u || w > ((size_t)-1) / h) {
            return false;
        }
        area = w * h;
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            count = &layout->primary_count;
            roi_list = layout->primary_roi;
            total = &layout->primary_pixels;
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            count = &layout->guard_count;
            roi_list = layout->guard_roi;
            total = &layout->guard_pixels;
        } else {
            return false;
        }
        if (*total > ((size_t)-1) - area) {
            return false;
        }
        roi_list[*count] = i;
        ++(*count);
        *total += area;
    }
    return layout->primary_count > 0u && layout->primary_pixels > 0u;
}

static double luma_guard_edge_count(const isp_eval_manifest *manifest, const luma_roi_layout *layout)
{
    size_t r;
    double edges = 0.0;

    for (r = 0u; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        uint64_t count = 0u;

        if (roi->width > 1u) {
            count += (uint64_t)(roi->width - 1u) * (uint64_t)roi->height;
        }
        if (roi->height > 1u) {
            count += (uint64_t)roi->width * (uint64_t)(roi->height - 1u);
        }
        edges += (double)count;
    }
    return edges;
}

/*
 * Primary ROI statistics: blockwise least-squares plane detrending over
 * native Y pixels, plus mean / clip fraction / mean abs neighbour gradient.
 */
static void luma_primary_stats_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                   const luma_roi_layout *layout, luma_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        uint32_t w = roi->width;
        uint32_t h = roi->height;
        uint32_t nbx = (w + LUMA_BLOCK_SIZE - 1u) / LUMA_BLOCK_SIZE;
        uint32_t nby = (h + LUMA_BLOCK_SIZE - 1u) / LUMA_BLOCK_SIZE;
        uint32_t bx;
        uint32_t by;
        uint32_t dy;
        uint32_t dx;

        /* Blockwise plane fit: z = a + b*(x-xc) + c*(y-yc). */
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
                double sum_z = 0.0;
                double sum_zx = 0.0;
                double sum_zy = 0.0;
                double sum_x2 = 0.0;
                double sum_y2 = 0.0;
                double n = (double)bw * (double)bh;
                double a;
                double b;
                double c;
                double sse = 0.0;

                for (dy = 0u; dy < bh; ++dy) {
                    const uint8_t *row = frame->data[0] +
                                         (size_t)(roi->y + y0 + dy) * (size_t)frame->stride[0] +
                                         (size_t)(roi->x + x0);
                    double yy = (double)dy - yc;
                    for (dx = 0u; dx < bw; ++dx) {
                        double z = (double)row[dx];
                        double xx = (double)dx - xc;
                        sum_z += z;
                        sum_zx += z * xx;
                        sum_zy += z * yy;
                        sum_x2 += xx * xx;
                        sum_y2 += yy * yy;
                    }
                }
                a = sum_z / n;
                b = sum_x2 > 0.0 ? sum_zx / sum_x2 : 0.0;
                c = sum_y2 > 0.0 ? sum_zy / sum_y2 : 0.0;
                for (dy = 0u; dy < bh; ++dy) {
                    const uint8_t *row = frame->data[0] +
                                         (size_t)(roi->y + y0 + dy) * (size_t)frame->stride[0] +
                                         (size_t)(roi->x + x0);
                    double yy = (double)dy - yc;
                    for (dx = 0u; dx < bw; ++dx) {
                        double z = (double)row[dx];
                        double p = a + b * ((double)dx - xc) + c * yy;
                        double res = z - p;
                        sse += res * res;
                    }
                }
                st->primary_sse += sse;
                st->primary_denom += n - 3.0;
            }
        }

        /* Mean, clipped fraction, and spatial texture over the full ROI. */
        for (dy = 0u; dy < h; ++dy) {
            const uint8_t *row = frame->data[0] +
                                 (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
            for (dx = 0u; dx < w; ++dx) {
                uint8_t yv = row[dx];
                st->primary_mean_sum += (double)yv;
                st->primary_pixels += 1.0;
                if (luma_is_clipped(yv, frame->range)) {
                    st->primary_clipped += 1.0;
                }
            }
            if (w > 1u) {
                for (dx = 0u; dx + 1u < w; ++dx) {
                    st->primary_tex_sum += luma_abs_diff_u8(row[dx], row[dx + 1u]);
                    st->primary_tex_edges += 1.0;
                }
            }
            if (dy + 1u < h) {
                const uint8_t *next = frame->data[0] +
                                      (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
                for (dx = 0u; dx < w; ++dx) {
                    st->primary_tex_sum += luma_abs_diff_u8(row[dx], next[dx]);
                    st->primary_tex_edges += 1.0;
                }
            }
        }
    }
}

static void luma_guard_stats_arm(const isp_eval_frame_view *frame, const isp_eval_manifest *manifest,
                                 const luma_roi_layout *layout, luma_arm_stats *st)
{
    size_t r;

    for (r = 0u; r < layout->guard_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->guard_roi[r]];
        uint32_t dy;
        uint32_t dx;

        for (dy = 0u; dy < roi->height; ++dy) {
            const uint8_t *row = frame->data[0] +
                                 (size_t)(roi->y + dy) * (size_t)frame->stride[0] + (size_t)roi->x;
            if (roi->width > 1u) {
                for (dx = 0u; dx + 1u < roi->width; ++dx) {
                    st->guard_detail_sq += luma_sq_diff_u8(row[dx], row[dx + 1u]);
                }
            }
            if (dy + 1u < roi->height) {
                const uint8_t *next = frame->data[0] +
                                      (size_t)(roi->y + dy + 1u) * (size_t)frame->stride[0] + (size_t)roi->x;
                for (dx = 0u; dx < roi->width; ++dx) {
                    st->guard_detail_sq += luma_sq_diff_u8(row[dx], next[dx]);
                }
            }
        }
    }
}

static bool luma_primary_too_small(const isp_eval_manifest *manifest, const luma_roi_layout *layout, char *reason,
                                   size_t cap)
{
    size_t r;

    for (r = 0u; r < layout->primary_count; ++r) {
        const isp_eval_roi *roi = &manifest->rois[layout->primary_roi[r]];
        if (roi->width < LUMA_MIN_ROI_SIDE || roi->height < LUMA_MIN_ROI_SIDE) {
            (void)snprintf(reason, cap, "primary_too_small:roi=%s:need_min_3x3_luma", roi->name);
            reason[cap - 1u] = '\0';
            return true;
        }
    }
    return false;
}

isp_eval_status isp_eval_eval_luma_nr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                      isp_eval_error *err)
{
    luma_metric_ptrs metrics;
    isp_eval_pair_reader reader;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    const isp_eval_manifest *manifest;
    luma_roi_layout layout;
    luma_arm_stats stats_a;
    luma_arm_stats stats_b;
    uint32_t warmup_seen = 0u;
    uint32_t scoring_seen = 0u;
    bool processed = false;
    bool failed = false;
    char fail_reason[ISP_EVAL_REASON_MAX];
    double guard_edges = 0.0;
    double primary_noise_a;
    double primary_noise_b;
    double primary_tex_a;
    double primary_tex_b;
    double primary_mean_a;
    double primary_mean_b;
    double primary_clipped_a;
    double primary_clipped_b;
    double guard_detail_a = 0.0;
    double guard_detail_b = 0.0;
    double primary_mean_delta;
    bool guard_present;
    bool guard_evidence_valid;
    bool mean_shift;
    bool detail_cost = false;
    bool any_cost;
    isp_eval_outcome base_outcome;
    double detail_loss_rel = 0.0;
    char note[ISP_EVAL_REASON_MAX];
    size_t note_used = 0u;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_LUMA_NR);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (!luma_add_metrics(out, &metrics)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add luma_nr metrics");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        luma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }

    manifest = input->manifest;
    if (manifest == NULL) {
        return luma_finish_unverified(out, &metrics, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        luma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_format:expected_nv12:got=%s",
                       isp_eval_pixel_format_name(info.format));
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (manifest->frame_count != 1u) {
        (void)snprintf(fail_reason, sizeof(fail_reason), "unsupported_frame_count:expected_1:got=%lu",
                       (unsigned long)manifest->frame_count);
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (!luma_build_layout(manifest, &layout)) {
        return luma_finish_unverified(out, &metrics, "roi_layout_invalid", err);
    }
    if (luma_primary_too_small(manifest, &layout, fail_reason, sizeof(fail_reason))) {
        return luma_finish_unverified(out, &metrics, fail_reason, err);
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
            luma_copy_reason(fail_reason, sizeof(fail_reason), &local_err, isp_eval_status_name(status));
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

        luma_primary_stats_arm(&frame.a, manifest, &layout, &stats_a);
        luma_primary_stats_arm(&frame.b, manifest, &layout, &stats_b);
        luma_guard_stats_arm(&frame.a, manifest, &layout, &stats_a);
        luma_guard_stats_arm(&frame.b, manifest, &layout, &stats_b);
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
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }

    primary_noise_a = stats_a.primary_denom > 0.0 ? sqrt(stats_a.primary_sse / stats_a.primary_denom) : 0.0;
    primary_noise_b = stats_b.primary_denom > 0.0 ? sqrt(stats_b.primary_sse / stats_b.primary_denom) : 0.0;
    primary_tex_a = stats_a.primary_tex_edges > 0.0 ? stats_a.primary_tex_sum / stats_a.primary_tex_edges : 0.0;
    primary_tex_b = stats_b.primary_tex_edges > 0.0 ? stats_b.primary_tex_sum / stats_b.primary_tex_edges : 0.0;
    primary_mean_a = stats_a.primary_pixels > 0.0 ? stats_a.primary_mean_sum / stats_a.primary_pixels : 0.0;
    primary_mean_b = stats_b.primary_pixels > 0.0 ? stats_b.primary_mean_sum / stats_b.primary_pixels : 0.0;
    primary_clipped_a = stats_a.primary_pixels > 0.0 ? stats_a.primary_clipped / stats_a.primary_pixels : 0.0;
    primary_clipped_b = stats_b.primary_pixels > 0.0 ? stats_b.primary_clipped / stats_b.primary_pixels : 0.0;

    guard_present = layout.guard_count > 0u && layout.guard_pixels > 0u;
    guard_edges = luma_guard_edge_count(manifest, &layout);
    if (guard_edges > 0.0) {
        guard_detail_a = sqrt(stats_a.guard_detail_sq / guard_edges);
        guard_detail_b = sqrt(stats_b.guard_detail_sq / guard_edges);
    }

    /* Flat-region anomaly checks (before any score is computed). */
    if (primary_clipped_a > LUMA_CLIP_FRACTION_MAX || primary_clipped_b > LUMA_CLIP_FRACTION_MAX) {
        double worst = primary_clipped_a > primary_clipped_b ? primary_clipped_a : primary_clipped_b;
        (void)snprintf(fail_reason, sizeof(fail_reason), "primary_clipped:clipped_fraction=%.3f>0.50", worst);
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }
    if (primary_tex_a > LUMA_FLAT_TEXTURE_MAX || primary_tex_b > LUMA_FLAT_TEXTURE_MAX) {
        double worst = primary_tex_a > primary_tex_b ? primary_tex_a : primary_tex_b;
        (void)snprintf(fail_reason, sizeof(fail_reason), "primary_not_flat:spatial_texture=%.2f>%.1f Y code",
                       worst, LUMA_FLAT_TEXTURE_MAX);
        return luma_finish_unverified(out, &metrics, fail_reason, err);
    }

    guard_evidence_valid = guard_present && guard_edges > 0.0 && guard_detail_a >= LUMA_GUARD_DETAIL_MIN_BASE;
    if (guard_present && guard_detail_a > 0.0) {
        double loss = guard_detail_a - guard_detail_b;
        if (loss > 0.0) {
            detail_loss_rel = loss / guard_detail_a;
            if (guard_evidence_valid && loss >= LUMA_GUARD_DETAIL_LOSS_ABS &&
                detail_loss_rel >= LUMA_GUARD_DETAIL_LOSS_REL) {
                detail_cost = true;
            }
        }
    }

    primary_mean_delta = primary_mean_b - primary_mean_a;
    mean_shift = luma_abs_double(primary_mean_delta) > LUMA_PRIMARY_MEAN_SHIFT_MAX;
    any_cost = mean_shift || detail_cost;

    if (primary_noise_a <= LUMA_ZERO_BASELINE_NOISE) {
        if (primary_noise_b - primary_noise_a >= LUMA_TARGET_MIN_ABS_DELTA) {
            base_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    } else if (primary_noise_a - primary_noise_b >= LUMA_TARGET_MIN_ABS_DELTA &&
               (primary_noise_a - primary_noise_b) / primary_noise_a >= LUMA_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (primary_noise_b - primary_noise_a >= LUMA_TARGET_MIN_ABS_DELTA &&
               (primary_noise_b - primary_noise_a) / primary_noise_a >= LUMA_TARGET_MIN_REL_DELTA) {
        base_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else {
        base_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    isp_eval_metric_set_valid(metrics.primary_noise, primary_noise_a, primary_noise_b);
    isp_eval_metric_set_valid(metrics.primary_texture, primary_tex_a, primary_tex_b);
    isp_eval_metric_set_valid(metrics.primary_mean, primary_mean_a, primary_mean_b);
    isp_eval_metric_set_valid(metrics.primary_clipped, primary_clipped_a, primary_clipped_b);
    if (!guard_present) {
        isp_eval_metric_set_invalid(metrics.guard_detail, "missing_roi:guard");
    } else if (!guard_evidence_valid) {
        isp_eval_metric_set_invalid(metrics.guard_detail, "no_texture_evidence");
    } else {
        isp_eval_metric_set_valid(metrics.guard_detail, guard_detail_a, guard_detail_b);
    }

    note[0] = '\0';
    note_used = 0u;
    if (any_cost) {
        luma_note_appendf(note, sizeof(note), &note_used, "side_effect_cost:");
        if (mean_shift) {
            luma_note_appendf(note, sizeof(note), &note_used, " primary_mean_shift=%.2f Y code (%s);",
                              primary_mean_delta, primary_mean_delta < 0.0 ? "darkened" : "brightened");
        }
        if (detail_cost) {
            luma_note_appendf(note, sizeof(note), &note_used, " guard_detail_loss=%.1f%%(A=%.2f B=%.2f);",
                              detail_loss_rel * 100.0, guard_detail_a, guard_detail_b);
        }
        if (!guard_present) {
            luma_note_appendf(note, sizeof(note), &note_used, " missing_guard_roi:detail_unmeasured;");
        } else if (!guard_evidence_valid) {
            luma_note_appendf(note, sizeof(note), &note_used, " guard_texture_unmeasured:no_texture_evidence;");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    } else if (!guard_present) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "missing_roi:guard; over-blur/texture detail not assessed (not clean)");
    } else if (!guard_evidence_valid) {
        isp_eval_module_result_set_side_effect(
            out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
            "no_texture_evidence: guard detail below empirical threshold; over-blur not assessed (not clean)");
    } else {
        luma_note_appendf(note, sizeof(note), &note_used,
                          "texture_present: detail_loss=%.1f%%(<20%%); primary_mean_shift=%.2f(<=2.0 Y code)",
                          detail_loss_rel * 100.0, primary_mean_delta);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    }

    out->target_outcome = base_outcome;
    if (base_outcome == ISP_EVAL_OUTCOME_IMPROVED && mean_shift) {
        isp_eval_module_result_set_unverified(out, "anti_misjudgment:primary_mean_shift");
    }
    return isp_eval_module_result_finalize(out, err);
}
