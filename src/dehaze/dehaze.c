/*
 * v0.4 dehaze output-effect evaluator (contract version 1, schema 1).
 *
 * Compares same-source single-frame NV12 A/B outputs (A = baseline/hazy,
 * B = candidate/dehazed) against one external haze-free target reference
 * (ref.full_color, PPM P6 RGB8 single frame, same width/height).
 *
 * This is an output-domain evaluator, not an ISP: it never estimates real
 * atmospheric light or transmission from a physical haze model and never
 * reads RAW/Bayer data. All target metrics measure the distance between an
 * arm output and the explicit haze-free target reference inside the primary
 * ROI "haze_region" (luma visibility error, contrast error and chroma error).
 * Guard ROI "detail_guard" protects the clear/detail area and checks halo,
 * noise amplification, colour cast and clipping/over-enhancement.
 *
 * See docs/dehaze.md for formulas, units, empirical thresholds and limits.
 */

#include "isp_eval/analysis.h"

#include "isp_eval/error.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Empirical thresholds/constants (frozen in docs/dehaze.md). */
#define DEHAZE_MIN_REGION_PIXELS 8u     /* minimum haze_region pixel count */
#define DEHAZE_MIN_GUARD_PIXELS 8u      /* minimum detail_guard pixel count */
#define DEHAZE_MIN_EDGE_PIXELS 4u       /* minimum reference edge pixels in guard */
#define DEHAZE_MIN_FLAT_PIXELS 4u       /* minimum reference flat pixels in guard */
#define DEHAZE_EDGE_GRAD_MIN 12.0       /* code8/px, |dx|+|dy| reference luma gradient */
#define DEHAZE_FLAT_GRAD_MAX 2.0        /* code8/px, reference luma gradient flat mask */
#define DEHAZE_MIN_TARGET_STD 2.0       /* code8, minimum target reference luma stddev */
#define DEHAZE_MIN_TARGET_RANGE 8.0     /* code8, minimum target reference luma range */
#define DEHAZE_TARGET_ABS_DELTA_MIN 0.5 /* code8, target significance absolute floor */
#define DEHAZE_TARGET_REL_DELTA_MIN 0.05 /* 5 % of A-side target error */
#define DEHAZE_GUARD_ABS_COST 0.75      /* code8, guard error-increase absolute floor */
#define DEHAZE_GUARD_REL_COST 0.10      /* 10 % of A-side guard value */
#define DEHAZE_HALO_ABS_COST 1.0        /* code8, guard halo increase absolute floor */
#define DEHAZE_HALO_REL_COST 0.10       /* 10 % of A-side halo error */
#define DEHAZE_CLIP_PP_COST 1.0         /* percentage points clip increase */
#define DEHAZE_SCENE_MATCH_TOL 0.25     /* code8, A-vs-target identity tolerance */

typedef enum dehaze_metric_index {
    M_REGION_LUMA_MAE = 0,
    M_REGION_CONTRAST_ERROR = 1,
    M_REGION_COLOR_ERROR = 2,
    M_GUARD_TARGET_ERROR = 3,
    M_GUARD_HALO = 4,
    M_GUARD_NOISE = 5,
    M_GUARD_COLOR_ERROR = 6,
    M_GUARD_CLIP_PCT = 7,
    DEHAZE_METRIC_COUNT = 8
} dehaze_metric_index;

typedef struct dehaze_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} dehaze_metric_desc;

static const dehaze_metric_desc k_metric_desc[DEHAZE_METRIC_COUNT] = {
    { "dehaze_region_luma_mae", "Haze ROI mean luma error vs haze-free target", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "dehaze_region_contrast_error", "Haze ROI luma contrast deviation from target", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "dehaze_region_color_error", "Haze ROI chroma error vs haze-free target", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "detail_guard_target_error", "Guard clear-area RGB MAE vs target", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "detail_guard_halo", "Guard reference-edge luma error vs target (halo)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "detail_guard_noise", "Guard flat-area neighbor luma difference (noise)", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "detail_guard_color_error", "Guard chroma error vs target", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "code8" },
    { "detail_guard_clip_pct", "Guard clipped-pixel percentage (any RGB 0/255)",
      ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" }
};

typedef struct dehaze_region_stats {
    uint64_t pixel_count;
    double ref_luma_sum;
    double ref_luma_sq_sum;
    double ref_luma_min;
    double ref_luma_max;
    double a_luma_sum;
    double a_luma_sq_sum;
    double b_luma_sum;
    double b_luma_sq_sum;
    double a_luma_err_sum;
    double b_luma_err_sum;
    double a_rgb_err_sum;
    double b_rgb_err_sum;
    double a_chroma_err_sum;
    double b_chroma_err_sum;
} dehaze_region_stats;

typedef struct dehaze_guard_stats {
    uint64_t pixel_count;
    uint64_t edge_count;
    uint64_t flat_count;
    uint64_t noise_diff_count;
    uint64_t clip_a;
    uint64_t clip_b;
    double a_rgb_err_sum;
    double b_rgb_err_sum;
    double a_chroma_err_sum;
    double b_chroma_err_sum;
    double a_edge_luma_err_sum;
    double b_edge_luma_err_sum;
    double a_noise_sum;
    double b_noise_sum;
} dehaze_guard_stats;

static void dh_copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1u] = '\0';
}

static void dh_fmt_text(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (buf == NULL || cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    buf[cap - 1u] = '\0';
}

static void dh_append_note(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (buf == NULL || cap == 0u || len == NULL || *len >= cap - 1u) {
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

static double dh_abs(double v)
{
    return v < 0.0 ? -v : v;
}

/* Small Newton iteration sqrt so the module stays libm-free. */
static double dh_sqrt(double value)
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

static void rgb_to_ycc(const uint8_t rgb[3], double *y, double *cb, double *cr)
{
    double r = (double)rgb[0];
    double g = (double)rgb[1];
    double b = (double)rgb[2];

    *y = 0.299 * r + 0.587 * g + 0.114 * b;
    *cb = -0.168736 * r - 0.331264 * g + 0.5 * b;
    *cr = 0.5 * r - 0.418688 * g - 0.081312 * b;
}

static double rgb_luma(const uint8_t rgb[3])
{
    return 0.299 * (double)rgb[0] + 0.587 * (double)rgb[1] + 0.114 * (double)rgb[2];
}

static double rgb_mae(const uint8_t a[3], const uint8_t b[3])
{
    return (dh_abs((double)a[0] - (double)b[0]) + dh_abs((double)a[1] - (double)b[1]) +
            dh_abs((double)a[2] - (double)b[2])) /
           3.0;
}

static double chroma_l1(double cb0, double cr0, double cb1, double cr1)
{
    return (dh_abs(cb0 - cb1) + dh_abs(cr0 - cr1)) * 0.5;
}

static bool pixel_is_clipped(const uint8_t rgb[3])
{
    int i;

    for (i = 0; i < 3; ++i) {
        if (rgb[i] == 0u || rgb[i] == 255u) {
            return true;
        }
    }
    return false;
}

static isp_eval_status convert_roi_row(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t width,
                                       uint8_t *rgb_row, isp_eval_error *err)
{
    if (width == 0u || width > 0xFFFFFFFFu / 3u) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "roi row width invalid");
    }
    return isp_eval_frame_to_rgb8(frame, x, y, width, 1u, rgb_row, width * 3u, err);
}

static isp_eval_status alloc_rgb_row_triplet(uint32_t width, uint8_t **out_buf, size_t *out_row_bytes,
                                             isp_eval_error *err)
{
    uint64_t row_bytes64 = (uint64_t)width * 3u;
    uint64_t total;

    if (width == 0u || row_bytes64 == 0u || row_bytes64 > (uint64_t)SIZE_MAX / 3u) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "roi row buffer size overflow");
    }
    total = row_bytes64 * 3u;
    if (total > (uint64_t)SIZE_MAX) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "roi row buffer size overflow");
    }
    *out_buf = (uint8_t *)malloc((size_t)total);
    if (*out_buf == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for dehaze row buffers");
    }
    *out_row_bytes = (size_t)row_bytes64;
    return ISP_EVAL_OK;
}

static isp_eval_status alloc_guard_luma(uint32_t width, double **out_luma, isp_eval_error *err)
{
    uint64_t elems = (uint64_t)width * 9u;
    uint64_t bytes;

    if (width == 0u || elems > (uint64_t)SIZE_MAX) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "guard luma buffer size overflow");
    }
    bytes = elems * (uint64_t)sizeof(double);
    if (elems != 0u && bytes / (uint64_t)sizeof(double) != elems) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "guard luma buffer size overflow");
    }
    if (bytes > (uint64_t)SIZE_MAX) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "guard luma buffer size overflow");
    }
    *out_luma = (double *)malloc((size_t)bytes);
    if (*out_luma == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for dehaze guard luma");
    }
    return ISP_EVAL_OK;
}

static isp_eval_status measure_region(const isp_eval_frame_view *ref, const isp_eval_frame_view *arm_a,
                                      const isp_eval_frame_view *arm_b, const isp_eval_roi *roi,
                                      dehaze_region_stats *out, isp_eval_error *err)
{
    uint8_t *buf = NULL;
    size_t row_bytes = 0u;
    uint8_t *ref_row;
    uint8_t *a_row;
    uint8_t *b_row;
    uint32_t dy;
    uint32_t dx;
    isp_eval_status status;

    memset(out, 0, sizeof(*out));
    out->ref_luma_min = 255.0;
    out->ref_luma_max = 0.0;

    status = alloc_rgb_row_triplet(roi->width, &buf, &row_bytes, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    ref_row = buf;
    a_row = buf + row_bytes;
    b_row = buf + row_bytes * 2u;

    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;

        status = convert_roi_row(ref, roi->x, gy, roi->width, ref_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }
        status = convert_roi_row(arm_a, roi->x, gy, roi->width, a_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }
        status = convert_roi_row(arm_b, roi->x, gy, roi->width, b_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }

        for (dx = 0u; dx < roi->width; ++dx) {
            const uint8_t *rp = ref_row + (size_t)dx * 3u;
            const uint8_t *ap = a_row + (size_t)dx * 3u;
            const uint8_t *bp = b_row + (size_t)dx * 3u;
            double ry;
            double rcb;
            double rcr;
            double ay;
            double acb;
            double acr;
            double by;
            double bcb;
            double bcr;

            rgb_to_ycc(rp, &ry, &rcb, &rcr);
            rgb_to_ycc(ap, &ay, &acb, &acr);
            rgb_to_ycc(bp, &by, &bcb, &bcr);

            ++out->pixel_count;
            out->ref_luma_sum += ry;
            out->ref_luma_sq_sum += ry * ry;
            if (ry < out->ref_luma_min) {
                out->ref_luma_min = ry;
            }
            if (ry > out->ref_luma_max) {
                out->ref_luma_max = ry;
            }
            out->a_luma_sum += ay;
            out->a_luma_sq_sum += ay * ay;
            out->b_luma_sum += by;
            out->b_luma_sq_sum += by * by;
            out->a_luma_err_sum += dh_abs(ay - ry);
            out->b_luma_err_sum += dh_abs(by - ry);
            out->a_rgb_err_sum += rgb_mae(ap, rp);
            out->b_rgb_err_sum += rgb_mae(bp, rp);
            out->a_chroma_err_sum += chroma_l1(acb, acr, rcb, rcr);
            out->b_chroma_err_sum += chroma_l1(bcb, bcr, rcb, rcr);
        }
    }

    free(buf);
    return ISP_EVAL_OK;
}

static isp_eval_status measure_guard_base(const isp_eval_frame_view *ref, const isp_eval_frame_view *arm_a,
                                          const isp_eval_frame_view *arm_b, const isp_eval_roi *roi,
                                          dehaze_guard_stats *out, isp_eval_error *err)
{
    uint8_t *buf = NULL;
    size_t row_bytes = 0u;
    uint8_t *ref_row;
    uint8_t *a_row;
    uint8_t *b_row;
    uint32_t dy;
    uint32_t dx;
    isp_eval_status status;

    status = alloc_rgb_row_triplet(roi->width, &buf, &row_bytes, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    ref_row = buf;
    a_row = buf + row_bytes;
    b_row = buf + row_bytes * 2u;

    for (dy = 0u; dy < roi->height; ++dy) {
        uint32_t gy = roi->y + dy;

        status = convert_roi_row(ref, roi->x, gy, roi->width, ref_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }
        status = convert_roi_row(arm_a, roi->x, gy, roi->width, a_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }
        status = convert_roi_row(arm_b, roi->x, gy, roi->width, b_row, err);
        if (status != ISP_EVAL_OK) {
            free(buf);
            return status;
        }

        for (dx = 0u; dx < roi->width; ++dx) {
            const uint8_t *rp = ref_row + (size_t)dx * 3u;
            const uint8_t *ap = a_row + (size_t)dx * 3u;
            const uint8_t *bp = b_row + (size_t)dx * 3u;
            double rcb;
            double rcr;
            double acb;
            double acr;
            double bcb;
            double bcr;
            double dummy_y;

            rgb_to_ycc(rp, &dummy_y, &rcb, &rcr);
            rgb_to_ycc(ap, &dummy_y, &acb, &acr);
            rgb_to_ycc(bp, &dummy_y, &bcb, &bcr);

            ++out->pixel_count;
            out->a_rgb_err_sum += rgb_mae(ap, rp);
            out->b_rgb_err_sum += rgb_mae(bp, rp);
            out->a_chroma_err_sum += chroma_l1(acb, acr, rcb, rcr);
            out->b_chroma_err_sum += chroma_l1(bcb, bcr, rcb, rcr);
            if (pixel_is_clipped(ap)) {
                ++out->clip_a;
            }
            if (pixel_is_clipped(bp)) {
                ++out->clip_b;
            }
        }
    }

    free(buf);
    return ISP_EVAL_OK;
}

static isp_eval_status load_luma_row(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t width,
                                     uint8_t *tmp_rgb, double *luma_out, isp_eval_error *err)
{
    uint32_t dx;
    isp_eval_status status;

    status = convert_roi_row(frame, x, y, width, tmp_rgb, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    for (dx = 0u; dx < width; ++dx) {
        luma_out[dx] = rgb_luma(tmp_rgb + (size_t)dx * 3u);
    }
    return ISP_EVAL_OK;
}

/*
 * Second guard pass: reference-derived edge/flat masks and neighbour luma
 * differences strictly inside the ROI (forward difference, one-sided on the
 * last row/column; no pixels outside the ROI are read).
 */
static isp_eval_status measure_guard_detail(const isp_eval_frame_view *ref, const isp_eval_frame_view *arm_a,
                                            const isp_eval_frame_view *arm_b, const isp_eval_roi *roi,
                                            dehaze_guard_stats *out, isp_eval_error *err)
{
    uint8_t *tmp_rgb = NULL;
    double *lum = NULL;
    double *r_prev;
    double *r_cur;
    double *r_next;
    double *a_prev;
    double *a_cur;
    double *a_next;
    double *b_prev;
    double *b_cur;
    double *b_next;
    size_t w = (size_t)roi->width;
    uint32_t dy;
    uint32_t dx;
    isp_eval_status status;

    {
        uint64_t row_bytes64 = (uint64_t)roi->width * 3u;

        if (row_bytes64 == 0u || row_bytes64 > (uint64_t)SIZE_MAX) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "guard row buffer size overflow");
        }
        tmp_rgb = (uint8_t *)malloc((size_t)row_bytes64);
        if (tmp_rgb == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory for dehaze guard row buffer");
        }
    }
    status = alloc_guard_luma(roi->width, &lum, err);
    if (status != ISP_EVAL_OK) {
        free(tmp_rgb);
        return status;
    }
    memset(lum, 0, sizeof(double) * w * 9u);

    r_prev = lum;
    r_cur = lum + w;
    r_next = lum + w * 2u;
    a_prev = lum + w * 3u;
    a_cur = lum + w * 4u;
    a_next = lum + w * 5u;
    b_prev = lum + w * 6u;
    b_cur = lum + w * 7u;
    b_next = lum + w * 8u;

    status = load_luma_row(ref, roi->x, roi->y, roi->width, tmp_rgb, r_cur, err);
    if (status == ISP_EVAL_OK) {
        status = load_luma_row(arm_a, roi->x, roi->y, roi->width, tmp_rgb, a_cur, err);
    }
    if (status == ISP_EVAL_OK) {
        status = load_luma_row(arm_b, roi->x, roi->y, roi->width, tmp_rgb, b_cur, err);
    }
    if (status == ISP_EVAL_OK && roi->height > 1u) {
        uint32_t y1 = roi->y + 1u;
        status = load_luma_row(ref, roi->x, y1, roi->width, tmp_rgb, r_next, err);
        if (status == ISP_EVAL_OK) {
            status = load_luma_row(arm_a, roi->x, y1, roi->width, tmp_rgb, a_next, err);
        }
        if (status == ISP_EVAL_OK) {
            status = load_luma_row(arm_b, roi->x, y1, roi->width, tmp_rgb, b_next, err);
        }
    }
    if (status != ISP_EVAL_OK) {
        free(tmp_rgb);
        free(lum);
        return status;
    }

    for (dy = 0u; dy < roi->height; ++dy) {
        for (dx = 0u; dx < roi->width; ++dx) {
            size_t ix = (size_t)dx;
            double dx_grad = 0.0;
            double dy_grad = 0.0;
            double grad;

            if (roi->width > 1u) {
                if (dx + 1u < roi->width) {
                    dx_grad = dh_abs(r_cur[ix + 1u] - r_cur[ix]);
                } else if (dx > 0u) {
                    dx_grad = dh_abs(r_cur[ix] - r_cur[ix - 1u]);
                }
            }
            if (roi->height > 1u) {
                if (dy + 1u < roi->height) {
                    dy_grad = dh_abs(r_next[ix] - r_cur[ix]);
                } else if (dy > 0u) {
                    dy_grad = dh_abs(r_cur[ix] - r_prev[ix]);
                }
            }
            grad = dx_grad + dy_grad;

            if (grad >= DEHAZE_EDGE_GRAD_MIN) {
                ++out->edge_count;
                out->a_edge_luma_err_sum += dh_abs(a_cur[ix] - r_cur[ix]);
                out->b_edge_luma_err_sum += dh_abs(b_cur[ix] - r_cur[ix]);
            }
            if (grad <= DEHAZE_FLAT_GRAD_MAX) {
                ++out->flat_count;
                if (roi->width > 1u) {
                    size_t nx = (dx + 1u < roi->width) ? ix + 1u : ix - 1u;

                    out->a_noise_sum += dh_abs(a_cur[ix] - a_cur[nx]);
                    out->b_noise_sum += dh_abs(b_cur[ix] - b_cur[nx]);
                    ++out->noise_diff_count;
                }
                if (roi->height > 1u) {
                    if (dy + 1u < roi->height) {
                        out->a_noise_sum += dh_abs(a_cur[ix] - a_next[ix]);
                        out->b_noise_sum += dh_abs(b_cur[ix] - b_next[ix]);
                    } else if (dy > 0u) {
                        out->a_noise_sum += dh_abs(a_cur[ix] - a_prev[ix]);
                        out->b_noise_sum += dh_abs(b_cur[ix] - b_prev[ix]);
                    } else {
                        continue;
                    }
                    ++out->noise_diff_count;
                }
            }
        }

        if (dy + 1u < roi->height) {
            double *tmp;
            uint32_t ny = roi->y + dy + 2u;

            tmp = r_prev;
            r_prev = r_cur;
            r_cur = r_next;
            r_next = tmp;
            tmp = a_prev;
            a_prev = a_cur;
            a_cur = a_next;
            a_next = tmp;
            tmp = b_prev;
            b_prev = b_cur;
            b_cur = b_next;
            b_next = tmp;

            if (dy + 2u < roi->height) {
                status = load_luma_row(ref, roi->x, ny, roi->width, tmp_rgb, r_next, err);
                if (status == ISP_EVAL_OK) {
                    status = load_luma_row(arm_a, roi->x, ny, roi->width, tmp_rgb, a_next, err);
                }
                if (status == ISP_EVAL_OK) {
                    status = load_luma_row(arm_b, roi->x, ny, roi->width, tmp_rgb, b_next, err);
                }
                if (status != ISP_EVAL_OK) {
                    free(tmp_rgb);
                    free(lum);
                    return status;
                }
            }
        }
    }

    free(tmp_rgb);
    free(lum);
    return ISP_EVAL_OK;
}

static bool dehaze_add_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[DEHAZE_METRIC_COUNT])
{
    size_t i;

    for (i = 0u; i < (size_t)DEHAZE_METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, k_metric_desc[i].id, k_metric_desc[i].label,
                                                     k_metric_desc[i].role, k_metric_desc[i].direction,
                                                     k_metric_desc[i].unit);
        if (slots[i] == NULL) {
            return false;
        }
    }
    return true;
}

static void dehaze_mark_all_invalid(isp_eval_metric_result *slots[DEHAZE_METRIC_COUNT], const char *reason)
{
    size_t i;
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    for (i = 0u; i < (size_t)DEHAZE_METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], text);
    }
}

static void dehaze_copy_source_error(char *dst, size_t cap, const isp_eval_error *local_err, isp_eval_status status)
{
    if (local_err != NULL && local_err->message[0] != '\0') {
        dh_fmt_text(dst, cap, "%s", local_err->message);
    } else {
        dh_fmt_text(dst, cap, "%s", isp_eval_status_name(status));
    }
}

static isp_eval_status dehaze_finish_unverified(isp_eval_module_result *out,
                                                isp_eval_metric_result *slots[DEHAZE_METRIC_COUNT],
                                                const char *reason, isp_eval_error *err)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];

    dehaze_mark_all_invalid(slots, text);
    isp_eval_module_result_set_unverified(out, text);
    dh_fmt_text(note, sizeof(note), "not_measured: %s", text);
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static isp_eval_status dehaze_finish_reasonf(isp_eval_module_result *out,
                                             isp_eval_metric_result *slots[DEHAZE_METRIC_COUNT],
                                             isp_eval_error *err, const char *fmt, ...)
{
    char reason[ISP_EVAL_REASON_MAX];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(reason, sizeof(reason), fmt, ap);
    va_end(ap);
    reason[sizeof(reason) - 1u] = '\0';
    return dehaze_finish_unverified(out, slots, reason, err);
}

static double change_threshold(double a_value, double abs_floor, double rel_ratio)
{
    double rel = rel_ratio * dh_abs(a_value);

    return rel > abs_floor ? rel : abs_floor;
}

/* Returns 1 when B is significantly closer to the target (lower is better). */
static int classify_lower(double a_value, double b_value, double abs_floor, double rel_ratio)
{
    double threshold = change_threshold(a_value, abs_floor, rel_ratio);

    if (a_value - b_value >= threshold) {
        return 1;
    }
    if (b_value - a_value >= threshold) {
        return -1;
    }
    return 0;
}

static bool guard_cost_exceeded(double a_value, double b_value, double abs_floor, double rel_ratio)
{
    double threshold = change_threshold(a_value, abs_floor, rel_ratio);

    return b_value - a_value >= threshold;
}

static double luma_stddev(double sum, double sq_sum, uint64_t count)
{
    double inv;
    double mean;
    double var;

    if (count == 0u) {
        return 0.0;
    }
    inv = 1.0 / (double)count;
    mean = sum * inv;
    var = sq_sum * inv - mean * mean;
    if (var < 0.0) {
        var = 0.0;
    }
    return dh_sqrt(var);
}

isp_eval_status isp_eval_eval_dehaze(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                     isp_eval_error *err)
{
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_source_info info;
    isp_eval_source_info ref_info;
    isp_eval_frame_view ref_view;
    const isp_eval_manifest *manifest;
    const isp_eval_roi *haze_roi;
    const isp_eval_roi *guard_roi;
    isp_eval_metric_result *slots[DEHAZE_METRIC_COUNT];
    dehaze_region_stats rs;
    dehaze_guard_stats gs;
    char reason[ISP_EVAL_REASON_MAX];
    char guard_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    char halo_invalid_reason[ISP_EVAL_REASON_MAX];
    char noise_invalid_reason[ISP_EVAL_REASON_MAX];
    size_t note_used;
    bool guard_roi_ok;
    bool halo_valid;
    bool noise_valid;
    bool evidence_ok;
    bool any_worse;
    bool any_improved;
    isp_eval_outcome outcome;
    double inv_n;
    double ref_std;
    double ref_range;
    double a_std;
    double b_std;
    double a_luma_mae;
    double b_luma_mae;
    double a_contrast_err;
    double b_contrast_err;
    double a_color_err;
    double b_color_err;
    double a_rgb_mae;
    double guard_target_a;
    double guard_target_b;
    double guard_color_a;
    double guard_color_b;
    double guard_clip_a;
    double guard_clip_b;
    double halo_a = 0.0;
    double halo_b = 0.0;
    double noise_a = 0.0;
    double noise_b = 0.0;
    int c;
    size_t i;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_DEHAZE);
    for (i = 0u; i < (size_t)DEHAZE_METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!dehaze_add_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add dehaze metrics");
    }
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }

    memset(&reader, 0, sizeof(reader));
    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_open(input, &reader, &local_err);
    if (status != ISP_EVAL_OK) {
        dehaze_copy_source_error(reason, sizeof(reason), &local_err, status);
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    manifest = input->manifest;
    if (manifest == NULL) {
        return dehaze_finish_unverified(out, slots, "missing_manifest", err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info, &local_err);
    if (status != ISP_EVAL_OK) {
        dehaze_copy_source_error(reason, sizeof(reason), &local_err, status);
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    if (info.format != ISP_EVAL_PIX_NV12) {
        dh_fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                    isp_eval_pixel_format_name(info.format));
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    if (manifest->frame_count != 1u || manifest->warmup_frames != 0u) {
        dh_fmt_text(reason, sizeof(reason),
                    "unsupported_sequence:frame_count=%lu:warmup_frames=%lu:dehaze_evaluates_single_scoring_frame",
                    (unsigned long)manifest->frame_count, (unsigned long)manifest->warmup_frames);
        return dehaze_finish_unverified(out, slots, reason, err);
    }

    haze_roi = isp_eval_manifest_find_roi(manifest, "haze_region");
    if (haze_roi == NULL) {
        return dehaze_finish_unverified(out, slots, "missing_roi:haze_region", err);
    }
    if (haze_roi->role != ISP_EVAL_ROI_PRIMARY) {
        return dehaze_finish_unverified(out, slots, "roi_role_invalid:haze_region:expected_primary", err);
    }
    if ((uint64_t)haze_roi->width * (uint64_t)haze_roi->height < (uint64_t)DEHAZE_MIN_REGION_PIXELS) {
        return dehaze_finish_reasonf(out, slots, err,
                                     "no_target_evidence:haze_region_too_small:pixels=%lu:min=%u",
                                     (unsigned long)((uint64_t)haze_roi->width * (uint64_t)haze_roi->height),
                                     (unsigned)DEHAZE_MIN_REGION_PIXELS);
    }

    guard_roi = isp_eval_manifest_find_roi(manifest, "detail_guard");
    guard_reason[0] = '\0';
    halo_invalid_reason[0] = '\0';
    noise_invalid_reason[0] = '\0';
    guard_roi_ok = false;
    if (guard_roi == NULL) {
        dh_copy_text(guard_reason, sizeof(guard_reason), "missing_roi:detail_guard");
    } else if (guard_roi->role != ISP_EVAL_ROI_GUARD) {
        dh_copy_text(guard_reason, sizeof(guard_reason), "roi_role_invalid:detail_guard:expected_guard");
    } else if ((uint64_t)guard_roi->width * (uint64_t)guard_roi->height < (uint64_t)DEHAZE_MIN_GUARD_PIXELS) {
        dh_copy_text(guard_reason, sizeof(guard_reason), "no_guard_evidence:guard_too_small");
    } else {
        guard_roi_ok = true;
    }

    if (!isp_eval_ref_available(input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason))) {
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_info, &local_err);
    if (status != ISP_EVAL_OK) {
        dehaze_copy_source_error(reason, sizeof(reason), &local_err, status);
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    if (ref_info.format != ISP_EVAL_PIX_RGB24 || ref_info.frame_count != 1u) {
        return dehaze_finish_unverified(out, slots, "unsupported_format: full_color reference must be ppm single frame",
                                        err);
    }
    if (ref_info.width != info.width || ref_info.height != info.height) {
        return dehaze_finish_reasonf(out, slots, err,
                                     "ab_mismatch: reference dimensions arm=%lux%lu reference=%lux%lu",
                                     (unsigned long)info.width, (unsigned long)info.height,
                                     (unsigned long)ref_info.width, (unsigned long)ref_info.height);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->refs[ISP_EVAL_REF_FULL_COLOR], &local_err);
    if (status != ISP_EVAL_OK) {
        return dehaze_finish_reasonf(out, slots, err, "reference_reset_failed: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_next(input->refs[ISP_EVAL_REF_FULL_COLOR], &ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        return dehaze_finish_reasonf(out, slots, err, "reference_read_failed: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&ref_view, &local_err);
    if (status != ISP_EVAL_OK) {
        return dehaze_finish_reasonf(out, slots, err, "invalid_reference_frame: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    if (ref_view.format != ISP_EVAL_PIX_RGB24 || ref_view.width != info.width || ref_view.height != info.height) {
        return dehaze_finish_reasonf(out, slots, err,
                                     "ab_mismatch: reference frame dimensions arm=%lux%lu reference=%lux%lu",
                                     (unsigned long)info.width, (unsigned long)info.height,
                                     (unsigned long)ref_view.width, (unsigned long)ref_view.height);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_pair_reader_next(&reader, &pair, &local_err);
    if (status == ISP_EVAL_EOF) {
        return dehaze_finish_unverified(out, slots, "sequence_eof:no_scoring_frame", err);
    }
    if (status != ISP_EVAL_OK) {
        dehaze_copy_source_error(reason, sizeof(reason), &local_err, status);
        return dehaze_finish_unverified(out, slots, reason, err);
    }
    if (pair.is_warmup) {
        return dehaze_finish_unverified(out, slots, "unsupported_sequence:warmup_frame_not_scoring", err);
    }
    if (pair.a.format != ISP_EVAL_PIX_NV12 || pair.b.format != ISP_EVAL_PIX_NV12 ||
        pair.a.width != info.width || pair.a.height != info.height || pair.b.width != info.width ||
        pair.b.height != info.height) {
        dh_fmt_text(reason, sizeof(reason),
                    "frame_view_mismatch:expected=%ux%u nv12 got_a=%s %ux%u got_b=%s %ux%u",
                    (unsigned)info.width, (unsigned)info.height, isp_eval_pixel_format_name(pair.a.format),
                    (unsigned)pair.a.width, (unsigned)pair.a.height, isp_eval_pixel_format_name(pair.b.format),
                    (unsigned)pair.b.width, (unsigned)pair.b.height);
        return dehaze_finish_unverified(out, slots, reason, err);
    }

    /* ---- Primary ROI: target visibility/contrast/colour error ---- */
    isp_eval_error_clear(&local_err);
    status = measure_region(&ref_view, &pair.a, &pair.b, haze_roi, &rs, &local_err);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_ERR_NO_MEMORY) {
            return status;
        }
        return dehaze_finish_reasonf(out, slots, err, "frame_convert_failed: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    if (rs.pixel_count == 0u) {
        return dehaze_finish_unverified(out, slots, "no_target_evidence:haze_region_empty", err);
    }

    inv_n = 1.0 / (double)rs.pixel_count;
    ref_std = luma_stddev(rs.ref_luma_sum, rs.ref_luma_sq_sum, rs.pixel_count);
    ref_range = rs.ref_luma_max - rs.ref_luma_min;
    if (ref_std < DEHAZE_MIN_TARGET_STD || ref_range < DEHAZE_MIN_TARGET_RANGE) {
        return dehaze_finish_reasonf(out, slots, err,
                                     "degenerate_reference:full_color_low_contrast_in_haze_region:std=%.3f:range=%.3f",
                                     ref_std, ref_range);
    }
    {
        char identity_reason[ISP_EVAL_REASON_MAX];
        isp_eval_target_ref_check_result trc = isp_eval_target_ref_check_frames(
            ISP_EVAL_MODULE_DEHAZE, ISP_EVAL_REF_FULL_COLOR, &ref_view, &pair.a, NULL, NULL, pair.frame_index,
            identity_reason, sizeof(identity_reason));
        if (trc == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL) {
            return dehaze_finish_unverified(out, slots, "scene_not_triggered:arm_a_matches_target_reference", err);
        }
    }

    a_std = luma_stddev(rs.a_luma_sum, rs.a_luma_sq_sum, rs.pixel_count);
    b_std = luma_stddev(rs.b_luma_sum, rs.b_luma_sq_sum, rs.pixel_count);
    a_luma_mae = rs.a_luma_err_sum * inv_n;
    b_luma_mae = rs.b_luma_err_sum * inv_n;
    a_contrast_err = dh_abs(a_std - ref_std);
    b_contrast_err = dh_abs(b_std - ref_std);
    a_color_err = rs.a_chroma_err_sum * inv_n;
    b_color_err = rs.b_chroma_err_sum * inv_n;
    a_rgb_mae = rs.a_rgb_err_sum * inv_n;

    if (a_rgb_mae <= DEHAZE_SCENE_MATCH_TOL && a_luma_mae <= DEHAZE_SCENE_MATCH_TOL &&
        a_contrast_err <= DEHAZE_SCENE_MATCH_TOL && a_color_err <= DEHAZE_SCENE_MATCH_TOL) {
        return dehaze_finish_unverified(out, slots, "scene_not_triggered:arm_a_matches_target_reference", err);
    }

    isp_eval_metric_set_valid(slots[M_REGION_LUMA_MAE], a_luma_mae, b_luma_mae);
    isp_eval_metric_set_valid(slots[M_REGION_CONTRAST_ERROR], a_contrast_err, b_contrast_err);
    isp_eval_metric_set_valid(slots[M_REGION_COLOR_ERROR], a_color_err, b_color_err);

    any_worse = false;
    any_improved = false;
    for (i = 0u; i < 3u; ++i) {
        c = classify_lower(slots[i]->a_value, slots[i]->b_value, DEHAZE_TARGET_ABS_DELTA_MIN,
                           DEHAZE_TARGET_REL_DELTA_MIN);
        if (c < 0) {
            any_worse = true;
        } else if (c > 0) {
            any_improved = true;
        }
    }
    if (any_worse) {
        outcome = ISP_EVAL_OUTCOME_WORSE;
    } else if (any_improved) {
        outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else {
        outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    /* ---- Guard ROI: halo/noise/colour/clipping/over-enhancement ---- */
    if (!guard_roi_ok) {
        for (i = (size_t)M_GUARD_TARGET_ERROR; i < (size_t)DEHAZE_METRIC_COUNT; ++i) {
            isp_eval_metric_set_invalid(slots[i], guard_reason);
        }
        dh_fmt_text(note, sizeof(note), "not_measured: %s", guard_reason);
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
        out->target_outcome = outcome;
        return isp_eval_module_result_finalize(out, err);
    }

    memset(&gs, 0, sizeof(gs));
    isp_eval_error_clear(&local_err);
    status = measure_guard_base(&ref_view, &pair.a, &pair.b, guard_roi, &gs, &local_err);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_ERR_NO_MEMORY) {
            return status;
        }
        return dehaze_finish_reasonf(out, slots, err, "frame_convert_failed: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    isp_eval_error_clear(&local_err);
    status = measure_guard_detail(&ref_view, &pair.a, &pair.b, guard_roi, &gs, &local_err);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_ERR_NO_MEMORY) {
            return status;
        }
        return dehaze_finish_reasonf(out, slots, err, "frame_convert_failed: %s",
                                     local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
    }
    if (gs.pixel_count == 0u) {
        for (i = (size_t)M_GUARD_TARGET_ERROR; i < (size_t)DEHAZE_METRIC_COUNT; ++i) {
            isp_eval_metric_set_invalid(slots[i], "no_guard_evidence:detail_guard_empty");
        }
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                                               "not_measured: no_guard_evidence:detail_guard_empty");
        out->target_outcome = outcome;
        return isp_eval_module_result_finalize(out, err);
    }

    {
        double ginv = 1.0 / (double)gs.pixel_count;

        guard_target_a = gs.a_rgb_err_sum * ginv;
        guard_target_b = gs.b_rgb_err_sum * ginv;
        guard_color_a = gs.a_chroma_err_sum * ginv;
        guard_color_b = gs.b_chroma_err_sum * ginv;
        guard_clip_a = 100.0 * (double)gs.clip_a * ginv;
        guard_clip_b = 100.0 * (double)gs.clip_b * ginv;
    }
    isp_eval_metric_set_valid(slots[M_GUARD_TARGET_ERROR], guard_target_a, guard_target_b);
    isp_eval_metric_set_valid(slots[M_GUARD_COLOR_ERROR], guard_color_a, guard_color_b);
    isp_eval_metric_set_valid(slots[M_GUARD_CLIP_PCT], guard_clip_a, guard_clip_b);

    halo_valid = gs.edge_count >= (uint64_t)DEHAZE_MIN_EDGE_PIXELS;
    noise_valid = gs.flat_count >= (uint64_t)DEHAZE_MIN_FLAT_PIXELS && gs.noise_diff_count > 0u;
    if (halo_valid) {
        double einv = 1.0 / (double)gs.edge_count;
        double hedge_a = gs.a_edge_luma_err_sum * einv;
        double hedge_b = gs.b_edge_luma_err_sum * einv;

        halo_a = hedge_a;
        halo_b = hedge_b;
        isp_eval_metric_set_valid(slots[M_GUARD_HALO], halo_a, halo_b);
        halo_invalid_reason[0] = '\0';
    } else {
        dh_fmt_text(halo_invalid_reason, sizeof(halo_invalid_reason),
                    "no_guard_edge_evidence:edge_pixels=%lu:min=%u", (unsigned long)gs.edge_count,
                    (unsigned)DEHAZE_MIN_EDGE_PIXELS);
        isp_eval_metric_set_invalid(slots[M_GUARD_HALO], halo_invalid_reason);
    }
    if (noise_valid) {
        double ninv = 1.0 / (double)gs.noise_diff_count;

        noise_a = gs.a_noise_sum * ninv;
        noise_b = gs.b_noise_sum * ninv;
        isp_eval_metric_set_valid(slots[M_GUARD_NOISE], noise_a, noise_b);
        noise_invalid_reason[0] = '\0';
    } else if (gs.flat_count < (uint64_t)DEHAZE_MIN_FLAT_PIXELS) {
        dh_fmt_text(noise_invalid_reason, sizeof(noise_invalid_reason),
                    "no_guard_flat_evidence:flat_pixels=%lu:min=%u", (unsigned long)gs.flat_count,
                    (unsigned)DEHAZE_MIN_FLAT_PIXELS);
        isp_eval_metric_set_invalid(slots[M_GUARD_NOISE], noise_invalid_reason);
    } else {
        dh_fmt_text(noise_invalid_reason, sizeof(noise_invalid_reason),
                    "no_guard_flat_evidence:no_neighbor_pairs:flat_pixels=%lu", (unsigned long)gs.flat_count);
        isp_eval_metric_set_invalid(slots[M_GUARD_NOISE], noise_invalid_reason);
    }

    evidence_ok = halo_valid || noise_valid;
    {
        bool cost_target = guard_cost_exceeded(guard_target_a, guard_target_b, DEHAZE_GUARD_ABS_COST,
                                               DEHAZE_GUARD_REL_COST);
        bool cost_color =
            guard_cost_exceeded(guard_color_a, guard_color_b, DEHAZE_GUARD_ABS_COST, DEHAZE_GUARD_REL_COST);
        bool cost_clip = guard_clip_b >= guard_clip_a + DEHAZE_CLIP_PP_COST;
        bool cost_halo =
            halo_valid && guard_cost_exceeded(halo_a, halo_b, DEHAZE_HALO_ABS_COST, DEHAZE_HALO_REL_COST);
        bool cost_noise =
            noise_valid && guard_cost_exceeded(noise_a, noise_b, DEHAZE_GUARD_ABS_COST, DEHAZE_GUARD_REL_COST);
        bool any_cost = cost_target || cost_color || cost_clip || cost_halo || cost_noise;

        note[0] = '\0';
        note_used = 0u;
        if (any_cost) {
            dh_append_note(note, sizeof(note), &note_used, "cost:");
            if (cost_target) {
                dh_append_note(note, sizeof(note), &note_used, " guard_target_error_increase(A=%.2f,B=%.2f)",
                               guard_target_a, guard_target_b);
            }
            if (cost_halo) {
                dh_append_note(note, sizeof(note), &note_used, " guard_halo_increase(A=%.2f,B=%.2f)", halo_a, halo_b);
            }
            if (cost_noise) {
                dh_append_note(note, sizeof(note), &note_used, " guard_noise_amplified(A=%.2f,B=%.2f)", noise_a,
                               noise_b);
            }
            if (cost_color) {
                dh_append_note(note, sizeof(note), &note_used, " guard_color_error_increase(A=%.2f,B=%.2f)",
                               guard_color_a, guard_color_b);
            }
            if (cost_clip) {
                dh_append_note(note, sizeof(note), &note_used, " guard_clip_increase(A=%.2f%%,B=%.2f%%)",
                               guard_clip_a, guard_clip_b);
            }
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
        } else if (!evidence_ok) {
            dh_fmt_text(note, sizeof(note),
                        "not_measured: no_guard_detail_evidence:edge_pixels=%lu:flat_pixels=%lu",
                        (unsigned long)gs.edge_count, (unsigned long)gs.flat_count);
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
        } else {
            dh_append_note(note, sizeof(note), &note_used,
                           "clean: guard_target_error=%.2f->%.2f; guard_color_error=%.2f->%.2f; "
                           "guard_clip_pct=%.2f%%->%.2f%%",
                           guard_target_a, guard_target_b, guard_color_a, guard_color_b, guard_clip_a,
                           guard_clip_b);
            if (halo_valid) {
                dh_append_note(note, sizeof(note), &note_used, "; guard_halo=%.2f->%.2f", halo_a, halo_b);
            } else {
                dh_append_note(note, sizeof(note), &note_used, "; guard_halo=not_measured(%s)", halo_invalid_reason);
            }
            if (noise_valid) {
                dh_append_note(note, sizeof(note), &note_used, "; guard_noise=%.2f->%.2f", noise_a, noise_b);
            } else {
                dh_append_note(note, sizeof(note), &note_used, "; guard_noise=not_measured(%s)",
                               noise_invalid_reason);
            }
            isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN, note);
        }
    }

    out->target_outcome = outcome;
    return isp_eval_module_result_finalize(out, err);
}
