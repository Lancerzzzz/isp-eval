#ifndef ISP_EVAL_HDRWDR_INTERNAL_H
#define ISP_EVAL_HDRWDR_INTERNAL_H

/*
 * W4 internal helpers for the HDR and WDR single-frame NV12 evaluators.
 * Not part of the public API.
 */

#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdint.h>

/*
 * Project heuristics (NOT industry standards and NOT sensor calibrations).
 * All luma measurements are computed in 8-bit Y code values of the supplied
 * NV12 frame (limited or full range as declared by the frame). Units:
 *  - local contrast / gradation / noise: "code" (8-bit luma code values)
 *  - crush / clip fractions: "ratio" (0..1 of ROI pixels)
 */
#define HDRWDR_LOC_CONTRAST_ABS 0.5
#define HDRWDR_LOC_CONTRAST_REL 0.10
#define HDRWDR_GRADATION_ABS 2.0
#define HDRWDR_GRADATION_REL 0.10
#define HDRWDR_NOISE_COST_ABS 0.3
#define HDRWDR_NOISE_COST_REL 0.15
#define HDRWDR_FRACTION_COST_ABS 0.005
#define HDRWDR_GUARD_DEV_ABS 0.5
#define HDRWDR_GUARD_DEV_REL 0.10

/*
 * Partition limit: block rows are streamed and only one row of block means is
 * kept. Up to 1024 block columns use ~4x4 pixel blocks; wider ROIs scale the
 * block width up so no heap allocation is needed.
 */
#define HDRWDR_MAX_BLOCK_COLS 1024u

typedef struct hdrwdr_roi_stats {
    double local_contrast; /* mean |diff| between adjacent block means */
    double gradation_span; /* P90 - P10 of block means */
    double noise;          /* P25 of |2Y(x,y)-Y(x-1,y)-Y(x+1,y)| (robust HF noise proxy) */
    double crush_fraction; /* pixels <= black floor */
    double clip_fraction;  /* pixels >= white ceiling */
} hdrwdr_roi_stats;

typedef struct hdrwdr_ctx {
    bool ready; /* true only after all required input/ROI checks and stats succeeded */
    const isp_eval_manifest *manifest;
    const isp_eval_roi *dark_roi;
    const isp_eval_roi *bright_roi;
    const isp_eval_roi *guard_roi;
    bool has_guard;
    hdrwdr_roi_stats a_dark;
    hdrwdr_roi_stats b_dark;
    hdrwdr_roi_stats a_bright;
    hdrwdr_roi_stats b_bright;
    hdrwdr_roi_stats a_guard;
    hdrwdr_roi_stats b_guard;
} hdrwdr_ctx;

/*
 * Shared setup for isp_eval_eval_hdr / isp_eval_eval_wdr:
 *  - initialises *out for module
 *  - validates single-frame NV12 input through the pair reader
 *  - requires non-empty exposure_group ("exposure source" provenance)
 *  - requires primary ROIs named "dark" and "bright"
 *  - selects optional guard ROI (prefers "halo", else first guard)
 *  - computes luma block statistics for both arms and stores only numbers
 *
 * Expected input problems (missing ROI/ref, mismatch, switch not confirmed,
 * unsupported format/sequence, missing exposure source) are returned as
 * ISP_EVAL_OK with an UNVERIFIED result. Hard API misuse / internal failure
 * returns a non-OK error status (with *out left UNVERIFIED when possible).
 */
isp_eval_status hdrwdr_prepare(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_module module,
                               hdrwdr_ctx *ctx, isp_eval_error *err);

/* Compute luma statistics for one ROI; false if frame/ROI are unusable. */
bool hdrwdr_roi_stats_compute(const isp_eval_frame_view *frame, const isp_eval_roi *roi, hdrwdr_roi_stats *out);

/* Threshold helpers (all pure C, no libm). */
double hdrwdr_abs(double v);
bool hdrwdr_is_improved_higher(double a, double b, double abs_eps, double rel_eps);
bool hdrwdr_is_degraded_higher(double a, double b, double abs_eps, double rel_eps);
bool hdrwdr_is_cost_lower(double a, double b, double abs_eps, double rel_eps);
bool hdrwdr_is_guard_deviation(double a, double b);

/*
 * Noise-attribution guard (project heuristic): if the noise proxy increased
 * in the same ROI, a block-mean target gain is only counted as improvement
 * when it is larger than factor * noise_delta (0.5 for local contrast, 1.0
 * for gradation span); otherwise it cannot be separated from noise.
 */
bool hdrwdr_improvement_noise_contaminated(double a, double b, double noise_a, double noise_b, double factor);

/* Append a metric; returns NULL only on internal misuse/capacity. */
isp_eval_metric_result *hdrwdr_add_metric(isp_eval_module_result *out, const char *id, const char *label,
                                          isp_eval_metric_role role, isp_eval_metric_direction direction,
                                          const char *unit);

/* Finalize *out; always returns ISP_EVAL_OK unless finalize itself fails. */
isp_eval_status hdrwdr_finish(isp_eval_module_result *out, isp_eval_error *err);

#endif /* ISP_EVAL_HDRWDR_INTERNAL_H */
