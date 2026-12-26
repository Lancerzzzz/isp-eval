#include "qa_render_features.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QR_FULL_FRAME_ROI_NAME "qa_full_frame"

static double qr_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double qr_min_d(double a, double b)
{
    return a < b ? a : b;
}

static double qr_max_d(double a, double b)
{
    return a > b ? a : b;
}

static uint8_t qr_clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (uint8_t)(v + 0.5);
}

void qr_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t rgb[3])
{
    double yv, cb, cr, kr, kb, kg, r, g, b;

    if (img == NULL) {
        rgb[0] = rgb[1] = rgb[2] = 0;
        return;
    }
    if (img->format == ISP_EVAL_PIX_RGB24) {
        const unsigned char *p = qa_img_rgb(img, x, y);
        rgb[0] = p[0];
        rgb[1] = p[1];
        rgb[2] = p[2];
        return;
    }
    if (img->format != ISP_EVAL_PIX_NV12) {
        rgb[0] = rgb[1] = rgb[2] = 0;
        return;
    }
    yv = (double)qa_img_y(img, x, y);
    cb = (double)qa_img_u(img, x, y) - 128.0;
    cr = (double)qa_img_v(img, x, y) - 128.0;
    if (img->range == ISP_EVAL_RANGE_LIMITED) {
        yv = (yv - 16.0) * (255.0 / 219.0);
        cb = cb * (255.0 / 224.0);
        cr = cr * (255.0 / 224.0);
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
    rgb[0] = qr_clamp_round_u8(r);
    rgb[1] = qr_clamp_round_u8(g);
    rgb[2] = qr_clamp_round_u8(b);
}

static double qr_rgb_luma(const uint8_t rgb[3])
{
    return 0.2126 * (double)rgb[0] + 0.7152 * (double)rgb[1] + 0.0722 * (double)rgb[2];
}

double qr_images_rgb_mae(const qa_image *a, const qa_image *b, const isp_eval_roi *roi)
{
    uint32_t y, x;
    double sum = 0.0;
    double count;
    if (a == NULL || b == NULL || roi == NULL || roi->width == 0u || roi->height == 0u) {
        return -1.0;
    }
    if (roi->x + roi->width > a->width || roi->y + roi->height > a->height ||
        roi->x + roi->width > b->width || roi->y + roi->height > b->height) {
        return -1.0;
    }
    for (y = 0; y < roi->height; ++y) {
        for (x = 0; x < roi->width; ++x) {
            uint8_t pa[3], pb[3];
            qr_pixel_rgb(a, roi->x + x, roi->y + y, pa);
            qr_pixel_rgb(b, roi->x + x, roi->y + y, pb);
            sum += qr_abs((double)pa[0] - (double)pb[0]) + qr_abs((double)pa[1] - (double)pb[1]) +
                   qr_abs((double)pa[2] - (double)pb[2]);
        }
    }
    count = (double)roi->width * (double)roi->height * 3.0;
    return count > 0.0 ? sum / count : -1.0;
}

void qr_region_stats_compute(const qa_image *img, const isp_eval_roi *roi, const qa_image *ref,
                             qr_region_stats *out)
{
    uint32_t w, h, x, y;
    double *lum = NULL;
    double sum_luma = 0.0, sum_chroma = 0.0, sum_cast = 0.0, sum_warmth = 0.0;
    double sum_ref_rgb = 0.0, sum_ref_luma = 0.0;
    double clip_count = 0.0;
    double count;

    memset(out, 0, sizeof(*out));
    out->rgb_mae_ref = -1.0;
    out->luma_mae_ref = -1.0;
    if (img == NULL || roi == NULL || roi->width == 0u || roi->height == 0u) {
        return;
    }
    w = roi->width;
    h = roi->height;
    lum = (double *)malloc((size_t)w * (size_t)h * sizeof(double));
    if (lum == NULL) {
        return;
    }
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            uint8_t rgb[3];
            double l, maxc, minc;
            qr_pixel_rgb(img, roi->x + x, roi->y + y, rgb);
            l = qr_rgb_luma(rgb);
            lum[(size_t)y * w + x] = l;
            sum_luma += l;
            maxc = qr_max_d(qr_max_d((double)rgb[0], (double)rgb[1]), (double)rgb[2]);
            minc = qr_min_d(qr_min_d((double)rgb[0], (double)rgb[1]), (double)rgb[2]);
            sum_chroma += maxc - minc;
            sum_cast += qr_abs((double)rgb[0] - (double)rgb[1]) + qr_abs((double)rgb[1] - (double)rgb[2]);
            sum_warmth += (double)rgb[0] - (double)rgb[2];
            if (rgb[0] <= 1u || rgb[0] >= 254u || rgb[1] <= 1u || rgb[1] >= 254u || rgb[2] <= 1u ||
                rgb[2] >= 254u) {
                clip_count += 1.0;
            }
            if (ref != NULL) {
                uint8_t rr[3];
                double rl;
                qr_pixel_rgb(ref, roi->x + x, roi->y + y, rr);
                sum_ref_rgb += qr_abs((double)rgb[0] - (double)rr[0]) +
                               qr_abs((double)rgb[1] - (double)rr[1]) +
                               qr_abs((double)rgb[2] - (double)rr[2]);
                rl = qr_rgb_luma(rr);
                sum_ref_luma += qr_abs(l - rl);
            }
        }
    }
    count = (double)w * (double)h;
    out->mean_luma = sum_luma / count;
    out->chroma = sum_chroma / count;
    out->cast = sum_cast / count;
    out->warmth = sum_warmth / count;
    out->clip = clip_count / count;
    if (ref != NULL) {
        out->rgb_mae_ref = sum_ref_rgb / (count * 3.0);
        out->luma_mae_ref = sum_ref_luma / count;
    }
    {
        double dev = 0.0;
        size_t i, total = (size_t)w * (size_t)h;
        for (i = 0; i < total; ++i) {
            dev += qr_abs(lum[i] - out->mean_luma);
        }
        out->luma_dev = dev / count;
    }
    {
        double gsum = 0.0;
        double gcount = 0.0;
        for (y = 0; y < h; ++y) {
            for (x = 0; x < w; ++x) {
                double l = lum[(size_t)y * w + x];
                if (x + 1u < w) {
                    gsum += qr_abs(lum[(size_t)y * w + x + 1u] - l);
                    gcount += 1.0;
                }
                if (y + 1u < h) {
                    gsum += qr_abs(lum[(size_t)(y + 1u) * w + x] - l);
                    gcount += 1.0;
                }
            }
        }
        out->grad = gcount > 0.0 ? gsum / gcount : 0.0;
    }
    if (w >= 3u && h >= 3u) {
        double hsum = 0.0;
        double hcount = 0.0;
        for (y = 1; y + 1u < h; ++y) {
            for (x = 1; x + 1u < w; ++x) {
                double l = lum[(size_t)y * w + x];
                double avg = (lum[(size_t)y * w + x - 1u] + lum[(size_t)y * w + x + 1u] +
                              lum[(size_t)(y - 1u) * w + x] + lum[(size_t)(y + 1u) * w + x]) *
                             0.25;
                hsum += qr_abs(l - avg);
                hcount += 1.0;
            }
        }
        out->hf = hcount > 0.0 ? hsum / hcount : 0.0;
    }
    free(lum);
}

int qr_image_to_rgb_buffer(const qa_image *img, unsigned char **out_rgb)
{
    size_t total;
    unsigned char *buf;
    uint32_t y, x;
    if (img == NULL || out_rgb == NULL) {
        return -1;
    }
    *out_rgb = NULL;
    total = (size_t)img->width * (size_t)img->height * 3u;
    buf = (unsigned char *)malloc(total);
    if (buf == NULL) {
        return -1;
    }
    for (y = 0; y < img->height; ++y) {
        for (x = 0; x < img->width; ++x) {
            uint8_t rgb[3];
            qr_pixel_rgb(img, x, y, rgb);
            memcpy(buf + ((size_t)y * img->width + x) * 3u, rgb, 3u);
        }
    }
    *out_rgb = buf;
    return 0;
}

void qr_sample_free(qr_sample *s)
{
    int k;
    if (s == NULL) {
        return;
    }
    qa_images_free(&s->a);
    qa_images_free(&s->b);
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        if (s->ref_loaded[k]) {
            qa_images_free(&s->refs[k]);
            s->ref_loaded[k] = 0;
        }
    }
}

int qr_sample_load(qr_sample *s, const char *manifest_path, const char *module, const char *case_id, char *err,
                   size_t err_size)
{
    isp_eval_error lerr;
    isp_eval_status st;
    int k;

    memset(s, 0, sizeof(*s));
    s->mod = qr_find_module(module);
    s->expect = qr_find_case(case_id);
    if (s->mod == NULL || s->expect == NULL || strcmp(s->expect->module, module) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "unknown module/case expectation '%s'/'%s'", module, case_id);
        }
        return -1;
    }
    if (snprintf(s->manifest_path, sizeof(s->manifest_path), "%s", manifest_path) < 0 ||
        strlen(manifest_path) >= sizeof(s->manifest_path) ||
        qr_dirname(manifest_path, s->dir, sizeof(s->dir)) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "manifest path too long or invalid: '%s'", manifest_path);
        }
        return -1;
    }
    isp_eval_error_clear(&lerr);
    st = isp_eval_manifest_load_file(manifest_path, &s->m, &lerr);
    if (st != ISP_EVAL_OK) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "manifest load failed: %s", lerr.message);
        }
        return -1;
    }
    isp_eval_error_clear(&lerr);
    if (qa_source_read_all(&s->m.arm_a, NULL, &s->a, err, err_size) != 0) {
        return -1;
    }
    isp_eval_error_clear(&lerr);
    if (qa_source_read_all(&s->m.arm_b, NULL, &s->b, err, err_size) != 0) {
        qa_images_free(&s->a);
        return -1;
    }
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        const isp_eval_ref_spec *ref = &s->m.refs[k];
        if (ref->present && ref->valid) {
            isp_eval_error_clear(&lerr);
            if (qa_source_read_all(&ref->source, NULL, &s->refs[k], err, err_size) != 0) {
                qr_sample_free(s);
                return -1;
            }
            s->ref_loaded[k] = 1;
        }
    }
    return 0;
}

static const isp_eval_roi *qr_find_roi(const isp_eval_manifest *m, const char *name, isp_eval_roi_role role)
{
    size_t i;
    if (m == NULL || name == NULL) {
        return NULL;
    }
    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].name, name) == 0 && m->rois[i].role == role) {
            return &m->rois[i];
        }
    }
    return NULL;
}

static const isp_eval_roi *qr_find_roi_any(const isp_eval_manifest *m, const char *name)
{
    size_t i;
    if (m == NULL || name == NULL) {
        return NULL;
    }
    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].name, name) == 0) {
            return &m->rois[i];
        }
    }
    return NULL;
}

static const qa_image *qr_ref_frame(const qr_sample *s, isp_eval_ref_kind kind)
{
    if (s == NULL || kind < 0 || kind >= ISP_EVAL_REF_KIND_COUNT || !s->ref_loaded[kind] ||
        s->refs[kind].count < 1u) {
        return NULL;
    }
    return &s->refs[kind].frames[0];
}

static size_t qr_scored_frames(const isp_eval_manifest *m, uint32_t *out, size_t cap)
{
    size_t i;
    if (m == NULL) {
        return 0;
    }
    if ((size_t)m->frame_count > cap) {
        return 0;
    }
    for (i = 0; i < (size_t)m->frame_count; ++i) {
        out[i] = m->start_frame + (uint32_t)i;
    }
    return (size_t)m->frame_count;
}

static int qr_text_has_synthetic_marker_comment(const char *text)
{
    const char *p = text;
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        size_t i = 0;
        if (len > 0u && p[len - 1u] == '\r') {
            --len;
        }
        while (i < len && (p[i] == ' ' || p[i] == '\t')) {
            ++i;
        }
        if (i < len && p[i] == '#') {
            char copy[512];
            size_t clen = len - i;
            if (clen >= sizeof(copy)) {
                clen = sizeof(copy) - 1u;
            }
            memcpy(copy, p + i, clen);
            copy[clen] = '\0';
            if (qa_str_contains(copy, "synthetic") || qa_str_contains(copy, "generated by isp_eval_synth")) {
                return 1;
            }
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    return 0;
}

static int qr_check_roi_bounds(qa_ctx *ctx, const char *test, const isp_eval_manifest *m, const isp_eval_roi *roi,
                               const char *label)
{
    uint64_t x1 = (uint64_t)roi->x + (uint64_t)roi->width;
    uint64_t y1 = (uint64_t)roi->y + (uint64_t)roi->height;
    int ok = roi->width > 0u && roi->height > 0u && x1 <= (uint64_t)m->arm_a.width &&
             y1 <= (uint64_t)m->arm_a.height;
    QA_CHECK(ctx, ok, "%s: %s ROI '%s' invalid/out of bounds (%ux%u at %u,%u in %ux%u)", test, label, roi->name,
             (unsigned)roi->width, (unsigned)roi->height, (unsigned)roi->x, (unsigned)roi->y,
             (unsigned)m->arm_a.width, (unsigned)m->arm_a.height);
    return ok;
}

static void qr_rgb_non_degenerate(const qa_image *ref, double *range_out, double *mad_out)
{
    uint32_t x, y;
    double minc[3] = {255.0, 255.0, 255.0}, maxc[3] = {0.0, 0.0, 0.0};
    double sum[3] = {0.0, 0.0, 0.0}, mad = 0.0, range = 0.0;
    double count = (double)ref->width * (double)ref->height;
    int c;
    if (count <= 0.0) {
        if (range_out) {
            *range_out = 0.0;
        }
        if (mad_out) {
            *mad_out = 0.0;
        }
        return;
    }
    for (y = 0; y < ref->height; ++y) {
        for (x = 0; x < ref->width; ++x) {
            uint8_t rgb[3];
            qr_pixel_rgb(ref, x, y, rgb);
            for (c = 0; c < 3; ++c) {
                if ((double)rgb[c] < minc[c]) {
                    minc[c] = (double)rgb[c];
                }
                if ((double)rgb[c] > maxc[c]) {
                    maxc[c] = (double)rgb[c];
                }
                sum[c] += (double)rgb[c];
            }
        }
    }
    for (c = 0; c < 3; ++c) {
        double mean = sum[c] / count;
        double r = maxc[c] - minc[c];
        if (r > range) {
            range = r;
        }
        sum[c] = mean;
    }
    for (y = 0; y < ref->height; ++y) {
        for (x = 0; x < ref->width; ++x) {
            uint8_t rgb[3];
            qr_pixel_rgb(ref, x, y, rgb);
            for (c = 0; c < 3; ++c) {
                mad += qr_abs((double)rgb[c] - sum[c]);
            }
        }
    }
    mad /= count * 3.0;
    if (range_out) {
        *range_out = range;
    }
    if (mad_out) {
        *mad_out = mad;
    }
}

static int qr_cell_mean_rgb(const qa_image *img, const isp_eval_roi *primary, uint32_t base_x, uint32_t base_y,
                            uint32_t base_w, uint32_t base_h, uint32_t cols, uint32_t rows, uint32_t inset,
                            uint32_t col, uint32_t row, double mean[3])
{
    uint32_t x0, x1, y0, y1, sx, sy, ex, ey, x, y;
    double sum[3] = {0.0, 0.0, 0.0};
    double count = 0.0;
    (void)primary;
    if (cols == 0u || rows == 0u || col >= cols || row >= rows || base_w == 0u || base_h == 0u) {
        return -1;
    }
    x0 = (uint32_t)(((uint64_t)col * (uint64_t)base_w) / (uint64_t)cols);
    x1 = (uint32_t)((((uint64_t)col + 1u) * (uint64_t)base_w) / (uint64_t)cols);
    y0 = (uint32_t)(((uint64_t)row * (uint64_t)base_h) / (uint64_t)rows);
    y1 = (uint32_t)((((uint64_t)row + 1u) * (uint64_t)base_h) / (uint64_t)rows);
    if (x1 <= x0 || y1 <= y0 || (x1 - x0) <= 2u * inset || (y1 - y0) <= 2u * inset) {
        return -1;
    }
    sx = base_x + x0 + inset;
    ex = base_x + x1 - inset;
    sy = base_y + y0 + inset;
    ey = base_y + y1 - inset;
    if (sx >= ex || sy >= ey || ex > img->width || ey > img->height) {
        return -1;
    }
    for (y = sy; y < ey; ++y) {
        for (x = sx; x < ex; ++x) {
            uint8_t rgb[3];
            qr_pixel_rgb(img, x, y, rgb);
            sum[0] += (double)rgb[0];
            sum[1] += (double)rgb[1];
            sum[2] += (double)rgb[2];
            count += 1.0;
        }
    }
    if (count <= 0.0) {
        return -1;
    }
    mean[0] = sum[0] / count;
    mean[1] = sum[1] / count;
    mean[2] = sum[2] / count;
    return 0;
}

static void qr_rgb_to_hsv(double r, double g, double b, double *h, double *s, double *v)
{
    double rn = r / 255.0, gn = g / 255.0, bn = b / 255.0;
    double maxc = qr_max_d(qr_max_d(rn, gn), bn);
    double minc = qr_min_d(qr_min_d(rn, gn), bn);
    double delta = maxc - minc;
    *v = maxc;
    *s = maxc > 1e-12 ? delta / maxc : 0.0;
    if (delta <= 1e-12) {
        *h = 0.0;
        return;
    }
    if (maxc == rn) {
        *h = 60.0 * ((gn - bn) / delta);
        if (*h < 0.0) {
            *h += 360.0;
        }
    } else if (maxc == gn) {
        *h = 60.0 * ((bn - rn) / delta + 2.0);
    } else {
        *h = 60.0 * ((rn - gn) / delta + 4.0);
    }
    if (*h >= 360.0) {
        *h -= 360.0;
    }
}

static double qr_hue_circ_diff(double h1, double h2)
{
    double d = qr_abs(h1 - h2);
    if (d > 180.0) {
        d = 360.0 - d;
    }
    return d;
}

typedef struct qr_chart_stats {
    size_t cells;
    double rgb_err_a;
    double rgb_err_b;
    double hsv_dist_a;
    double hsv_dist_b;
    double hue_err_a;
    double hue_err_b;
    double sat_err_a;
    double sat_err_b;
    double val_err_a;
    double val_err_b;
} qr_chart_stats;

static int qr_chart_stats_compute(const qa_image *a, const qa_image *b, const qa_image *ref,
                                  const isp_eval_roi *primary, uint32_t cols, uint32_t rows, uint32_t inset,
                                  qr_chart_stats *out)
{
    uint32_t col, row;
    size_t cells = 0;
    double hue_w_a = 0.0, hue_w_b = 0.0, hue_sum_a = 0.0, hue_sum_b = 0.0;
    memset(out, 0, sizeof(*out));
    if (a == NULL || b == NULL || ref == NULL || primary == NULL || cols == 0u || rows == 0u) {
        return -1;
    }
    if ((uint64_t)cols * (uint64_t)rows > 4096u) {
        return -1;
    }
    for (row = 0; row < rows; ++row) {
        for (col = 0; col < cols; ++col) {
            double mref[3], ma[3], mb[3];
            double hr, sr, vr, ha, sa, va, hb, sb, vb;
            double circ_a, circ_b, dist_a, dist_b;
            if (qr_cell_mean_rgb(ref, NULL, 0u, 0u, ref->width, ref->height, cols, rows, inset, col, row,
                                 mref) != 0 ||
                qr_cell_mean_rgb(a, primary, primary->x, primary->y, primary->width, primary->height, cols, rows,
                                 inset, col, row, ma) != 0 ||
                qr_cell_mean_rgb(b, primary, primary->x, primary->y, primary->width, primary->height, cols, rows,
                                 inset, col, row, mb) != 0) {
                return -1;
            }
            qr_rgb_to_hsv(mref[0], mref[1], mref[2], &hr, &sr, &vr);
            qr_rgb_to_hsv(ma[0], ma[1], ma[2], &ha, &sa, &va);
            qr_rgb_to_hsv(mb[0], mb[1], mb[2], &hb, &sb, &vb);
            out->rgb_err_a += (qr_abs(ma[0] - mref[0]) + qr_abs(ma[1] - mref[1]) + qr_abs(ma[2] - mref[2])) / 3.0;
            out->rgb_err_b += (qr_abs(mb[0] - mref[0]) + qr_abs(mb[1] - mref[1]) + qr_abs(mb[2] - mref[2])) / 3.0;
            circ_a = qr_hue_circ_diff(ha, hr);
            circ_b = qr_hue_circ_diff(hb, hr);
            dist_a = 0.5 * (circ_a / 180.0) * qr_min_d(sa, sr) + qr_abs(sa - sr) + qr_abs(va - vr);
            dist_b = 0.5 * (circ_b / 180.0) * qr_min_d(sb, sr) + qr_abs(sb - sr) + qr_abs(vb - vr);
            out->hsv_dist_a += dist_a;
            out->hsv_dist_b += dist_b;
            hue_sum_a += circ_a * qr_min_d(sa, sr);
            hue_w_a += qr_min_d(sa, sr);
            hue_sum_b += circ_b * qr_min_d(sb, sr);
            hue_w_b += qr_min_d(sb, sr);
            out->sat_err_a += qr_abs(sa - sr);
            out->sat_err_b += qr_abs(sb - sr);
            out->val_err_a += qr_abs(va - vr);
            out->val_err_b += qr_abs(vb - vr);
            ++cells;
        }
    }
    if (cells == 0u) {
        return -1;
    }
    out->cells = cells;
    out->rgb_err_a /= (double)cells;
    out->rgb_err_b /= (double)cells;
    out->hsv_dist_a /= (double)cells;
    out->hsv_dist_b /= (double)cells;
    out->sat_err_a /= (double)cells;
    out->sat_err_b /= (double)cells;
    out->val_err_a /= (double)cells;
    out->val_err_b /= (double)cells;
    out->hue_err_a = hue_w_a > 1e-9 ? hue_sum_a / hue_w_a : 0.0;
    out->hue_err_b = hue_w_b > 1e-9 ? hue_sum_b / hue_w_b : 0.0;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Detailed sample static validation                                         */
/* ------------------------------------------------------------------------- */

int qr_verify_sample_static(qa_ctx *ctx, const char *test, const qr_sample *s)
{
    const qr_module_expect *mod;
    const qr_case_expect *exp;
    char *raw = NULL;
    size_t raw_size = 0;
    char err[512];
    int k;

    if (s == NULL || s->mod == NULL || s->expect == NULL) {
        QA_CHECK(ctx, 0, "%s: sample not loaded", test);
        return -1;
    }
    mod = s->mod;
    exp = s->expect;
    err[0] = '\0';
    if (qr_read_text_file(s->manifest_path, &raw, &raw_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read raw manifest: %s", test, err);
        return -1;
    }
    (void)raw_size;

    QA_CHECK(ctx, s->m.schema_version == 1u, "%s: schema_version=%u expected 1", test,
             (unsigned)s->m.schema_version);
    QA_CHECK(ctx, s->m.provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK,
             "%s: provenance=%s expected synthetic_selfcheck", test, isp_eval_provenance_name(s->m.provenance));
    QA_CHECK(ctx, strcmp(s->m.case_id, exp->case_id) == 0, "%s: case_id='%s' expected '%s'", test, s->m.case_id,
             exp->case_id);
    QA_CHECK(ctx, strcmp(isp_eval_module_name(s->m.module), mod->module) == 0,
             "%s: module token='%s' expected '%s'", test, isp_eval_module_name(s->m.module), mod->module);
    QA_CHECK(ctx, s->m.scene[0] != '\0', "%s: manifest scene empty", test);
    QA_CHECK(ctx, qa_str_contains(s->m.source_id, "synth"), "%s: source_id='%s' lacks synthetic marker",
             test, s->m.source_id);
    QA_CHECK(ctx, s->m.source_frames[0] != '\0' && s->m.exposure_group[0] != '\0',
             "%s: source_frames/exposure_group empty", test);
    QA_CHECK(ctx, qa_str_contains(s->m.arm_a_config, "synth") && qa_str_contains(s->m.arm_b_config, "synth"),
             "%s: arm configs lack synthetic marker (a='%s' b='%s')", test, s->m.arm_a_config,
             s->m.arm_b_config);
    QA_CHECK(ctx, s->m.switch_confirmed, "%s: switch_confirmed must be yes", test);

    QA_CHECK(ctx, qa_str_contains(raw, "provenance = synthetic_selfcheck") ||
                     qa_str_contains(raw, "provenance=synthetic_selfcheck"),
             "%s: raw manifest missing provenance = synthetic_selfcheck", test);
    QA_CHECK(ctx, qr_text_has_synthetic_marker_comment(raw), "%s: manifest lacks synthetic comment marker", test);
    {
        char verdict_comment[64];
        if (qr_manifest_has_expected_verdict_comment(raw, verdict_comment, sizeof(verdict_comment))) {
            QA_CHECK(ctx, strcmp(verdict_comment, exp->expected_verdict) == 0,
                     "%s: manifest # expected_verdict '%s' != frozen '%s'", test, verdict_comment,
                     exp->expected_verdict);
        }
    }
    {
        static const char *const arm_secs[2] = {"arm_a", "arm_b"};
        for (k = 0; k < 2; ++k) {
            char pval[QR_PATH_MAX];
            int rv = qr_raw_manifest_value(raw, arm_secs[k], "path", pval, sizeof(pval));
            QA_CHECK(ctx, rv == 1, "%s: raw manifest [%s] path missing/ambiguous", test, arm_secs[k]);
            if (rv == 1) {
                QA_CHECK(ctx, qr_relative_path_is_safe(pval), "%s: [%s] path='%s' must be safe relative path",
                         test, arm_secs[k], pval);
            }
        }
    }

    if (mod->temporal) {
        QA_CHECK(ctx, s->m.frame_count >= 2u, "%s: temporal module frame_count=%u must be >=2", test,
                 (unsigned)s->m.frame_count);
    } else {
        QA_CHECK(ctx, s->m.frame_count == 1u && s->m.warmup_frames == 0u,
                 "%s: single-frame module requires frame_count=1,warmup_frames=0 (got %u/%u)", test,
                 (unsigned)s->m.frame_count, (unsigned)s->m.warmup_frames);
    }
    QA_CHECK(ctx, s->m.warmup_frames <= s->m.start_frame,
             "%s: warmup_frames=%u > start_frame=%u", test, (unsigned)s->m.warmup_frames,
             (unsigned)s->m.start_frame);
    QA_CHECK(ctx, (uint64_t)s->m.start_frame + (uint64_t)s->m.frame_count <= (uint64_t)s->m.arm_a.frames,
             "%s: compared frame range [%u,+%u) exceeds source frames=%u", test, (unsigned)s->m.start_frame,
             (unsigned)s->m.frame_count, (unsigned)s->m.arm_a.frames);

    {
        const isp_eval_source_spec *a = &s->m.arm_a;
        const isp_eval_source_spec *b = &s->m.arm_b;
        QA_CHECK(ctx, a->format == ISP_EVAL_PIX_NV12 && b->format == ISP_EVAL_PIX_NV12,
                 "%s: arms must be NV12", test);
        QA_CHECK(ctx, a->width >= 2u && a->height >= 2u && (a->width % 2u) == 0u && (a->height % 2u) == 0u,
                 "%s: arm dimensions %ux%u must be even >=2", test, (unsigned)a->width, (unsigned)a->height);
        QA_CHECK(ctx, a->stride_y >= a->width && a->stride_uv >= a->width && (a->stride_uv % 2u) == 0u,
                 "%s: arm strides invalid (y=%u uv=%u width=%u)", test, (unsigned)a->stride_y,
                 (unsigned)a->stride_uv, (unsigned)a->width);
        QA_CHECK(ctx, a->frames >= 1u && b->frames >= 1u, "%s: arm frames must be >=1", test);
        QA_CHECK(ctx, a->width == b->width && a->height == b->height && a->frames == b->frames &&
                         a->range == b->range && a->matrix == b->matrix,
                 "%s: arm A/B metadata mismatch", test);
        QA_CHECK(ctx, (a->range == ISP_EVAL_RANGE_LIMITED || a->range == ISP_EVAL_RANGE_FULL) &&
                         (a->matrix == ISP_EVAL_MATRIX_BT601 || a->matrix == ISP_EVAL_MATRIX_BT709),
                 "%s: arm range/matrix invalid", test);
        {
            uint64_t ybytes = (uint64_t)a->stride_y * (uint64_t)a->height;
            uint64_t uvbytes = (uint64_t)a->stride_uv * (uint64_t)(a->height / 2u);
            uint64_t expected = (ybytes + uvbytes) * (uint64_t)a->frames;
            uint64_t asz = 0, bsz = 0;
            QA_CHECK(ctx, qa_file_size(a->path, &asz) == 0 && asz == expected,
                     "%s: arm_a media size=%llu expected=%llu (%s)", test, (unsigned long long)asz,
                     (unsigned long long)expected, a->path);
            QA_CHECK(ctx, qa_file_size(b->path, &bsz) == 0 && bsz == expected,
                     "%s: arm_b media size=%llu expected=%llu (%s)", test, (unsigned long long)bsz,
                     (unsigned long long)expected, b->path);
        }
    }

    {
        const isp_eval_roi *primary = qr_find_roi(&s->m, mod->primary_roi, ISP_EVAL_ROI_PRIMARY);
        const isp_eval_roi *guard = qr_find_roi(&s->m, mod->guard_roi, ISP_EVAL_ROI_GUARD);
        size_t i;
        QA_CHECK(ctx, primary != NULL, "%s: missing required primary ROI '%s'", test, mod->primary_roi);
        QA_CHECK(ctx, guard != NULL, "%s: missing required guard ROI '%s'", test, mod->guard_roi);
        QA_CHECK(ctx, qr_find_roi_any(&s->m, mod->primary_roi) == primary &&
                         qr_find_roi_any(&s->m, mod->guard_roi) == guard,
                 "%s: required ROI name has wrong role or duplicate", test);
        for (i = 0; i < s->m.roi_count; ++i) {
            (void)qr_check_roi_bounds(ctx, test, &s->m, &s->m.rois[i],
                                      s->m.rois[i].role == ISP_EVAL_ROI_PRIMARY ? "primary" : "guard");
        }
        if (primary != NULL) {
            (void)qr_check_roi_bounds(ctx, test, &s->m, primary, "primary");
            QA_CHECK(ctx, (uint64_t)primary->width * (uint64_t)primary->height >= 16u,
                     "%s: required primary ROI '%s' too small for independent pixel checks", test,
                     primary->name);
        }
        if (guard != NULL) {
            (void)qr_check_roi_bounds(ctx, test, &s->m, guard, "guard");
            QA_CHECK(ctx, (uint64_t)guard->width * (uint64_t)guard->height >= 16u,
                     "%s: required guard ROI '%s' too small for independent pixel checks", test,
                     guard->name);
        }
    }

    for (k = 0; k < mod->ref_count; ++k) {
        isp_eval_ref_kind kind = mod->refs[k];
        const isp_eval_ref_spec *ref = &s->m.refs[kind];
        const char *kind_name = isp_eval_ref_kind_name(kind);
        const qa_image *ref_img;
        char section[64];
        char pval[QR_PATH_MAX];
        int rv;
        (void)snprintf(section, sizeof(section), "ref.%s", kind_name);
        QA_CHECK(ctx, ref->present && ref->valid, "%s: required ref.%s missing or invalid (present=%d valid=%d)",
                 test, kind_name, ref->present ? 1 : 0, ref->valid ? 1 : 0);
        if (!ref->present || !ref->valid) {
            continue;
        }
        QA_CHECK(ctx, ref->invalid_reason[0] == '\0', "%s: ref.%s valid=yes must not carry reason", test,
                 kind_name);
        QA_CHECK(ctx, ref->source.format == ISP_EVAL_PIX_RGB24, "%s: ref.%s must be PPM RGB", test, kind_name);
        QA_CHECK(ctx, ref->source.frames == 1u, "%s: ref.%s frames=%u expected 1", test, kind_name,
                 (unsigned)ref->source.frames);
        if (!mod->color_chart) {
            QA_CHECK(ctx, ref->source.width == s->m.arm_a.width && ref->source.height == s->m.arm_a.height,
                     "%s: ref.%s dimensions %ux%u must match arm frames %ux%u", test, kind_name,
                     (unsigned)ref->source.width, (unsigned)ref->source.height, (unsigned)s->m.arm_a.width,
                     (unsigned)s->m.arm_a.height);
        } else {
            QA_CHECK(ctx, ref->source.width >= 1u && ref->source.height >= 1u,
                     "%s: ref.%s non-empty dimensions required", test, kind_name);
        }
        rv = qr_raw_manifest_value(raw, section, "path", pval, sizeof(pval));
        QA_CHECK(ctx, rv == 1, "%s: raw manifest [%s] path missing", test, section);
        if (rv == 1) {
            QA_CHECK(ctx, qr_relative_path_is_safe(pval), "%s: [%s] path='%s' must be safe relative path", test,
                     section, pval);
        }
        QA_CHECK(ctx, s->ref_loaded[kind] && s->refs[kind].count == 1u,
                 "%s: ref.%s image not loaded/one frame", test, kind_name);
        ref_img = qr_ref_frame(s, kind);
        if (ref_img != NULL) {
            double rng = 0.0, mad = 0.0;
            QA_CHECK(ctx, ref_img->format == ISP_EVAL_PIX_RGB24 &&
                             (mod->color_chart ||
                              (ref_img->width == s->m.arm_a.width && ref_img->height == s->m.arm_a.height)),
                     "%s: ref.%s loaded image dims/format mismatch", test, kind_name);
            qr_rgb_non_degenerate(ref_img, &rng, &mad);
            QA_CHECK(ctx, rng >= 4.0 && mad >= 0.5, "%s: ref.%s degenerate target (range=%.3f mad=%.3f)", test,
                     kind_name, rng, mad);
            if (mod->color_chart) {
                uint32_t cols = ref->chart_cols, rows = ref->chart_rows, inset = ref->chart_inset;
                uint32_t col, row;
                double first[3] = {0.0, 0.0, 0.0};
                int first_ok = 0;
                double max_cell_diff = 0.0;
                QA_CHECK(ctx, cols >= 1u && rows >= 1u, "%s: ref.%s chart grid invalid (%ux%u)", test,
                         kind_name, (unsigned)cols, (unsigned)rows);
                QA_CHECK(ctx, cols > 0u && rows > 0u &&
                                 (ref->source.width / cols) > 2u * inset &&
                                 (ref->source.height / rows) > 2u * inset,
                         "%s: ref.%s chart grid/inset leaves empty sample box", test, kind_name);
                if (cols > 0u && rows > 0u && (uint64_t)cols * (uint64_t)rows <= 4096u) {
                    for (row = 0; row < rows; ++row) {
                        for (col = 0; col < cols; ++col) {
                            double m[3];
                            if (qr_cell_mean_rgb(ref_img, NULL, 0u, 0u, ref_img->width, ref_img->height, cols,
                                                 rows, inset, col, row, m) == 0) {
                                if (!first_ok) {
                                    first[0] = m[0];
                                    first[1] = m[1];
                                    first[2] = m[2];
                                    first_ok = 1;
                                } else {
                                    double d = qr_abs(m[0] - first[0]) + qr_abs(m[1] - first[1]) +
                                               qr_abs(m[2] - first[2]);
                                    if (d > max_cell_diff) {
                                        max_cell_diff = d;
                                    }
                                }
                            }
                        }
                    }
                }
                QA_CHECK(ctx, first_ok && max_cell_diff >= 3.0,
                         "%s: ref.%s color chart cells are degenerate (max cell L1 diff=%.3f)", test,
                         kind_name, max_cell_diff);
            }
        }
    }

    {
        isp_eval_roi full;
        memset(&full, 0, sizeof(full));
        (void)snprintf(full.name, sizeof(full.name), "%s", QR_FULL_FRAME_ROI_NAME);
        full.x = 0u;
        full.y = 0u;
        full.width = s->m.arm_a.width;
        full.height = s->m.arm_a.height;
        full.role = ISP_EVAL_ROI_PRIMARY;
        if (strcmp(mod->module, "adaptive_gamma") == 0) {
            const qa_image *dark = qr_ref_frame(s, ISP_EVAL_REF_DARK);
            const qa_image *bright = qr_ref_frame(s, ISP_EVAL_REF_BRIGHT);
            const qa_image *a_first = s->a.count > 0u ? &s->a.frames[0] : NULL;
            uint32_t bright_idx = s->m.start_frame + s->m.frame_count / 2u;
            const qa_image *a_bright = NULL;
            if (s->m.start_frame + s->m.frame_count <= s->a.count) {
                a_bright = &s->a.frames[bright_idx];
            }
            if (dark != NULL && bright != NULL && a_first != NULL && a_bright != NULL) {
                double d_dark = qr_images_rgb_mae(dark, a_first, &full);
                double d_bright = qr_images_rgb_mae(bright, a_bright, &full);
                double d_refs = qr_images_rgb_mae(dark, bright, &full);
                QA_CHECK(ctx, d_dark > 0.05 && d_bright > 0.05,
                         "%s: adaptive targets identical to input (dark=%.4f bright=%.4f)", test, d_dark,
                         d_bright);
                QA_CHECK(ctx, d_refs >= 2.0,
                         "%s: ref.dark/ref.bright not distinguishable (full-frame mae=%.4f)", test, d_refs);
            } else {
                QA_CHECK(ctx, 0, "%s: adaptive refs/input unavailable for target checks", test);
            }
        } else if (strcmp(mod->module, "temperature_compensation") == 0) {
            const qa_image *ref = qr_ref_frame(s, ISP_EVAL_REF_FULL_COLOR);
            if (ref != NULL && s->m.start_frame + s->m.frame_count <= s->a.count) {
                const qa_image *a_first = &s->a.frames[s->m.start_frame];
                const qa_image *a_last = &s->a.frames[s->m.start_frame + s->m.frame_count - 1u];
                double d_first = qr_images_rgb_mae(ref, a_first, &full);
                double d_last = qr_images_rgb_mae(ref, a_last, &full);
                QA_CHECK(ctx, d_first > 0.05 && d_last > 0.05,
                         "%s: target ref identical to cold/hot input (first=%.4f last=%.4f)", test, d_first,
                         d_last);
            } else {
                QA_CHECK(ctx, 0, "%s: full_color target/input unavailable for target check", test);
            }
        } else if (mod->color_chart) {
            const qa_image *ref = qr_ref_frame(s, ISP_EVAL_REF_COLOR_CHART);
            const isp_eval_roi *primary = qr_find_roi(&s->m, mod->primary_roi, ISP_EVAL_ROI_PRIMARY);
            const isp_eval_ref_spec *rs = &s->m.refs[ISP_EVAL_REF_COLOR_CHART];
            if (ref != NULL && primary != NULL && s->a.count > s->m.start_frame && rs->chart_cols > 0u &&
                rs->chart_rows > 0u) {
                const qa_image *a_first = &s->a.frames[s->m.start_frame];
                uint32_t col, row;
                double sum_diff = 0.0;
                size_t cells = 0;
                int ok = 1;
                for (row = 0; row < rs->chart_rows; ++row) {
                    for (col = 0; col < rs->chart_cols; ++col) {
                        double mref[3], ma[3];
                        if (qr_cell_mean_rgb(ref, NULL, 0u, 0u, ref->width, ref->height, rs->chart_cols,
                                             rs->chart_rows, rs->chart_inset, col, row, mref) != 0 ||
                            qr_cell_mean_rgb(a_first, primary, primary->x, primary->y, primary->width,
                                             primary->height, rs->chart_cols, rs->chart_rows,
                                             rs->chart_inset, col, row, ma) != 0) {
                            ok = 0;
                            break;
                        }
                        sum_diff += qr_abs(ma[0] - mref[0]) + qr_abs(ma[1] - mref[1]) + qr_abs(ma[2] - mref[2]);
                        ++cells;
                    }
                    if (!ok) {
                        break;
                    }
                }
                QA_CHECK(ctx, ok && cells > 0u && sum_diff / (double)(cells * 3u) > 0.05,
                         "%s: chart target ref is pixel-identical to input arm A (grid mae=%.4f)", test,
                         cells > 0u ? sum_diff / (double)(cells * 3u) : 0.0);
            } else {
                QA_CHECK(ctx, 0, "%s: chart target ref/input unavailable for identical check", test);
            }
        } else {
            const qa_image *ref = qr_ref_frame(s, mod->refs[0]);
            if (ref != NULL && s->a.count > s->m.start_frame) {
                const qa_image *a_first = &s->a.frames[s->m.start_frame];
                double d = qr_images_rgb_mae(ref, a_first, &full);
                QA_CHECK(ctx, d > 0.05, "%s: target ref is pixel-identical to input arm A (mae=%.4f)", test, d);
            } else {
                QA_CHECK(ctx, 0, "%s: target ref/input unavailable for identical check", test);
            }
        }
    }
    free(raw);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Independent phenomenon checks                                             */
/* ------------------------------------------------------------------------- */

typedef struct qr_guard_eval {
    double err_a_ref;
    double err_b_ref;
    double mae_ab;
    double grad_a;
    double grad_b;
    double chroma_a;
    double chroma_b;
    double cast_a;
    double cast_b;
    double clip_a;
    double clip_b;
    double noise_a;
    double noise_b;
    double luma_a;
    double luma_b;
    double warmth_a;
    double warmth_b;
    double jitter_a;
    double jitter_b;
} qr_guard_eval;

static void qr_guard_eval_single(const qa_images *a, const qa_images *b, uint32_t frame,
                                 const isp_eval_roi *guard, const qa_image *ref, int use_ref,
                                 qr_guard_eval *g)
{
    qr_region_stats sa, sb;
    memset(g, 0, sizeof(*g));
    if (frame >= a->count || frame >= b->count || guard == NULL) {
        return;
    }
    qr_region_stats_compute(&a->frames[frame], guard, use_ref ? ref : NULL, &sa);
    qr_region_stats_compute(&b->frames[frame], guard, use_ref ? ref : NULL, &sb);
    g->err_a_ref = use_ref ? sa.rgb_mae_ref : 0.0;
    g->err_b_ref = use_ref ? sb.rgb_mae_ref : 0.0;
    g->mae_ab = qr_images_rgb_mae(&a->frames[frame], &b->frames[frame], guard);
    g->grad_a = sa.grad;
    g->grad_b = sb.grad;
    g->chroma_a = sa.chroma;
    g->chroma_b = sb.chroma;
    g->cast_a = sa.cast;
    g->cast_b = sb.cast;
    g->clip_a = sa.clip;
    g->clip_b = sb.clip;
    g->noise_a = sa.hf;
    g->noise_b = sb.hf;
    g->luma_a = sa.mean_luma;
    g->luma_b = sb.mean_luma;
    g->warmth_a = sa.warmth;
    g->warmth_b = sb.warmth;
    g->jitter_a = 0.0;
    g->jitter_b = 0.0;
}

static void qr_guard_eval_temporal(const qa_images *a, const qa_images *b, const uint32_t *frames, size_t n,
                                   const isp_eval_roi *guard, const qa_image *const *ref_frames, int use_ref,
                                   qr_guard_eval *g)
{
    size_t t;
    memset(g, 0, sizeof(*g));
    if (n == 0u || guard == NULL) {
        return;
    }
    for (t = 0; t < n; ++t) {
        qr_region_stats sa, sb;
        uint32_t f = frames[t];
        const qa_image *ref = use_ref ? ref_frames[t] : NULL;
        if (f >= a->count || f >= b->count) {
            return;
        }
        qr_region_stats_compute(&a->frames[f], guard, ref, &sa);
        qr_region_stats_compute(&b->frames[f], guard, ref, &sb);
        g->err_a_ref += use_ref ? sa.rgb_mae_ref : 0.0;
        g->err_b_ref += use_ref ? sb.rgb_mae_ref : 0.0;
        g->mae_ab += qr_images_rgb_mae(&a->frames[f], &b->frames[f], guard);
        g->grad_a += sa.grad;
        g->grad_b += sb.grad;
        g->chroma_a += sa.chroma;
        g->chroma_b += sb.chroma;
        g->cast_a += sa.cast;
        g->cast_b += sb.cast;
        g->clip_a += sa.clip;
        g->clip_b += sb.clip;
        g->noise_a += sa.hf;
        g->noise_b += sb.hf;
        g->luma_a += sa.mean_luma;
        g->luma_b += sb.mean_luma;
        g->warmth_a += sa.warmth;
        g->warmth_b += sb.warmth;
        if (t > 0u) {
            double ja = qr_images_rgb_mae(&a->frames[frames[0]], &a->frames[f], guard);
            double jb = qr_images_rgb_mae(&b->frames[frames[0]], &b->frames[f], guard);
            if (ja > g->jitter_a) {
                g->jitter_a = ja;
            }
            if (jb > g->jitter_b) {
                g->jitter_b = jb;
            }
        }
    }
    g->err_a_ref /= (double)n;
    g->err_b_ref /= (double)n;
    g->mae_ab /= (double)n;
    g->grad_a /= (double)n;
    g->grad_b /= (double)n;
    g->chroma_a /= (double)n;
    g->chroma_b /= (double)n;
    g->cast_a /= (double)n;
    g->cast_b /= (double)n;
    g->clip_a /= (double)n;
    g->clip_b /= (double)n;
    g->noise_a /= (double)n;
    g->noise_b /= (double)n;
    g->luma_a /= (double)n;
    g->luma_b /= (double)n;
    g->warmth_a /= (double)n;
    g->warmth_b /= (double)n;
}

static int qr_guard_cost(const qr_guard_eval *g, int is_neutral_guard, int use_target, char *why, size_t cap)
{
    int any = 0;
    if (cap > 0u) {
        why[0] = '\0';
    }
#define QR_COST_ADD(cond_, name_)                                                                     \
    do {                                                                                              \
        if (cond_) {                                                                                  \
            any = 1;                                                                                  \
            if (why != NULL && cap > 0u) {                                                            \
                size_t used = strlen(why);                                                            \
                (void)snprintf(why + used, cap - used, "%s%s", used > 0u ? "," : "", (name_));        \
            }                                                                                         \
        }                                                                                             \
    } while (0)
    QR_COST_ADD(use_target && (g->err_b_ref - g->err_a_ref) >= 0.75, "target_error_worse");
    QR_COST_ADD(g->grad_a >= 1.0 && g->grad_b <= 0.85 * g->grad_a &&
                    (!use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "detail_loss");
    QR_COST_ADD(g->chroma_a >= 4.0 && g->chroma_b <= 0.80 * g->chroma_a &&
                    (!use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "chroma_loss");
    QR_COST_ADD(g->chroma_b >= g->chroma_a + 2.5 && g->chroma_b >= 3.0 &&
                    (is_neutral_guard || !use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "chroma_cast");
    QR_COST_ADD(g->cast_b >= g->cast_a + 2.0 &&
                    (is_neutral_guard || !use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "cast_increase");
    QR_COST_ADD(qr_abs(g->warmth_b - g->warmth_a) >= 2.5 &&
                    (is_neutral_guard || !use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "warmth_shift");
    QR_COST_ADD(g->clip_b - g->clip_a >= 0.03, "clip_increase");
    QR_COST_ADD(g->noise_b >= 1.5 * g->noise_a + 0.5 && g->noise_b >= 1.0 &&
                    (is_neutral_guard || !use_target || g->err_b_ref >= g->err_a_ref - 0.5),
                "noise_increase");
    QR_COST_ADD(g->jitter_b >= 1.0 && (g->jitter_b >= 2.0 * g->jitter_a + 0.5 ||
                                       g->jitter_b >= g->jitter_a + 1.5),
                "jitter_increase");
#undef QR_COST_ADD
    return any;
}

static void qr_verify_guard(qa_ctx *ctx, const char *test, const qr_module_expect *mod, const qr_guard_eval *g,
                            int is_sidefx, int use_target, int is_temporal)
{
    int is_neutral_guard = strcmp(mod->guard_roi, "neutral_guard") == 0 ||
                           strcmp(mod->guard_roi, "gray_steps") == 0;
    char why[256];
    int cost = qr_guard_cost(g, is_neutral_guard, use_target, why, sizeof(why));
    (void)is_temporal;
    (void)printf("  guard %s: mae_ab=%.3f err_ref=%.3f->%.3f grad=%.3f->%.3f chroma=%.2f->%.2f "
                 "cast=%.2f->%.2f clip=%.4f->%.4f noise=%.3f->%.3f jitter=%.3f->%.3f cost=%s%s%s%s\n",
                 mod->module, g->mae_ab, g->err_a_ref, g->err_b_ref, g->grad_a, g->grad_b, g->chroma_a,
                 g->chroma_b, g->cast_a, g->cast_b, g->clip_a, g->clip_b, g->noise_a, g->noise_b, g->jitter_a,
                 g->jitter_b, cost ? "yes" : "no", cost ? " [" : "", cost ? why : "", cost ? "]" : "");
    if (is_sidefx) {
        QA_CHECK(ctx, cost, "%s: side_effect case guard must show an independently measurable cost (why='%s')",
                 test, why);
    } else {
        QA_CHECK(ctx, !cost, "%s: clean-case guard has independent side-effect cost: %s", test, why);
    }
}

static int qr_images_identical(const qa_image *a, const qa_image *b)
{
    if (a == NULL || b == NULL || a->width != b->width || a->height != b->height ||
        a->format != b->format || a->data_size != b->data_size) {
        return 0;
    }
    return memcmp(a->data, b->data, a->data_size) == 0;
}

static void qr_verify_adaptive(qa_ctx *ctx, const char *test, const qr_sample *s, const isp_eval_roi *primary,
                               const isp_eval_roi *guard, const uint32_t *frames, size_t n, int is_nochange,
                               int is_sidefx)
{
    const qa_image *dark = qr_ref_frame(s, ISP_EVAL_REF_DARK);
    const qa_image *bright = qr_ref_frame(s, ISP_EVAL_REF_BRIGHT);
    size_t mid = n / 2u;
    size_t t;
    double dark_a = 0.0, bright_a = 0.0, dark_b = 0.0, bright_b = 0.0;
    const qa_image *ref_frames[64];
    qr_guard_eval g;
    double dark_err_a = 0.0, dark_err_b = 0.0, bright_err_a = 0.0, bright_err_b = 0.0;
    double err_a, err_b;
    double range_a = 0.0, range_b = 0.0;
    double min_la = 1e9, max_la = -1e9, min_lb = 1e9, max_lb = -1e9;

    QA_CHECK(ctx, n >= 2u && mid >= 1u && mid < n, "%s: adaptive_gamma needs >=2 scored frames", test);
    if (n < 2u || mid == 0u || mid >= n) {
        return;
    }
    if (dark == NULL || bright == NULL) {
        QA_CHECK(ctx, 0, "%s: adaptive_gamma targets not loaded", test);
        return;
    }
    for (t = 0; t < n; ++t) {
        qr_region_stats sa, sb;
        uint32_t fi = frames[t];
        qr_region_stats_compute(&s->a.frames[fi], primary, NULL, &sa);
        qr_region_stats_compute(&s->b.frames[fi], primary, NULL, &sb);
        if (t < mid) {
            dark_a += sa.mean_luma;
            dark_b += sb.mean_luma;
        } else {
            bright_a += sa.mean_luma;
            bright_b += sb.mean_luma;
        }
        ref_frames[t] = t < mid ? dark : bright;
        QA_CHECK(ctx, fi < s->a.count && fi < s->b.count, "%s: frame index %u out of range", test,
                 (unsigned)fi);
    }
    dark_a /= (double)mid;
    dark_b /= (double)mid;
    bright_a /= (double)(n - mid);
    bright_b /= (double)(n - mid);
    QA_CHECK(ctx, bright_a - dark_a >= 8.0,
             "%s: adaptive_gamma scored first half must be dark and second half bright (A mean luma %.3f -> %.3f)",
             test, dark_a, bright_a);

    for (t = 0; t < n; ++t) {
        qr_region_stats sa, sb;
        qr_region_stats_compute(&s->a.frames[frames[t]], guard, NULL, &sa);
        qr_region_stats_compute(&s->b.frames[frames[t]], guard, NULL, &sb);
        if (sa.mean_luma < min_la) min_la = sa.mean_luma;
        if (sa.mean_luma > max_la) max_la = sa.mean_luma;
        if (sb.mean_luma < min_lb) min_lb = sb.mean_luma;
        if (sb.mean_luma > max_lb) max_lb = sb.mean_luma;
    }
    range_a = max_la - min_la;
    range_b = max_lb - min_lb;
    qr_guard_eval_temporal(&s->a, &s->b, frames, n, guard, ref_frames, 1, &g);

    if (is_nochange) {
        QA_CHECK(ctx, range_a <= 2.0 && range_b <= 2.0 && g.jitter_a <= 2.0 && g.jitter_b <= 2.0,
                 "%s: adaptive_gamma protected guard must stay stable (range %.3f/%.3f jitter %.3f/%.3f)", test,
                 range_a, range_b, g.jitter_a, g.jitter_b);
        return;
    }

    err_a = 0.0;
    err_b = 0.0;
    for (t = 0; t < n; ++t) {
        double ea = qr_images_rgb_mae(&s->a.frames[frames[t]], ref_frames[t], primary);
        double eb = qr_images_rgb_mae(&s->b.frames[frames[t]], ref_frames[t], primary);
        err_a += ea;
        err_b += eb;
        if (t < mid) {
            dark_err_a += ea;
            dark_err_b += eb;
        } else {
            bright_err_a += ea;
            bright_err_b += eb;
        }
    }
    err_a /= (double)n;
    err_b /= (double)n;
    dark_err_a /= (double)mid;
    dark_err_b /= (double)mid;
    bright_err_a /= (double)(n - mid);
    bright_err_b /= (double)(n - mid);
    (void)printf("  adaptive_gamma primary: dark luma %.2f->%.2f bright luma %.2f->%.2f "
                 "err_ref=%.3f->%.3f dark=%.3f->%.3f bright=%.3f->%.3f guard_range=%.3f/%.3f\n",
                 dark_a, dark_b, bright_a, bright_b, err_a, err_b, dark_err_a, dark_err_b, bright_err_a,
                 bright_err_b, range_a, range_b);
    QA_CHECK(ctx, err_a >= 0.5, "%s: adaptive_gamma target error at A too small (%.3f) to prove improvement",
             test, err_a);
    QA_CHECK(ctx, err_a - err_b >= qr_max_d(0.5, 0.05 * err_a),
             "%s: adaptive_gamma B must move closer to matched dark/bright target (%.3f -> %.3f)", test,
             err_a, err_b);
    QA_CHECK(ctx, dark_err_b < dark_err_a && bright_err_b < bright_err_a,
             "%s: adaptive_gamma must improve both dark and bright halves (dark %.3f->%.3f bright %.3f->%.3f)",
             test, dark_err_a, dark_err_b, bright_err_a, bright_err_b);
    if (is_sidefx) {
        qr_verify_guard(ctx, test, s->mod, &g, 1, 1, 1);
    } else {
        QA_CHECK(ctx, range_a <= 2.0 && range_b <= 2.0 && g.jitter_a <= 2.0 && g.jitter_b <= 2.0,
                 "%s: adaptive_gamma protected guard must stay stable (range %.3f/%.3f jitter %.3f/%.3f)", test,
                 range_a, range_b, g.jitter_a, g.jitter_b);
        qr_verify_guard(ctx, test, s->mod, &g, 0, 1, 1);
    }
}

static void qr_verify_temperature(qa_ctx *ctx, const char *test, const qr_sample *s,
                                  const isp_eval_roi *primary, const isp_eval_roi *guard,
                                  const uint32_t *frames, size_t n, int is_nochange, int is_sidefx)
{
    const qa_image *ref = qr_ref_frame(s, ISP_EVAL_REF_FULL_COLOR);
    size_t t;
    double warmth[64];
    double err_a = 0.0, err_b = 0.0;
    double drift_a = 0.0, drift_b = 0.0;
    double first_last_a;
    int inc_steps = 0, dec_steps = 0, good_steps;
    double cold_warmth = 0.0, hot_warmth = 0.0;
    size_t mid = n / 2u;
    const qa_image *ref_frames[64];
    qr_guard_eval g;

    if (ref == NULL) {
        QA_CHECK(ctx, 0, "%s: temperature_compensation target ref not loaded", test);
        return;
    }
    QA_CHECK(ctx, n >= 2u, "%s: temperature_compensation needs >=2 scored frames", test);
    if (n < 2u) {
        return;
    }
    for (t = 0; t < n; ++t) {
        qr_region_stats sa;
        qr_region_stats_compute(&s->a.frames[frames[t]], primary, NULL, &sa);
        warmth[t] = sa.warmth;
        ref_frames[t] = ref;
    }
    for (t = 0; t + 1u < n; ++t) {
        if (warmth[t + 1u] >= warmth[t] - 0.25) {
            ++inc_steps;
        }
        if (warmth[t + 1u] <= warmth[t] + 0.25) {
            ++dec_steps;
        }
    }
    good_steps = inc_steps > dec_steps ? inc_steps : dec_steps;
    for (t = 0; t < mid; ++t) {
        cold_warmth += warmth[t];
    }
    for (t = mid; t < n; ++t) {
        hot_warmth += warmth[t];
    }
    cold_warmth /= (double)mid;
    hot_warmth /= (double)(n - mid);
    first_last_a = qr_images_rgb_mae(&s->a.frames[frames[0]], &s->a.frames[frames[n - 1u]], primary);
    (void)printf("  temperature primary A warmth(R-B) %.3f -> %.3f (monotonic inc=%d dec=%d of %lu), "
                 "cold/hot half warmth %.3f -> %.3f, drift first-last %.3f\n",
                 warmth[0], warmth[n - 1u], inc_steps, dec_steps, (unsigned long)(n - 1u), cold_warmth,
                 hot_warmth, first_last_a);
    /* Contract freezes a cold->hot frame order and measurable pixel drift,
     * not a particular RGB color-temperature polarity; accept strictly
     * progressive drift in either direction and require half-state change. */
    QA_CHECK(ctx, qr_abs(warmth[n - 1u] - warmth[0]) >= 1.0,
             "%s: temperature_compensation scored frames must progress monotonically to a distinct "
             "cold/hot color state (R-B %.3f -> %.3f)",
             test, warmth[0], warmth[n - 1u]);
    QA_CHECK(ctx, (size_t)good_steps * 4u >= 3u * (n - 1u),
             "%s: temperature_compensation cold->hot progression not mostly monotonic (inc=%d dec=%d/%lu)",
             test, inc_steps, dec_steps, (unsigned long)(n - 1u));
    QA_CHECK(ctx, qr_abs(hot_warmth - cold_warmth) >= 1.0,
             "%s: temperature_compensation cold/hot halves must differ in pixel state (%.3f -> %.3f)",
             test, cold_warmth, hot_warmth);
    QA_CHECK(ctx, first_last_a >= 0.5, "%s: temperature_compensation measurable cold->hot drift missing (%.3f)",
             test, first_last_a);

    qr_guard_eval_temporal(&s->a, &s->b, frames, n, guard, ref_frames, 1, &g);
    if (is_nochange) {
        return;
    }
    for (t = 0; t < n; ++t) {
        err_a += qr_images_rgb_mae(&s->a.frames[frames[t]], ref, primary);
        err_b += qr_images_rgb_mae(&s->b.frames[frames[t]], ref, primary);
        if (t > 0u) {
            drift_a += qr_images_rgb_mae(&s->a.frames[frames[t - 1u]], &s->a.frames[frames[t]], primary);
            drift_b += qr_images_rgb_mae(&s->b.frames[frames[t - 1u]], &s->b.frames[frames[t]], primary);
        }
    }
    err_a /= (double)n;
    err_b /= (double)n;
    drift_a /= (double)(n - 1u);
    drift_b /= (double)(n - 1u);
    (void)printf("  temperature primary: target err=%.3f->%.3f drift=%.3f->%.3f\n", err_a, err_b, drift_a,
                 drift_b);
    QA_CHECK(ctx, err_a >= 0.5, "%s: temperature_compensation target error at A too small (%.3f)", test,
             err_a);
    QA_CHECK(ctx, err_a - err_b >= qr_max_d(0.5, 0.05 * err_a),
             "%s: temperature_compensation B must move closer to stable target (%.3f -> %.3f)", test, err_a,
             err_b);
    QA_CHECK(ctx, drift_a >= 0.5, "%s: temperature_compensation measurable frame drift missing (%.3f)", test,
             drift_a);
    QA_CHECK(ctx, drift_b <= drift_a * 0.95, "%s: temperature_compensation B must reduce frame drift (%.3f -> %.3f)",
             test, drift_a, drift_b);
    qr_verify_guard(ctx, test, s->mod, &g, is_sidefx, 1, 1);
}

static void qr_verify_single_frame(qa_ctx *ctx, const char *test, const qr_sample *s, const isp_eval_roi *primary,
                                   const isp_eval_roi *guard, int is_nochange, int is_sidefx)
{
    const qr_module_expect *mod = s->mod;
    uint32_t fi = s->m.start_frame;
    const qa_image *a0;
    const qa_image *b0;
    qr_guard_eval g;

    if (fi >= s->a.count || fi >= s->b.count) {
        QA_CHECK(ctx, 0, "%s: start_frame %u out of loaded range", test, (unsigned)fi);
        return;
    }
    a0 = &s->a.frames[fi];
    b0 = &s->b.frames[fi];
    if (is_nochange) {
        return;
    }
    if (mod->color_chart) {
        const isp_eval_ref_spec *rs = &s->m.refs[ISP_EVAL_REF_COLOR_CHART];
        const qa_image *ref = qr_ref_frame(s, ISP_EVAL_REF_COLOR_CHART);
        qr_chart_stats cs;
        if (ref == NULL) {
            QA_CHECK(ctx, 0, "%s: color_chart target not loaded", test);
            return;
        }
        if (qr_chart_stats_compute(a0, b0, ref, primary, rs->chart_cols, rs->chart_rows, rs->chart_inset, &cs) !=
            0) {
            QA_CHECK(ctx, 0, "%s: independent chart cell sampling failed", test);
            return;
        }
        QA_CHECK(ctx, cs.cells >= 2u, "%s: chart has fewer than 2 cells", test);
        (void)printf("  %s primary cells=%lu rgb_err=%.3f->%.3f hsv=%.4f->%.4f sat=%.4f->%.4f hue_deg=%.2f->%.2f "
                     "val=%.4f->%.4f\n",
                     mod->module, (unsigned long)cs.cells, cs.rgb_err_a, cs.rgb_err_b, cs.hsv_dist_a,
                     cs.hsv_dist_b, cs.sat_err_a, cs.sat_err_b, cs.hue_err_a, cs.hue_err_b, cs.val_err_a,
                     cs.val_err_b);
        if (strcmp(mod->module, "hsv") == 0) {
            QA_CHECK(ctx, cs.hsv_dist_a >= 0.005,
                     "%s: hsv chart target distance at A too small (%.4f)", test, cs.hsv_dist_a);
            QA_CHECK(ctx, cs.hsv_dist_a - cs.hsv_dist_b >= qr_max_d(0.005, 0.05 * cs.hsv_dist_a),
                     "%s: hsv B must reduce target HSV distance (%.4f -> %.4f)", test, cs.hsv_dist_a,
                     cs.hsv_dist_b);
            QA_CHECK(ctx, cs.rgb_err_b < cs.rgb_err_a, "%s: hsv cell RGB target error must fall (%.3f -> %.3f)",
                     test, cs.rgb_err_a, cs.rgb_err_b);
        } else {
            QA_CHECK(ctx, cs.sat_err_a >= 0.01, "%s: saturation target error at A too small (%.4f)", test,
                     cs.sat_err_a);
            QA_CHECK(ctx, cs.sat_err_a - cs.sat_err_b >= qr_max_d(0.01, 0.05 * cs.sat_err_a),
                     "%s: saturation B must reduce target saturation error (%.4f -> %.4f)", test, cs.sat_err_a,
                     cs.sat_err_b);
            QA_CHECK(ctx, cs.hue_err_b <= cs.hue_err_a + 10.0,
                     "%s: saturation must not wreck hue toward target (%.2f -> %.2f deg)", test, cs.hue_err_a,
                     cs.hue_err_b);
            QA_CHECK(ctx, cs.val_err_b <= cs.val_err_a + 0.05,
                     "%s: saturation must not wreck value toward target (%.4f -> %.4f)", test, cs.val_err_a,
                     cs.val_err_b);
            QA_CHECK(ctx, cs.rgb_err_b < cs.rgb_err_a,
                     "%s: saturation cell RGB target error must fall (%.3f -> %.3f)", test, cs.rgb_err_a,
                     cs.rgb_err_b);
        }
        qr_guard_eval_single(&s->a, &s->b, fi, guard, NULL, 0, &g);
        qr_verify_guard(ctx, test, mod, &g, is_sidefx, 0, 0);
        return;
    }

    {
        const qa_image *ref = qr_ref_frame(s, mod->refs[0]);
        qr_region_stats sa, sb, sref;
        double err_a, err_b, ab;
        if (ref == NULL) {
            QA_CHECK(ctx, 0, "%s: full_color target not loaded", test);
            return;
        }
        qr_region_stats_compute(a0, primary, ref, &sa);
        qr_region_stats_compute(b0, primary, ref, &sb);
        qr_region_stats_compute(ref, primary, NULL, &sref);
        err_a = sa.rgb_mae_ref;
        err_b = sb.rgb_mae_ref;
        ab = qr_images_rgb_mae(a0, b0, primary);
        (void)printf("  %s primary: err_ref=%.3f->%.3f luma_err=%.3f->%.3f chroma=%.2f->%.2f "
                     "clip=%.4f->%.4f dev=%.3f->%.3f(ref %.3f) mae_ab=%.3f\n",
                     mod->module, err_a, err_b, sa.luma_mae_ref, sb.luma_mae_ref, sa.chroma, sb.chroma,
                     sa.clip, sb.clip, sa.luma_dev, sb.luma_dev, sref.luma_dev, ab);
        QA_CHECK(ctx, err_a >= 0.5, "%s: target error at A too small (%.3f) to prove scenario trigger", test,
                 err_a);
        QA_CHECK(ctx, err_a - err_b >= qr_max_d(0.5, 0.05 * err_a),
                 "%s: B must reduce target RGB error (%.3f -> %.3f)", test, err_a, err_b);
        QA_CHECK(ctx, ab >= 0.25, "%s: B does not change primary ROI (A-B mae %.3f)", test, ab);
        if (strcmp(mod->module, "color_to_gray") == 0) {
            QA_CHECK(ctx, sb.chroma <= 4.0 && sa.chroma > sb.chroma + 1.0,
                     "%s: color_to_gray B primary must be neutral toward target (chroma %.2f -> %.2f)", test,
                     sa.chroma, sb.chroma);
            QA_CHECK(ctx, sb.luma_mae_ref <= sa.luma_mae_ref + 0.25,
                     "%s: color_to_gray must not lose gray/luma accuracy (%.3f -> %.3f)", test,
                     sa.luma_mae_ref, sb.luma_mae_ref);
        } else if (strcmp(mod->module, "contrast_brightness") == 0) {
            QA_CHECK(ctx, sa.luma_mae_ref >= 0.25 &&
                             sa.luma_mae_ref - sb.luma_mae_ref >= qr_max_d(0.25, 0.02 * sa.luma_mae_ref),
                     "%s: contrast_brightness must reduce target luma mapping error (%.3f -> %.3f)", test,
                     sa.luma_mae_ref, sb.luma_mae_ref);
            QA_CHECK(ctx, sb.clip <= sa.clip + 0.02,
                     "%s: contrast_brightness must not gain clipping (%.4f -> %.4f)", test, sa.clip, sb.clip);
        } else if (strcmp(mod->module, "gamma") == 0) {
            QA_CHECK(ctx, sa.luma_mae_ref >= 0.25 &&
                             sa.luma_mae_ref - sb.luma_mae_ref >= qr_max_d(0.25, 0.02 * sa.luma_mae_ref),
                     "%s: gamma must reduce target ramp luma error (%.3f -> %.3f)", test, sa.luma_mae_ref,
                     sb.luma_mae_ref);
            QA_CHECK(ctx, sb.clip <= sa.clip + 0.03,
                     "%s: gamma must not gain clipping/black crash (%.4f -> %.4f)", test, sa.clip, sb.clip);
        } else if (strcmp(mod->module, "color_transform") == 0) {
            QA_CHECK(ctx, sb.clip <= sa.clip + 0.03,
                     "%s: color_transform must not gain clipping (%.4f -> %.4f)", test, sa.clip, sb.clip);
        } else if (strcmp(mod->module, "dehaze") == 0) {
            double da = qr_abs(sa.luma_dev - sref.luma_dev);
            double db = qr_abs(sb.luma_dev - sref.luma_dev);
            QA_CHECK(ctx, db <= da + 0.5,
                     "%s: dehaze primary contrast must move toward clear target (dev A=%.3f B=%.3f ref=%.3f)",
                     test, sa.luma_dev, sb.luma_dev, sref.luma_dev);
            QA_CHECK(ctx, sb.luma_mae_ref <= sa.luma_mae_ref + 0.25,
                     "%s: dehaze must not lose target luma accuracy (%.3f -> %.3f)", test, sa.luma_mae_ref,
                     sb.luma_mae_ref);
        }
        qr_guard_eval_single(&s->a, &s->b, fi, guard, ref, 1, &g);
        qr_verify_guard(ctx, test, mod, &g, is_sidefx, 1, 0);
    }
}

int qr_verify_phenomena(qa_ctx *ctx, const char *test, const qr_sample *s)
{
    const qr_module_expect *mod;
    const qr_case_expect *exp;
    const isp_eval_roi *primary;
    const isp_eval_roi *guard;
    uint32_t frames[64];
    size_t n;
    int is_nochange;
    int is_sidefx;
    size_t t;
    int identical = 1;

    if (s == NULL || s->mod == NULL || s->expect == NULL) {
        QA_CHECK(ctx, 0, "%s: phenomena called without sample", test);
        return -1;
    }
    mod = s->mod;
    exp = s->expect;
    is_nochange = exp->behavior == QR_BEHAVIOR_NOCHANGE;
    is_sidefx = exp->behavior == QR_BEHAVIOR_SIDE_EFFECT;
    primary = qr_find_roi(&s->m, mod->primary_roi, ISP_EVAL_ROI_PRIMARY);
    guard = qr_find_roi(&s->m, mod->guard_roi, ISP_EVAL_ROI_GUARD);
    QA_CHECK(ctx, primary != NULL && guard != NULL, "%s: required primary/guard ROI missing", test);
    if (primary == NULL || guard == NULL) {
        return -1;
    }
    n = qr_scored_frames(&s->m, frames, 64u);
    QA_CHECK(ctx, n > 0u, "%s: could not enumerate scored frames (frame_count=%u)", test,
             (unsigned)s->m.frame_count);
    if (n == 0u) {
        return -1;
    }
    for (t = 0; t < n; ++t) {
        if (frames[t] >= s->a.count || frames[t] >= s->b.count) {
            QA_CHECK(ctx, 0, "%s: scored frame %u missing in loaded outputs", test, (unsigned)frames[t]);
            return -1;
        }
    }

    if (is_nochange) {
        for (t = 0; t < n; ++t) {
            if (!qr_images_identical(&s->a.frames[frames[t]], &s->b.frames[frames[t]])) {
                identical = 0;
                (void)printf("  %s nochange mismatch at frame %u\n", test, (unsigned)frames[t]);
                break;
            }
        }
        QA_CHECK(ctx, identical, "%s: nochange sample must have identical effective A/B pixels in scored frames",
                 test);
        if (!identical) {
            return 0;
        }
    }

    if (strcmp(mod->module, "adaptive_gamma") == 0) {
        qr_verify_adaptive(ctx, test, s, primary, guard, frames, n, is_nochange, is_sidefx);
    } else if (strcmp(mod->module, "temperature_compensation") == 0) {
        qr_verify_temperature(ctx, test, s, primary, guard, frames, n, is_nochange, is_sidefx);
    } else {
        qr_verify_single_frame(ctx, test, s, primary, guard, is_nochange, is_sidefx);
    }
    return 0;
}
