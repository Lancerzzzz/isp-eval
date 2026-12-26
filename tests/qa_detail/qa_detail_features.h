#ifndef QA_DETAIL_FEATURES_H
#define QA_DETAIL_FEATURES_H

#include "isp_eval/isp_eval.h"
#include "qa_util.h"

#include <stddef.h>
#include <stdint.h>

/*
 * Independent QA input-feature measurements for the five v0.2 detail modules.
 * These are fixture-classification heuristics derived only from the A/B pixel
 * data and manifest ROIs; they never read analysis output or report files.
 */
typedef struct qd_features {
    int identical;
    size_t diff_pixels;

    double p_luma_noise_a;
    double p_luma_noise_b;
    double p_luma_grad_a;
    double p_luma_grad_b;
    double p_luma_grad_energy_a;
    double p_luma_grad_energy_b;
    double p_chroma_noise_a;
    double p_chroma_noise_b;
    double p_chroma_grad_a;
    double p_chroma_grad_b;
    double p_outlier_energy_a;
    double p_outlier_energy_b;
    double p_outlier_count_a;
    double p_outlier_count_b;

    double g_luma_mae;
    double g_chroma_mae;
    double g_luma_grad_a;
    double g_luma_grad_b;
    double g_chroma_grad_a;
    double g_chroma_grad_b;
    double g_luma_noise_a;
    double g_luma_noise_b;
    double g_bright_count_a;
    double g_bright_count_b;
    double g_bright_energy_a;
    double g_bright_energy_b;
    double g_worst_luma_mae;
    double g_worst_chroma_mae;
    double g_worst_luma_grad_loss;
    double g_worst_chroma_grad_loss;
    double g_worst_luma_noise_increase;
    double g_worst_luma_noise_delta;
    double g_worst_bright_loss;
    double g_worst_bright_gain;
} qd_features;

void qd_compute_features(const qa_image *a, const qa_image *b, const isp_eval_manifest *manifest,
                         qd_features *out);

/*
 * Classifies one sample purely from input features:
 *  - identical A/B pixels -> same_input_unchanged
 *  - target feature improved from A to B + guard preserved -> target_improved
 *  - target feature improved from A to B + obvious guard degradation -> improved_with_cost
 * Returns 0 on success, -1 with a diagnostic when the input does not clearly
 * match one frozen behavior (never guesses).
 */
int qd_classify_input(const char *module, const qd_features *features, int *behavior_out, char *diag,
                      size_t diag_size);

/* Independent contract section 1.3 RGB8 conversion for crop verification. */
void qd_image_pixel_rgb(const qa_image *img, uint32_t x, uint32_t y, uint8_t out[3]);

#endif /* QA_DETAIL_FEATURES_H */
