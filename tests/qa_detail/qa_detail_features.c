#include "qa_detail_features.h"

#include "qa_detail_expected.h"

#include <stdio.h>
#include <string.h>

typedef struct qd_roi_metrics {
    double luma_noise_sum;
    size_t luma_noise_n;
    double luma_grad_sum;
    size_t luma_grad_n;
    double luma_grad_energy_sum;
    double chroma_noise_sum;
    size_t chroma_noise_n;
    double chroma_grad_sum;
    size_t chroma_grad_n;
    double outlier_energy_sum;
    double outlier_count_sum;
    size_t pixel_n;
    double bright_count_sum;
    double bright_energy_sum;
} qd_roi_metrics;

static double abs_d(double v)
{
    return v < 0.0 ? -v : v;
}

static int abs_i(int v)
{
    return v < 0 ? -v : v;
}

static uint32_t clamp_u32(int64_t v, uint32_t lo, uint32_t hi)
{
    if (v < (int64_t)lo) {
        return lo;
    }
    if (v > (int64_t)hi) {
        return hi;
    }
    return (uint32_t)v;
}

static uint8_t image_y(const qa_image *img, uint32_t x, uint32_t y)
{
    return qa_img_y(img, x, y);
}

static uint8_t image_u(const qa_image *img, uint32_t cx, uint32_t cy)
{
    size_t y_bytes = (size_t)img->width * img->height;
    size_t uv_off = (size_t)cy * img->width + (size_t)cx * 2u;
    return img->data[y_bytes + uv_off];
}

static uint8_t image_v(const qa_image *img, uint32_t cx, uint32_t cy)
{
    size_t y_bytes = (size_t)img->width * img->height;
    size_t uv_off = (size_t)cy * img->width + (size_t)cx * 2u;
    return img->data[y_bytes + uv_off + 1u];
}

static int median9(const uint8_t values[9])
{
    int v[9];
    int i, j;
    for (i = 0; i < 9; ++i) {
        v[i] = (int)values[i];
    }
    for (i = 1; i < 9; ++i) {
        int key = v[i];
        j = i - 1;
        while (j >= 0 && v[j] > key) {
            v[j + 1] = v[j];
            --j;
        }
        v[j + 1] = key;
    }
    return v[4];
}

static void add_roi_single(const qa_image *img, const isp_eval_roi *roi, int want_bright,
                           qd_roi_metrics *out)
{
    uint32_t x0 = roi->x;
    uint32_t y0 = roi->y;
    uint32_t x1 = roi->x + roi->width;
    uint32_t y1 = roi->y + roi->height;
    uint32_t x, y;
    uint32_t cx_max = img->width / 2u;
    uint32_t cy_max = img->height / 2u;
    uint32_t cx0, cx1, cy0, cy1, cx, cy;
    int64_t max_x = (int64_t)x1 - 1;
    int64_t max_y = (int64_t)y1 - 1;

    for (y = y0; y < y1; ++y) {
        for (x = x0; x < x1; ++x) {
            uint32_t xl = clamp_u32((int64_t)x - 1, x0, (uint32_t)max_x);
            uint32_t xr = clamp_u32((int64_t)x + 1, x0, (uint32_t)max_x);
            uint32_t yu = clamp_u32((int64_t)y - 1, y0, (uint32_t)max_y);
            uint32_t yd = clamp_u32((int64_t)y + 1, y0, (uint32_t)max_y);
            int yc = (int)image_y(img, x, y);
            double avg4 = ((double)image_y(img, xl, y) + (double)image_y(img, xr, y) +
                           (double)image_y(img, x, yu) + (double)image_y(img, x, yd)) /
                          4.0;
            uint8_t neigh[9];
            uint32_t ny, nx;
            int med, diff, ad;

            out->luma_noise_sum += abs_d((double)yc - avg4);
            ++out->luma_noise_n;
            out->luma_grad_sum += (double)abs_i((int)image_y(img, xr, y) - yc) +
                                  (double)abs_i((int)image_y(img, x, yd) - yc);
            out->luma_grad_n += 2u;
            {
                double dx = (double)image_y(img, xr, y) - (double)yc;
                double dy = (double)image_y(img, x, yd) - (double)yc;
                out->luma_grad_energy_sum += dx * dx + dy * dy;
            }

            for (ny = 0; ny < 3u; ++ny) {
                uint32_t sy = clamp_u32((int64_t)y + (int64_t)ny - 1, y0, (uint32_t)max_y);
                for (nx = 0; nx < 3u; ++nx) {
                    uint32_t sx = clamp_u32((int64_t)x + (int64_t)nx - 1, x0, (uint32_t)max_x);
                    neigh[ny * 3u + nx] = image_y(img, sx, sy);
                }
            }
            med = median9(neigh);
            diff = yc - med;
            ad = abs_i(diff);
            if (ad > 25) {
                out->outlier_energy_sum += (double)(ad - 25);
                out->outlier_count_sum += 1.0;
            }
            if (want_bright && diff > 25) {
                out->bright_count_sum += 1.0;
                out->bright_energy_sum += (double)(diff - 25);
            }
            ++out->pixel_n;
        }
    }

    if (cx_max == 0u || cy_max == 0u) {
        return;
    }
    cx0 = (roi->x / 2u < cx_max) ? roi->x / 2u : cx_max - 1u;
    cx1 = ((roi->x + roi->width - 1u) / 2u < cx_max) ? (roi->x + roi->width - 1u) / 2u : cx_max - 1u;
    cy0 = (roi->y / 2u < cy_max) ? roi->y / 2u : cy_max - 1u;
    cy1 = ((roi->y + roi->height - 1u) / 2u < cy_max) ? (roi->y + roi->height - 1u) / 2u : cy_max - 1u;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            uint32_t cxl = clamp_u32((int64_t)cx - 1, cx0, cx1);
            uint32_t cxr = clamp_u32((int64_t)cx + 1, cx0, cx1);
            uint32_t cyu = clamp_u32((int64_t)cy - 1, cy0, cy1);
            uint32_t cyd = clamp_u32((int64_t)cy + 1, cy0, cy1);
            int u = (int)image_u(img, cx, cy);
            int v = (int)image_v(img, cx, cy);
            double avg_u = ((double)image_u(img, cxl, cy) + (double)image_u(img, cxr, cy) +
                            (double)image_u(img, cx, cyu) + (double)image_u(img, cx, cyd)) /
                           4.0;
            double avg_v = ((double)image_v(img, cxl, cy) + (double)image_v(img, cxr, cy) +
                            (double)image_v(img, cx, cyu) + (double)image_v(img, cx, cyd)) /
                           4.0;
            out->chroma_noise_sum += abs_d((double)u - avg_u) + abs_d((double)v - avg_v);
            out->chroma_noise_n += 2u;
            out->chroma_grad_sum += (double)abs_i((int)image_u(img, cxr, cy) - u) +
                                    (double)abs_i((int)image_v(img, cxr, cy) - v) +
                                    (double)abs_i((int)image_u(img, cx, cyd) - u) +
                                    (double)abs_i((int)image_v(img, cx, cyd) - v);
            out->chroma_grad_n += 2u;
        }
    }
}

static void add_roi_pair_diff(const qa_image *a, const qa_image *b, const isp_eval_roi *roi,
                              double *luma_sum, size_t *luma_n, double *chroma_sum, size_t *chroma_n)
{
    uint32_t x0 = roi->x;
    uint32_t y0 = roi->y;
    uint32_t x1 = roi->x + roi->width;
    uint32_t y1 = roi->y + roi->height;
    uint32_t x, y;
    uint32_t cx_max = a->width / 2u;
    uint32_t cy_max = a->height / 2u;
    uint32_t cx0, cx1, cy0, cy1, cx, cy;

    for (y = y0; y < y1; ++y) {
        for (x = x0; x < x1; ++x) {
            *luma_sum += (double)abs_i((int)image_y(a, x, y) - (int)image_y(b, x, y));
            ++(*luma_n);
        }
    }
    if (cx_max == 0u || cy_max == 0u) {
        return;
    }
    cx0 = (roi->x / 2u < cx_max) ? roi->x / 2u : cx_max - 1u;
    cx1 = ((roi->x + roi->width - 1u) / 2u < cx_max) ? (roi->x + roi->width - 1u) / 2u : cx_max - 1u;
    cy0 = (roi->y / 2u < cy_max) ? roi->y / 2u : cy_max - 1u;
    cy1 = ((roi->y + roi->height - 1u) / 2u < cy_max) ? (roi->y + roi->height - 1u) / 2u : cy_max - 1u;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            *chroma_sum += (double)abs_i((int)image_u(a, cx, cy) - (int)image_u(b, cx, cy)) +
                           (double)abs_i((int)image_v(a, cx, cy) - (int)image_v(b, cx, cy));
            *chroma_n += 2u;
        }
    }
}

static double mean_of(double sum, size_t n)
{
    return n > 0u ? sum / (double)n : 0.0;
}

static double per_pixel(double sum, size_t n)
{
    return n > 0u ? sum / (double)n : 0.0;
}

void qd_compute_features(const qa_image *a, const qa_image *b, const isp_eval_manifest *manifest,
                         qd_features *out)
{
    qd_roi_metrics pa, pb, ga, gb;
    double guard_luma_diff_sum = 0.0;
    size_t guard_luma_diff_n = 0;
    double guard_chroma_diff_sum = 0.0;
    size_t guard_chroma_diff_n = 0;
    size_t i;
    uint32_t y, x;

    memset(out, 0, sizeof(*out));
    memset(&pa, 0, sizeof(pa));
    memset(&pb, 0, sizeof(pb));
    memset(&ga, 0, sizeof(ga));
    memset(&gb, 0, sizeof(gb));

    out->identical = (a->format == b->format && a->width == b->width && a->height == b->height &&
                      a->stride_y == b->stride_y && a->stride_uv == b->stride_uv && a->range == b->range &&
                      a->matrix == b->matrix && a->data_size == b->data_size && a->data != NULL && b->data != NULL &&
                      memcmp(a->data, b->data, a->data_size) == 0);
    for (y = 0; y < a->height; ++y) {
        for (x = 0; x < a->width; ++x) {
            if (qa_img_y(a, x, y) != qa_img_y(b, x, y)) {
                ++out->diff_pixels;
            }
        }
    }

    for (i = 0; i < manifest->roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        if (roi->role == ISP_EVAL_ROI_PRIMARY) {
            add_roi_single(a, roi, 0, &pa);
            add_roi_single(b, roi, 0, &pb);
        } else if (roi->role == ISP_EVAL_ROI_GUARD) {
            qd_roi_metrics gla, glb;
            double roi_luma_sum = 0.0, roi_chroma_sum = 0.0;
            size_t roi_luma_n = 0, roi_chroma_n = 0;
            double lmae, cmae, lgrad_a, lgrad_b, cgrad_a, cgrad_b;
            double lgrad_loss, cgrad_loss, noise_inc, noise_delta;
            double bright_loss, bright_gain;
            memset(&gla, 0, sizeof(gla));
            memset(&glb, 0, sizeof(glb));
            add_roi_single(a, roi, 1, &gla);
            add_roi_single(b, roi, 1, &glb);
            add_roi_pair_diff(a, b, roi, &roi_luma_sum, &roi_luma_n, &roi_chroma_sum, &roi_chroma_n);
            guard_luma_diff_sum += roi_luma_sum;
            guard_luma_diff_n += roi_luma_n;
            guard_chroma_diff_sum += roi_chroma_sum;
            guard_chroma_diff_n += roi_chroma_n;
            ga.luma_noise_sum += gla.luma_noise_sum;
            ga.luma_noise_n += gla.luma_noise_n;
            ga.luma_grad_sum += gla.luma_grad_sum;
            ga.luma_grad_n += gla.luma_grad_n;
            ga.chroma_noise_sum += gla.chroma_noise_sum;
            ga.chroma_noise_n += gla.chroma_noise_n;
            ga.chroma_grad_sum += gla.chroma_grad_sum;
            ga.chroma_grad_n += gla.chroma_grad_n;
            ga.outlier_energy_sum += gla.outlier_energy_sum;
            ga.outlier_count_sum += gla.outlier_count_sum;
            ga.pixel_n += gla.pixel_n;
            ga.bright_count_sum += gla.bright_count_sum;
            ga.bright_energy_sum += gla.bright_energy_sum;
            gb.luma_noise_sum += glb.luma_noise_sum;
            gb.luma_noise_n += glb.luma_noise_n;
            gb.luma_grad_sum += glb.luma_grad_sum;
            gb.luma_grad_n += glb.luma_grad_n;
            gb.chroma_noise_sum += glb.chroma_noise_sum;
            gb.chroma_noise_n += glb.chroma_noise_n;
            gb.chroma_grad_sum += glb.chroma_grad_sum;
            gb.chroma_grad_n += glb.chroma_grad_n;
            gb.outlier_energy_sum += glb.outlier_energy_sum;
            gb.outlier_count_sum += glb.outlier_count_sum;
            gb.pixel_n += glb.pixel_n;
            gb.bright_count_sum += glb.bright_count_sum;
            gb.bright_energy_sum += glb.bright_energy_sum;

            lmae = mean_of(roi_luma_sum, roi_luma_n);
            cmae = mean_of(roi_chroma_sum, roi_chroma_n);
            lgrad_a = mean_of(gla.luma_grad_sum, gla.luma_grad_n);
            lgrad_b = mean_of(glb.luma_grad_sum, glb.luma_grad_n);
            cgrad_a = mean_of(gla.chroma_grad_sum, gla.chroma_grad_n);
            cgrad_b = mean_of(glb.chroma_grad_sum, glb.chroma_grad_n);
            lgrad_loss = lgrad_a > 1e-9 ? (lgrad_a - lgrad_b) / lgrad_a : (lgrad_b > 1e-9 ? -1.0 : 0.0);
            cgrad_loss = cgrad_a > 1e-9 ? (cgrad_a - cgrad_b) / cgrad_a : (cgrad_b > 1e-9 ? -1.0 : 0.0);
            {
                double na = mean_of(gla.luma_noise_sum, gla.luma_noise_n);
                double nb = mean_of(glb.luma_noise_sum, glb.luma_noise_n);
                noise_inc = na > 1e-9 ? (nb - na) / na : (nb > 1e-9 ? 1e6 : 0.0);
                noise_delta = nb - na;
            }
            if (gla.bright_count_sum > 0.0) {
                bright_loss = (gla.bright_count_sum - glb.bright_count_sum) / gla.bright_count_sum;
            } else {
                bright_loss = glb.bright_count_sum > 0.0 ? -1.0 : 0.0;
            }
            bright_gain = -bright_loss;
            if (lmae > out->g_worst_luma_mae) out->g_worst_luma_mae = lmae;
            if (cmae > out->g_worst_chroma_mae) out->g_worst_chroma_mae = cmae;
            if (lgrad_loss > out->g_worst_luma_grad_loss) out->g_worst_luma_grad_loss = lgrad_loss;
            if (cgrad_loss > out->g_worst_chroma_grad_loss) out->g_worst_chroma_grad_loss = cgrad_loss;
            if (noise_inc > out->g_worst_luma_noise_increase) {
                out->g_worst_luma_noise_increase = noise_inc;
                out->g_worst_luma_noise_delta = noise_delta;
            }
            if (bright_loss > out->g_worst_bright_loss) out->g_worst_bright_loss = bright_loss;
            if (bright_gain > out->g_worst_bright_gain) out->g_worst_bright_gain = bright_gain;
        }
    }

    out->p_luma_noise_a = mean_of(pa.luma_noise_sum, pa.luma_noise_n);
    out->p_luma_noise_b = mean_of(pb.luma_noise_sum, pb.luma_noise_n);
    out->p_luma_grad_a = mean_of(pa.luma_grad_sum, pa.luma_grad_n);
    out->p_luma_grad_b = mean_of(pb.luma_grad_sum, pb.luma_grad_n);
    out->p_luma_grad_energy_a = mean_of(pa.luma_grad_energy_sum, pa.luma_grad_n);
    out->p_luma_grad_energy_b = mean_of(pb.luma_grad_energy_sum, pb.luma_grad_n);
    out->p_chroma_noise_a = mean_of(pa.chroma_noise_sum, pa.chroma_noise_n);
    out->p_chroma_noise_b = mean_of(pb.chroma_noise_sum, pb.chroma_noise_n);
    out->p_chroma_grad_a = mean_of(pa.chroma_grad_sum, pa.chroma_grad_n);
    out->p_chroma_grad_b = mean_of(pb.chroma_grad_sum, pb.chroma_grad_n);
    out->p_outlier_energy_a = per_pixel(pa.outlier_energy_sum, pa.pixel_n);
    out->p_outlier_energy_b = per_pixel(pb.outlier_energy_sum, pb.pixel_n);
    out->p_outlier_count_a = per_pixel(pa.outlier_count_sum, pa.pixel_n);
    out->p_outlier_count_b = per_pixel(pb.outlier_count_sum, pb.pixel_n);

    out->g_luma_mae = mean_of(guard_luma_diff_sum, guard_luma_diff_n);
    out->g_chroma_mae = mean_of(guard_chroma_diff_sum, guard_chroma_diff_n);
    out->g_luma_grad_a = mean_of(ga.luma_grad_sum, ga.luma_grad_n);
    out->g_luma_grad_b = mean_of(gb.luma_grad_sum, gb.luma_grad_n);
    out->g_chroma_grad_a = mean_of(ga.chroma_grad_sum, ga.chroma_grad_n);
    out->g_chroma_grad_b = mean_of(gb.chroma_grad_sum, gb.chroma_grad_n);
    out->g_luma_noise_a = mean_of(ga.luma_noise_sum, ga.luma_noise_n);
    out->g_luma_noise_b = mean_of(gb.luma_noise_sum, gb.luma_noise_n);
    out->g_bright_count_a = ga.bright_count_sum;
    out->g_bright_count_b = gb.bright_count_sum;
    out->g_bright_energy_a = ga.bright_energy_sum;
    out->g_bright_energy_b = gb.bright_energy_sum;
}

static double safe_ratio(double numerator, double denominator, double fallback)
{
    if (denominator > 1e-9) {
        return numerator / denominator;
    }
    return fallback;
}

int qd_classify_input(const char *module, const qd_features *f, int *behavior_out, char *diag,
                      size_t diag_size)
{
    double primary_improvement = 0.0;
    int primary_ok = 0;
    double luma_grad_ratio;
    double chroma_grad_ratio;
    int guard_clean;
    int guard_cost;
    const char *primary_label = "";

    if (module == NULL || f == NULL || behavior_out == NULL) {
        return -1;
    }
    if (f->identical) {
        *behavior_out = (int)QD_BEHAVIOR_NOCHANGE;
        if (diag && diag_size) {
            (void)snprintf(diag, diag_size, "identical A/B pixel data (diff_pixels=0)");
        }
        return 0;
    }

    if (strcmp(module, "luma_nr") == 0) {
        primary_improvement = safe_ratio(f->p_luma_noise_a - f->p_luma_noise_b, f->p_luma_noise_a, 0.0);
        primary_ok = f->p_luma_noise_a > 1e-9 && primary_improvement >= 0.10;
        primary_label = "primary_luma_noise_reduction";
    } else if (strcmp(module, "chroma_nr") == 0) {
        primary_improvement = safe_ratio(f->p_chroma_noise_a - f->p_chroma_noise_b, f->p_chroma_noise_a, 0.0);
        primary_ok = f->p_chroma_noise_a > 1e-9 && primary_improvement >= 0.10;
        primary_label = "primary_chroma_noise_reduction";
    } else if (strcmp(module, "sharpness") == 0) {
        primary_improvement = safe_ratio(f->p_luma_grad_energy_b - f->p_luma_grad_energy_a,
                                         f->p_luma_grad_energy_a, 0.0);
        primary_ok = f->p_luma_grad_energy_a > 1e-9 && primary_improvement >= 0.10;
        primary_label = "primary_luma_gradient_energy_increase";
    } else if (strcmp(module, "dpc") == 0 || strcmp(module, "despike") == 0) {
        primary_improvement = safe_ratio(f->p_outlier_energy_a - f->p_outlier_energy_b, f->p_outlier_energy_a, 0.0);
        primary_ok = f->p_outlier_energy_a > 1e-9 && primary_improvement >= 0.30;
        primary_label = "primary_outlier_energy_reduction";
    } else {
        if (diag && diag_size) {
            (void)snprintf(diag, diag_size, "unknown detail module '%s'", module);
        }
        return -1;
    }

    luma_grad_ratio = safe_ratio(f->g_luma_grad_b, f->g_luma_grad_a, 1.0);
    chroma_grad_ratio = safe_ratio(f->g_chroma_grad_b, f->g_chroma_grad_a, 1.0);

    /* Clean uses the worst individual guard ROI so a damaged ROI cannot be diluted. */
    guard_clean = f->g_worst_luma_mae <= 2.0 && f->g_worst_chroma_mae <= 2.0 &&
                  f->g_worst_luma_grad_loss <= 0.10 && f->g_worst_chroma_grad_loss <= 0.10 &&
                  (f->g_worst_luma_noise_increase <= 0.10 ||
                   (f->g_worst_luma_noise_delta <= 0.5 && f->g_worst_luma_noise_increase <= 0.20)) &&
                  f->g_worst_bright_loss <= 0.20 && f->g_worst_bright_gain <= 0.20;

    guard_cost = 0;
    if (f->g_worst_luma_mae >= 3.0 || f->g_worst_chroma_mae >= 3.0 ||
        f->g_worst_luma_grad_loss >= 0.20 || f->g_worst_chroma_grad_loss >= 0.20) {
        guard_cost = 1;
    }
    if (f->g_worst_luma_noise_increase >= 0.20 && f->g_worst_luma_noise_delta >= 0.5) {
        guard_cost = 1;
    }
    if (f->g_worst_bright_loss >= 0.30 || f->g_worst_bright_gain >= 0.30) {
        guard_cost = 1;
    }

    if (diag && diag_size) {
        (void)snprintf(diag, diag_size,
                       "%s=%.4f primary_ok=%d guard_luma_mae=%.4f guard_chroma_mae=%.4f "
                       "guard_luma_grad_ratio=%.4f guard_chroma_grad_ratio=%.4f guard_luma_noise=%.4f->%.4f "
                       "guard_bright_count=%.0f->%.0f worst_luma_mae=%.4f worst_grad_loss=%.4f "
                       "worst_bright_loss=%.4f guard_clean=%d guard_cost=%d",
                       primary_label, primary_improvement, primary_ok, f->g_luma_mae, f->g_chroma_mae,
                       luma_grad_ratio, chroma_grad_ratio, f->g_luma_noise_a, f->g_luma_noise_b,
                       f->g_bright_count_a, f->g_bright_count_b, f->g_worst_luma_mae,
                       f->g_worst_luma_grad_loss, f->g_worst_bright_loss, guard_clean, guard_cost);
    }

    if (!primary_ok) {
        if (diag && diag_size) {
            size_t used = strlen(diag);
            if (used + 32u < diag_size) {
                (void)snprintf(diag + used, diag_size - used, " (primary feature not improved)");
            }
        }
        return -1;
    }
    if (guard_clean && !guard_cost) {
        *behavior_out = (int)QD_BEHAVIOR_IMPROVED;
        return 0;
    }
    if (guard_cost && !guard_clean) {
        *behavior_out = (int)QD_BEHAVIOR_COST;
        return 0;
    }
    if (diag && diag_size) {
        size_t used = strlen(diag);
        if (used + 48u < diag_size) {
            (void)snprintf(diag + used, diag_size - used,
                           guard_clean ? " (guard both clean and cost)" : " (guard neither clean nor obvious cost)");
        }
    }
    return -1;
}

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (uint8_t)(v + 0.5);
}

void qd_image_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t out[3])
{
    if (img->format == ISP_EVAL_PIX_RGB24) {
        const unsigned char *p = img->data + ((size_t)y * img->width + x) * 3u;
        out[0] = p[0];
        out[1] = p[1];
        out[2] = p[2];
        return;
    } else {
        double yv = (double)image_y(img, x, y);
        double cb = (double)image_u(img, x / 2u, y / 2u) - 128.0;
        double cr = (double)image_v(img, x / 2u, y / 2u) - 128.0;
        double kr, kb, kg, r, g, b;
        if (img->range == ISP_EVAL_RANGE_LIMITED) {
            yv = (yv - 16.0) * (255.0 / 219.0);
            cb *= 255.0 / 224.0;
            cr *= 255.0 / 224.0;
        }
        if (img->matrix == ISP_EVAL_MATRIX_BT709) {
            kr = 0.2126;
            kb = 0.0722;
        } else {
            kr = 0.299;
            kb = 0.114;
        }
        kg = 1.0 - kr - kb;
        r = yv + 2.0 * (1.0 - kr) * cr;
        b = yv + 2.0 * (1.0 - kb) * cb;
        g = yv - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr;
        out[0] = clamp_round_u8(r);
        out[1] = clamp_round_u8(g);
        out[2] = clamp_round_u8(b);
    }
}
