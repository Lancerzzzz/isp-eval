/*
 * Pure C11, in-memory self-tests for A05 `awb_stats` trace evaluator.
 * No file IO, no hardware, no AWB self-estimates: fixtures are explicit
 * synthetic in-memory documents. Device-record fixtures exist only to exercise
 * the hardware-evidence logic branch and are not real device records.
 */
#include "isp_eval/trace.h"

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

static void base_doc(isp_eval_trace_module module, const char *const *names, const char *const *units,
                     size_t value_count)
{
    size_t i;

    memset(&g_doc, 0, sizeof(g_doc));
    memset(g_frames, 0, sizeof(g_frames));
    memset(&g_res, 0, sizeof(g_res));
    memset(&g_err, 0, sizeof(g_err));

    g_doc.trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    g_doc.module = module;
    set_text(g_doc.trace_id, sizeof(g_doc.trace_id), "test_trace_id");
    set_text(g_doc.source, sizeof(g_doc.source), "synthetic_selfcheck/logs");
    set_text(g_doc.device, sizeof(g_doc.device), "synthetic-device-fw-0.0");
    set_text(g_doc.scene, sizeof(g_doc.scene), "neutral_light_switch");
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

    g_doc.value_count = value_count;
    for (i = 0u; i < value_count; ++i) {
        set_text(g_doc.values[i].name, sizeof(g_doc.values[i].name), names[i]);
        set_text(g_doc.values[i].unit, sizeof(g_doc.values[i].unit), units[i]);
    }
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

static isp_eval_trace_frame *add_awbs_frame(char arm, uint64_t index, double time_ms, double chroma, double lat,
                                            double cast)
{
    isp_eval_trace_frame *f = add_frame(arm, index, time_ms);

    if (f == NULL) {
        return NULL;
    }
    f->value_valid[0] = true;
    f->values[0] = chroma;
    f->value_valid[1] = true;
    f->values[1] = lat;
    f->value_valid[2] = true;
    f->values[2] = cast;
    return f;
}

static const char *const g_value_names[3] = {"awb_chroma_error", "awb_stats_latency_ms", "neutral_cast_error"};
static const char *const g_value_units[3] = {"code8", "ms", "code8"};

static void build_base_awbs(void)
{
    base_doc(ISP_EVAL_TRACE_MODULE_AWB_STATS, g_value_names, g_value_units, 3u);
}

static void build_positive_awbs(void)
{
    build_base_awbs();
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 1u, 1100.0, 6.0, 110.0, 4.0);
    (void)add_awbs_frame('B', 1u, 1100.0, 2.0, 70.0, 4.0);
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
    return isp_eval_trace_eval_awb_stats(&g_doc, &g_res, &g_err);
}

static void expect_invalid_format(const char *tag)
{
    isp_eval_status status = run_eval();
    size_t i;

    ++g_checks;
    if (status != ISP_EVAL_OK) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: status=%d expected OK\n", tag, (int)status);
        return;
    }
    if (g_res.log_format != ISP_EVAL_TRACE_FORMAT_INVALID) {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: log_format=%d expected INVALID reason=%s\n", tag,
                      (int)g_res.log_format, g_res.log_format_reason);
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

static void expect_controlled_unverified_metric_shape(const char *tag)
{
    size_t i;

    ++g_checks;
    if (g_res.controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
        g_res.controlled_ab_reason[0] == '\0' || g_res.side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED ||
        g_res.side_effect_note[0] == '\0') {
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s: expected controlled unverified + unmeasured side effect, got %d/%d\n",
                      tag, (int)g_res.controlled_ab, (int)g_res.side_effect_status);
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

    build_positive_awbs();
    status = run_eval();
    CHECK(status == ISP_EVAL_OK);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AWB_STATS);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.log_format_reason[0] != '\0');
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "target_improved");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "synthetic_selfcheck") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(strstr(g_res.side_effect_note, "neutral_cast_clean") != NULL);
    CHECK(g_res.metric_count == 3u);
    CHECK_STR_EQ(g_res.metrics[0].id, "awb_chroma_error");
    CHECK_STR_EQ(g_res.metrics[1].id, "awb_stats_latency_ms");
    CHECK_STR_EQ(g_res.metrics[2].id, "neutral_cast_error");
    CHECK(g_res.metrics[0].role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(g_res.metrics[1].role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(g_res.metrics[2].role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(g_res.metrics[0].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(g_res.metrics[1].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(g_res.metrics[2].direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK_STR_EQ(g_res.metrics[0].unit, "code8");
    CHECK_STR_EQ(g_res.metrics[1].unit, "ms");
    CHECK_STR_EQ(g_res.metrics[2].unit, "code8");
    CHECK(g_res.metrics[0].valid && g_res.metrics[1].valid && g_res.metrics[2].valid);
    CHECK(g_res.metrics[0].a_value == 6.0 && g_res.metrics[0].b_value == 2.0);
    CHECK(g_res.metrics[1].a_value == 110.0 && g_res.metrics[1].b_value == 70.0);
    CHECK(g_res.metrics[2].a_value == 4.0 && g_res.metrics[2].b_value == 4.0);
}

static void test_no_change_worse_and_cost(void)
{
    build_base_awbs();
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 1u, 1100.0, 5.0, 100.0, 4.0);
    (void)add_awbs_frame('B', 1u, 1100.0, 5.0, 100.0, 4.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == g_res.metrics[0].b_value);

    build_positive_awbs();
    g_frames[2].values[0] = 8.0; /* A post chroma worse -> B 8 */
    g_frames[3].values[0] = 8.0;
    g_frames[3].values[1] = 130.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "target_outcome_worse");

    /* Latency-only improvement is a target improvement. */
    build_positive_awbs();
    g_frames[3].values[0] = 6.0;
    g_frames[3].values[1] = 70.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Chroma improves but latency regresses -> overall worse. */
    build_positive_awbs();
    g_frames[3].values[1] = 150.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);

    /* Side-effect cost without target change -> worse. */
    build_base_awbs();
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 1u, 1100.0, 5.0, 100.0, 2.0);
    (void)add_awbs_frame('B', 1u, 1100.0, 5.0, 100.0, 3.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "side_effect_cost_without_target_improvement");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(g_res.side_effect_note, "neutral_cast_cost") != NULL);

    /* Target improvement with side-effect cost: conclusions stay separate. */
    build_positive_awbs();
    g_frames[2].values[2] = 2.0;
    g_frames[3].values[2] = 3.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
}

static void test_self_estimate_stable_and_extra_columns_ignored(void)
{
    isp_eval_trace_frame *f;

    build_base_awbs();
    add_extra_column(&g_doc, "awb_cct_estimate", "K");
    add_extra_column(&g_doc, "awb_gain_r_estimate", "x");
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    f = add_awbs_frame('A', 1u, 1100.0, 4.0, 100.0, 4.0);
    if (f != NULL) {
        f->stable = ISP_EVAL_TRACE_TRI_NO;
    }
    f = add_awbs_frame('B', 1u, 1100.0, 8.0, 140.0, 4.0);
    if (f != NULL) {
        f->stable = ISP_EVAL_TRACE_TRI_YES;
        /* AWB's own favourable estimates must not override independent columns. */
        f->value_valid[3] = true;
        f->values[3] = 1.0;
        f->value_valid[4] = true;
        f->values[4] = 1.0;
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_time_alignment_and_boundaries(void)
{
    /* Different frame indices but same aligned event-relative times work. */
    build_base_awbs();
    (void)add_awbs_frame('A', 10u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 11u, 1100.0, 6.0, 110.0, 4.0);
    (void)add_awbs_frame('B', 3u, 1100.0, 2.0, 70.0, 4.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Equal frame indices with B post time outside tolerance -> unaligned. */
    build_base_awbs();
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 1u, 1100.0, 6.0, 110.0, 4.0);
    (void)add_awbs_frame('B', 1u, 1200.0, 2.0, 70.0, 4.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Tolerance boundary inclusive: 900 and 1100 with tolerance 100. */
    build_positive_awbs();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Just outside the before/after anchor window -> unverified. */
    build_positive_awbs();
    g_frames[0].time_ms = 899.5;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=A:missing_pre_anchor") != NULL);

    build_positive_awbs();
    g_frames[3].time_ms = 1100.5;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=B:missing_post_anchor") != NULL);

    /* sync_tolerance_ms = 0 still aligns frames exactly at the event time. */
    build_base_awbs();
    g_doc.sync_tolerance_ms = 0u;
    (void)add_awbs_frame('A', 0u, 1000.0, 8.0, 100.0, 3.0);
    (void)add_awbs_frame('B', 0u, 1000.0, 2.0, 60.0, 3.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Next scenario event closes the response window. */
    build_positive_awbs();
    g_doc.event_count = 2u;
    set_text(g_doc.events[1].id, sizeof(g_doc.events[1].id), "restore");
    set_text(g_doc.events[1].kind, sizeof(g_doc.events[1].kind), "restore");
    g_doc.events[1].time_ms = 1200.0;
    g_doc.events[1].time_valid = true;
    set_text(g_doc.events[1].arm, sizeof(g_doc.events[1].arm), "both");
    /* A maliciously good post-restore row must not be scored. */
    (void)add_awbs_frame('A', 2u, 1300.0, 0.0, 1.0, 0.0);
    (void)add_awbs_frame('B', 2u, 1300.0, 99.0, 999.0, 99.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.metrics[0].valid && g_res.metrics[0].a_value == 6.0 && g_res.metrics[0].b_value == 2.0);
}

static void test_frame_config_refinement(void)
{
    size_t i;

    build_positive_awbs();
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            set_text(g_frames[i].config_applied, sizeof(g_frames[i].config_applied), "awb=on;gain=1.0");
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_hardware_evidence_branches(void)
{
    size_t i;

    /* Simulated device_record logic-branch fixture (not a real device record). */
    build_positive_awbs();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    for (i = 0u; i < g_doc.frame_count; ++i) {
        g_frames[i].stable = ISP_EVAL_TRACE_TRI_NO;
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_confirmed") != NULL);

    /* Synthetic provenance never confirms hardware even with complete fields. */
    build_positive_awbs();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_EQ(g_res.hardware_evidence_reason, "synthetic_selfcheck:cannot_confirm_hardware");

    /* Other explicit provenance is also not device_record. */
    build_positive_awbs();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "placeholder_demo");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "provenance_not_device_record") != NULL);

    /* stable=yes alone cannot rescue missing readback evidence. */
    build_positive_awbs();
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
}

static void test_negative_evidence_and_reference(void)
{
    size_t i;

    /* No neutral target reference -> no colour-accuracy claim. */
    build_positive_awbs();
    g_doc.reference_count = 0u;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_reference:neutral_target") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    expect_controlled_unverified_metric_shape("missing_reference");

    /* Missing/disabled reference reasons are preserved. */
    build_positive_awbs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason),
             "gray_card_not_in_scene");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_present") != NULL);
    CHECK(strstr(g_res.controlled_ab_reason, "gray_card_not_in_scene") != NULL);

    build_positive_awbs();
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "invalid_measurement");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_invalid") != NULL);

    /* Mixed-light / non-independent neutral reference must not score accuracy. */
    build_positive_awbs();
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "mixed_light");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_independent") != NULL);
    expect_controlled_unverified_metric_shape("reference_not_independent");

    build_positive_awbs();
    set_text(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason),
             "manual_review_required");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_missing_reason") != NULL);

    /* Missing required column or wrong unit. */
    build_base_awbs();
    set_text(g_doc.values[0].name, sizeof(g_doc.values[0].name), "unrelated_metric_a");
    set_text(g_doc.values[1].name, sizeof(g_doc.values[1].name), "unrelated_metric_b");
    set_text(g_doc.values[2].name, sizeof(g_doc.values[2].name), "unrelated_metric_c");
    (void)add_awbs_frame('A', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('B', 0u, 900.0, 10.0, 120.0, 5.0);
    (void)add_awbs_frame('A', 1u, 1100.0, 6.0, 110.0, 4.0);
    (void)add_awbs_frame('B', 1u, 1100.0, 2.0, 70.0, 4.0);
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_observation_column:awb_chroma_error") != NULL);

    build_positive_awbs();
    set_text(g_doc.values[0].unit, sizeof(g_doc.values[0].unit), "flag");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "observation_unit_mismatch") != NULL);

    /* Missing observation cell: target metric invalid, controlled unverified. */
    build_positive_awbs();
    g_frames[3].value_valid[0] = false;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(!g_res.metrics[0].valid);
    CHECK(strstr(g_res.metrics[0].invalid_reason, "missing_observation_value") != NULL);
    CHECK(g_res.side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    /* Negative independent observation value is not silently averaged. */
    build_positive_awbs();
    g_frames[3].values[1] = -1.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(!g_res.metrics[1].valid);
    CHECK(strstr(g_res.metrics[1].invalid_reason, "negative") != NULL);

    /* Missing side-effect column data -> side effect unmeasured -> unverified. */
    build_positive_awbs();
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].time_ms >= 1000.0) {
            g_frames[i].value_valid[2] = false;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "side_effect_not_measured") != NULL);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(g_res.side_effect_note, "not_measured") != NULL);

    /* Frame-level reference evidence missing despite usable manifest reference. */
    build_positive_awbs();
    g_frames[3].reference_present = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_not_confirmed_in_frames") != NULL);

    build_positive_awbs();
    set_text(g_frames[3].reference_missing, sizeof(g_frames[3].reference_missing), "occluded");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "reference_missing_in_frames") != NULL);

    /* Declared missing critical fields always block verification. */
    build_positive_awbs();
    set_text(g_frames[2].missing_fields, sizeof(g_frames[2].missing_fields), "awb_chroma_error");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "missing_fields") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Event kind/arm and alignment failures. */
    build_positive_awbs();
    set_text(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "settle");
    for (i = 0u; i < g_doc.frame_count; ++i) {
        set_text(g_frames[i].event_kind, sizeof(g_frames[i].event_kind), "settle");
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "missing_perturbation_event");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    build_positive_awbs();
    set_text(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "A");
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(g_res.controlled_ab_reason, "event_not_shared_by_ab");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    build_positive_awbs();
    g_frames[0].time_ms = 700.0; /* A pre anchor missing */
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned:arm=A:missing_pre_anchor") != NULL);

    build_positive_awbs();
    g_frames[2].time_ms = 800.0; /* A post anchor missing but time order still nondecreasing? 900 pre then 800 */
    /* Restore valid monotonic order: swap -> A frames 800 (index 0) and 900 (index1) */
    g_frames[0].time_ms = 800.0;
    g_frames[1].time_ms = 800.0;
    g_frames[2].time_ms = 900.0;
    g_frames[3].time_ms = 900.0;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(g_res.controlled_ab_reason, "event_not_aligned") != NULL);
}

static void test_execution_evidence_negative(void)
{
    size_t i;
    isp_eval_trace_frame *f;

    /* Not effective: explicit NO is not_confirmed in hardware, unverified A/B. */
    build_positive_awbs();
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
    CHECK(strstr(g_res.controlled_ab_reason, "execution_evidence_not_complete") != NULL);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(strstr(g_res.hardware_evidence_reason, "effective=no") != NULL);
    expect_controlled_unverified_metric_shape("effective_no");

    /* readback_ok = no is explicit non-execution. */
    build_positive_awbs();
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

    /* readback_ok = yes but readback != requested -> contradicted. */
    build_positive_awbs();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    set_text(g_doc.arm_b.config_readback, sizeof(g_doc.arm_b.config_readback), "awb=off");
    sync_frame_configs_from_manifest();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_contradicted") != NULL);

    /* effective = yes while readback_ok = no -> contradicted. */
    build_positive_awbs();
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
    build_positive_awbs();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    f = &g_frames[3];
    f->effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(g_res.hardware_evidence_reason, "effective_conflicts_manifest") != NULL);

    /* Unknown fields -> unverified, never confirmed. */
    build_positive_awbs();
    set_text(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    g_doc.arm_b.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            g_frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(g_res.hardware_evidence_reason, "execution_evidence_missing") != NULL);

    /* Missing status fields with synthetic provenance cannot become confirmed. */
    build_positive_awbs();
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        if (g_frames[i].arm == 'B') {
            g_frames[i].readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
            g_frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
        }
    }
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
}

static void test_format_boundaries(void)
{
    size_t i;
    isp_eval_trace_frame *f;

    /* Valid baseline first. */
    build_positive_awbs();
    CHECK(run_eval() == ISP_EVAL_OK);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);

    build_positive_awbs();
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_CONTROL;
    expect_invalid_format("module_mismatch");

    build_positive_awbs();
    g_doc.trace_schema = 2u;
    expect_invalid_format("trace_schema");

    build_positive_awbs();
    set_text(g_doc.time_basis, sizeof(g_doc.time_basis), "frame_index");
    expect_invalid_format("time_basis");

    build_positive_awbs();
    g_doc.trace_id[0] = '\0';
    expect_invalid_format("trace_id_empty");
    build_positive_awbs();
    g_doc.source[0] = '\0';
    expect_invalid_format("source_empty");
    build_positive_awbs();
    g_doc.device[0] = '\0';
    expect_invalid_format("device_empty");
    build_positive_awbs();
    g_doc.scene[0] = '\0';
    expect_invalid_format("scene_empty");
    build_positive_awbs();
    g_doc.provenance[0] = '\0';
    expect_invalid_format("provenance_empty");
    build_positive_awbs();
    g_doc.frames_csv[0] = '\0';
    expect_invalid_format("frames_csv_empty");

    build_positive_awbs();
    g_doc.event_count = 0u;
    expect_invalid_format("no_events");
    build_positive_awbs();
    g_doc.event_count = 2u;
    set_text(g_doc.events[1].id, sizeof(g_doc.events[1].id), "light_switch");
    set_text(g_doc.events[1].kind, sizeof(g_doc.events[1].kind), "perturbation");
    g_doc.events[1].time_ms = 2000.0;
    g_doc.events[1].time_valid = true;
    set_text(g_doc.events[1].arm, sizeof(g_doc.events[1].arm), "both");
    expect_invalid_format("duplicate_event");
    build_positive_awbs();
    set_text(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "bogus");
    expect_invalid_format("event_kind");
    build_positive_awbs();
    set_text(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "AB");
    expect_invalid_format("event_arm");
    build_positive_awbs();
    g_doc.events[0].time_valid = false;
    expect_invalid_format("event_time_invalid");
    build_positive_awbs();
    g_doc.events[0].time_ms = NAN;
    expect_invalid_format("event_time_nan");

    build_positive_awbs();
    g_doc.arm_a.config_requested[0] = '\0';
    expect_invalid_format("arm_config_empty");
    build_positive_awbs();
    g_doc.arm_b.config_applied[0] = '\0';
    expect_invalid_format("arm_b_config_empty");
    build_positive_awbs();
    g_doc.arm_a.effective = (isp_eval_trace_tri_state)99;
    expect_invalid_format("arm_tri_invalid");

    build_positive_awbs();
    g_doc.reference_count = 2u;
    g_doc.references[1] = g_doc.references[0];
    expect_invalid_format("reference_duplicate");
    build_positive_awbs();
    g_doc.references[0].kind[0] = '\0';
    expect_invalid_format("reference_kind_empty");
    build_positive_awbs();
    g_doc.references[0].independent = (isp_eval_trace_tri_state)99;
    expect_invalid_format("reference_tri_invalid");
    build_positive_awbs();
    g_doc.references[0].unit[0] = '\0';
    expect_invalid_format("reference_unit_required");
    build_positive_awbs();
    g_doc.references[0].value = NAN;
    expect_invalid_format("reference_value_nan");
    build_positive_awbs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].missing_reason[0] = '\0';
    expect_invalid_format("reference_missing_reason_required");
    build_positive_awbs();
    g_doc.references[0].source[0] = '\0';
    expect_invalid_format("reference_source_missing");
    build_positive_awbs();
    g_doc.references[0].has_time_ms = true;
    g_doc.references[0].time_ms = NAN;
    expect_invalid_format("reference_time_nan");

    build_positive_awbs();
    g_doc.values[0].name[0] = '\0';
    expect_invalid_format("value_name_empty");
    build_positive_awbs();
    g_doc.values[0].unit[0] = '\0';
    expect_invalid_format("value_unit_empty");
    build_positive_awbs();
    set_text(g_doc.values[1].name, sizeof(g_doc.values[1].name), "awb_chroma_error");
    expect_invalid_format("value_duplicate");
    build_positive_awbs();
    set_text(g_doc.values[0].name, sizeof(g_doc.values[0].name), "time_ms");
    expect_invalid_format("value_core_collision");
    build_positive_awbs();
    g_doc.value_count = (size_t)ISP_EVAL_TRACE_MAX_VALUES + 1u;
    expect_invalid_format("too_many_values");
    build_positive_awbs();
    g_doc.event_count = (size_t)ISP_EVAL_TRACE_MAX_EVENTS + 1u;
    expect_invalid_format("too_many_events");
    build_positive_awbs();
    g_doc.reference_count = (size_t)ISP_EVAL_TRACE_MAX_REFERENCES + 1u;
    expect_invalid_format("too_many_references");

    build_positive_awbs();
    g_doc.frame_count = 0u;
    expect_unverified_no_frames("no_frames");
    build_positive_awbs();
    g_doc.frames = NULL;
    expect_invalid_format("frames_null");
    build_positive_awbs();
    g_doc.frames = NULL;
    g_doc.frame_count = 0u;
    expect_unverified_no_frames("no_frames_nullptr");

    build_positive_awbs();
    g_frames[0].arm = 'C';
    expect_invalid_format("frame_arm");
    build_positive_awbs();
    g_frames[0].time_ms = NAN;
    expect_invalid_format("frame_time_nan");
    build_positive_awbs();
    g_frames[0].time_valid = false;
    expect_invalid_format("frame_time_invalid");
    build_positive_awbs();
    g_frames[2].time_ms = 800.0; /* A time regression 900 -> 800 */
    expect_invalid_format("frame_time_regression");
    build_positive_awbs();
    g_frames[2].frame_index = g_frames[0].frame_index;
    expect_invalid_format("duplicate_arm_frame");
    build_positive_awbs();
    set_text(g_frames[0].source, sizeof(g_frames[0].source), "other_source");
    expect_invalid_format("frame_source_mismatch");
    build_positive_awbs();
    set_text(g_frames[1].device, sizeof(g_frames[1].device), "other_device");
    expect_invalid_format("frame_device_mismatch");
    build_positive_awbs();
    set_text(g_frames[2].scene, sizeof(g_frames[2].scene), "other_scene");
    expect_invalid_format("frame_scene_mismatch");
    build_positive_awbs();
    g_frames[0].config_requested[0] = '\0';
    expect_invalid_format("frame_config_missing");
    build_positive_awbs();
    set_text(g_frames[2].config_applied, sizeof(g_frames[2].config_applied), "awb=on");
    expect_invalid_format("frame_config_conflict");
    build_positive_awbs();
    g_frames[0].effective = (isp_eval_trace_tri_state)99;
    expect_invalid_format("frame_effective_tri");
    build_positive_awbs();
    g_frames[1].reference_valid = (isp_eval_trace_tri_state)99;
    expect_invalid_format("frame_reference_tri");
    build_positive_awbs();
    set_text(g_frames[0].event_id, sizeof(g_frames[0].event_id), "unknown_event");
    expect_invalid_format("frame_event_unknown");
    build_positive_awbs();
    set_text(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "restore");
    expect_invalid_format("frame_event_kind_mismatch");
    build_positive_awbs();
    g_frames[0].event_time_ms = 1234.0;
    expect_invalid_format("frame_event_time_mismatch");
    build_positive_awbs();
    g_frames[0].event_id[0] = '\0';
    expect_invalid_format("frame_event_kind_without_id");
    build_positive_awbs();
    g_frames[0].event_id[0] = '\0';
    g_frames[0].event_kind[0] = '\0';
    expect_invalid_format("frame_event_time_without_id");
    build_positive_awbs();
    g_frames[0].values[0] = NAN;
    expect_invalid_format("nonfinite_observation");
    build_positive_awbs();
    f = &g_frames[0];
    f->value_valid[3] = true;
    f->values[3] = 1.0;
    expect_invalid_format("extra_observation");

    /* API misuse and default fail-safe result shape. */
    build_positive_awbs();
    memset(&g_res, 0x5a, sizeof(g_res));
    CHECK(isp_eval_trace_eval_awb_stats(&g_doc, NULL, &g_err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&g_res, 0x5a, sizeof(g_res));
    CHECK(isp_eval_trace_eval_awb_stats(NULL, &g_res, &g_err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AWB_STATS);
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_UNVERIFIED);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    (void)i;
}

static void run_suite_positive(void)
{
    test_positive_and_schema();
    test_no_change_worse_and_cost();
    test_self_estimate_stable_and_extra_columns_ignored();
    test_time_alignment_and_boundaries();
    test_frame_config_refinement();
    test_hardware_evidence_branches();
}

static void run_suite_negative(void)
{
    test_negative_evidence_and_reference();
    test_execution_evidence_negative();
}

static void run_suite_format(void)
{
    test_format_boundaries();
}

int main(int argc, char **argv)
{
    const char *suite = argc > 1 ? argv[1] : "all";

    if (strcmp(suite, "positive") == 0) {
        run_suite_positive();
    } else if (strcmp(suite, "negative") == 0) {
        run_suite_negative();
    } else if (strcmp(suite, "format") == 0) {
        run_suite_format();
    } else {
        run_suite_positive();
        run_suite_negative();
        run_suite_format();
    }
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_awb_stats %s: %d/%d checks failed\n", suite, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_awb_stats %s: %d checks passed\n", suite, g_checks);
    return 0;
}
