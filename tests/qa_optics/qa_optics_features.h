#ifndef QA_OPTICS_FEATURES_H
#define QA_OPTICS_FEATURES_H

#include "isp_eval/isp_eval.h"
#include "qa_util.h"

#include <stddef.h>
#include <stdint.h>

double qo_sqrt(double v);

uint8_t qo_img_y(const qa_image *img, uint32_t x, uint32_t y);
uint8_t qo_img_u(const qa_image *img, uint32_t x, uint32_t y);
uint8_t qo_img_v(const qa_image *img, uint32_t x, uint32_t y);
void qo_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t out[3]);

int qo_frames_identical(const qa_image *a, const qa_image *b);
int qo_roi_y_equal(const qa_image *a, const qa_image *b, const isp_eval_roi *roi);
int qo_roi_uv_equal(const qa_image *a, const qa_image *b, const isp_eval_roi *roi);

double qo_roi_y_mean(const qa_image *img, const isp_eval_roi *roi);
void qo_roi_y_stats(const qa_image *img, const isp_eval_roi *roi, double *mean, uint8_t *min_y, uint8_t *max_y);
size_t qo_roi_y_count(const qa_image *img, const isp_eval_roi *roi, uint8_t value);
size_t qo_roi_y_count_le(const qa_image *img, const isp_eval_roi *roi, uint8_t limit);
double qo_roi_luma_grad_rms(const qa_image *img, const isp_eval_roi *roi);
double qo_roi_mean_absdiff_luma(const qa_image *a, const qa_image *b, const isp_eval_roi *roi);

void qo_roi_chroma_stats(const qa_image *img, const isp_eval_roi *roi, double *mean_u, double *mean_v,
                         double *mean_l1, double *max_l1);
size_t qo_roi_chroma_samples(const qa_image *img, const isp_eval_roi *roi);
size_t qo_roi_chroma_non_neutral_samples(const qa_image *img, const isp_eval_roi *roi);
double qo_roi_chroma_grad_rms(const qa_image *img, const isp_eval_roi *roi);

void qo_full_frame_rgb_stats(const qa_image *img, double *max_rgb, size_t *rgb_clip_ge250);

#endif /* QA_OPTICS_FEATURES_H */
