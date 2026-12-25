#include "hdrwdr_internal.h"

#include <stdio.h>
#include <string.h>

double hdrwdr_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double combined_threshold(double a, double abs_eps, double rel_eps)
{
    double rel = rel_eps * hdrwdr_abs(a);
    return rel > abs_eps ? rel : abs_eps;
}

bool hdrwdr_is_improved_higher(double a, double b, double abs_eps, double rel_eps)
{
    return (b - a) >= combined_threshold(a, abs_eps, rel_eps);
}

bool hdrwdr_is_degraded_higher(double a, double b, double abs_eps, double rel_eps)
{
    return (a - b) >= combined_threshold(a, abs_eps, rel_eps);
}

bool hdrwdr_is_cost_lower(double a, double b, double abs_eps, double rel_eps)
{
    return (b - a) >= combined_threshold(a, abs_eps, rel_eps);
}

bool hdrwdr_is_guard_deviation(double a, double b)
{
    double diff = hdrwdr_abs(b - a);
    double ref = hdrwdr_abs(a) > hdrwdr_abs(b) ? hdrwdr_abs(a) : hdrwdr_abs(b);
    double need = HDRWDR_GUARD_DEV_REL * ref;
    if (need < HDRWDR_GUARD_DEV_ABS) {
        need = HDRWDR_GUARD_DEV_ABS;
    }
    return diff >= need;
}

bool hdrwdr_improvement_noise_contaminated(double a, double b, double noise_a, double noise_b, double factor)
{
    double noise_delta = noise_b - noise_a;
    if (noise_delta <= 0.0) {
        return false;
    }
    return (b - a) <= factor * noise_delta;
}

isp_eval_metric_result *hdrwdr_add_metric(isp_eval_module_result *out, const char *id, const char *label,
                                          isp_eval_metric_role role, isp_eval_metric_direction direction,
                                          const char *unit)
{
    return isp_eval_module_result_add_metric(out, id, label, role, direction, unit);
}

isp_eval_status hdrwdr_finish(isp_eval_module_result *out, isp_eval_error *err)
{
    return isp_eval_module_result_finalize(out, err);
}

static void frame_floor_ceiling(const isp_eval_frame_view *frame, uint32_t *floor_out, uint32_t *ceiling_out)
{
    if (frame->range == ISP_EVAL_RANGE_LIMITED) {
        *floor_out = 16u;
        *ceiling_out = 235u;
    } else {
        *floor_out = 0u;
        *ceiling_out = 255u;
    }
}

static uint32_t clamp_block_count(uint32_t roi_extent)
{
    uint32_t blocks;

    if (roi_extent <= 1u) {
        return 1u;
    }
    blocks = roi_extent / 4u;
    if (blocks < 2u) {
        blocks = 2u; /* keeps at least 2x2 blocks for tiny ROIs */
    }
    if (blocks > roi_extent) {
        blocks = roi_extent;
    }
    if (blocks > HDRWDR_MAX_BLOCK_COLS) {
        blocks = HDRWDR_MAX_BLOCK_COLS;
    }
    return blocks;
}

static uint32_t histogram_percentile(const uint64_t hist[256], uint64_t total, double fraction)
{
    double target = fraction * (double)total;
    uint64_t cumulative = 0;
    uint32_t i;

    if (target < 1.0) {
        target = 1.0;
    }
    for (i = 0; i < 256u; ++i) {
        cumulative += hist[i];
        if ((double)cumulative >= target) {
            return i;
        }
    }
    return 255u;
}

static uint32_t noise_histogram_percentile(const uint64_t hist[511], uint64_t total, double fraction)
{
    double target = fraction * (double)total;
    uint64_t cumulative = 0;
    uint32_t i;

    if (target < 1.0) {
        target = 1.0;
    }
    for (i = 0; i < 511u; ++i) {
        cumulative += hist[i];
        if ((double)cumulative >= target) {
            return i;
        }
    }
    return 510u;
}

bool hdrwdr_roi_stats_compute(const isp_eval_frame_view *frame, const isp_eval_roi *roi, hdrwdr_roi_stats *out)
{
    uint32_t black_floor;
    uint32_t white_ceiling;
    uint32_t nx;
    uint32_t ny;
    uint32_t bx;
    uint32_t by;
    uint64_t hist[256];
    uint64_t noise_hist[511];
    double row_even[HDRWDR_MAX_BLOCK_COLS];
    double row_odd[HDRWDR_MAX_BLOCK_COLS];
    double *prev_row = row_even;
    double *curr_row = row_odd;
    double *swap_row;
    double contrast_sum = 0.0;
    uint64_t contrast_pairs = 0;
    uint64_t total_pixels = 0;
    uint64_t crush_count = 0;
    uint64_t clip_count = 0;
    uint64_t total_blocks;
    const uint8_t *yplane;

    if (frame == NULL || roi == NULL || out == NULL) {
        return false;
    }
    if (frame->format != ISP_EVAL_PIX_NV12 || frame->data[0] == NULL || frame->width == 0 || frame->height == 0) {
        return false;
    }
    if (roi->width == 0 || roi->height == 0) {
        return false;
    }
    if ((uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)frame->width ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)frame->height) {
        return false;
    }
    if (frame->stride[0] < frame->width) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    memset(hist, 0, sizeof(hist));
    memset(noise_hist, 0, sizeof(noise_hist));
    frame_floor_ceiling(frame, &black_floor, &white_ceiling);

    nx = clamp_block_count(roi->width);
    ny = clamp_block_count(roi->height);
    yplane = frame->data[0];

    for (by = 0; by < ny; ++by) {
        uint32_t y0 = roi->y + (uint32_t)(((uint64_t)by * roi->height) / ny);
        uint32_t y1 = roi->y + (uint32_t)(((uint64_t)(by + 1u) * roi->height) / ny);
        if (y1 <= y0) {
            y1 = y0 + 1u;
        }
        for (bx = 0; bx < nx; ++bx) {
            uint32_t x0 = roi->x + (uint32_t)(((uint64_t)bx * roi->width) / nx);
            uint32_t x1 = roi->x + (uint32_t)(((uint64_t)(bx + 1u) * roi->width) / nx);
            uint64_t sum = 0;
            uint64_t count = 0;
            double mean;
            double bin_f;
            uint32_t bin;
            uint32_t x;
            uint32_t yy;

            if (x1 <= x0) {
                x1 = x0 + 1u;
            }
            for (yy = y0; yy < y1; ++yy) {
                const uint8_t *row = yplane + (size_t)yy * (size_t)frame->stride[0];
                for (x = x0; x < x1; ++x) {
                    uint8_t v = row[x];
                    sum += (uint64_t)v;
                    ++count;
                    if ((uint32_t)v >= white_ceiling) {
                        ++clip_count;
                    }
                    if ((uint32_t)v <= black_floor) {
                        ++crush_count;
                    }
                }
            }
            if (count == 0) {
                return false;
            }
            mean = (double)sum / (double)count;
            total_pixels += count;
            curr_row[bx] = mean;
            bin_f = mean + 0.5;
            if (bin_f <= 0.0) {
                bin = 0u;
            } else if (bin_f >= 255.0) {
                bin = 255u;
            } else {
                bin = (uint32_t)bin_f;
            }
            ++hist[bin];
        }

        for (bx = 0; bx + 1u < nx; ++bx) {
            contrast_sum += hdrwdr_abs(curr_row[bx + 1u] - curr_row[bx]);
            ++contrast_pairs;
        }
        if (by > 0) {
            for (bx = 0; bx < nx; ++bx) {
                contrast_sum += hdrwdr_abs(curr_row[bx] - prev_row[bx]);
                ++contrast_pairs;
            }
        }
        swap_row = prev_row;
        prev_row = curr_row;
        curr_row = swap_row;
    }

    total_blocks = (uint64_t)nx * (uint64_t)ny;
    out->local_contrast = contrast_pairs > 0 ? contrast_sum / (double)contrast_pairs : 0.0;
    out->gradation_span = (double)histogram_percentile(hist, total_blocks, 0.90) -
                          (double)histogram_percentile(hist, total_blocks, 0.10);
    if (roi->width >= 3u) {
        uint64_t noise_samples = 0;
        uint32_t ry;
        uint32_t rx;

        for (ry = roi->y; ry < roi->y + roi->height; ++ry) {
            const uint8_t *row = yplane + (size_t)ry * (size_t)frame->stride[0];
            for (rx = roi->x + 1u; rx + 1u < roi->x + roi->width; ++rx) {
                int second = 2 * (int)row[rx] - (int)row[rx - 1u] - (int)row[rx + 1u];
                uint32_t mag = (uint32_t)(second < 0 ? -second : second);
                /* 1-code dead zone suppresses integer-quantized smooth ramps. */
                mag = mag > 1u ? mag - 1u : 0u;
                ++noise_hist[mag];
                ++noise_samples;
            }
        }
        out->noise = noise_samples > 0 ? (double)noise_histogram_percentile(noise_hist, noise_samples, 0.25) : 0.0;
    } else {
        out->noise = 0.0;
    }
    out->crush_fraction = total_pixels > 0 ? (double)crush_count / (double)total_pixels : 0.0;
    out->clip_fraction = total_pixels > 0 ? (double)clip_count / (double)total_pixels : 0.0;
    return true;
}

static isp_eval_status set_unverified_result(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    isp_eval_module_result_set_unverified(out, reason);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                                           "side effects not measured: required input missing or unsupported");
    return isp_eval_module_result_finalize(out, err);
}

static bool roi_usable_for_frames(const isp_eval_frame_view *a, const isp_eval_frame_view *b, const isp_eval_roi *roi)
{
    if ((uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)a->width ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)a->height) {
        return false;
    }
    if ((uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)b->width ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)b->height) {
        return false;
    }
    return true;
}

static const isp_eval_roi *select_guard_roi(const isp_eval_manifest *manifest)
{
    const isp_eval_roi *first_guard = NULL;
    size_t i;

    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        if (roi->role != ISP_EVAL_ROI_GUARD) {
            continue;
        }
        if (strcmp(roi->name, "halo") == 0) {
            return roi;
        }
        if (first_guard == NULL) {
            first_guard = roi;
        }
    }
    return first_guard;
}

isp_eval_status hdrwdr_prepare(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_module module,
                               hdrwdr_ctx *ctx, isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *dark;
    const isp_eval_roi *bright;
    const isp_eval_roi *guard;
    char message[ISP_EVAL_REASON_MAX];

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out result is null");
    }
    isp_eval_module_result_init(out, module);
    if (ctx == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "internal context is null");
    }
    memset(ctx, 0, sizeof(*ctx));
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        return set_unverified_result(out,
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status),
                                     err);
    }
    manifest = input->manifest;
    ctx->manifest = manifest;

    /* HDR/WDR compare one exposure group; empty provenance is not usable. */
    if (manifest->exposure_group[0] == '\0') {
        return set_unverified_result(out, "missing_exposure_source", err);
    }

    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        (void)snprintf(message, sizeof(message),
                       "unsupported_sequence: HDR/WDR single-frame mode requires frame_count=1 and warmup_frames=0 "
                       "(got frame_count=%lu warmup_frames=%lu)",
                       (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return set_unverified_result(out, message, err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
    if (status != ISP_EVAL_OK) {
        return set_unverified_result(out,
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status),
                                     err);
    }

    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12) {
        (void)snprintf(message, sizeof(message), "unsupported_format:%s",
                       isp_eval_pixel_format_name(pair.a.format));
        return set_unverified_result(out, message, err);
    }

    dark = isp_eval_manifest_find_roi(manifest, "dark");
    if (dark == NULL) {
        return set_unverified_result(out, "missing_roi:dark", err);
    }
    if (dark->role != ISP_EVAL_ROI_PRIMARY) {
        return set_unverified_result(out, "roi_not_primary:dark", err);
    }
    bright = isp_eval_manifest_find_roi(manifest, "bright");
    if (bright == NULL) {
        return set_unverified_result(out, "missing_roi:bright", err);
    }
    if (bright->role != ISP_EVAL_ROI_PRIMARY) {
        return set_unverified_result(out, "roi_not_primary:bright", err);
    }
    guard = select_guard_roi(manifest);

    if (!roi_usable_for_frames(&pair.a, &pair.b, dark)) {
        return set_unverified_result(out, "invalid_roi:dark", err);
    }
    if (!roi_usable_for_frames(&pair.a, &pair.b, bright)) {
        return set_unverified_result(out, "invalid_roi:bright", err);
    }
    if (guard != NULL && !roi_usable_for_frames(&pair.a, &pair.b, guard)) {
        return set_unverified_result(out, "invalid_roi:guard", err);
    }

    if (!hdrwdr_roi_stats_compute(&pair.a, dark, &ctx->a_dark) ||
        !hdrwdr_roi_stats_compute(&pair.b, dark, &ctx->b_dark)) {
        return set_unverified_result(out, "invalid_roi:dark", err);
    }
    if (!hdrwdr_roi_stats_compute(&pair.a, bright, &ctx->a_bright) ||
        !hdrwdr_roi_stats_compute(&pair.b, bright, &ctx->b_bright)) {
        return set_unverified_result(out, "invalid_roi:bright", err);
    }
    if (guard != NULL) {
        if (!hdrwdr_roi_stats_compute(&pair.a, guard, &ctx->a_guard) ||
            !hdrwdr_roi_stats_compute(&pair.b, guard, &ctx->b_guard)) {
            return set_unverified_result(out, "invalid_roi:guard", err);
        }
        ctx->has_guard = true;
    }

    ctx->dark_roi = dark;
    ctx->bright_roi = bright;
    ctx->guard_roi = guard;
    ctx->ready = true;
    return ISP_EVAL_OK;
}
