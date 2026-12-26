#ifndef QA_RENDER_FEATURES_H
#define QA_RENDER_FEATURES_H

#include "qa_render_expected.h"
#include "qa_render_util.h"
#include "qa_util.h"

#include <stddef.h>
#include <stdint.h>

typedef struct qr_sample {
    char dir[QR_PATH_MAX];
    char manifest_path[QR_PATH_MAX];
    isp_eval_manifest m;
    qa_images a;
    qa_images b;
    qa_images refs[ISP_EVAL_REF_KIND_COUNT];
    int ref_loaded[ISP_EVAL_REF_KIND_COUNT];
    const qr_module_expect *mod;
    const qr_case_expect *expect;
} qr_sample;

typedef struct qr_region_stats {
    double mean_luma;
    double luma_dev;
    double chroma;
    double cast;
    double grad;
    double hf;
    double clip;
    double warmth;
    double rgb_mae_ref;  /* -1 when no reference supplied */
    double luma_mae_ref; /* -1 when no reference supplied */
} qr_region_stats;

int qr_sample_load(qr_sample *s, const char *manifest_path, const char *module, const char *case_id, char *err,
                   size_t err_size);
void qr_sample_free(qr_sample *s);
int qr_verify_sample_static(qa_ctx *ctx, const char *test, const qr_sample *s);
int qr_verify_phenomena(qa_ctx *ctx, const char *test, const qr_sample *s);

void qr_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t rgb[3]);
double qr_images_rgb_mae(const qa_image *a, const qa_image *b, const isp_eval_roi *roi);
void qr_region_stats_compute(const qa_image *img, const isp_eval_roi *roi, const qa_image *ref,
                             qr_region_stats *out);
int qr_image_to_rgb_buffer(const qa_image *img, unsigned char **out_rgb);

#endif /* QA_RENDER_FEATURES_H */
