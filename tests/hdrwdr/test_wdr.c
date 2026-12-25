/*
 * W4 WDR evaluator tests: in-memory NV12 sources only (no isp_eval_io).
 * Covers real dark-area local contrast/gradation improvement, plain lift,
 * bright detail loss, highlight clipping, noise increase, halo guard cost,
 * A/B swap, identical input, missing required ROI / exposure source,
 * unsupported format/sequence and API misuse.
 */
#include "test_support.h"

/* Dark ROI gets the expanded pattern; bright ROI stays at baseline. */
static void fill_wdr_dark_improved_only(test_mem_source *ms)
{
    uint32_t x;
    uint32_t y;

    fill_baseline_frame(ms);
    for (y = 0; y < 32u; ++y) {
        for (x = 0; x < 32u; ++x) {
            set_luma(ms, x, y, 30 + (int)(x / 4u) * 5 + (int)(y / 4u) * 4);
        }
    }
}

static void test_real_improvement_clean(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *guard_metric;
    const isp_eval_metric_result *bright_metric;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_MODULE_WDR);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_EQ(result.verdict_reason, "target_improved");
    CHECK(result.metric_count == 8u);
    CHECK(metric_delta(&result, "dark_local_contrast") >= 2.0);
    CHECK(metric_delta(&result, "dark_gradation") >= 15.0);

    bright_metric = find_metric(&result, "bright_local_contrast");
    CHECK(bright_metric != NULL && bright_metric->valid);
    CHECK(bright_metric != NULL && bright_metric->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(bright_metric != NULL && bright_metric->a_value == bright_metric->b_value);
    guard_metric = find_metric(&result, "guard_local_contrast");
    CHECK(guard_metric != NULL && !guard_metric->valid);
    CHECK(guard_metric != NULL && strcmp(guard_metric->invalid_reason, "missing_roi:guard") == 0);
    CHECK_STR_CONTAINS(result.side_effect_note, "ghosting not assessed");
    CHECK_STR_CONTAINS(result.side_effect_note, "no guard ROI");
    CHECK_STR_NOT_CONTAINS(result.side_effect_note, "excluded");
}

static void test_real_improvement_with_guard_clean(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *guard_metric;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest_add_halo_guard(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    guard_metric = find_metric(&result, "guard_local_contrast");
    CHECK(guard_metric != NULL && guard_metric->valid);
    CHECK(guard_metric != NULL && guard_metric->a_value == 0.0 && guard_metric->b_value == 0.0);
    CHECK_STR_CONTAINS(result.side_effect_note, "guard_local_contrast");
}

static void test_uniform_brightening_not_improved(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_uniform_offset(&a, &b, 20, 235);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(result.verdict != ISP_EVAL_VERDICT_IMPROVED);
    CHECK(metric_delta(&result, "dark_local_contrast") == 0.0);
    CHECK(metric_delta(&result, "dark_gradation") == 0.0);
    CHECK(metric_delta(&result, "bright_local_contrast") == 0.0);
    CHECK(metric_delta(&result, "dark_noise") == 0.0);
}

static void test_uniform_brightening_clipped_worse(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *clip;
    const isp_eval_metric_result *bright;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_uniform_offset(&a, &b, 60, 235);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(result.verdict != ISP_EVAL_VERDICT_IMPROVED);
    clip = find_metric(&result, "highlight_clip");
    CHECK(clip != NULL && clip->valid && clip->a_value == 0.0 && clip->b_value > 0.9);
    bright = find_metric(&result, "bright_local_contrast");
    CHECK(bright != NULL && bright->valid && bright->b_value < bright->a_value);
}

static void test_noise_increase_not_improved(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *noise;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_dark_noise(&a, &b, 8);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(result.verdict != ISP_EVAL_VERDICT_IMPROVED);
    noise = find_metric(&result, "dark_noise");
    CHECK(noise != NULL && noise->valid && noise->a_value == 0.0 && noise->b_value > 7.9);
    CHECK(metric_delta(&result, "dark_local_contrast") == 0.0);
    CHECK(metric_delta(&result, "dark_gradation") == 0.0);

    /* Bright-region noise increase counts as bright-area side-effect cost. */
    fill_bright_noise(&a, &b, 8);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    noise = find_metric(&result, "bright_noise");
    CHECK(noise != NULL && noise->valid && noise->a_value == 0.0 && noise->b_value > 7.9);
    CHECK(metric_delta(&result, "bright_local_contrast") == 0.0);
}

static void test_bright_detail_loss_cost(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *bright;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_lost_bright_detail(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_EQ(result.verdict_reason, "target_improved_with_side_effect_cost");
    bright = find_metric(&result, "bright_local_contrast");
    CHECK(bright != NULL && bright->valid);
    CHECK(bright != NULL && bright->b_value == 0.0 && bright->a_value > 1.0);
    CHECK_STR_CONTAINS(result.side_effect_note, "cost detected");
}

static void test_halo_guard_degradation_cost(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *guard_metric;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);
    degrade_guard_strip(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest_add_halo_guard(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    guard_metric = find_metric(&result, "guard_local_contrast");
    CHECK(guard_metric != NULL && guard_metric->valid);
    CHECK(guard_metric != NULL && guard_metric->a_value == 0.0 && guard_metric->b_value > 50.0);
}

static void test_halo_guard_only_degradation_worse(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    copy_frame(&a, &b);
    degrade_guard_strip(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest_add_halo_guard(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK_STR_EQ(result.verdict_reason, "side_effect_cost_without_target_improvement");
}

static void test_ab_swap_flips_outcome(void)
{
    test_mem_source baseline;
    test_mem_source improved_dark;
    isp_eval_manifest manifest;
    isp_eval_module_result forward;
    isp_eval_module_result swapped;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&baseline, 1);
    nv12_source_init(&improved_dark, 1);
    fill_baseline_frame(&baseline);
    fill_wdr_dark_improved_only(&improved_dark);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &baseline, &improved_dark, &forward, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(forward.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(forward.verdict == ISP_EVAL_VERDICT_IMPROVED);

    status = run_eval(isp_eval_eval_wdr, &manifest, &improved_dark, &baseline, &swapped, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(swapped.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(swapped.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(metric_delta(&swapped, "dark_local_contrast") < -2.0);
    CHECK(metric_delta(&swapped, "dark_gradation") < -15.0);
}

static void test_identical_input_no_change(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *guard_metric;
    size_t i;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    copy_frame(&a, &b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest_add_halo_guard(&manifest);

    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_EQ(result.verdict_reason, "target_no_significant_change");
    guard_metric = find_metric(&result, "guard_local_contrast");
    CHECK(guard_metric != NULL && guard_metric->valid);
    CHECK(guard_metric != NULL && guard_metric->a_value == 0.0 && guard_metric->b_value == 0.0);
    for (i = 0; i < result.metric_count; ++i) {
        const isp_eval_metric_result *m = &result.metrics[i];
        if (m->role == ISP_EVAL_METRIC_ROLE_TARGET) {
            CHECK(m->valid);
            CHECK(isp_eval_metric_delta(m) == 0.0);
        }
    }
}

static void test_missing_required_rois(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_roi(&manifest, "dark", 0, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(result.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_STR_EQ(result.verdict_reason, "missing_roi:bright");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_roi(&manifest, "bright", 32, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "missing_roi:dark");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_roi(&manifest, "dark", 0, 0, 32, 32, ISP_EVAL_ROI_GUARD);
    manifest_add_roi(&manifest, "bright", 32, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "roi_not_primary:dark");
}

static void test_missing_exposure_source_and_gates(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest.exposure_group[0] = '\0';
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_STR_EQ(result.verdict_reason, "missing_exposure_source");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, NULL, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "missing_source:arm_b");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest.switch_confirmed = false;
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "switch_not_confirmed");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    b.width = 32;
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.verdict_reason, "ab_mismatch");
}

static void test_unsupported_format_and_sequence(void)
{
    test_mem_source a;
    test_mem_source b;
    test_mem_source seq_a;
    test_mem_source seq_b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    rgb24_source_init(&a);
    rgb24_source_init(&b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_EQ(result.verdict_reason, "unsupported_format:ppm");

    nv12_source_init(&seq_a, 2);
    nv12_source_init(&seq_b, 2);
    fill_baseline_frame(&seq_a);
    fill_wdr_dark_improved_only(&seq_b);
    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest.frame_count = 2;
    status = run_eval(isp_eval_eval_wdr, &manifest, &seq_a, &seq_b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.verdict_reason, "unsupported_sequence");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest.start_frame = 1;
    manifest.warmup_frames = 1;
    manifest.frame_count = 1;
    status = run_eval(isp_eval_eval_wdr, &manifest, &seq_a, &seq_b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.verdict_reason, "unsupported_sequence");
}

static void test_optional_refs_invalid_roi_and_api_misuse(void)
{
    test_mem_source a;
    test_mem_source b;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_error err;
    isp_eval_status status;

    nv12_source_init(&a, 1);
    nv12_source_init(&b, 1);
    fill_baseline_frame(&a);
    fill_wdr_dark_improved_only(&b);

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_default_rois(&manifest);
    manifest.refs[ISP_EVAL_REF_DARK].present = true;
    manifest.refs[ISP_EVAL_REF_DARK].valid = false;
    (void)snprintf(manifest.refs[ISP_EVAL_REF_DARK].invalid_reason,
                   sizeof(manifest.refs[ISP_EVAL_REF_DARK].invalid_reason), "short exposure unavailable");
    manifest.refs[ISP_EVAL_REF_BRIGHT].present = false;
    manifest.refs[ISP_EVAL_REF_MOTION].present = false;
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_CONTAINS(result.side_effect_note, "ghosting not assessed");
    CHECK_STR_NOT_CONTAINS(result.side_effect_note, "excluded");

    manifest_init_basic(&manifest, ISP_EVAL_MODULE_WDR);
    manifest_add_roi(&manifest, "dark", 60, 40, 16, 16, ISP_EVAL_ROI_PRIMARY);
    manifest_add_roi(&manifest, "bright", 32, 0, 32, 32, ISP_EVAL_ROI_PRIMARY);
    status = run_eval(isp_eval_eval_wdr, &manifest, &a, &b, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.verdict_reason, "invalid_roi");

    status = isp_eval_eval_wdr(NULL, &result, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    status = isp_eval_eval_wdr(NULL, NULL, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
}

int main(void)
{
    test_real_improvement_clean();
    test_real_improvement_with_guard_clean();
    test_uniform_brightening_not_improved();
    test_uniform_brightening_clipped_worse();
    test_noise_increase_not_improved();
    test_bright_detail_loss_cost();
    test_halo_guard_degradation_cost();
    test_halo_guard_only_degradation_worse();
    test_ab_swap_flips_outcome();
    test_identical_input_no_change();
    test_missing_required_rois();
    test_missing_exposure_source_and_gates();
    test_unsupported_format_and_sequence();
    test_optional_refs_invalid_roi_and_api_misuse();
    return test_report("hdrwdr.wdr");
}
