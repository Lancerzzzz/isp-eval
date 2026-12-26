#ifndef ISP_EVAL_HSV_COLOR_H
#define ISP_EVAL_HSV_COLOR_H

/*
 * Internal colour math for the HSV target-chart evaluator (v0.4).
 *
 * Inputs are display-referred RGB8 values produced by the frozen core
 * conversion (sRGB-coded RGB24 copied verbatim, NV12 converted with the
 * frame range/matrix). Means of integer RGB8 samples may be fractional.
 *
 * Definitions (frozen in docs/hsv.md):
 *   C = max(R,G,B) - min(R,G,B)        in [0,1]  (HSV chroma, V * S)
 *   V = max(R,G,B)                     in [0,1]
 *   S = C / V if V > 0 else 0          in [0,1]  (HSV saturation)
 *   H in [0,360) degrees; 0 when C == 0
 *
 * The functions use only basic arithmetic (no libm, no libc math calls).
 */

typedef struct hsv_color_value {
    double h; /* hue in degrees, [0,360); 0 when chroma c == 0 */
    double s; /* HSV saturation, [0,1] */
    double v; /* HSV value, [0,1] */
    double c; /* HSV chroma (max-min)/255, [0,1]; equals s * v */
} hsv_color_value;

/* Convert RGB8 channel values (nominally 0..255) to HSV. */
void isp_eval_hsv_rgb8_to_hsv(double r8, double g8, double b8, hsv_color_value *out);

/* RGB8 chroma (max-min)/255 in [0,1] without computing hue. */
double isp_eval_hsv_rgb8_chroma(double r8, double g8, double b8);

/* Circular hue distance in degrees, [0,180]; inputs normalised to [0,360). */
double isp_eval_hsv_hue_distance_deg(double hue_a, double hue_b);

#endif /* ISP_EVAL_HSV_COLOR_H */
