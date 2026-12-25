#ifndef ISP_EVAL_CCM_COLOR_H
#define ISP_EVAL_CCM_COLOR_H

/*
 * W6 internal colour math for the CCM evaluator.
 *
 * Input RGB values are sRGB-coded 8-bit-domain values in [0,255] (the
 * display-referred RGB8 produced by the frozen core conversion for NV12 and
 * copied directly for PPM RGB24). The transform below is fixed:
 *   sRGB EOTF -> linear sRGB primaries -> XYZ (D65) -> CIE L*a*b* (D65).
 * No per-image white-balance or colour-matrix fitting is performed.
 *
 * The functions avoid libm so the module has no extra link dependency.
 */

typedef struct ccm_lab {
    double L;
    double a;
    double b;
} ccm_lab;

/* sRGB EOTF for one 8-bit-coded channel value (0..255). */
double isp_eval_ccm_srgb8_channel_to_linear(double value8);

/* Convert mean RGB8 values (0..255, sRGB-coded) to CIE Lab under D65. */
void isp_eval_ccm_srgb8_to_lab(double r8, double g8, double b8, ccm_lab *out);

/* CIE Lab chroma C*ab = sqrt(a^2 + b^2). */
double isp_eval_ccm_lab_chroma(const ccm_lab *lab);

/* CIEDE2000 colour difference (kL = kC = kH = 1). */
double isp_eval_ccm_delta_e00(const ccm_lab *first, const ccm_lab *second);

#endif /* ISP_EVAL_CCM_COLOR_H */
