#include "hdrwdr_internal.h"

#include <stdio.h>

static void classify_higher(double a, double b, double noise_a, double noise_b, int *improved, int *degraded)
{
    if (hdrwdr_is_improved_higher(a, b, HDRWDR_LOC_CONTRAST_ABS, HDRWDR_LOC_CONTRAST_REL) &&
        !hdrwdr_improvement_noise_contaminated(a, b, noise_a, noise_b, 0.5)) {
        ++(*improved);
    } else if (hdrwdr_is_degraded_higher(a, b, HDRWDR_LOC_CONTRAST_ABS, HDRWDR_LOC_CONTRAST_REL)) {
        ++(*degraded);
    }
}

static void classify_gradation(double a, double b, double noise_a, double noise_b, int *improved, int *degraded)
{
    if (hdrwdr_is_improved_higher(a, b, HDRWDR_GRADATION_ABS, HDRWDR_GRADATION_REL) &&
        !hdrwdr_improvement_noise_contaminated(a, b, noise_a, noise_b, 1.0)) {
        ++(*improved);
    } else if (hdrwdr_is_degraded_higher(a, b, HDRWDR_GRADATION_ABS, HDRWDR_GRADATION_REL)) {
        ++(*degraded);
    }
}

isp_eval_status isp_eval_eval_hdr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err)
{
    hdrwdr_ctx ctx;
    isp_eval_metric_result *m;
    isp_eval_status status;
    int improved = 0;
    int degraded = 0;
    bool noise_cost;
    bool bright_noise_cost;
    bool crush_cost;
    bool clip_cost;
    bool guard_cost;
    bool cost;
    char note[ISP_EVAL_REASON_MAX];

    status = hdrwdr_prepare(input, out, ISP_EVAL_MODULE_HDR, &ctx, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    if (!ctx.ready) {
        return ISP_EVAL_OK; /* prepared UNVERIFIED result, already finalized */
    }

    /* Target metrics: effective gradation and local contrast at both ends. */
    m = hdrwdr_add_metric(out, "dark_local_contrast",
                          "Dark ROI local contrast (adjacent 4x4 block mean abs diff)", ISP_EVAL_METRIC_ROLE_TARGET,
                          ISP_EVAL_DIR_HIGHER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add target metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_dark.local_contrast, ctx.b_dark.local_contrast);
    classify_higher(ctx.a_dark.local_contrast, ctx.b_dark.local_contrast, ctx.a_dark.noise, ctx.b_dark.noise,
                    &improved, &degraded);

    m = hdrwdr_add_metric(out, "dark_gradation", "Dark ROI effective gradation span (block mean P90-P10)",
                          ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add target metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_dark.gradation_span, ctx.b_dark.gradation_span);
    classify_gradation(ctx.a_dark.gradation_span, ctx.b_dark.gradation_span, ctx.a_dark.noise, ctx.b_dark.noise,
                       &improved, &degraded);

    m = hdrwdr_add_metric(out, "bright_local_contrast",
                          "Bright ROI local contrast (adjacent 4x4 block mean abs diff)",
                          ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add target metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_bright.local_contrast, ctx.b_bright.local_contrast);
    classify_higher(ctx.a_bright.local_contrast, ctx.b_bright.local_contrast, ctx.a_bright.noise, ctx.b_bright.noise,
                    &improved, &degraded);

    m = hdrwdr_add_metric(out, "bright_gradation", "Bright ROI effective gradation span (block mean P90-P10)",
                          ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_HIGHER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add target metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_bright.gradation_span, ctx.b_bright.gradation_span);
    classify_gradation(ctx.a_bright.gradation_span, ctx.b_bright.gradation_span, ctx.a_bright.noise,
                       ctx.b_bright.noise, &improved, &degraded);

    /* Side-effect metrics: dark noise, clipping risk at both ends, guard ROI. */
    noise_cost = hdrwdr_is_cost_lower(ctx.a_dark.noise, ctx.b_dark.noise, HDRWDR_NOISE_COST_ABS,
                                      HDRWDR_NOISE_COST_REL);
    bright_noise_cost = hdrwdr_is_cost_lower(ctx.a_bright.noise, ctx.b_bright.noise, HDRWDR_NOISE_COST_ABS,
                                             HDRWDR_NOISE_COST_REL);
    crush_cost = hdrwdr_is_cost_lower(ctx.a_dark.crush_fraction, ctx.b_dark.crush_fraction,
                                      HDRWDR_FRACTION_COST_ABS, 0.0);
    clip_cost = hdrwdr_is_cost_lower(ctx.a_bright.clip_fraction, ctx.b_bright.clip_fraction,
                                     HDRWDR_FRACTION_COST_ABS, 0.0);
    guard_cost = ctx.has_guard &&
                 hdrwdr_is_guard_deviation(ctx.a_guard.local_contrast, ctx.b_guard.local_contrast);

    m = hdrwdr_add_metric(out, "dark_noise", "Dark ROI noise (P25 abs horizontal 2nd diff)",
                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add side-effect metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_dark.noise, ctx.b_dark.noise);

    m = hdrwdr_add_metric(out, "bright_noise", "Bright ROI noise (P25 abs horizontal 2nd diff)",
                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add side-effect metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_bright.noise, ctx.b_bright.noise);

    m = hdrwdr_add_metric(out, "shadow_crush", "Dark ROI shadow crush fraction (pixels at/below floor)",
                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add side-effect metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_dark.crush_fraction, ctx.b_dark.crush_fraction);

    m = hdrwdr_add_metric(out, "highlight_clip", "Bright ROI highlight clip fraction (pixels at/above ceiling)",
                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add side-effect metric");
    }
    isp_eval_metric_set_valid(m, ctx.a_bright.clip_fraction, ctx.b_bright.clip_fraction);

    m = hdrwdr_add_metric(out, "guard_local_contrast",
                          "Guard ROI local contrast deviation (halo/overshoot or detail loss)",
                          ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "code");
    if (m == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add side-effect metric");
    }
    if (ctx.has_guard) {
        isp_eval_metric_set_valid(m, ctx.a_guard.local_contrast, ctx.b_guard.local_contrast);
    } else {
        isp_eval_metric_set_invalid(m, "missing_roi:guard");
    }

    cost = noise_cost || bright_noise_cost || crush_cost || clip_cost || guard_cost;

    if (degraded > 0 && improved == 0) {
        out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
    } else if (degraded > 0) {
        out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE; /* mixed bright/dark response */
    } else if (improved > 0) {
        out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    } else {
        out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    }

    (void)snprintf(note, sizeof(note),
                   "checked dark_noise, bright_noise, shadow_crush, highlight_clip%s; %s; ghosting not assessed; "
                   "sensor dynamic range not measured",
                   ctx.has_guard ? ", guard_local_contrast" : " (no guard ROI: halo/detail not directly measured)",
                   cost ? "cost detected" : "no obvious cost");
    isp_eval_module_result_set_side_effect(out, cost ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_CLEAN, note);
    return hdrwdr_finish(out, err);
}
