/*
 * W5 ALSC (Auto Lens Shading Correction) output-effect evaluator.
 *
 * Measures flat-field A/B output frames (NV12 or RGB24/PPM) only. It never
 * inspects or infers internal RAW data, lens shading tables or gain grids.
 * All pixel statistics are computed on the frozen RGB8 conversion of the
 * ISP output frames (isp_eval_frame_to_rgb8), so NV12 limited/full range and
 * PPM inputs share one full-scale 0..255 code domain.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Empirical thresholds; documented in docs/alsc.md. */
#define ALSC_NEAR_BLACK_LUMA_CODE 16.0
#define ALSC_SATURATED_CLIP_FRACTION 0.05
#define ALSC_SATURATED_MEAN_LUMA_CODE 245.0
#define ALSC_HIGHLIGHT_CODE 250
#define ALSC_DEV_SIGNIFICANCE_PP 1.0
#define ALSC_CENTER_DARKEN_TOL_PCT 5.0
#define ALSC_HIGHLIGHT_CLIP_INCREASE_PP 5.0
#define ALSC_OVERCOMP_COST_PCT 3.0
#define ALSC_OVERCOMP_COST_DELTA_PCT 1.0
#define ALSC_COLOR_CAST_COST_DELTA_CODE 1.5
#define ALSC_NOISE_ABS_DELTA_CODE 1.5
#define ALSC_NOISE_REL_RATIO 1.25
#define ALSC_NOISE_REL_MIN_DELTA_CODE 0.75
#define ALSC_CLIP_CHUNK_ROWS 32u

enum {
    ROI_CENTER = 0,
    ROI_CORNER_TL = 1,
    ROI_CORNER_TR = 2,
    ROI_CORNER_BL = 3,
    ROI_CORNER_BR = 4,
    ROI_COUNT = 5
};

static const char *const k_required_roi_names[ROI_COUNT] = {
    "center", "corner_tl", "corner_tr", "corner_bl", "corner_br"
};

enum {
    M_WORST_DEV = 0,
    M_WORST_DARK = 1,
    M_WORST_OVERCOMP = 2,
    M_COLOR_CAST = 3,
    M_CORNER_NOISE = 4,
    M_CENTER_LUMA = 5,
    M_HIGHLIGHT_CLIP = 6,
    METRIC_COUNT = 7
};

typedef struct alsc_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} alsc_metric_desc;

static const alsc_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "alsc_worst_corner_dev_pct", "worst corner output luma deviation vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "alsc_worst_dark_corner_pct", "worst corner output darkening vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "alsc_worst_overcomp_pct", "worst corner output over-compensation vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "alsc_corner_color_cast", "worst corner output color cast vs center", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "chroma code" },
    { "alsc_corner_spatial_noise", "worst corner output spatial luma noise", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "luma code" },
    { "alsc_center_luma", "center ROI mean output luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
      "luma code" },
    { "alsc_highlight_clip_pct", "output frame highlight-clipped pixels", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" }
};

typedef struct alsc_roi_stats {
    double mean_luma;
    double mean_cb;
    double mean_cr;
    double noise_luma;
    double clip_fraction;
    bool noise_measurable;
} alsc_roi_stats;

typedef struct alsc_arm_stats {
    alsc_roi_stats roi[ROI_COUNT];
    double frame_clip_fraction;
} alsc_arm_stats;

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
}

static void fmt_text(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (buf == NULL || cap == 0) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    buf[cap - 1] = '\0';
}

static void append_note(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (buf == NULL || cap == 0 || len == NULL || *len >= cap - 1u) {
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (written < 0) {
        return;
    }
    if ((size_t)written >= cap - *len) {
        *len = cap - 1u;
    } else {
        *len += (size_t)written;
    }
}

static double dabs(double v)
{
    return v < 0.0 ? -v : v;
}

/* Small Newton iteration sqrt so the module stays libm-free like core. */
static double alsc_sqrt(double value)
{
    double x;
    int i;

    if (!(value > 0.0)) {
        return 0.0;
    }
    x = value > 1.0 ? value : 1.0;
    for (i = 0; i < 60; ++i) {
        double next = 0.5 * (x + value / x);
        if (next == x) {
            break;
        }
        x = next;
    }
    return x;
}

/* Rec.709 luma on full-scale 0..255 RGB8 output codes. */
static double luma_from_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return 0.2126 * (double)r + 0.7152 * (double)g + 0.0722 * (double)b;
}

/* Full-range BT.601-like RGB-derived chroma (neutral gray -> 128, 128). */
static void chroma_from_rgb(uint8_t r, uint8_t g, uint8_t b, double *cb, double *cr)
{
    double rd = (double)r;
    double gd = (double)g;
    double bd = (double)b;

    *cb = 128.0 - 0.168736 * rd - 0.331264 * gd + 0.5 * bd;
    *cr = 128.0 + 0.5 * rd - 0.418688 * gd - 0.081312 * bd;
}

static isp_eval_status compute_roi_stats(const uint8_t *rgb, uint32_t width, uint32_t height, alsc_roi_stats *out,
                                         isp_eval_error *err)
{
    double *row_a;
    double *row_b;
    double *prev;
    double *cur;
    double sum_luma = 0.0;
    double sum_cb = 0.0;
    double sum_cr = 0.0;
    double sq_diff = 0.0;
    uint64_t pair_count = 0;
    uint64_t clip_count = 0;
    uint64_t pixel_count;
    uint32_t x;
    uint32_t y;

    row_a = (double *)malloc((size_t)width * sizeof(double));
    row_b = (double *)malloc((size_t)width * sizeof(double));
    if (row_a == NULL || row_b == NULL) {
        free(row_a);
        free(row_b);
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for alsc row buffers");
    }
    prev = row_a;
    cur = row_b;

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            const uint8_t *p = rgb + ((size_t)y * (size_t)width + (size_t)x) * 3u;
            uint8_t r = p[0];
            uint8_t g = p[1];
            uint8_t b = p[2];
            double l = luma_from_rgb(r, g, b);
            double cb;
            double cr;
            uint8_t mx;

            chroma_from_rgb(r, g, b, &cb, &cr);
            sum_luma += l;
            sum_cb += cb;
            sum_cr += cr;

            mx = r > g ? r : g;
            if (b > mx) {
                mx = b;
            }
            if ((int)mx >= ALSC_HIGHLIGHT_CODE) {
                ++clip_count;
            }

            if (x > 0) {
                double d = l - cur[x - 1];
                sq_diff += d * d;
                ++pair_count;
            }
            if (y > 0) {
                double d = l - prev[x];
                sq_diff += d * d;
                ++pair_count;
            }
            cur[x] = l;
        }
        {
            double *tmp = prev;
            prev = cur;
            cur = tmp;
        }
    }

    pixel_count = (uint64_t)width * (uint64_t)height;
    out->mean_luma = sum_luma / (double)pixel_count;
    out->mean_cb = sum_cb / (double)pixel_count;
    out->mean_cr = sum_cr / (double)pixel_count;
    out->clip_fraction = (double)clip_count / (double)pixel_count;
    if (pair_count > 0) {
        out->noise_measurable = true;
        out->noise_luma = alsc_sqrt(sq_diff / (2.0 * (double)pair_count));
    } else {
        out->noise_measurable = false;
        out->noise_luma = 0.0;
    }

    free(row_a);
    free(row_b);
    return ISP_EVAL_OK;
}

static isp_eval_status measure_frame_clip(const isp_eval_frame_view *frame, double *out_fraction,
                                          char *invalid_reason, size_t reason_cap, isp_eval_error *err)
{
    uint32_t chunk_rows;
    uint64_t need_bytes;
    uint8_t *buf;
    uint64_t clipped = 0;
    uint64_t total_pixels;
    uint32_t y;

    *out_fraction = 0.0;
    if (frame->width > 0xFFFFFFFFu / 3u) {
        fmt_text(invalid_reason, reason_cap, "frame_too_wide:%lu", (unsigned long)frame->width);
        return ISP_EVAL_OK;
    }
    chunk_rows = frame->height < ALSC_CLIP_CHUNK_ROWS ? frame->height : ALSC_CLIP_CHUNK_ROWS;
    need_bytes = (uint64_t)frame->width * 3u * (uint64_t)chunk_rows;
    if (need_bytes > (uint64_t)SIZE_MAX) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "frame chunk size overflow");
    }
    buf = (uint8_t *)malloc((size_t)need_bytes);
    if (buf == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for alsc scan buffer");
    }

    for (y = 0; y < frame->height; y += chunk_rows) {
        uint32_t rows = frame->height - y < chunk_rows ? frame->height - y : chunk_rows;
        isp_eval_error local_err;
        isp_eval_status status;
        uint32_t row;
        uint32_t x;

        isp_eval_error_clear(&local_err);
        status = isp_eval_frame_to_rgb8(frame, 0, y, frame->width, rows, buf, frame->width * 3u, &local_err);
        if (status != ISP_EVAL_OK) {
            fmt_text(invalid_reason, reason_cap, "frame_convert_failed:%s",
                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            free(buf);
            return ISP_EVAL_OK;
        }
        for (row = 0; row < rows; ++row) {
            const uint8_t *p = buf + (size_t)row * (size_t)frame->width * 3u;
            for (x = 0; x < frame->width; ++x) {
                uint8_t r = p[x * 3u];
                uint8_t g = p[x * 3u + 1u];
                uint8_t b = p[x * 3u + 2u];
                uint8_t mx = r > g ? r : g;
                if (b > mx) {
                    mx = b;
                }
                if ((int)mx >= ALSC_HIGHLIGHT_CODE) {
                    ++clipped;
                }
            }
        }
    }

    total_pixels = (uint64_t)frame->width * (uint64_t)frame->height;
    *out_fraction = (double)clipped / (double)total_pixels;
    free(buf);
    return ISP_EVAL_OK;
}

static isp_eval_status measure_arm(const isp_eval_frame_view *frame, const isp_eval_roi *const rois[ROI_COUNT],
                                   const char *arm_name, alsc_arm_stats *out, char *invalid_reason, size_t reason_cap,
                                   isp_eval_error *err)
{
    uint64_t max_pixels = 0;
    uint64_t max_bytes;
    uint8_t *buf;
    size_t i;

    memset(out, 0, sizeof(*out));
    invalid_reason[0] = '\0';

    if (frame->format != ISP_EVAL_PIX_NV12 && frame->format != ISP_EVAL_PIX_RGB24) {
        fmt_text(invalid_reason, reason_cap, "unsupported_format:%s:%s", isp_eval_pixel_format_name(frame->format),
                 arm_name);
        return ISP_EVAL_OK;
    }

    for (i = 0; i < ROI_COUNT; ++i) {
        uint64_t px = (uint64_t)rois[i]->width * (uint64_t)rois[i]->height;
        if (px > max_pixels) {
            max_pixels = px;
        }
    }
    max_bytes = max_pixels * 3u;
    if (max_bytes > (uint64_t)SIZE_MAX || max_bytes == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "roi buffer size invalid");
    }
    buf = (uint8_t *)malloc((size_t)max_bytes);
    if (buf == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for alsc roi buffer");
    }

    for (i = 0; i < ROI_COUNT; ++i) {
        const isp_eval_roi *roi = rois[i];
        isp_eval_error local_err;
        isp_eval_status status;
        alsc_roi_stats st;

        if (roi->width > 0xFFFFFFFFu / 3u) {
            if (invalid_reason[0] == '\0') {
                fmt_text(invalid_reason, reason_cap, "roi_too_wide:%s:%s", roi->name, arm_name);
            }
            continue;
        }
        memset(&st, 0, sizeof(st));
        isp_eval_error_clear(&local_err);
        status = isp_eval_frame_to_rgb8(frame, roi->x, roi->y, roi->width, roi->height, buf, roi->width * 3u,
                                        &local_err);
        if (status != ISP_EVAL_OK) {
            if (invalid_reason[0] == '\0') {
                fmt_text(invalid_reason, reason_cap, "roi_convert_failed:%s:%s:%s", roi->name, arm_name,
                         local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
            }
            continue;
        }
        status = compute_roi_stats(buf, roi->width, roi->height, &st, &local_err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return isp_eval_error_set(err, status, local_err.message[0] != '\0' ? local_err.message
                                                                                : "roi statistics failed");
        }
        out->roi[i] = st;
        if (invalid_reason[0] == '\0') {
            if (st.mean_luma < ALSC_NEAR_BLACK_LUMA_CODE) {
                fmt_text(invalid_reason, reason_cap, "near_black_roi:%s:%s", k_required_roi_names[i], arm_name);
            } else if (st.clip_fraction >= ALSC_SATURATED_CLIP_FRACTION ||
                       st.mean_luma >= ALSC_SATURATED_MEAN_LUMA_CODE) {
                fmt_text(invalid_reason, reason_cap, "saturated_roi:%s:%s", k_required_roi_names[i], arm_name);
            }
        }
    }
    free(buf);

    if (invalid_reason[0] == '\0') {
        char clip_reason[ISP_EVAL_REASON_MAX];
        isp_eval_status status;

        clip_reason[0] = '\0';
        isp_eval_error_clear(err);
        status = measure_frame_clip(frame, &out->frame_clip_fraction, clip_reason, sizeof(clip_reason), err);
        if (status != ISP_EVAL_OK) {
            return status;
        }
        if (clip_reason[0] != '\0') {
            copy_text(invalid_reason, reason_cap, clip_reason);
        }
    }
    return ISP_EVAL_OK;
}

static bool build_result_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT])
{
    size_t i;

    for (i = 0; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, k_metric_desc[i].id, k_metric_desc[i].label,
                                                     k_metric_desc[i].role, k_metric_desc[i].direction,
                                                     k_metric_desc[i].unit);
        if (slots[i] == NULL) {
            return false;
        }
    }
    return true;
}

static void mark_all_invalid(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                             const char *reason)
{
    char note[ISP_EVAL_REASON_MAX];
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    size_t i;

    for (i = 0; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], text);
    }
    isp_eval_module_result_set_unverified(out, text);
    fmt_text(note, sizeof(note), "not measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
}

static isp_eval_status finish_unverified(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT],
                                         const char *reason, isp_eval_error *err)
{
    mark_all_invalid(out, slots, reason);
    return isp_eval_module_result_finalize(out, err);
}

static void corner_metrics(const alsc_arm_stats *stats, double *worst_dev, double *worst_dark, double *worst_over)
{
    double center = stats->roi[ROI_CENTER].mean_luma;
    double max_dev = 0.0;
    double max_dark = 0.0;
    double max_over = 0.0;
    size_t i;

    for (i = ROI_CORNER_TL; i <= ROI_CORNER_BR; ++i) {
        double signed_dev = (center - stats->roi[i].mean_luma) / center * 100.0;
        if (dabs(signed_dev) > max_dev) {
            max_dev = dabs(signed_dev);
        }
        if (signed_dev > max_dark) {
            max_dark = signed_dev;
        }
        if (-signed_dev > max_over) {
            max_over = -signed_dev;
        }
    }
    *worst_dev = max_dev;
    *worst_dark = max_dark;
    *worst_over = max_over;
}

static double corner_color_cast(const alsc_arm_stats *stats)
{
    const alsc_roi_stats *center = &stats->roi[ROI_CENTER];
    double worst = 0.0;
    size_t i;

    for (i = ROI_CORNER_TL; i <= ROI_CORNER_BR; ++i) {
        double dcb = dabs(stats->roi[i].mean_cb - center->mean_cb);
        double dcr = dabs(stats->roi[i].mean_cr - center->mean_cr);
        double cast = dcb > dcr ? dcb : dcr;
        if (cast > worst) {
            worst = cast;
        }
    }
    return worst;
}

isp_eval_status isp_eval_eval_alsc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                   isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_metric_result *slots[METRIC_COUNT];
    const isp_eval_roi *rois[ROI_COUNT];
    alsc_arm_stats stats_a;
    alsc_arm_stats stats_b;
    char reason[ISP_EVAL_REASON_MAX];
    char reason_a[ISP_EVAL_REASON_MAX];
    char reason_b[ISP_EVAL_REASON_MAX];
    char noise_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t note_len;
    size_t i;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_ALSC);
    for (i = 0; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!build_result_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add alsc metrics");
    }
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        fmt_text(reason, sizeof(reason), "%s",
                 local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return finish_unverified(out, slots, reason, err);
    }

    for (i = 0; i < (size_t)ROI_COUNT; ++i) {
        rois[i] = isp_eval_manifest_find_roi(input->manifest, k_required_roi_names[i]);
        if (rois[i] == NULL) {
            fmt_text(reason, sizeof(reason), "missing_roi:%s", k_required_roi_names[i]);
            return finish_unverified(out, slots, reason, err);
        }
        if (rois[i]->role != ISP_EVAL_ROI_PRIMARY) {
            fmt_text(reason, sizeof(reason), "roi_role_invalid:%s:expected_primary", k_required_roi_names[i]);
            return finish_unverified(out, slots, reason, err);
        }
    }

    if (input->manifest->frame_count != 1u || input->manifest->warmup_frames != 0u) {
        fmt_text(reason, sizeof(reason),
                 "unsupported_sequence:frame_count=%lu:warmup_frames=%lu:alsc_evaluates_single_scoring_frame",
                 (unsigned long)input->manifest->frame_count, (unsigned long)input->manifest->warmup_frames);
        return finish_unverified(out, slots, reason, err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_EOF) {
            copy_text(reason, sizeof(reason), "sequence_eof:no_scoring_frame");
        } else {
            fmt_text(reason, sizeof(reason), "%s",
                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        }
        return finish_unverified(out, slots, reason, err);
    }
    if (pair.is_warmup) {
        return finish_unverified(out, slots, "unsupported_sequence:warmup_frame_not_scoring", err);
    }
    if (pair.a.format != ISP_EVAL_PIX_NV12 && pair.a.format != ISP_EVAL_PIX_RGB24) {
        return finish_unverified(out, slots, "unsupported_format", err);
    }
    if (pair.a.format != pair.b.format) {
        return finish_unverified(out, slots, "ab_mismatch:format", err);
    }

    reason_a[0] = '\0';
    reason_b[0] = '\0';
    memset(&stats_a, 0, sizeof(stats_a));
    memset(&stats_b, 0, sizeof(stats_b));
    isp_eval_error_clear(&local_err);
    status = measure_arm(&pair.a, rois, "arm_a", &stats_a, reason_a, sizeof(reason_a), &local_err);
    if (status != ISP_EVAL_OK) {
        copy_text(reason, sizeof(reason), local_err.message[0] != '\0' ? local_err.message
                                                                       : isp_eval_status_name(status));
        mark_all_invalid(out, slots, reason);
        return isp_eval_error_set(err, status, reason);
    }
    isp_eval_error_clear(&local_err);
    status = measure_arm(&pair.b, rois, "arm_b", &stats_b, reason_b, sizeof(reason_b), &local_err);
    if (status != ISP_EVAL_OK) {
        copy_text(reason, sizeof(reason), local_err.message[0] != '\0' ? local_err.message
                                                                       : isp_eval_status_name(status));
        mark_all_invalid(out, slots, reason);
        return isp_eval_error_set(err, status, reason);
    }
    if (reason_a[0] != '\0') {
        return finish_unverified(out, slots, reason_a, err);
    }
    if (reason_b[0] != '\0') {
        return finish_unverified(out, slots, reason_b, err);
    }

    {
        double center_a = stats_a.roi[ROI_CENTER].mean_luma;
        double center_b = stats_b.roi[ROI_CENTER].mean_luma;
        double worst_dev_a;
        double worst_dev_b;
        double worst_dark_a;
        double worst_dark_b;
        double worst_over_a;
        double worst_over_b;
        double cast_a;
        double cast_b;
        double noise_a = 0.0;
        double noise_b = 0.0;
        double clip_a_pct;
        double clip_b_pct;
        double center_shift_pct;
        double clip_delta_pp;
        double noise_delta;
        bool noise_ok = true;
        const char *noise_bad_roi = NULL;
        bool guard_center;
        bool guard_clip;
        bool over_cost;
        bool cast_cost;
        bool noise_cost = false;
        bool any_cost;
        isp_eval_outcome outcome;

        corner_metrics(&stats_a, &worst_dev_a, &worst_dark_a, &worst_over_a);
        corner_metrics(&stats_b, &worst_dev_b, &worst_dark_b, &worst_over_b);
        cast_a = corner_color_cast(&stats_a);
        cast_b = corner_color_cast(&stats_b);

        for (i = ROI_CORNER_TL; i <= ROI_CORNER_BR; ++i) {
            if (!stats_a.roi[i].noise_measurable || !stats_b.roi[i].noise_measurable) {
                noise_ok = false;
                noise_bad_roi = k_required_roi_names[i];
                break;
            }
        }
        if (noise_ok) {
            for (i = ROI_CORNER_TL; i <= ROI_CORNER_BR; ++i) {
                if (stats_a.roi[i].noise_luma > noise_a) {
                    noise_a = stats_a.roi[i].noise_luma;
                }
                if (stats_b.roi[i].noise_luma > noise_b) {
                    noise_b = stats_b.roi[i].noise_luma;
                }
            }
        }

        clip_a_pct = stats_a.frame_clip_fraction * 100.0;
        clip_b_pct = stats_b.frame_clip_fraction * 100.0;
        center_shift_pct = (center_b - center_a) / center_a * 100.0;
        clip_delta_pp = clip_b_pct - clip_a_pct;

        isp_eval_metric_set_valid(slots[M_WORST_DEV], worst_dev_a, worst_dev_b);
        isp_eval_metric_set_valid(slots[M_WORST_DARK], worst_dark_a, worst_dark_b);
        isp_eval_metric_set_valid(slots[M_WORST_OVERCOMP], worst_over_a, worst_over_b);
        isp_eval_metric_set_valid(slots[M_COLOR_CAST], cast_a, cast_b);
        if (noise_ok) {
            isp_eval_metric_set_valid(slots[M_CORNER_NOISE], noise_a, noise_b);
        } else {
            fmt_text(noise_reason, sizeof(noise_reason), "noise_unmeasurable:roi_too_small:%s", noise_bad_roi);
            isp_eval_metric_set_invalid(slots[M_CORNER_NOISE], noise_reason);
        }
        isp_eval_metric_set_valid(slots[M_CENTER_LUMA], center_a, center_b);
        isp_eval_metric_set_valid(slots[M_HIGHLIGHT_CLIP], clip_a_pct, clip_b_pct);

        guard_center = center_shift_pct <= -ALSC_CENTER_DARKEN_TOL_PCT;
        guard_clip = clip_delta_pp >= ALSC_HIGHLIGHT_CLIP_INCREASE_PP;
        over_cost = (worst_over_b >= ALSC_OVERCOMP_COST_PCT &&
                     worst_over_b >= worst_over_a + ALSC_OVERCOMP_COST_DELTA_PCT);
        cast_cost = cast_b >= cast_a + ALSC_COLOR_CAST_COST_DELTA_CODE;
        if (noise_ok) {
            noise_delta = noise_b - noise_a;
            if (noise_delta >= ALSC_NOISE_ABS_DELTA_CODE) {
                noise_cost = true;
            } else if (noise_b >= noise_a * ALSC_NOISE_REL_RATIO &&
                       noise_delta >= ALSC_NOISE_REL_MIN_DELTA_CODE) {
                noise_cost = true;
            }
        }
        any_cost = guard_center || guard_clip || over_cost || cast_cost || noise_cost;

        if (guard_center || guard_clip) {
            outcome = ISP_EVAL_OUTCOME_WORSE;
        } else if (worst_dev_b <= worst_dev_a - ALSC_DEV_SIGNIFICANCE_PP) {
            outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else if (worst_dev_b >= worst_dev_a + ALSC_DEV_SIGNIFICANCE_PP) {
            outcome = ISP_EVAL_OUTCOME_WORSE;
        } else {
            outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
        out->target_outcome = outcome;

        note[0] = '\0';
        note_len = 0;
        if (!noise_ok) {
            append_note(note, sizeof(note), &note_len, "unmeasured: noise_unmeasurable:roi_too_small:%s",
                        noise_bad_roi);
            if (any_cost) {
                append_note(note, sizeof(note), &note_len, "; observed cost flags while noise unmeasured");
            }
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
        } else if (any_cost) {
            note_len = 0;
            if (guard_center) {
                append_note(note, sizeof(note), &note_len, "center_darkened(center %.1f->%.1f, %.1f%%)",
                            center_a, center_b, center_shift_pct);
            }
            if (guard_clip) {
                if (note_len > 0) {
                    append_note(note, sizeof(note), &note_len, "; ");
                }
                append_note(note, sizeof(note), &note_len, "highlight_clipping(clip %.1f%%->%.1f%%, +%.1f pp)",
                            clip_a_pct, clip_b_pct, clip_delta_pp);
            }
            if (over_cost) {
                if (note_len > 0) {
                    append_note(note, sizeof(note), &note_len, "; ");
                }
                append_note(note, sizeof(note), &note_len, "overcompensation(b=%.1f%% vs a=%.1f%%)", worst_over_b,
                            worst_over_a);
            }
            if (cast_cost) {
                if (note_len > 0) {
                    append_note(note, sizeof(note), &note_len, "; ");
                }
                append_note(note, sizeof(note), &note_len, "corner_color_cast(a=%.2f,b=%.2f)", cast_a, cast_b);
            }
            if (noise_cost) {
                if (note_len > 0) {
                    append_note(note, sizeof(note), &note_len, "; ");
                }
                append_note(note, sizeof(note), &note_len, "corner_noise(a=%.2f,b=%.2f)", noise_a, noise_b);
            }
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
        } else {
            fmt_text(note, sizeof(note),
                     "clean: output corner overcomp=%.2f%%, color_cast=%.2f, spatial_noise=%.2f; center luma "
                     "%.1f->%.1f; frame clip %.1f%%->%.1f%%",
                     worst_over_b, cast_b, noise_b, center_a, center_b, clip_a_pct, clip_b_pct);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
        }
    }

    return isp_eval_module_result_finalize(out, err);
}
