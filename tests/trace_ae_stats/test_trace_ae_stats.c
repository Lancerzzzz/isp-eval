/*
 * A01 AE statistics trace evaluator tests (pure C11, in-memory documents).
 *
 * No file IO, no parser, no device. Fixtures exercise the frozen A01 metrics,
 * target reference, event-relative alignment, statistics consistency,
 * protected-zone side effect, failure-safe defaults and synthetic provenance.
 */
#include "isp_eval/isp_eval.h"

#include <float.h>
#include <stdbool.h>
#include <stdint.h>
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

static double t_abs(double v)
{
    return v < 0.0 ? -v : v;
}

#define CHECK_NEAR(actual, expected, tol)                                                             \
    do {                                                                                              \
        double a_ = (double)(actual);                                                                 \
        double e_ = (double)(expected);                                                               \
        double t_ = (double)(tol);                                                                    \
        ++g_checks;                                                                                   \
        if (!(t_abs(a_ - e_) <= t_)) {                                                                \
            ++g_failures;                                                                             \
            (void)fprintf(stderr, "FAIL %s:%d: %s = %.6f expected %.6f +/- %.6f\n", __FILE__,         \
                          __LINE__, #actual, a_, e_, t_);                                             \
        }                                                                                             \
    } while (0)

#define CHECK_CONTAINS(actual, needle)                                                                \
    do {                                                                                              \
        const char *a_ = (actual);                                                                    \
        const char *n_ = (needle);                                                                    \
        ++g_checks;                                                                                   \
        if (a_ == NULL || n_ == NULL || strstr(a_, n_) == NULL) {                                     \
            ++g_failures;                                                                             \
            (void)fprintf(stderr, "FAIL %s:%d: '%s' does not contain '%s'\n", __FILE__, __LINE__,     \
                          a_ != NULL ? a_ : "(null)", n_);                                            \
        }                                                                                             \
    } while (0)

#define MAX_TEST_FRAMES 64u

static isp_eval_trace_document g_doc;
static isp_eval_trace_frame g_frames[MAX_TEST_FRAMES];
static isp_eval_error g_err;
static isp_eval_trace_result g_res;
static isp_eval_status g_status;

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1u] = '\0';
}

static double make_nan(void)
{
    volatile double z = 0.0;
    return z / z;
}

static double make_inf(void)
{
    volatile double z = 0.0;
    return 1.0 / z;
}

static void env_reset(void)
{
    memset(&g_doc, 0, sizeof(g_doc));
    memset(g_frames, 0, sizeof(g_frames));
    memset(&g_err, 0, sizeof(g_err));
    memset(&g_res, 0, sizeof(g_res));
    g_doc.trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_STATS;
    copy_str(g_doc.trace_id, sizeof(g_doc.trace_id), "trace_ae_stats_test");
    copy_str(g_doc.source, sizeof(g_doc.source), "in_memory_test/logs");
    copy_str(g_doc.device, sizeof(g_doc.device), "test-device-fw");
    copy_str(g_doc.scene, sizeof(g_doc.scene), "ae_stats_scene");
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "device_record");
    copy_str(g_doc.time_basis, sizeof(g_doc.time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    g_doc.sync_tolerance_ms = 100u;
    copy_str(g_doc.frames_csv, sizeof(g_doc.frames_csv), "frames.csv");
    copy_str(g_doc.description, sizeof(g_doc.description), "in-memory unit fixture");
    copy_str(g_doc.arm_a.config_requested, sizeof(g_doc.arm_a.config_requested), "ae=off");
    copy_str(g_doc.arm_a.config_readback, sizeof(g_doc.arm_a.config_readback), "ae=off");
    copy_str(g_doc.arm_a.config_applied, sizeof(g_doc.arm_a.config_applied), "ae=off");
    g_doc.arm_a.effective = ISP_EVAL_TRACE_TRI_YES;
    g_doc.arm_a.readback_ok = ISP_EVAL_TRACE_TRI_YES;
    copy_str(g_doc.arm_b.config_requested, sizeof(g_doc.arm_b.config_requested), "ae=on");
    copy_str(g_doc.arm_b.config_readback, sizeof(g_doc.arm_b.config_readback), "ae=on");
    copy_str(g_doc.arm_b.config_applied, sizeof(g_doc.arm_b.config_applied), "ae=on");
    g_doc.arm_b.effective = ISP_EVAL_TRACE_TRI_YES;
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_YES;
    g_doc.frames = g_frames;
    g_doc.frames_csv[0] = '\0';
    copy_str(g_doc.frames_csv, sizeof(g_doc.frames_csv), "frames.csv");
    g_doc.frame_count = 0u;
    g_doc.event_count = 0u;
    g_doc.reference_count = 0u;
    g_doc.value_count = 0u;
}

static isp_eval_trace_event *add_event(const char *id, const char *kind, double time, const char *arm)
{
    isp_eval_trace_event *ev = &g_doc.events[g_doc.event_count++];

    memset(ev, 0, sizeof(*ev));
    copy_str(ev->id, sizeof(ev->id), id);
    copy_str(ev->kind, sizeof(ev->kind), kind);
    ev->time_ms = time;
    ev->time_valid = true;
    copy_str(ev->arm, sizeof(ev->arm), arm);
    return ev;
}

static isp_eval_trace_reference *add_reference(const char *name)
{
    isp_eval_trace_reference *ref = &g_doc.references[g_doc.reference_count++];

    memset(ref, 0, sizeof(*ref));
    copy_str(ref->name, sizeof(ref->name), name);
    copy_str(ref->kind, sizeof(ref->kind), name);
    copy_str(ref->source, sizeof(ref->source), "independent/ref");
    ref->present = ISP_EVAL_TRACE_TRI_YES;
    ref->valid = ISP_EVAL_TRACE_TRI_YES;
    ref->independent = ISP_EVAL_TRACE_TRI_YES;
    ref->has_time_ms = true;
    ref->time_ms = 1000.0;
    return ref;
}

static void add_value_def(const char *name, const char *unit)
{
    isp_eval_trace_value_def *def = &g_doc.values[g_doc.value_count++];

    memset(def, 0, sizeof(*def));
    copy_str(def->name, sizeof(def->name), name);
    copy_str(def->unit, sizeof(def->unit), unit);
}

static void env_add_target_reference(double value)
{
    isp_eval_trace_reference *ref = add_reference("target_luma");

    ref->has_value = true;
    ref->value = value;
    copy_str(ref->unit, sizeof(ref->unit), "code8");
}

static void env_add_default_values(void)
{
    add_value_def("ae_stats_reported_luma", "code8");
    add_value_def("ae_stats_observed_luma", "code8");
    add_value_def("ae_stats_latency_ms", "ms");
    add_value_def("ae_stats_clip_pct", "%");
}

static void env_init_default(void)
{
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_target_reference(128.0);
    env_add_default_values();
}

static isp_eval_trace_frame *append_frame(char arm, uint64_t frame_index, double time_ms)
{
    isp_eval_trace_frame *f = &g_frames[g_doc.frame_count++];
    size_t i;

    memset(f, 0, sizeof(*f));
    f->arm = arm;
    f->frame_index = frame_index;
    f->time_ms = time_ms;
    f->time_valid = true;
    copy_str(f->source, sizeof(f->source), g_doc.source);
    copy_str(f->device, sizeof(f->device), g_doc.device);
    copy_str(f->scene, sizeof(f->scene), g_doc.scene);
    if (arm == 'A') {
        copy_str(f->config_requested, sizeof(f->config_requested), g_doc.arm_a.config_requested);
        copy_str(f->config_readback, sizeof(f->config_readback), g_doc.arm_a.config_readback);
        copy_str(f->config_applied, sizeof(f->config_applied), g_doc.arm_a.config_applied);
        f->effective = g_doc.arm_a.effective;
        f->readback_ok = g_doc.arm_a.readback_ok;
    } else {
        copy_str(f->config_requested, sizeof(f->config_requested), g_doc.arm_b.config_requested);
        copy_str(f->config_readback, sizeof(f->config_readback), g_doc.arm_b.config_readback);
        copy_str(f->config_applied, sizeof(f->config_applied), g_doc.arm_b.config_applied);
        f->effective = g_doc.arm_b.effective;
        f->readback_ok = g_doc.arm_b.readback_ok;
    }
    f->stable = ISP_EVAL_TRACE_TRI_YES;
    f->perturbation = ISP_EVAL_TRACE_TRI_NO;
    f->reference_present = ISP_EVAL_TRACE_TRI_YES;
    f->reference_valid = ISP_EVAL_TRACE_TRI_YES;
    f->reference_independent = ISP_EVAL_TRACE_TRI_YES;
    for (i = 0u; i < (size_t)ISP_EVAL_TRACE_MAX_VALUES; ++i) {
        f->value_valid[i] = i < g_doc.value_count;
        f->values[i] = 0.0;
    }
    return f;
}

static void add_pair(uint64_t frame_index, double time_ms, double rep_a, double obs_a, double lat_a, double clip_a,
                     double rep_b, double obs_b, double lat_b, double clip_b)
{
    isp_eval_trace_frame *fa = append_frame('A', frame_index, time_ms);
    isp_eval_trace_frame *fb = append_frame('B', frame_index, time_ms);

    fa->values[0] = rep_a;
    fa->values[1] = obs_a;
    fa->values[2] = lat_a;
    fa->values[3] = clip_a;
    fb->values[0] = rep_b;
    fb->values[1] = obs_b;
    fb->values[2] = lat_b;
    fb->values[3] = clip_b;
}

static void add_standard_pairs(void)
{
    add_pair(0u, 1000.0, 108.0, 108.0, 120.0, 2.0, 123.0, 123.0, 80.0, 2.5);
    add_pair(1u, 1200.0, 112.0, 112.0, 120.0, 2.0, 125.0, 125.0, 80.0, 2.5);
    add_pair(2u, 1400.0, 116.0, 116.0, 120.0, 2.0, 126.0, 126.0, 80.0, 2.5);
    add_pair(3u, 1600.0, 118.0, 118.0, 120.0, 2.0, 127.0, 127.0, 80.0, 2.5);
}

static void run_eval(void)
{
    isp_eval_error_clear(&g_err);
    memset(&g_res, 0, sizeof(g_res));
    g_status = isp_eval_trace_eval_ae_stats(&g_doc, &g_res, &g_err);
    CHECK(g_status == ISP_EVAL_OK);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AE_STATS);
}

static const isp_eval_metric_result *find_metric(const char *id)
{
    size_t i;

    for (i = 0u; i < g_res.metric_count; ++i) {
        if (strcmp(g_res.metrics[i].id, id) == 0) {
            return &g_res.metrics[i];
        }
    }
    return NULL;
}

static void check_metric_valid(const char *id, isp_eval_metric_role role, isp_eval_metric_direction dir,
                               const char *unit, double a, double b)
{
    const isp_eval_metric_result *m = find_metric(id);

    CHECK(m != NULL);
    if (m == NULL) {
        return;
    }
    CHECK(m->valid);
    CHECK(m->role == role);
    CHECK(m->direction == dir);
    CHECK_STR_EQ(m->unit, unit);
    CHECK_NEAR(m->a_value, a, 1e-9);
    CHECK_NEAR(m->b_value, b, 1e-9);
    CHECK_STR_EQ(m->invalid_reason, "");
}

static void check_all_metrics_invalid(void)
{
    size_t i;

    CHECK(g_res.metric_count == 3u);
    for (i = 0u; i < g_res.metric_count; ++i) {
        CHECK(!g_res.metrics[i].valid);
        CHECK(g_res.metrics[i].invalid_reason[0] != '\0');
    }
}

static void check_format_invalid(const char *needle)
{
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_CONTAINS(g_res.log_format_reason, needle);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "log_format_invalid");
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "log_format_invalid");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK_CONTAINS(g_res.side_effect_note, "not_measured");
    check_all_metrics_invalid();
}

static void set_all_frames_effective(isp_eval_trace_tri_state state, isp_eval_trace_tri_state rb)
{
    size_t i;

    g_doc.arm_a.effective = state;
    g_doc.arm_a.readback_ok = rb;
    g_doc.arm_b.effective = state;
    g_doc.arm_b.readback_ok = rb;
    for (i = 0u; i < g_doc.frame_count; ++i) {
        g_frames[i].effective = state;
        g_frames[i].readback_ok = rb;
    }
}

/* ---------------------------------------------------------------------- */
/* positive suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_positive_improved_clean(void)
{
    env_init_default();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_STR_EQ(g_res.log_format_reason, "format_ok:trace_schema=1");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_improved");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "hardware_execution_confirmed");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_clean");
    CHECK(g_res.metric_count == 3u);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 14.5,
                       2.75);
    check_metric_valid("ae_stats_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms",
                       120.0, 80.0);
    check_metric_valid("ae_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%", 2.0,
                       2.5);
    {
        const isp_eval_metric_result *m = find_metric("ae_luma_error");
        if (m != NULL) {
            CHECK_NEAR(isp_eval_metric_delta(m), -11.75, 1e-9);
        }
    }
}

static void test_positive_no_change(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 118.0, 100.0, 1.0, 118.0, 118.0, 100.0, 1.0);
    add_pair(1u, 1200.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 100.0, 1.0);
    add_pair(2u, 1400.0, 122.0, 122.0, 100.0, 1.0, 122.0, 122.0, 100.0, 1.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_no_significant_change");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 8.0, 8.0);
    check_metric_valid("ae_stats_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 100.0,
                       100.0);
    check_metric_valid("ae_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%", 1.0, 1.0);
}

static void test_positive_worse(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 123.0, 123.0, 80.0, 2.0, 108.0, 108.0, 140.0, 2.0);
    add_pair(1u, 1200.0, 125.0, 125.0, 80.0, 2.0, 105.0, 105.0, 140.0, 2.0);
    add_pair(2u, 1400.0, 127.0, 127.0, 80.0, 2.0, 102.0, 102.0, 140.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_worse");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_positive_latency_only_improved(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 120.0, 120.0, 120.0, 1.0, 120.0, 120.0, 60.0, 1.0);
    add_pair(1u, 1200.0, 120.0, 120.0, 120.0, 1.0, 120.0, 120.0, 60.0, 1.0);
    add_pair(2u, 1400.0, 120.0, 120.0, 120.0, 1.0, 120.0, 120.0, 60.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 8.0, 8.0);
    check_metric_valid("ae_stats_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 120.0,
                       60.0);
}

static void test_positive_side_effect_cost(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 118.0, 120.0, 1.0, 126.0, 126.0, 80.0, 2.5);
    add_pair(1u, 1200.0, 118.0, 118.0, 120.0, 1.0, 126.0, 126.0, 80.0, 2.5);
    add_pair(2u, 1400.0, 118.0, 118.0, 120.0, 1.0, 126.0, 126.0, 80.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_cost");
    CHECK_CONTAINS(g_res.side_effect_note, "ae_clip_pct");
    check_metric_valid("ae_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%", 1.0, 2.5);
}

static void test_positive_darkening_cheat_rejected(void)
{
    env_init_default();
    /* Honest darkening moves away from the locked target -> worse. */
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 100.0, 100.0, 100.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 100.0, 100.0, 100.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 100.0, 100.0, 100.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Fabricated reported AE statistics disagree with independent observation. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 125.0, 100.0, 100.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 125.0, 100.0, 100.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 125.0, 100.0, 100.0, 1.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "stats_inconsistent");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_all_metrics_invalid();
}

static void test_positive_consistency_boundary_accepted(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    /* Reported luma differs from independent observation by exactly 4.0 code8 (allowed). */
    g_frames[1].values[0] = 127.0;
    g_frames[3].values[0] = 127.0;
    g_frames[5].values[0] = 127.0;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_positive_stable_flag_is_not_proof(void)
{
    size_t i;

    env_init_default();
    add_pair(0u, 1000.0, 118.0, 118.0, 100.0, 1.0, 118.0, 118.0, 100.0, 1.0);
    add_pair(1u, 1200.0, 118.0, 118.0, 100.0, 1.0, 118.0, 118.0, 100.0, 1.0);
    add_pair(2u, 1400.0, 118.0, 118.0, 100.0, 1.0, 118.0, 118.0, 100.0, 1.0);
    for (i = 0u; i < g_doc.frame_count; ++i) {
        g_frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

/* ---------------------------------------------------------------------- */
/* negative suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_negative_reference_cases(void)
{
    /* Missing declaration. */
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_default_values();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference:target_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_all_metrics_invalid();

    /* present=no with missing_reason. */
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "target not shot");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_present:target_luma");

    /* valid=no. */
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "bad reference");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_valid:target_luma");

    /* independent=no. */
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "derived from arm A");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_independent:target_luma");

    /* Non-empty missing_reason even with yes flags. */
    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "stale");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_missing_reason:target_luma");

    /* Missing value. */
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].has_value = false;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference_value:target_luma");

    /* Unit mismatch. */
    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.references[0].unit, sizeof(g_doc.references[0].unit), "ms");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_unit_mismatch:target_luma");

    /* Out-of-range target code8. */
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].value = 300.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:target_luma");
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].value = -1.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:target_luma");
}

static void test_negative_frame_reference_and_missing_fields(void)
{
    env_init_default();
    add_standard_pairs();
    g_frames[3].reference_independent = ISP_EVAL_TRACE_TRI_NO;
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_not_independent");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_standard_pairs();
    g_frames[1].reference_valid = ISP_EVAL_TRACE_TRI_UNKNOWN;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_not_independent");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].reference_missing, sizeof(g_frames[0].reference_missing), "missing reference row");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_missing");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[5].missing_fields, sizeof(g_frames[5].missing_fields),
             "ae_stats_observed_luma;ae_stats_clip_pct");
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_fields");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_all_metrics_invalid();
}

static void test_negative_observations(void)
{
    /* Missing required column. */
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_target_reference(128.0);
    add_value_def("ae_stats_reported_luma", "code8");
    add_value_def("ae_stats_latency_ms", "ms");
    add_value_def("ae_stats_clip_pct", "%");
    {
        size_t idx;
        for (idx = 0u; idx < 3u; ++idx) {
            double t = 1000.0 + 200.0 * (double)idx;
            isp_eval_trace_frame *fa = append_frame('A', idx, t);
            isp_eval_trace_frame *fb = append_frame('B', idx, t);
            fa->values[0] = 118.0;
            fa->values[1] = 100.0;
            fa->values[2] = 1.0;
            fb->values[0] = 126.0;
            fb->values[1] = 80.0;
            fb->values[2] = 1.0;
        }
    }
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_column:ae_stats_observed_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    /* Unit mismatch. */
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_target_reference(128.0);
    add_value_def("ae_stats_reported_luma", "code8");
    add_value_def("ae_stats_observed_luma", "code8");
    add_value_def("ae_stats_latency_ms", "ms");
    add_value_def("ae_stats_clip_pct", "pp");
    add_standard_pairs();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_unit_mismatch:ae_stats_clip_pct");

    /* Per-frame missing value. */
    env_init_default();
    add_standard_pairs();
    g_frames[2].value_valid[1] = false;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_value:ae_stats_observed_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_all_metrics_invalid();
}

static void test_negative_sequence_and_event_alignment(void)
{
    /* Short sequence: only 2 post pairs. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "short_sequence");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    /* Frames all after event+tolerance: no event anchor. */
    env_init_default();
    add_pair(0u, 1500.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1700.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1900.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "event_not_aligned");

    /* Only pre-event frames inside tolerance: no post anchor. */
    env_init_default();
    add_pair(0u, 900.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");

    /* Same frame indices but A/B timestamps offset beyond tolerance. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            isp_eval_trace_frame *fa = append_frame('A', i, 1000.0 + 100.0 * (double)i);
            isp_eval_trace_frame *fb = append_frame('B', i, 1250.0 + 100.0 * (double)i);
            fa->values[0] = 108.0;
            fa->values[1] = 108.0;
            fa->values[2] = 100.0;
            fa->values[3] = 1.0;
            fb->values[0] = 123.0;
            fb->values[1] = 123.0;
            fb->values[2] = 80.0;
            fb->values[3] = 1.0;
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
}

static void test_negative_format_metadata(void)
{
    env_init_default();
    add_standard_pairs();
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_CONTROL;
    check_format_invalid("module_mismatch");

    env_init_default();
    add_standard_pairs();
    g_doc.trace_schema = 2u;
    check_format_invalid("invalid_trace_schema");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.time_basis, sizeof(g_doc.time_basis), "absolute_ms");
    check_format_invalid("invalid_time_basis");

    env_init_default();
    add_standard_pairs();
    g_doc.trace_id[0] = '\0';
    check_format_invalid("missing_metadata:trace_id");

    env_init_default();
    add_standard_pairs();
    g_doc.source[0] = '\0';
    check_format_invalid("missing_metadata:source");

    env_init_default();
    add_standard_pairs();
    g_doc.device[0] = '\0';
    check_format_invalid("missing_metadata:device");

    env_init_default();
    add_standard_pairs();
    g_doc.scene[0] = '\0';
    check_format_invalid("missing_metadata:scene");

    env_init_default();
    add_standard_pairs();
    g_doc.provenance[0] = '\0';
    check_format_invalid("missing_metadata:provenance");

    env_init_default();
    add_standard_pairs();
    g_doc.frames_csv[0] = '\0';
    check_format_invalid("missing_metadata:frames_csv");
}

static void test_negative_format_events(void)
{
    env_init_default();
    add_standard_pairs();
    g_doc.event_count = 0u;
    check_format_invalid("missing_event");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "bogus");
    check_format_invalid("invalid_event_kind");

    env_init_default();
    add_standard_pairs();
    g_doc.events[0].time_valid = false;
    check_format_invalid("invalid_event_time");

    env_init_default();
    add_standard_pairs();
    g_doc.events[0].time_ms = make_nan();
    g_doc.events[0].time_valid = true;
    check_format_invalid("invalid_event_time");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "C");
    check_format_invalid("invalid_event_arm");

    env_init_default();
    add_standard_pairs();
    add_event("switch", "stimulus", 1200.0, "both");
    check_format_invalid("duplicate_event_id");

    env_init_default();
    add_standard_pairs();
    g_doc.event_count = (size_t)ISP_EVAL_TRACE_MAX_EVENTS + 1u;
    check_format_invalid("too_many_events");

    env_init_default();
    add_standard_pairs();
    g_doc.events[0].id[0] = '\0';
    check_format_invalid("missing_event_id");
}

static void test_negative_format_references(void)
{
    env_init_default();
    add_standard_pairs();
    add_reference("target_luma");
    check_format_invalid("duplicate_reference_name");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].source[0] = '\0';
    check_format_invalid("missing_reference_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].missing_reason[0] = '\0';
    check_format_invalid("missing_reason_required");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].valid = (isp_eval_trace_tri_state)9;
    check_format_invalid("invalid_reference_state");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].unit[0] = '\0';
    check_format_invalid("missing_reference_unit");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].value = make_nan();
    check_format_invalid("invalid_reference_value");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].time_ms = make_inf();
    check_format_invalid("invalid_reference_time");

    env_init_default();
    add_standard_pairs();
    g_doc.reference_count = (size_t)ISP_EVAL_TRACE_MAX_REFERENCES + 1u;
    check_format_invalid("too_many_references");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].kind[0] = '\0';
    check_format_invalid("missing_reference_kind");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].name[0] = '\0';
    check_format_invalid("missing_reference_name");
}

static void test_negative_format_values(void)
{
    env_init_default();
    add_standard_pairs();
    add_value_def("ae_stats_clip_pct", "%");
    check_format_invalid("duplicate_value_name");

    env_init_default();
    add_standard_pairs();
    g_doc.values[2].unit[0] = '\0';
    check_format_invalid("missing_value_unit");

    env_init_default();
    add_standard_pairs();
    g_doc.value_count = (size_t)ISP_EVAL_TRACE_MAX_VALUES + 1u;
    check_format_invalid("too_many_values");

    env_init_default();
    add_standard_pairs();
    g_doc.values[0].name[0] = '\0';
    check_format_invalid("missing_value_name");
}

static void test_negative_format_frames(void)
{
    env_init_default();
    add_standard_pairs();
    g_doc.frame_count = 0u;
    check_format_invalid("no_frames");

    env_init_default();
    add_standard_pairs();
    g_doc.frames = NULL;
    check_format_invalid("missing_frames");

    env_init_default();
    add_standard_pairs();
    g_frames[0].arm = 'C';
    check_format_invalid("invalid_frame_arm");

    env_init_default();
    add_standard_pairs();
    g_frames[0].time_valid = false;
    check_format_invalid("invalid_frame_time");

    env_init_default();
    add_standard_pairs();
    g_frames[0].time_ms = make_nan();
    check_format_invalid("invalid_frame_time");

    env_init_default();
    add_standard_pairs();
    g_frames[0].effective = (isp_eval_trace_tri_state)7;
    check_format_invalid("invalid_frame_tristate");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].source, sizeof(g_frames[0].source), "other/logs");
    check_format_invalid("frame_metadata_mismatch");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].event_id, sizeof(g_frames[0].event_id), "missing_event_id");
    check_format_invalid("unknown_event_id");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].event_id, sizeof(g_frames[0].event_id), "switch");
    copy_str(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "stimulus");
    g_frames[0].event_time_valid = true;
    g_frames[0].event_time_ms = 1000.0;
    check_format_invalid("event_kind_mismatch");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].event_id, sizeof(g_frames[0].event_id), "switch");
    copy_str(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "perturbation");
    g_frames[0].event_time_valid = true;
    g_frames[0].event_time_ms = 999.0;
    check_format_invalid("event_time_mismatch");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "perturbation");
    check_format_invalid("event_fields_without_id");

    env_init_default();
    add_standard_pairs();
    g_frames[2].frame_index = g_frames[0].frame_index;
    check_format_invalid("duplicate_frame_index");

    env_init_default();
    add_standard_pairs();
    g_frames[0].time_ms = 1500.0;
    check_format_invalid("frame_time_regression");

    env_init_default();
    add_standard_pairs();
    g_frames[1].time_ms = 2000.0;
    check_format_invalid("frame_time_regression");
}

static void test_negative_synthetic_provenance(void)
{
    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "placeholder_record");
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");
}

/* ---------------------------------------------------------------------- */
/* boundary suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_boundary_consistency(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[1].values[0] = 127.001;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "stats_inconsistent");
    check_all_metrics_invalid();
}

static void test_boundary_change_thresholds(void)
{
    /* Luma error 20 -> 18: exactly 1.0? gain=2, rel=10% -> improved. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 110.0, 110.0, 100.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 110.0, 110.0, 100.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 110.0, 110.0, 100.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Gain 0.5 code8 < min_abs 1.0 -> no significant change. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 108.5, 108.5, 100.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 108.5, 108.5, 100.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 108.5, 108.5, 100.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    /* Latency 100 -> 90: gain 10, rel 10% -> improved. */
    env_init_default();
    add_pair(0u, 1000.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 90.0, 1.0);
    add_pair(1u, 1200.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 90.0, 1.0);
    add_pair(2u, 1400.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 90.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Latency 112 -> 100: gain 12 >=1 but rel 10.7%; 100 -> 112 loss 12% -> worse. */
    env_init_default();
    add_pair(0u, 1000.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 112.0, 1.0);
    add_pair(1u, 1200.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 112.0, 1.0);
    add_pair(2u, 1400.0, 120.0, 120.0, 100.0, 1.0, 120.0, 120.0, 112.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
}

static void test_boundary_clip_cost(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.999);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.999);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.999);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 2.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 2.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
}

static void test_boundary_numeric_domains(void)
{
    /* Valid domain edges: luma 0/255, clip 0/100, latency 0. */
    env_init_default();
    add_pair(0u, 1000.0, 0.0, 0.0, 0.0, 0.0, 255.0, 255.0, 0.0, 100.0);
    add_pair(1u, 1200.0, 0.0, 0.0, 0.0, 0.0, 255.0, 255.0, 0.0, 100.0);
    add_pair(2u, 1400.0, 0.0, 0.0, 0.0, 0.0, 255.0, 255.0, 0.0, 100.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    check_metric_valid("ae_clip_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%", 0.0, 100.0);

    /* Out-of-range observations. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[2].values[1] = -0.001;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_stats_observed_luma");
    check_all_metrics_invalid();

    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[4].values[3] = 100.001;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_stats_clip_pct");

    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[0].values[2] = -1.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_stats_latency_ms");

    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[3].values[1] = make_nan();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_stats_observed_luma");

    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[1].values[0] = make_inf();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_stats_reported_luma");

    /* Extreme finite latency overflows aggregate -> unverified, not inf pass. */
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 118.0, 1e308, 1.0, 118.0, 118.0, 1e308, 1.0);
    add_pair(1u, 1200.0, 118.0, 118.0, 1e308, 1.0, 118.0, 118.0, 1e308, 1.0);
    add_pair(2u, 1400.0, 118.0, 118.0, 1e308, 1.0, 118.0, 118.0, 1e308, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_metric");
    check_all_metrics_invalid();
}

static void test_boundary_time_alignment(void)
{
    /* Anchor exactly at event + tolerance is accepted. */
    env_init_default();
    add_pair(0u, 1100.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1300.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1500.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Just beyond event + tolerance: not event aligned. */
    env_init_default();
    add_pair(0u, 1100.001, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1300.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1500.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");

    /* A/B timestamp difference exactly at tolerance is paired. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[1].time_ms = 1100.0;
    g_frames[3].time_ms = 1300.0;
    g_frames[5].time_ms = 1500.0;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Beyond tolerance: pairs missed -> unverified. */
    env_init_default();
    add_pair(0u, 1000.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    g_frames[1].time_ms = 1100.001;
    g_frames[3].time_ms = 1300.001;
    g_frames[5].time_ms = 1500.001;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
}

static void test_boundary_target_reference_limits(void)
{
    /* Target 0 accepted. */
    env_init_default();
    g_doc.references[0].value = 0.0;
    add_pair(0u, 1000.0, 5.0, 5.0, 100.0, 1.0, 3.0, 3.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 5.0, 5.0, 100.0, 1.0, 3.0, 3.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 5.0, 5.0, 100.0, 1.0, 3.0, 3.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 5.0, 3.0);

    /* Target 255 accepted. */
    env_init_default();
    g_doc.references[0].value = 255.0;
    add_pair(0u, 1000.0, 250.0, 250.0, 100.0, 1.0, 252.0, 252.0, 80.0, 1.0);
    add_pair(1u, 1200.0, 250.0, 250.0, 100.0, 1.0, 252.0, 252.0, 80.0, 1.0);
    add_pair(2u, 1400.0, 250.0, 250.0, 100.0, 1.0, 252.0, 252.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 5.0, 3.0);

    /* Out-of-range target just outside code8. */
    env_init_default();
    g_doc.references[0].value = 255.001;
    add_standard_pairs();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:target_luma");
}

static void test_boundary_event_selection(void)
{
    env_init_default();
    /* capability event (ineligible) plus A-only perturbation (wrong scope) plus both perturbation. */
    memset(&g_doc.events[0], 0, sizeof(g_doc.events[0]));
    copy_str(g_doc.events[0].id, sizeof(g_doc.events[0].id), "cap");
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "capability");
    g_doc.events[0].time_ms = 0.0;
    g_doc.events[0].time_valid = true;
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "none");
    add_event("arm_a_only", "stimulus", 500.0, "A");
    add_event("light_on", "perturbation", 1000.0, "both");
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_improved");

    /* Only capability/A-only events: required event missing -> unverified. */
    env_init_default();
    memset(&g_doc.events[0], 0, sizeof(g_doc.events[0]));
    copy_str(g_doc.events[0].id, sizeof(g_doc.events[0].id), "cap");
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "capability");
    g_doc.events[0].time_ms = 0.0;
    g_doc.events[0].time_valid = true;
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "none");
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_required_event");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_required_event");
}

/* ---------------------------------------------------------------------- */
/* hardware suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_hardware_confirmed_and_synthetic(void)
{
    env_init_default();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "readback_applied_effective_ok");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");
}

static void test_hardware_not_confirmed(void)
{
    /* effective=no everywhere -> explicit not executed. */
    env_init_default();
    add_standard_pairs();
    set_all_frames_effective(ISP_EVAL_TRACE_TRI_NO, ISP_EVAL_TRACE_TRI_YES);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "execution_not_confirmed");
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "effective_no");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_not_effective");
    check_all_metrics_invalid();

    /* readback_ok=no with effective=no -> not_confirmed. */
    env_init_default();
    add_standard_pairs();
    set_all_frames_effective(ISP_EVAL_TRACE_TRI_NO, ISP_EVAL_TRACE_TRI_NO);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);

    /* requested != applied (readback==applied) -> requested change not applied. */
    env_init_default();
    copy_str(g_doc.arm_b.config_readback, sizeof(g_doc.arm_b.config_readback), "ae=off");
    copy_str(g_doc.arm_b.config_applied, sizeof(g_doc.arm_b.config_applied), "ae=off");
    add_standard_pairs();
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "applied_differs_requested");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_not_effective");
}

static void test_hardware_contradicted(void)
{
    /* readback != applied. */
    env_init_default();
    copy_str(g_doc.arm_b.config_applied, sizeof(g_doc.arm_b.config_applied), "ae=off");
    add_standard_pairs();
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "readback_applied_conflict");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_contradicted");

    /* effective=yes with readback_ok=no. */
    env_init_default();
    add_standard_pairs();
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    g_frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    g_frames[3].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    g_frames[5].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    g_frames[7].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "effective_without_readback");

    /* Frame config conflict with manifest. */
    env_init_default();
    add_standard_pairs();
    g_frames[1].config_applied[0] = '\0';
    copy_str(g_frames[1].config_applied, sizeof(g_frames[1].config_applied), "ae=off");
    copy_str(g_frames[1].config_readback, sizeof(g_frames[1].config_readback), "ae=off");
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "config_conflict");

    /* Frame state conflict with manifest. */
    env_init_default();
    add_standard_pairs();
    g_frames[3].effective = ISP_EVAL_TRACE_TRI_NO;
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "state_conflict");
}

static void test_hardware_missing_evidence(void)
{
    /* Manifest config_readback empty. */
    env_init_default();
    add_standard_pairs();
    g_doc.arm_a.config_readback[0] = '\0';
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_execution_evidence");
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_config_readback:arm_a");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_missing");
    check_all_metrics_invalid();

    /* Frame effective unknown. */
    env_init_default();
    add_standard_pairs();
    g_frames[2].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_effective");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);

    /* Frame readback_ok unknown. */
    env_init_default();
    add_standard_pairs();
    g_frames[5].readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_readback_ok");

    /* Empty applied config string on a frame. */
    env_init_default();
    add_standard_pairs();
    g_frames[1].config_applied[0] = '\0';
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_config_applied");
}

static void test_hardware_event_alignment_and_separation(void)
{
    /* Complete execution evidence but frames unaligned to event -> hardware unverified. */
    env_init_default();
    add_pair(0u, 1500.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(1u, 1700.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    add_pair(2u, 1900.0, 108.0, 108.0, 100.0, 1.0, 123.0, 123.0, 80.0, 1.0);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "event_not_aligned");

    /* Missing reference blocks controlled_ab but not device-record hardware evidence. */
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_default_values();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void run_suite(const char *name)
{
    if (strcmp(name, "positive") == 0) {
        test_positive_improved_clean();
        test_positive_no_change();
        test_positive_worse();
        test_positive_latency_only_improved();
        test_positive_side_effect_cost();
        test_positive_darkening_cheat_rejected();
        test_positive_consistency_boundary_accepted();
        test_positive_stable_flag_is_not_proof();
    } else if (strcmp(name, "negative") == 0) {
        test_negative_reference_cases();
        test_negative_frame_reference_and_missing_fields();
        test_negative_observations();
        test_negative_sequence_and_event_alignment();
        test_negative_format_metadata();
        test_negative_format_events();
        test_negative_format_references();
        test_negative_format_values();
        test_negative_format_frames();
        test_negative_synthetic_provenance();
    } else if (strcmp(name, "boundary") == 0) {
        test_boundary_consistency();
        test_boundary_change_thresholds();
        test_boundary_clip_cost();
        test_boundary_numeric_domains();
        test_boundary_time_alignment();
        test_boundary_target_reference_limits();
        test_boundary_event_selection();
    } else if (strcmp(name, "hardware") == 0) {
        test_hardware_confirmed_and_synthetic();
        test_hardware_not_confirmed();
        test_hardware_contradicted();
        test_hardware_missing_evidence();
        test_hardware_event_alignment_and_separation();
    } else {
        (void)fprintf(stderr, "unknown suite: %s\n", name);
        g_failures++;
    }
}

int main(int argc, char **argv)
{
    const char *suite = argc > 1 ? argv[1] : "positive";

    run_suite(suite);
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_ae_stats %s: %d/%d checks failed\n", suite, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_ae_stats %s: %d checks passed\n", suite, g_checks);
    return 0;
}
