/*
 * A02 AE control trace evaluator tests (pure C11, in-memory documents).
 *
 * Suites cover positive/negative/no-change/cost/failure, event-relative time
 * alignment, numeric boundaries, target locking, synthetic provenance and
 * hardware evidence separation.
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
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_CONTROL;
    copy_str(g_doc.trace_id, sizeof(g_doc.trace_id), "trace_ae_control_test");
    copy_str(g_doc.source, sizeof(g_doc.source), "in_memory_test/logs");
    copy_str(g_doc.device, sizeof(g_doc.device), "test-device-fw");
    copy_str(g_doc.scene, sizeof(g_doc.scene), "ae_control_light_switch");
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

static void env_init_default(void)
{
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_target_reference(128.0);
    add_value_def("ae_control_luma", "code8");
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

static void add_pair(uint64_t frame_index, double time_ms, double luma_a, double luma_b)
{
    isp_eval_trace_frame *fa = append_frame('A', frame_index, time_ms);
    isp_eval_trace_frame *fb = append_frame('B', frame_index, time_ms);

    fa->values[0] = luma_a;
    fb->values[0] = luma_b;
}

static void run_eval(void)
{
    isp_eval_error_clear(&g_err);
    memset(&g_res, 0, sizeof(g_res));
    g_status = isp_eval_trace_eval_ae_control(&g_doc, &g_res, &g_err);
    CHECK(g_status == ISP_EVAL_OK);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AE_CONTROL);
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

static void test_positive_improved(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 108.0, 110.0);
    add_pair(1u, 1300.0, 110.0, 119.0);
    add_pair(2u, 1500.0, 112.0, 123.0);
    add_pair(3u, 1700.0, 114.0, 126.0);
    add_pair(4u, 1900.0, 120.0, 127.0);
    add_pair(5u, 2100.0, 122.0, 128.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_STR_EQ(g_res.log_format_reason, "format_ok:trace_schema=1");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_improved");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_clean");
    CHECK(g_res.metric_count == 3u);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 900.0,
                       500.0);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8",
                       82.0 / 6.0, 35.0 / 6.0);
    check_metric_valid("ae_oscillation_count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                       "count", 0.0, 0.0);
    {
        const isp_eval_metric_result *m = find_metric("ae_settle_time_ms");
        if (m != NULL) {
            CHECK_NEAR(isp_eval_metric_delta(m), -400.0, 1e-9);
        }
    }
}

static void test_positive_no_change(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 108.0, 108.0);
    add_pair(1u, 1300.0, 112.0, 112.0);
    add_pair(2u, 1500.0, 120.0, 120.0);
    add_pair(3u, 1600.0, 122.0, 122.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_no_significant_change");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 500.0,
                       500.0);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 12.5,
                       12.5);
    check_metric_valid("ae_oscillation_count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                       "count", 0.0, 0.0);
}

static void test_positive_worse(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 114.0, 108.0);
    add_pair(1u, 1300.0, 118.0, 112.0);
    add_pair(2u, 1500.0, 121.0, 117.0);
    add_pair(3u, 1700.0, 123.0, 120.0);
    add_pair(4u, 1900.0, 125.0, 122.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_worse");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 500.0,
                       700.0);
}

static void test_positive_oscillation_cost(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 119.0, 136.0);
    add_pair(2u, 1500.0, 120.0, 120.0);
    add_pair(3u, 1700.0, 121.0, 136.0);
    add_pair(4u, 1900.0, 122.0, 120.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_cost");
    CHECK_CONTAINS(g_res.side_effect_note, "ae_oscillation_count");
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 500.0,
                       100.0);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 8.0,
                       8.0);
    check_metric_valid("ae_oscillation_count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                       "count", 0.0, 4.0);
}

static void test_positive_control_fields_do_not_spoof(void)
{
    size_t i;

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 118.0);
    add_pair(1u, 1300.0, 120.0, 120.0);
    add_pair(2u, 1500.0, 122.0, 122.0);
    add_pair(3u, 1700.0, 124.0, 124.0);
    for (i = 0u; i < g_doc.frame_count; ++i) {
        g_frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_positive_darkening_cheat_rejected(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 100.0);
    add_pair(1u, 1300.0, 120.0, 100.0);
    add_pair(2u, 1500.0, 122.0, 100.0);
    add_pair(3u, 1700.0, 124.0, 100.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_metric_invalid:ae_settle_time_ms");
    CHECK_CONTAINS(g_res.controlled_ab_reason, "not_settled_within_log");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();
}

/* ---------------------------------------------------------------------- */
/* negative suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_negative_reference(void)
{
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    add_value_def("ae_control_luma", "code8");
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference:target_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "not available");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_present:target_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "derived");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_independent:target_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_doc.references[0].unit, sizeof(g_doc.references[0].unit), "ms");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_unit_mismatch:target_luma");
}

static void test_negative_observations_and_reference_flags(void)
{
    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    env_add_target_reference(128.0);
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_column:ae_control_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    copy_str(g_doc.values[0].unit, sizeof(g_doc.values[0].unit), "ms");
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_unit_mismatch:ae_control_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[3].value_valid[0] = false;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_value:ae_control_luma");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[2].reference_independent = ISP_EVAL_TRACE_TRI_NO;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_not_independent");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_frames[4].missing_fields, sizeof(g_frames[4].missing_fields), "ae_control_luma");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_fields");
    check_all_metrics_invalid();
}

static void test_negative_alignment_and_short_sequence(void)
{
    /* Short sequence: 2 post pairs. */
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "short_sequence");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    /* No anchor inside (event, event+tolerance]. */
    env_init_default();
    add_pair(0u, 1500.0, 118.0, 122.0);
    add_pair(1u, 1700.0, 120.0, 123.0);
    add_pair(2u, 1900.0, 122.0, 124.0);
    add_pair(3u, 2100.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "event_not_aligned");

    /* Same frame_index, A/B time offset > tolerance. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            isp_eval_trace_frame *fa = append_frame('A', i, 1000.0 + 100.0 * (double)i);
            isp_eval_trace_frame *fb = append_frame('B', i, 1250.0 + 100.0 * (double)i);
            fa->values[0] = 118.0;
            fb->values[0] = 122.0;
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Pre-event frames only: no post anchor. */
    env_init_default();
    add_pair(0u, 900.0, 118.0, 122.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
}

static void test_negative_not_settled(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 123.0, 110.0);
    add_pair(1u, 1300.0, 125.0, 110.0);
    add_pair(2u, 1500.0, 127.0, 110.0);
    add_pair(3u, 1700.0, 128.0, 110.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_metric_invalid:ae_settle_time_ms");
    CHECK_CONTAINS(g_res.controlled_ab_reason, "not_settled_within_log");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();
}

static void test_negative_format_checks(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_POLICY;
    check_format_invalid("module_mismatch");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.trace_schema = 0u;
    check_format_invalid("invalid_trace_schema");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_doc.time_basis, sizeof(g_doc.time_basis), "absolute_ms");
    check_format_invalid("invalid_time_basis");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.source[0] = '\0';
    check_format_invalid("missing_metadata:source");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.event_count = 0u;
    check_format_invalid("missing_event");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "wrong");
    check_format_invalid("invalid_event_kind");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "both");
    g_doc.events[0].time_valid = false;
    check_format_invalid("invalid_event_time");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].missing_reason[0] = '\0';
    check_format_invalid("missing_reason_required");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.references[0].value = make_nan();
    check_format_invalid("invalid_reference_value");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.values[0].unit[0] = '\0';
    check_format_invalid("missing_value_unit");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[0].arm = '?';
    check_format_invalid("invalid_frame_arm");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[2].time_ms = 1000.0;
    check_format_invalid("frame_time_regression");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[2].frame_index = g_frames[0].frame_index;
    check_format_invalid("duplicate_frame_index");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 125.0, 125.0);
    copy_str(g_frames[0].source, sizeof(g_frames[0].source), "other/logs");
    check_format_invalid("frame_metadata_mismatch");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 122.0);
    add_pair(1u, 1300.0, 120.0, 123.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_frames[0].event_id, sizeof(g_frames[0].event_id), "unknown");
    check_format_invalid("unknown_event_id");
}

static void test_negative_synthetic_provenance(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 108.0, 110.0);
    add_pair(1u, 1300.0, 110.0, 119.0);
    add_pair(2u, 1500.0, 112.0, 123.0);
    add_pair(3u, 1700.0, 114.0, 126.0);
    add_pair(4u, 1900.0, 120.0, 127.0);
    add_pair(5u, 2100.0, 122.0, 128.0);
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");
}

/* ---------------------------------------------------------------------- */
/* boundary suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_boundary_settle_consecutive_and_zero(void)
{
    /* Single in-tolerance sample does not settle; two consecutive samples do. */
    env_init_default();
    add_pair(0u, 1100.0, 120.0, 119.0);
    add_pair(1u, 1300.0, 119.0, 120.0);
    add_pair(2u, 1500.0, 120.0, 121.0);
    add_pair(3u, 1700.0, 121.0, 122.0);
    /* A: errors 8,9,8,7 -> pairs 2-3 are consecutive -> settle at pair 2 time 1500 -> 500ms.
       B: errors 9,8,7,6 -> pairs 1-2 consecutive -> settle 1300 -> 300ms. */
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 500.0,
                       300.0);

    /* First post pair at event time with two consecutive in-tolerance -> 0 ms. */
    env_init_default();
    add_pair(0u, 1000.0, 122.0, 122.5);
    add_pair(1u, 1100.0, 123.0, 123.5);
    add_pair(2u, 1200.0, 124.0, 124.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 0.0,
                       0.0);
}

static void test_boundary_oscillation_deadband(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 124.0);
    add_pair(1u, 1300.0, 119.0, 132.0);
    add_pair(2u, 1500.0, 120.0, 124.0);
    add_pair(3u, 1700.0, 121.0, 132.0);
    /* B signed errors -4,+4,-4,+4: every sample reaches deadband 4.0, 3 flips. */
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_oscillation_count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                       "count", 0.0, 3.0);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
}

static void test_boundary_time_alignment(void)
{
    /* Anchor exactly at event + tolerance accepted. */
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Just beyond tolerance: no anchor. */
    env_init_default();
    add_pair(0u, 1100.001, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");

    /* A/B time difference exactly at tolerance pairs. */
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 120.0);
    add_pair(1u, 1200.0, 120.0, 122.0);
    add_pair(2u, 1400.0, 122.0, 124.0);
    add_pair(3u, 1600.0, 124.0, 125.0);
    g_frames[1].time_ms = 1100.0;
    g_frames[3].time_ms = 1300.0;
    g_frames[5].time_ms = 1500.0;
    g_frames[7].time_ms = 1700.0;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Beyond tolerance: left shifts miss pairs. */
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 120.0);
    add_pair(1u, 1200.0, 120.0, 122.0);
    add_pair(2u, 1400.0, 122.0, 124.0);
    add_pair(3u, 1600.0, 124.0, 125.0);
    g_frames[1].time_ms = 1100.001;
    g_frames[3].time_ms = 1300.001;
    g_frames[5].time_ms = 1500.001;
    g_frames[7].time_ms = 1700.001;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
}

static void test_boundary_target_and_numeric_domains(void)
{
    /* Target 0 accepted; target locked so same luma scores differently. */
    env_init_default();
    g_doc.references[0].value = 0.0;
    add_pair(0u, 1100.0, 5.0, 3.0);
    add_pair(1u, 1300.0, 4.0, 2.0);
    add_pair(2u, 1500.0, 3.0, 1.0);
    add_pair(3u, 1700.0, 2.0, 0.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 3.5,
                       1.5);

    /* Target 255 accepted. */
    env_init_default();
    g_doc.references[0].value = 255.0;
    add_pair(0u, 1100.0, 250.0, 253.0);
    add_pair(1u, 1300.0, 251.0, 254.0);
    add_pair(2u, 1500.0, 252.0, 255.0);
    add_pair(3u, 1700.0, 253.0, 255.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Out-of-range target. */
    env_init_default();
    g_doc.references[0].value = -0.001;
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:target_luma");

    /* Observation domain bounds. */
    env_init_default();
    add_pair(0u, 1100.0, 0.0, 0.0);
    add_pair(1u, 1300.0, 255.0, 255.0);
    add_pair(2u, 1500.0, 124.0, 124.0);
    add_pair(3u, 1700.0, 125.0, 125.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    check_metric_valid("ae_luma_error", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", 65.5,
                       65.5);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[2].values[0] = -0.001;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_control_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[1].values[0] = 255.001;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_control_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[0].values[0] = make_nan();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_control_luma");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_frames[5].values[0] = make_inf();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_control_luma");
}

static void test_boundary_change_thresholds(void)
{
    /* Luma error 10 -> 8: gain 2, rel 20% -> improved; settle 100ms improvement -> improved. */
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("ae_settle_time_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms", 300.0,
                       100.0);

    /* Settle difference below 20 ms min_abs and luma gain below 1.0 -> no change. */
    env_init_default();
    add_pair(0u, 1100.0, 120.0, 120.5);
    add_pair(1u, 1300.0, 121.0, 121.5);
    add_pair(2u, 1500.0, 122.0, 122.0);
    add_pair(3u, 1600.0, 123.0, 123.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    /* Event selection: restore/capability/A-only ignored; stimulus both accepted. */
    env_init_default();
    memset(&g_doc.events[0], 0, sizeof(g_doc.events[0]));
    copy_str(g_doc.events[0].id, sizeof(g_doc.events[0].id), "cap");
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "capability");
    g_doc.events[0].time_valid = true;
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "none");
    add_event("restore", "restore", 500.0, "both");
    add_event("a_only", "perturbation", 700.0, "A");
    add_event("light_on", "stimulus", 1000.0, "both");
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* No eligible perturbation/stimulus both event. */
    env_init_default();
    memset(&g_doc.events[0], 0, sizeof(g_doc.events[0]));
    copy_str(g_doc.events[0].id, sizeof(g_doc.events[0].id), "restore");
    copy_str(g_doc.events[0].kind, sizeof(g_doc.events[0].kind), "restore");
    g_doc.events[0].time_ms = 1000.0;
    g_doc.events[0].time_valid = true;
    copy_str(g_doc.events[0].arm, sizeof(g_doc.events[0].arm), "both");
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_required_event");
}

/* ---------------------------------------------------------------------- */
/* hardware suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_hardware_states(void)
{
    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    set_all_frames_effective(ISP_EVAL_TRACE_TRI_NO, ISP_EVAL_TRACE_TRI_YES);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_not_effective");

    env_init_default();
    copy_str(g_doc.arm_b.config_applied, sizeof(g_doc.arm_b.config_applied), "ae=off");
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "readback_applied_conflict");

    env_init_default();
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    g_doc.arm_a.config_requested[0] = '\0';
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_config_requested:arm_a");

    env_reset();
    add_event("switch", "perturbation", 1000.0, "both");
    add_value_def("ae_control_luma", "code8");
    add_pair(0u, 1100.0, 118.0, 120.0);
    add_pair(1u, 1300.0, 120.0, 122.0);
    add_pair(2u, 1500.0, 122.0, 124.0);
    add_pair(3u, 1700.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_pair(0u, 1500.0, 118.0, 120.0);
    add_pair(1u, 1700.0, 120.0, 122.0);
    add_pair(2u, 1900.0, 122.0, 124.0);
    add_pair(3u, 2100.0, 124.0, 125.0);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "event_not_aligned");
}

static void run_suite(const char *name)
{
    if (strcmp(name, "positive") == 0) {
        test_positive_improved();
        test_positive_no_change();
        test_positive_worse();
        test_positive_oscillation_cost();
        test_positive_control_fields_do_not_spoof();
        test_positive_darkening_cheat_rejected();
    } else if (strcmp(name, "negative") == 0) {
        test_negative_reference();
        test_negative_observations_and_reference_flags();
        test_negative_alignment_and_short_sequence();
        test_negative_not_settled();
        test_negative_format_checks();
        test_negative_synthetic_provenance();
    } else if (strcmp(name, "boundary") == 0) {
        test_boundary_settle_consecutive_and_zero();
        test_boundary_oscillation_deadband();
        test_boundary_time_alignment();
        test_boundary_target_and_numeric_domains();
        test_boundary_change_thresholds();
    } else if (strcmp(name, "hardware") == 0) {
        test_hardware_states();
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
        (void)fprintf(stderr, "trace_ae_control %s: %d/%d checks failed\n", suite, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_ae_control %s: %d checks passed\n", suite, g_checks);
    return 0;
}
