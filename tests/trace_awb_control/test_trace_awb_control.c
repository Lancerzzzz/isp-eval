/*
 * Pure C11, in-memory self-tests for A06 `awb_control` trace evaluator.
 * No file IO, no hardware, no AWB self-estimates, no `stable` self-proof:
 * fixtures are explicit synthetic in-memory documents. Device-record fixtures
 * exist only to exercise the hardware-evidence logic branch and are not real
 * device records.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        ++g_checks;                                                                                   \
        if (!(cond)) {                                                                                \
            ++g_failures;                                                                             \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                             \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                                \
    do {                                                                                              \
        const char *a_ = (actual);                                                                    \
        const char *e_ = (expected);                                                                  \
        ++g_checks;                                                                                   \
        if (a_ == NULL || e_ == NULL || strcmp(a_, e_) != 0) {                                        \
            ++g_failures;                                                                             \
            (void)fprintf(stderr, "FAIL %s:%d: got '%s' expected '%s'\n", __FILE__, __LINE__,         \
                          a_ != NULL ? a_ : "(null)", e_ != NULL ? e_ : "(null)");                     \
        }                                                                                             \
    } while (0)

static isp_eval_trace_document g_doc;
static isp_eval_trace_frame g_frames[64];
static isp_eval_trace_result g_res;
static isp_eval_error g_err;

static bool near_fixture_mean(double actual, unsigned int exact_sum_tenths)
{
    /* Each fixture has four nonnegative post-event observations. Its reference
     * is the exact decimal sum divided by four, not an evaluator recomputation.
     * Operand rounding, at most four additions, division and the final stores
     * are covered by 8*DBL_EPSILON relative under round-to-nearest. */
    const volatile double expected = (double)exact_sum_tenths / 40.0;
    double tolerance = 8.0 * DBL_EPSILON * expected;
    bool ok = isfinite(actual) && actual >= expected - tolerance && actual <= expected + tolerance;

    if (!ok) {
        (void)fprintf(stderr, "fixture mean: actual %.17g expected %.17g tolerance %.17g (FLT_EVAL_METHOD=%d)\n",
                      actual, expected, tolerance, FLT_EVAL_METHOD);
    }
    return ok;
}

static void set_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    (void)snprintf(dst, cap, "%s", src != NULL ? src : "");
    dst[cap - 1u] = '\0';
}

static void add_extra_column(isp_eval_trace_document *doc, const char *name, const char *unit)
{
    if (doc->value_count >= (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        return;
    }
    set_text(doc->values[doc->value_count].name, sizeof(doc->values[0].name), name);
    set_text(doc->values[doc->value_count].unit, sizeof(doc->values[0].unit), unit);
    ++doc->value_count;
}

static const char *const g_value_names[1] = {"awb_chroma_error"};
static const char *const g_value_units[1] = {"code8"};

static void base_doc(void)
{
    memset(&g_doc, 0, sizeof(g_doc));
    memset(g_frames, 0, sizeof(g_frames));
    memset(&g_res, 0, sizeof(g_res));
    memset(&g_err, 0, sizeof(g_err));

    g_doc.trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    g_doc.module = ISP_EVAL_TRACE_MODULE_AWB_CONTROL;
    set_text(g_doc.trace_id, sizeof(g_doc.trace_id), "test_trace_id");
    set_text(g_doc.source, sizeof(g_doc.source), "synthetic_selfcheck/logs");
    set_text(g_doc.device, sizeof(g_doc.device), "synthetic-device-fw-0.0");
    set_text(g_doc.scene, sizeof(g_doc.scene), "gray_card_light_switch");
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    set_text(g_doc.time_basis, sizeof(g_doc.time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    g_doc.sync_tolerance_ms = 100u;
    set_text(g_doc.frames_csv, sizeof(g_doc.frames_csv), "frames.csv");

    set_text(g_doc.arm_a.config_requested, sizeof(g_doc.arm_a.config_requested), "awb=off");
    set_text(g_doc.arm_a.config_readback, sizeof(g_doc.arm_a.config_readback), "awb=off");
    set_text(g_doc.arm_a.config_applied, sizeof(g_doc.arm_a.config_applied), "awb=off");
    g_doc.arm_a.effective = ISP_EVAL_TRACE_TRI_YES;
    g_doc.arm_a.readback_ok = ISP_EVAL_TRACE_TRI_YES;

    set_text(g_doc.arm_b.config_requested, sizeof(g_doc.arm_b.config_requested), "awb=on");
    set_text(g_doc.arm_b.config_readback, sizeof(g_doc.arm_b.config_readback), "awb=on");
    set_text(g_doc.arm_b.config_applied, sizeof(g_doc.arm_b.config_applied), "awb=on");
    g_doc.arm_b.effective = ISP_EVAL_TRACE_TRI_YES;
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_YES;

    g_doc.event_count = 1u;
    set_text(g_doc.events[0].id, sizeof(g_doc.events[0].id), "light_switch");
    set_text(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "perturbation");
    g_doc.events[0].time_ms = 1000.0;
    g_doc.events[0].time_valid = true;
    set_text(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "both");
    set_text(g_doc.events[0].description, sizeof(g_doc.events[0].description), "cool to warm");

    g_doc.reference_count = 1u;
    set_text(g_doc.references[0].name, sizeof(g_doc.references[0].name), "neutral_target");
    set_text(g_doc.references[0].kind, sizeof(g_doc.references[0].kind), "neutral_target");
    set_text(g_doc.references[0].source, sizeof(g_doc.references[0].source), "independent_gray_card");
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_YES;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_YES;
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_YES;
    g_doc.references[0].has_time_ms = true;
    g_doc.references[0].time_ms = 1000.0;
    g_doc.references[0].has_value = true;
    g_doc.references[0].value = 0.0;
    set_text(g_doc.references[0].unit, sizeof(g_doc.references[0].unit), "code8");

    g_doc.value_count = 1u;
    set_text(g_doc.values[0].name, sizeof(g_doc.values[0].name), g_value_names[0]);
    set_text(g_doc.values[0].unit, sizeof(g_doc.values[0].unit), g_value_units[0]);
    g_doc.frames = g_frames;
    g_doc.frame_count = 0u;
}

static isp_eval_trace_frame *add_frame(char arm, uint64_t index, double time_ms)
{
    isp_eval_trace_frame *f;
    const isp_eval_trace_arm_config *cfg = arm == 'A' ? &g_doc.arm_a : &g_doc.arm_b;

    if (g_doc.frame_count >= (size_t)(sizeof(g_frames) / sizeof(g_frames[0]))) {
        return NULL;
    }
    f = &g_frames[g_doc.frame_count++];
    memset(f, 0, sizeof(*f));
    f->frame_index = index;
    f->time_ms = time_ms;
    f->time_valid = true;
    f->arm = arm;
    set_text(f->source, sizeof(f->source), g_doc.source);
    set_text(f->device, sizeof(f->device), g_doc.device);
    set_text(f->scene, sizeof(f->scene), g_doc.scene);
    set_text(f->config_requested, sizeof(f->config_requested), cfg->config_requested);
    set_text(f->config_readback, sizeof(f->config_readback), cfg->config_readback);
    set_text(f->config_applied, sizeof(f->config_applied), cfg->config_applied);
    f->effective = cfg->effective;
    f->readback_ok = cfg->readback_ok;
    f->stable = ISP_EVAL_TRACE_TRI_YES;
    set_text(f->event_id, sizeof(f->event_id), "light_switch");
    set_text(f->event_kind, sizeof(f->event_kind), "perturbation");
    f->event_time_valid = true;
    f->event_time_ms = g_doc.events[0].time_ms;
    f->perturbation = ISP_EVAL_TRACE_TRI_NO;
    f->reference_present = ISP_EVAL_TRACE_TRI_YES;
    f->reference_valid = ISP_EVAL_TRACE_TRI_YES;
    f->reference_independent = ISP_EVAL_TRACE_TRI_YES;
    return f;
}

static isp_eval_trace_frame *add_awbc_frame(char arm, uint64_t index, double time_ms, double chroma)
{
    isp_eval_trace_frame *f = add_frame(arm, index, time_ms);

    if (f == NULL) {
        return NULL;
    }
    f->value_valid[0] = true;
    f->values[0] = chroma;
    return f;
}

static void add_arm_series(char arm, const double *times, const double *values, size_t count)
{
    size_t i;

    for (i = 0u; i < count; ++i) {
        (void)add_awbc_frame(arm, (uint64_t)i, times[i], values[i]);
    }
}

static void build_positive_awbc(void)
{
    static const double times[5] = {950.0, 1050.0, 1200.0, 1400.0, 1600.0};
    static const double a_vals[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
    static const double b_vals[5] = {20.0, 5.0, 2.0, 1.2, 1.0};

    base_doc();
    add_arm_series('A', times, a_vals, 5u);
    add_arm_series('B', times, b_vals, 5u);
}

static void sync_frame_configs_from_manifest(void)
{
    size_t i;

    for (i = 0u; i < g_doc.frame_count; ++i) {
        isp_eval_trace_frame *f = &g_frames[i];
        const isp_eval_trace_arm_config *cfg = f->arm == 'A' ? &g_doc.arm_a : &g_doc.arm_b;

        set_text(f->config_requested, sizeof(f->config_requested), cfg->config_requested);
        set_text(f->config_readback, sizeof(f->config_readback), cfg->config_readback);
        set_text(f->config_applied, sizeof(f->config_applied), cfg->config_applied);
    }
}

static isp_eval_status run_eval(void)
{
    memset(&g_res, 0, sizeof(g_res));
    memset(&g_err, 0, sizeof(g_err));
    return isp_eval_trace_eval_awb_control(&g_doc, &g_res, &g_err);
}

static void expect_invalid_format(const char *tag)
{
    isp_eval_status status = run_eval();
    size_t i;

    ++g_checks;
    if (status != ISP_EVAL_OK || g_res.log_format != ISP_EVAL_TRACE_FORMAT_INVALID) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: expected OK + log_format invalid, got status=%d fmt=%d reason=%s\n",
                      tag, (int)status, (int)g_res.log_format, g_res.log_format_reason);
        return;
    }
    if (g_res.log_format_reason[0] == '\0' || g_res.controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
        g_res.hardware_evidence != ISP_EVAL_TRACE_HW_UNVERIFIED ||
        g_res.side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED || g_res.metric_count != 3u) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: invalid format fail-safe fields wrong\n", tag);
    }
    for (i = 0u; i < g_res.metric_count; ++i) {
        if (g_res.metrics[i].valid || g_res.metrics[i].invalid_reason[0] == '\0') {
            ++g_failures;
            (void)fprintf(stderr, "FAIL %s: metric %lu not invalid with reason\n", tag, (unsigned long)i);
            break;
        }
    }
}

static void expect_unverified_no_frames(const char *tag)
{
    isp_eval_status status = run_eval();
    size_t i;

    ++g_checks;
    if (status != ISP_EVAL_OK || g_res.log_format != ISP_EVAL_TRACE_FORMAT_UNVERIFIED) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: expected OK + log_format unverified, got status=%d fmt=%d\n", tag,
                      (int)status, (int)g_res.log_format);
        return;
    }
    if (g_res.controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
        g_res.hardware_evidence != ISP_EVAL_TRACE_HW_UNVERIFIED ||
        g_res.side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: fail-safe conclusions wrong\n", tag);
    }
    for (i = 0u; i < g_res.metric_count; ++i) {
        if (g_res.metrics[i].valid || g_res.metrics[i].invalid_reason[0] == '\0') {
            ++g_failures;
            (void)fprintf(stderr, "FAIL %s: metric %lu not invalid with reason\n", tag, (unsigned long)i);
            break;
        }
    }
}

static void test_positive_and_schema(void)
{
    isp_eval_status status;

    build_positive_awbc();
    status = run_eval();
    CHECK(status == ISP_EVAL_OK);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AWB_CONTROL);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.log_format_reason[0] != '\0');
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "target_improved");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "synthetic_selfcheck") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(strstr(g_res.side_effect_note, "oscillation_clean") != NULL);
    CHECK(g_res.metric_count == 3u);
    CHECK_STR_EQ(g_res.metrics[0].id, "awb_settle_time_ms");
    CHECK_STR_EQ(g_res.metrics[1].id, "awb_chroma_error");
    CHECK_STR_EQ(g_res.metrics[2].id, "awb_oscillation_count");
    CHECK(g_res.metrics[0].role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(g_res.metrics[1].role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(g_res.metrics[2].role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(g_res.metrics[0].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(g_res.metrics[1].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(g_res.metrics[2].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK_STR_EQ(g_res.metrics[0].unit, "ms");
    CHECK_STR_EQ(g_res.metrics[1].unit, "code8");
    CHECK_STR_EQ(g_res.metrics[2].unit, "count");
    CHECK(g_res.metrics[0].valid && g_res.metrics[1].valid && g_res.metrics[2].valid);
    CHECK(g_res.metrics[0].a_value == 400.0 && g_res.metrics[0].b_value == 200.0);
    CHECK(near_fixture_mean(g_res.metrics[1].a_value, 185u));
    CHECK(near_fixture_mean(g_res.metrics[1].b_value, 92u));
    CHECK(g_res.metrics[2].a_value == 0.0 && g_res.metrics[2].b_value == 0.0);
}

static void test_no_change_cost_and_overshoot(void)
{
    static const double times[5] = {950.0, 1050.0, 1200.0, 1400.0, 1600.0};
    static const double a_cost[5] = {20.0, 10.0, 8.0, 4.0, 2.0};
    static const double b_cost[5] = {20.0, 10.0, 2.0, 5.0, 1.0};
    static const double a_flat[5] = {20.0, 10.0, 2.0, 1.2, 1.0};
    static const double b_flat[5] = {20.0, 10.0, 2.0, 2.8, 0.2};
    static const double a_over[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
    static const double b_over[5] = {20.0, 10.0, 1.0, 5.0, 1.2};
    static const double a_same[5] = {20.0, 10.0, 5.0, 2.0, 1.5};

    /* A == B no change. */
    base_doc();
    add_arm_series('A', times, a_same, 5u);
    add_arm_series('B', times, a_same, 5u);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == g_res.metrics[0].b_value);
    CHECK(g_res.metrics[1].valid && g_res.metrics[1].a_value == g_res.metrics[1].b_value);

    /* Worse settle and chroma error. */
    base_doc();
    add_arm_series('A', times, a_same, 5u);
    {
        static const double b_bad[5] = {20.0, 10.0, 8.0, 5.0, 2.0};

        add_arm_series('B', times, b_bad, 5u);
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "target_outcome_worse");

    /* Target improvement but more oscillation reversals -> separate cost. */
    base_doc();
    add_arm_series('A', times, a_cost, 5u);
    add_arm_series('B', times, b_cost, 5u);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(g_res.side_effect_note, "oscillation_cost") != NULL);
    CHECK(g_res.metrics[2].valid && g_res.metrics[2].a_value == 0.0 && g_res.metrics[2].b_value == 2.0);

    /* No target change but more oscillation -> worse without target improvement. */
    base_doc();
    add_arm_series('A', times, a_flat, 5u);
    add_arm_series('B', times, b_flat, 5u);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "side_effect_cost_without_target_improvement");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == 200.0 &&
          g_res.metrics[0].b_value == 200.0);
    CHECK(g_res.metrics[1].valid);
    CHECK(near_fixture_mean(g_res.metrics[1].a_value, 142u));
    CHECK(near_fixture_mean(g_res.metrics[1].b_value, 150u));

    /* Overshoot / rebound delays settle and counts oscillation reversals. */
    base_doc();
    add_arm_series('A', times, a_over, 5u);
    add_arm_series('B', times, b_over, 5u);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == 400.0 &&
          g_res.metrics[0].b_value == 600.0);
    CHECK(g_res.metrics[2].valid && g_res.metrics[2].a_value == 0.0 && g_res.metrics[2].b_value == 2.0);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
}

static void test_stable_self_estimates_and_indices_ignored(void)
{
    static const double times[5] = {950.0, 1050.0, 1200.0, 1400.0, 1600.0};
    static const double a_vals[5] = {20.0, 10.0, 8.0, 4.0, 2.0};
    static const double b_vals[5] = {20.0, 10.0, 2.0, 5.0, 1.0};
    isp_eval_trace_frame *f;
    size_t i;

    base_doc();
    add_extra_column(&g_doc, "awb_oscillation_count", "count");
    add_extra_column(&g_doc, "awb_cct_estimate", "K");
    add_arm_series('A', times, a_vals, 5u);
    add_arm_series('B', times, b_vals, 5u);
    for (i = 0u; i < g_doc.frame_count; ++i) {
        f = &g_frames[i];
        if (f->arm == 'B') {
            f->stable = ISP_EVAL_TRACE_TRI_YES;
            if (f->time_ms >= 1000.0) {
                /* AWB's own favourable oscillation/CCT estimates must be ignored. */
                f->value_valid[1] = true;
                f->values[1] = 0.0;
                f->value_valid[2] = true;
                f->values[2] = 3200.0;
            }
        } else {
            f->stable = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(g_res.metrics[2].valid && g_res.metrics[2].a_value == 0.0 && g_res.metrics[2].b_value == 2.0);

    /* stable=YES cannot mask worse independent measurements. */
    base_doc();
    {
        static const double a_good[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
        static const double b_bad[5] = {20.0, 10.0, 8.0, 5.0, 2.0};
        size_t j;

        add_arm_series('A', times, a_good, 5u);
        add_arm_series('B', times, b_bad, 5u);
        for (j = 0u; j < g_doc.frame_count; ++j) {
            if (g_frames[j].arm == 'B') {
                g_frames[j].stable = ISP_EVAL_TRACE_TRI_YES;
            }
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);

    /* Different frame indices with aligned event-relative times still work. */
    base_doc();
    {
        static const double a_ok[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
        static const double b_ok[5] = {20.0, 5.0, 2.0, 1.2, 1.0};

        for (i = 0u; i < 5u; ++i) {
            (void)add_awbc_frame('A', 100u + i, times[i], a_ok[i]);
            (void)add_awbc_frame('B', i * 3u, times[i], b_ok[i]);
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Equal frame indices with B post anchor outside tolerance -> unverified. */
    base_doc();
    {
        static const double a_ok[4] = {20.0, 10.0, 5.0, 2.0};
        static const double times2[4] = {950.0, 1050.0, 1200.0, 1400.0};
        static const double b_ok[4] = {20.0, 5.0, 2.0, 1.2};

        add_arm_series('A', times2, a_ok, 4u);
        for (i = 0u; i < 4u; ++i) {
            double t = times2[i] == 1050.0 ? 1200.0 : times2[i];
            double v = b_ok[i];

            if (i == 3u) {
                t = 1400.0;
            }
            (void)add_awbc_frame('B', i, t, v);
        }
        /* B times: 950, 1200, 1200, 1400 -> duplicate time allowed, no post anchor. */
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=B:missing_post_anchor") != NULL);
}

static void test_time_alignment_and_boundaries(void)
{
    static const double a_vals[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
    static const double b_vals[5] = {20.0, 5.0, 2.0, 1.2, 1.0};
    size_t i;

    /* Tolerance boundary inclusive: pre 900, post anchor 1100 with tol 100. */
    base_doc();
    (void)add_awbc_frame('A', 0u, 900.0, 20.0);
    (void)add_awbc_frame('B', 0u, 900.0, 20.0);
    (void)add_awbc_frame('A', 1u, 1100.0, 10.0);
    (void)add_awbc_frame('B', 1u, 1100.0, 5.0);
    (void)add_awbc_frame('A', 2u, 1200.0, 5.0);
    (void)add_awbc_frame('B', 2u, 1200.0, 2.0);
    (void)add_awbc_frame('A', 3u, 1400.0, 2.0);
    (void)add_awbc_frame('B', 3u, 1400.0, 1.2);
    (void)add_awbc_frame('A', 4u, 1600.0, 1.5);
    (void)add_awbc_frame('B', 4u, 1600.0, 1.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Just outside before/after anchor window -> unverified. */
    build_positive_awbc();
    g_frames[0].time_ms = 899.5;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=A:missing_pre_anchor") != NULL);

    build_positive_awbc();
    g_frames[6].time_ms = 1100.5;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=B:missing_post_anchor") != NULL);

    /* sync_tolerance_ms = 0 aligns exactly at event time; response uses real times. */
    base_doc();
    g_doc.sync_tolerance_ms = 0u;
    for (i = 0u; i < 5u; ++i) {
        double t = i == 0u ? 1000.0 : 1000.0 + (double)i * 100.0;

        (void)add_awbc_frame('A', i, t, a_vals[i]);
        (void)add_awbc_frame('B', i, t, b_vals[i]);
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == 300.0 &&
          g_res.metrics[0].b_value == 200.0);

    /* A later restore event closes the post window: frames after it are ignored. */
    build_positive_awbc();
    g_doc.event_count = 2u;
    set_text(g_doc.events[1].id, sizeof(g_doc.events[1].id), "restore");
    set_text(g_doc.events[1].kind, sizeof(g_doc.events[1].kind), "restore");
    g_doc.events[1].time_ms = 1300.0;
    g_doc.events[1].time_valid = true;
    set_text(g_doc.events[1].arm, sizeof(g_doc.events[1].arm), "both");
    g_frames[1].values[0] = 2.0;
    g_frames[2].values[0] = 1.0;
    g_frames[6].values[0] = 2.0;
    g_frames[7].values[0] = 1.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "side_effect_not_measured") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(g_res.metrics[0].valid && g_res.metrics[1].valid && !g_res.metrics[2].valid);
}

static void test_hardware_evidence_and_execution_negative(void)
{
    size_t i;
    isp_eval_trace_frame *f;

    /* Simulated device_record logic-branch fixture (not a real device record). */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    for (i = 0u; i < g_doc.frame_count; ++i) {
        g_frames[i].stable = ISP_EVAL_TRACE_TRI_NO;
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_confirmed") != NULL);

    /* Synthetic provenance never confirms hardware. */
    build_positive_awbc();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_EQ(g_res.hardware_evidence_reason, "synthetic_selfcheck:cannot_confirm_hardware");

    /* Other explicit provenance is not device_record. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "placeholder_demo");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "provenance_not_device_record") != NULL);

    /* stable=YES with missing readback cannot confirm. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            g_frames[i].readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
            g_frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "execution_evidence_not_complete") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_missing") != NULL);

    /* effective=NO -> hardware not_confirmed; controlled unverified. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_b.effective = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            g_frames[i].effective = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(strstr(g_res.hardware_evidence_reason, "effective=no") != NULL);

    /* readback_ok=NO -> hardware not_confirmed. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_a.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    g_doc.arm_a.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'A') {
            g_frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
            g_frames[i].readback_ok = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(strstr(g_res.hardware_evidence_reason, "readback_ok=no") != NULL);

    /* readback_ok=YES but readback != requested -> contradicted. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    set_text(g_doc.arm_b.config_readback, sizeof(g_doc.arm_b.config_readback), "awb=off");
    sync_frame_configs_from_manifest();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_contradicted") != NULL);

    /* effective=YES with readback_ok=NO -> contradicted. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            g_frames[i].readback_ok = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);

    /* Frame flag conflicts with manifest -> contradicted. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'A' && g_frames[i].time_ms >= 1000.0) {
            f = &g_frames[i];
            f->effective = ISP_EVAL_TRACE_TRI_NO;
            break;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(g_res.hardware_evidence_reason, "effective_conflicts_manifest") != NULL);

    /* Missing critical fields always block both conclusions. */
    build_positive_awbc();
    set_text(g_frames[6].missing_fields, sizeof(g_frames[6].missing_fields), "awb_chroma_error");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_fields") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    /* Unknown field -> unverified, never confirmed. */
    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_a.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'A') {
            g_frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_missing") != NULL);
}

static void test_negative_reference_evidence_and_series(void)
{
    static const double times[5] = {950.0, 1050.0, 1200.0, 1400.0, 1600.0};
    static const double a_vals[5] = {20.0, 10.0, 5.0, 2.0, 1.5};
    static const double b_vals[5] = {20.0, 5.0, 2.0, 1.2, 1.0};
    size_t i;

    /* Missing neutral target reference: controlled unverified, hardware still independent. */
    build_positive_awbc();
    g_doc.reference_count = 0u;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_reference:neutral_target") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_positive_awbc();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.reference_count = 0u;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Reference flag failures / missing reason / non-independence. */
    build_positive_awbc();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "no_gray_card");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_present") != NULL);

    build_positive_awbc();
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "blurred");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_invalid") != NULL);

    build_positive_awbc();
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "mixed_light");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_independent") != NULL);

    build_positive_awbc();
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason),
             "manual_check_needed");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_missing_reason") != NULL);

    /* Missing required column / wrong unit. */
    base_doc();
    set_text(g_doc.values[0].name, sizeof(g_doc.values[0].name), "unrelated_metric");
    set_text(g_doc.values[0].unit, sizeof(g_doc.values[0].unit), "x");
    add_arm_series('A', times, a_vals, 5u);
    add_arm_series('B', times, b_vals, 5u);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_observation_column:awb_chroma_error") != NULL);

    build_positive_awbc();
    set_text(g_doc.values[0].unit, sizeof(g_doc.values[0].unit), "ms");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "observation_unit_mismatch") != NULL);

    /* Missing observation cell in the post series -> all metrics invalid. */
    build_positive_awbc();
    g_frames[7].value_valid[0] = false;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_observation_value") != NULL);
    for (i = 0u; i < 3u; ++i) {
        CHECK(!g_res.metrics[i].valid);
        CHECK(g_res.metrics[i].invalid_reason[0] != '\0');
    }
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    /* Negative independent measurement value -> invalid evidence. */
    build_positive_awbc();
    g_frames[7].values[0] = -0.5;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "negative") != NULL);
    CHECK(!g_res.metrics[0].valid && !g_res.metrics[1].valid && !g_res.metrics[2].valid);

    /* Only two post-event samples: settle/chroma measurable, oscillation not measured. */
    base_doc();
    (void)add_awbc_frame('A', 0u, 950.0, 20.0);
    (void)add_awbc_frame('B', 0u, 950.0, 20.0);
    (void)add_awbc_frame('A', 1u, 1050.0, 2.0);
    (void)add_awbc_frame('B', 1u, 1050.0, 2.0);
    (void)add_awbc_frame('A', 2u, 1200.0, 1.0);
    (void)add_awbc_frame('B', 2u, 1200.0, 1.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "side_effect_not_measured") != NULL);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == 50.0 && g_res.metrics[0].b_value == 50.0);
    CHECK(g_res.metrics[1].valid && g_res.metrics[1].a_value == 1.5 && g_res.metrics[1].b_value == 1.5);
    CHECK(!g_res.metrics[2].valid);
    CHECK(strstr(g_res.metrics[2].invalid_reason, "insufficient_post_event_samples_for_oscillation") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    /* Never reaching the settle band -> settle metric invalid -> unverified. */
    base_doc();
    {
        static const double a_never[5] = {20.0, 10.0, 9.0, 8.0, 7.0};
        static const double b_never[5] = {20.0, 11.0, 8.0, 7.0, 6.0};

        add_arm_series('A', times, a_never, 5u);
        add_arm_series('B', times, b_never, 5u);
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "target_metric_invalid:awb_settle_time_ms") != NULL);
    CHECK(!g_res.metrics[0].valid);
    CHECK(strstr(g_res.metrics[0].invalid_reason, "settle_not_reached") != NULL);
    CHECK(g_res.metrics[1].valid && g_res.metrics[2].valid);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Frame-level reference missing / missing_fields. */
    build_positive_awbc();
    g_frames[7].reference_independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_confirmed_in_frames") != NULL);

    build_positive_awbc();
    set_text(g_frames[7].reference_missing, sizeof(g_frames[7].reference_missing), "occluded");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_missing_in_frames") != NULL);

    /* Event kind/arm and alignment failures. */
    build_positive_awbc();
    set_text(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "settle");
    for (i = 0u; i < g_doc.frame_count; ++i) {
        set_text(g_frames[i].event_kind, sizeof(g_frames[i].event_kind), "settle");
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "missing_perturbation_event");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    build_positive_awbc();
    set_text(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "B");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "event_not_shared_by_ab");

    build_positive_awbc();
    g_frames[0].time_ms = 800.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=A:missing_pre_anchor") != NULL);

    /* Frame missing_fields blocks everything. */
    build_positive_awbc();
    set_text(g_frames[6].missing_fields, sizeof(g_frames[6].missing_fields), "awb_chroma_error");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_fields") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
}

static void test_format_boundaries(void)
{
    isp_eval_trace_frame *f;

    build_positive_awbc();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);

    build_positive_awbc();
    g_doc.module = ISP_EVAL_TRACE_MODULE_AWB_STATS;
    expect_invalid_format("module_mismatch");
    build_positive_awbc();
    g_doc.trace_schema = 0u;
    expect_invalid_format("trace_schema");
    build_positive_awbc();
    set_text(g_doc.time_basis, sizeof(g_doc.time_basis), "absolute_ms");
    expect_invalid_format("time_basis");
    build_positive_awbc();
    g_doc.trace_id[0] = '\0';
    expect_invalid_format("trace_id_empty");
    build_positive_awbc();
    g_doc.source[0] = '\0';
    expect_invalid_format("source_empty");
    build_positive_awbc();
    g_doc.device[0] = '\0';
    expect_invalid_format("device_empty");
    build_positive_awbc();
    g_doc.scene[0] = '\0';
    expect_invalid_format("scene_empty");
    build_positive_awbc();
    g_doc.provenance[0] = '\0';
    expect_invalid_format("provenance_empty");
    build_positive_awbc();
    g_doc.frames_csv[0] = '\0';
    expect_invalid_format("frames_csv_empty");

    build_positive_awbc();
    g_doc.event_count = 0u;
    expect_invalid_format("no_events");
    build_positive_awbc();
    g_doc.event_count = 2u;
    set_text(g_doc.events[1].id, sizeof(g_doc.events[1].id), "light_switch");
    set_text(g_doc.events[1].kind, sizeof(g_doc.events[1].kind), "perturbation");
    g_doc.events[1].time_ms = 2000.0;
    g_doc.events[1].time_valid = true;
    set_text(g_doc.events[1].arm, sizeof(g_doc.events[1].arm), "both");
    expect_invalid_format("duplicate_event");
    build_positive_awbc();
    set_text(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "unknown_kind");
    expect_invalid_format("event_kind");
    build_positive_awbc();
    set_text(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "A+B");
    expect_invalid_format("event_arm");
    build_positive_awbc();
    g_doc.events[0].time_valid = false;
    expect_invalid_format("event_time_invalid");
    build_positive_awbc();
    g_doc.events[0].time_ms = NAN;
    expect_invalid_format("event_time_nan");

    build_positive_awbc();
    g_doc.arm_a.config_readback[0] = '\0';
    expect_invalid_format("arm_config_empty");
    build_positive_awbc();
    g_doc.arm_b.readback_ok = (isp_eval_trace_tri_state)99;
    expect_invalid_format("arm_tri_invalid");

    build_positive_awbc();
    g_doc.reference_count = 2u;
    g_doc.references[1] = g_doc.references[0];
    expect_invalid_format("reference_duplicate");
    build_positive_awbc();
    g_doc.references[0].name[0] = '\0';
    expect_invalid_format("reference_name_empty");
    build_positive_awbc();
    g_doc.references[0].kind[0] = '\0';
    expect_invalid_format("reference_kind_empty");
    build_positive_awbc();
    g_doc.references[0].valid = (isp_eval_trace_tri_state)99;
    expect_invalid_format("reference_tri_invalid");
    build_positive_awbc();
    g_doc.references[0].unit[0] = '\0';
    expect_invalid_format("reference_unit_required");
    build_positive_awbc();
    g_doc.references[0].value = NAN;
    expect_invalid_format("reference_value_nan");
    build_positive_awbc();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].missing_reason[0] = '\0';
    expect_invalid_format("reference_missing_reason_required");
    build_positive_awbc();
    g_doc.references[0].source[0] = '\0';
    expect_invalid_format("reference_source_missing");
    build_positive_awbc();
    g_doc.references[0].has_time_ms = true;
    g_doc.references[0].time_ms = NAN;
    expect_invalid_format("reference_time_nan");

    build_positive_awbc();
    g_doc.values[0].name[0] = '\0';
    expect_invalid_format("value_name_empty");
    build_positive_awbc();
    g_doc.values[0].unit[0] = '\0';
    expect_invalid_format("value_unit_empty");
    build_positive_awbc();
    set_text(g_doc.values[0].name, sizeof(g_doc.values[0].name), "frame_index");
    expect_invalid_format("value_core_collision");
    build_positive_awbc();
    add_extra_column(&g_doc, "awb_chroma_error", "code8");
    expect_invalid_format("value_duplicate");
    build_positive_awbc();
    g_doc.value_count = (size_t)ISP_EVAL_TRACE_MAX_VALUES + 1u;
    expect_invalid_format("too_many_values");
    build_positive_awbc();
    g_doc.event_count = (size_t)ISP_EVAL_TRACE_MAX_EVENTS + 1u;
    expect_invalid_format("too_many_events");
    build_positive_awbc();
    g_doc.reference_count = (size_t)ISP_EVAL_TRACE_MAX_REFERENCES + 1u;
    expect_invalid_format("too_many_references");

    build_positive_awbc();
    g_doc.frame_count = 0u;
    expect_unverified_no_frames("no_frames");
    build_positive_awbc();
    g_doc.frames = NULL;
    expect_invalid_format("frames_null");
    build_positive_awbc();
    g_doc.frames = NULL;
    g_doc.frame_count = 0u;
    expect_unverified_no_frames("no_frames_nullptr");

    build_positive_awbc();
    g_frames[0].arm = '?';
    expect_invalid_format("frame_arm");
    build_positive_awbc();
    g_frames[0].time_ms = NAN;
    expect_invalid_format("frame_time_nan");
    build_positive_awbc();
    g_frames[0].time_valid = false;
    expect_invalid_format("frame_time_invalid");
    build_positive_awbc();
    g_frames[2].time_ms = 800.0; /* A: 950 -> 1050 -> 800 regression */
    expect_invalid_format("frame_time_regression");
    build_positive_awbc();
    g_frames[1].frame_index = g_frames[0].frame_index;
    expect_invalid_format("duplicate_arm_frame");
    build_positive_awbc();
    set_text(g_frames[0].source, sizeof(g_frames[0].source), "other_source");
    expect_invalid_format("frame_source_mismatch");
    build_positive_awbc();
    set_text(g_frames[1].device, sizeof(g_frames[1].device), "other_device");
    expect_invalid_format("frame_device_mismatch");
    build_positive_awbc();
    set_text(g_frames[2].scene, sizeof(g_frames[2].scene), "other_scene");
    expect_invalid_format("frame_scene_mismatch");
    build_positive_awbc();
    g_frames[0].config_readback[0] = '\0';
    expect_invalid_format("frame_config_missing");
    build_positive_awbc();
    set_text(g_frames[6].config_applied, sizeof(g_frames[6].config_applied), "awb=off");
    expect_invalid_format("frame_config_conflict");
    build_positive_awbc();
    g_frames[0].stable = (isp_eval_trace_tri_state)99;
    expect_invalid_format("frame_stable_tri");
    build_positive_awbc();
    g_frames[1].effective = (isp_eval_trace_tri_state)99;
    expect_invalid_format("frame_effective_tri");
    build_positive_awbc();
    set_text(g_frames[0].event_id, sizeof(g_frames[0].event_id), "missing_event");
    expect_invalid_format("frame_event_unknown");
    build_positive_awbc();
    set_text(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "restore");
    expect_invalid_format("frame_event_kind_mismatch");
    build_positive_awbc();
    g_frames[0].event_time_ms = 1001.0;
    expect_invalid_format("frame_event_time_mismatch");
    build_positive_awbc();
    g_frames[0].event_id[0] = '\0';
    expect_invalid_format("frame_event_kind_without_id");
    build_positive_awbc();
    g_frames[0].event_id[0] = '\0';
    g_frames[0].event_kind[0] = '\0';
    expect_invalid_format("frame_event_time_without_id");
    build_positive_awbc();
    g_frames[0].values[0] = NAN;
    expect_invalid_format("nonfinite_observation");
    build_positive_awbc();
    f = &g_frames[0];
    f->value_valid[1] = true;
    f->values[1] = 1.0;
    expect_invalid_format("extra_observation");

    build_positive_awbc();
    memset(&g_res, 0x5a, sizeof(g_res));
    CHECK(isp_eval_trace_eval_awb_control(&g_doc, NULL, &g_err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&g_res, 0x5a, sizeof(g_res));
    CHECK(isp_eval_trace_eval_awb_control(NULL, &g_res, &g_err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AWB_CONTROL);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_UNVERIFIED);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
}

int main(int argc, char **argv)
{
    const char *suite = argc > 1 ? argv[1] : "all";

    if (strcmp(suite, "positive") == 0) {
        test_positive_and_schema();
        test_no_change_cost_and_overshoot();
        test_stable_self_estimates_and_indices_ignored();
        test_time_alignment_and_boundaries();
    } else if (strcmp(suite, "negative") == 0) {
        test_hardware_evidence_and_execution_negative();
        test_negative_reference_evidence_and_series();
    } else if (strcmp(suite, "format") == 0) {
        test_format_boundaries();
    } else {
        test_positive_and_schema();
        test_no_change_cost_and_overshoot();
        test_stable_self_estimates_and_indices_ignored();
        test_time_alignment_and_boundaries();
        test_hardware_evidence_and_execution_negative();
        test_negative_reference_evidence_and_series();
        test_format_boundaries();
    }
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_awb_control %s: %d/%d checks failed\n", suite, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_awb_control %s: %d checks passed\n", suite, g_checks);
    return 0;
}
