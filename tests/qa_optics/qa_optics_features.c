#include "qa_optics_features.h"

#include <string.h>

double qo_sqrt(double v)
{
    double x;
    int i;
    if (v <= 0.0) {
        return 0.0;
    }
    x = v >= 1.0 ? v : 1.0;
    for (i = 0; i < 64; ++i) {
        x = 0.5 * (x + v / x);
    }
    return x;
}

static size_t uv_offset(const qa_image *img, uint32_t cx, uint32_t cy)
{
    size_t y_bytes = (size_t)img->width * img->height;
    return y_bytes + (size_t)cy * img->width + (size_t)cx * 2u;
}

uint8_t qo_img_y(const qa_image *img, uint32_t x, uint32_t y)
{
    return img->data[(size_t)y * img->width + x];
}

uint8_t qo_img_u(const qa_image *img, uint32_t x, uint32_t y)
{
    return img->data[uv_offset(img, x / 2u, y / 2u)];
}

uint8_t qo_img_v(const qa_image *img, uint32_t x, uint32_t y)
{
    return img->data[uv_offset(img, x / 2u, y / 2u) + 1u];
}

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return (uint8_t)(v + 0.5);
}

void qo_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t out[3])
{
    double yv = (double)qo_img_y(img, x, y);
    double cb = (double)qo_img_u(img, x, y) - 128.0;
    double cr = (double)qo_img_v(img, x, y) - 128.0;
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

int qo_frames_identical(const qa_image *a, const qa_image *b)
{
    return a->format == b->format && a->width == b->width && a->height == b->height &&
           a->stride_y == b->stride_y && a->stride_uv == b->stride_uv && a->range == b->range &&
           a->matrix == b->matrix && a->data_size == b->data_size && a->data != NULL && b->data != NULL &&
           memcmp(a->data, b->data, a->data_size) == 0;
}

int qo_roi_y_equal(const qa_image *a, const qa_image *b, const isp_eval_roi *roi)
{
    uint32_t y, x;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            if (qo_img_y(a, x, y) != qo_img_y(b, x, y)) return 0;
        }
    }
    return 1;
}

int qo_roi_uv_equal(const qa_image *a, const qa_image *b, const isp_eval_roi *roi)
{
    uint32_t cy, cx;
    uint32_t cx0 = roi->x / 2u;
    uint32_t cx1 = (roi->x + roi->width - 1u) / 2u;
    uint32_t cy0 = roi->y / 2u;
    uint32_t cy1 = (roi->y + roi->height - 1u) / 2u;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            size_t oa = uv_offset(a, cx, cy);
            size_t ob = uv_offset(b, cx, cy);
            if (a->data[oa] != b->data[ob] || a->data[oa + 1u] != b->data[ob + 1u]) return 0;
        }
    }
    return 1;
}

void qo_roi_y_stats(const qa_image *img, const isp_eval_roi *roi, double *mean, uint8_t *min_y, uint8_t *max_y)
{
    uint32_t y, x;
    double sum = 0.0;
    uint32_t count = 0;
    uint8_t mn = 255u, mx = 0u;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            uint8_t v = qo_img_y(img, x, y);
            sum += (double)v;
            ++count;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    if (mean != NULL) *mean = count > 0u ? sum / (double)count : 0.0;
    if (min_y != NULL) *min_y = mn;
    if (max_y != NULL) *max_y = mx;
}

double qo_roi_y_mean(const qa_image *img, const isp_eval_roi *roi)
{
    double mean = 0.0;
    qo_roi_y_stats(img, roi, &mean, NULL, NULL);
    return mean;
}

size_t qo_roi_y_count(const qa_image *img, const isp_eval_roi *roi, uint8_t value)
{
    uint32_t y, x;
    size_t count = 0;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            if (qo_img_y(img, x, y) == value) ++count;
        }
    }
    return count;
}

size_t qo_roi_y_count_le(const qa_image *img, const isp_eval_roi *roi, uint8_t limit)
{
    uint32_t y, x;
    size_t count = 0;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            if (qo_img_y(img, x, y) <= limit) ++count;
        }
    }
    return count;
}

double qo_roi_luma_grad_rms(const qa_image *img, const isp_eval_roi *roi)
{
    uint32_t y, x;
    double sum_sq = 0.0;
    size_t edges = 0;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x + 1u < roi->x + roi->width; ++x) {
            double d = (double)qo_img_y(img, x + 1u, y) - (double)qo_img_y(img, x, y);
            sum_sq += d * d;
            ++edges;
        }
    }
    for (y = roi->y; y + 1u < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            double d = (double)qo_img_y(img, x, y + 1u) - (double)qo_img_y(img, x, y);
            sum_sq += d * d;
            ++edges;
        }
    }
    return edges > 0u ? qo_sqrt(sum_sq / (double)edges) : 0.0;
}

double qo_roi_mean_absdiff_luma(const qa_image *a, const qa_image *b, const isp_eval_roi *roi)
{
    uint32_t y, x;
    double sum = 0.0;
    size_t count = 0;
    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            int d = (int)qo_img_y(a, x, y) - (int)qo_img_y(b, x, y);
            sum += (double)(d < 0 ? -d : d);
            ++count;
        }
    }
    return count > 0u ? sum / (double)count : 0.0;
}

size_t qo_roi_chroma_samples(const qa_image *img, const isp_eval_roi *roi)
{
    uint32_t cx0 = roi->x / 2u;
    uint32_t cx1 = (roi->x + roi->width - 1u) / 2u;
    uint32_t cy0 = roi->y / 2u;
    uint32_t cy1 = (roi->y + roi->height - 1u) / 2u;
    (void)img;
    return (size_t)(cx1 - cx0 + 1u) * (size_t)(cy1 - cy0 + 1u);
}

void qo_roi_chroma_stats(const qa_image *img, const isp_eval_roi *roi, double *mean_u, double *mean_v,
                         double *mean_l1, double *max_l1)
{
    uint32_t cx0 = roi->x / 2u;
    uint32_t cx1 = (roi->x + roi->width - 1u) / 2u;
    uint32_t cy0 = roi->y / 2u;
    uint32_t cy1 = (roi->y + roi->height - 1u) / 2u;
    uint32_t cx, cy;
    double su = 0.0, sv = 0.0, sl1 = 0.0, ml1 = 0.0;
    size_t n = 0;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            size_t off = uv_offset(img, cx, cy);
            int du = (int)img->data[off] - 128;
            int dv = (int)img->data[off + 1u] - 128;
            double l1 = (double)(du < 0 ? -du : du) + (double)(dv < 0 ? -dv : dv);
            su += (double)img->data[off];
            sv += (double)img->data[off + 1u];
            sl1 += l1;
            if (l1 > ml1) ml1 = l1;
            ++n;
        }
    }
    if (mean_u) *mean_u = n > 0u ? su / (double)n : 0.0;
    if (mean_v) *mean_v = n > 0u ? sv / (double)n : 0.0;
    if (mean_l1) *mean_l1 = n > 0u ? sl1 / (double)n : 0.0;
    if (max_l1) *max_l1 = ml1;
}

size_t qo_roi_chroma_non_neutral_samples(const qa_image *img, const isp_eval_roi *roi)
{
    uint32_t cx0 = roi->x / 2u;
    uint32_t cx1 = (roi->x + roi->width - 1u) / 2u;
    uint32_t cy0 = roi->y / 2u;
    uint32_t cy1 = (roi->y + roi->height - 1u) / 2u;
    uint32_t cx, cy;
    size_t n = 0;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            size_t off = uv_offset(img, cx, cy);
            if (img->data[off] != 128u || img->data[off + 1u] != 128u) ++n;
        }
    }
    return n;
}

double qo_roi_chroma_grad_rms(const qa_image *img, const isp_eval_roi *roi)
{
    uint32_t cx0 = roi->x / 2u;
    uint32_t cx1 = (roi->x + roi->width - 1u) / 2u;
    uint32_t cy0 = roi->y / 2u;
    uint32_t cy1 = (roi->y + roi->height - 1u) / 2u;
    uint32_t cx, cy;
    double sum_sq = 0.0;
    size_t edges = 0;
    for (cy = cy0; cy <= cy1; ++cy) {
        for (cx = cx0; cx <= cx1; ++cx) {
            size_t off = uv_offset(img, cx, cy);
            if (cx < cx1) {
                size_t off2 = uv_offset(img, cx + 1u, cy);
                double du = (double)img->data[off2] - (double)img->data[off];
                double dv = (double)img->data[off2 + 1u] - (double)img->data[off + 1u];
                sum_sq += du * du + dv * dv;
                ++edges;
            }
            if (cy < cy1) {
                size_t off2 = uv_offset(img, cx, cy + 1u);
                double du = (double)img->data[off2] - (double)img->data[off];
                double dv = (double)img->data[off2 + 1u] - (double)img->data[off + 1u];
                sum_sq += du * du + dv * dv;
                ++edges;
            }
        }
    }
    return edges > 0u ? qo_sqrt(sum_sq / (double)edges) : 0.0;
}

void qo_full_frame_rgb_stats(const qa_image *img, double *max_rgb, size_t *rgb_clip_ge250)
{
    uint32_t y, x;
    double mx = 0.0;
    size_t clip = 0;
    for (y = 0; y < img->height; ++y) {
        for (x = 0; x < img->width; ++x) {
            uint8_t rgb[3];
            int i;
            int pixel_max = 0;
            qo_pixel_rgb(img, x, y, rgb);
            for (i = 0; i < 3; ++i) {
                if ((int)rgb[i] > pixel_max) pixel_max = (int)rgb[i];
                if ((double)rgb[i] > mx) mx = (double)rgb[i];
            }
            if (pixel_max >= 250) ++clip;
        }
    }
    if (max_rgb) *max_rgb = mx;
    if (rgb_clip_ge250) *rgb_clip_ge250 = clip;
}
