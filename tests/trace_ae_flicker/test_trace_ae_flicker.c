/*
 * A03 AE anti-flicker trace evaluator tests (pure C11, in-memory documents).
 *
 * Covers temporal fluctuation and spatial stripe amplitude, update latency,
 * underexposure/brightness side effects, flicker-source reference, illumination
 * coverage, event alignment, numeric boundaries and hardware evidence.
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
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_FLICKER;
    copy_str(g_doc.trace_id, sizeof(g_doc.trace_id), "trace_ae_flicker_test");
    copy_str(g_doc.source, sizeof(g_doc.source), "in_memory_test/logs");
    copy_str(g_doc.device, sizeof(g_doc.device), "test-device-fw");
    copy_str(g_doc.scene, sizeof(g_doc.scene), "ae_flicker_scene");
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
    copy_str(ref->source, sizeof(ref->source), "independent/flicker");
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

static void env_add_flicker_reference(double frequency_hz)
{
    isp_eval_trace_reference *ref = add_reference("flicker_source");

    ref->has_value = true;
    ref->value = frequency_hz;
    copy_str(ref->unit, sizeof(ref->unit), "Hz");
}

static void env_add_default_values(void)
{
    add_value_def("ae_flicker_band_luma", "code8");
    add_value_def("ae_flicker_stripe_delta", "code8");
    add_value_def("ae_flicker_update_latency_ms", "ms");
    add_value_def("ae_flicker_underexposure_pct", "%");
}

static void env_init_default(void)
{
    env_reset();
    add_event("flicker_on", "stimulus", 1000.0, "both");
    env_add_flicker_reference(50.0);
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

static void add_pair(uint64_t frame_index, double time_ms, double band_a, double stripe_a, double lat_a,
                     double under_a, double band_b, double stripe_b, double lat_b, double under_b)
{
    isp_eval_trace_frame *fa = append_frame('A', frame_index, time_ms);
    isp_eval_trace_frame *fb = append_frame('B', frame_index, time_ms);

    fa->values[0] = band_a;
    fa->values[1] = stripe_a;
    fa->values[2] = lat_a;
    fa->values[3] = under_a;
    fb->values[0] = band_b;
    fb->values[1] = stripe_b;
    fb->values[2] = lat_b;
    fb->values[3] = under_b;
}

static void add_standard_pairs(void)
{
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
}

static void run_eval(void)
{
    isp_eval_error_clear(&g_err);
    memset(&g_res, 0, sizeof(g_res));
    g_status = isp_eval_trace_eval_ae_flicker(&g_doc, &g_res, &g_err);
    CHECK(g_status == ISP_EVAL_OK);
    CHECK(g_res.module == ISP_EVAL_TRACE_MODULE_AE_FLICKER);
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
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_STR_EQ(g_res.log_format_reason, "format_ok:trace_schema=1");
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_improved");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_clean");
    CHECK(g_res.metric_count == 3u);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       40.0 / 120.0 * 100.0, 4.0 / 120.0 * 100.0);
    check_metric_valid("flicker_update_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms",
                       80.0, 30.0);
    check_metric_valid("underexposure_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       2.0, 2.5);
}

static void test_positive_no_change(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 100.0, 4.0, 80.0, 2.0);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 140.0, 4.0, 80.0, 2.0);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 100.0, 4.0, 80.0, 2.0);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 140.0, 4.0, 80.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_no_significant_change");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       40.0 / 120.0 * 100.0, 40.0 / 120.0 * 100.0);
}

static void test_positive_worse(void)
{
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 1.0, 30.0, 2.0, 100.0, 4.0, 90.0, 2.5);
    add_pair(1u, 1050.0, 122.0, 1.0, 30.0, 2.0, 140.0, 4.0, 90.0, 2.5);
    add_pair(2u, 1100.0, 118.0, 1.0, 30.0, 2.0, 100.0, 4.0, 90.0, 2.5);
    add_pair(3u, 1150.0, 122.0, 1.0, 30.0, 2.0, 140.0, 4.0, 90.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_worse");
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
}

static void test_positive_stripe_amplitude(void)
{
    env_init_default();
    /* Constant temporal band luma; spatial stripe delta dominates amplitude. */
    add_pair(0u, 1000.0, 120.0, 24.0, 80.0, 2.0, 120.0, 2.0, 80.0, 2.0);
    add_pair(1u, 1050.0, 120.0, 24.0, 80.0, 2.0, 120.0, 2.0, 80.0, 2.0);
    add_pair(2u, 1100.0, 120.0, 24.0, 80.0, 2.0, 120.0, 2.0, 80.0, 2.0);
    add_pair(3u, 1150.0, 120.0, 24.0, 80.0, 2.0, 120.0, 2.0, 80.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       20.0, 2.0 / 120.0 * 100.0);
    check_metric_valid("flicker_update_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms",
                       80.0, 80.0);

    /* B removes temporal fluctuation but leaves high stripes -> amplitude worse than A. */
    env_init_default();
    add_pair(0u, 1000.0, 118.0, 1.0, 80.0, 2.0, 120.0, 12.0, 80.0, 2.0);
    add_pair(1u, 1050.0, 122.0, 1.0, 80.0, 2.0, 120.0, 12.0, 80.0, 2.0);
    add_pair(2u, 1100.0, 118.0, 1.0, 80.0, 2.0, 120.0, 12.0, 80.0, 2.0);
    add_pair(3u, 1150.0, 122.0, 1.0, 80.0, 2.0, 120.0, 12.0, 80.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "target_worse");
}

static void test_positive_side_effect_costs(void)
{
    /* Underexposure increase >= 1 pp. */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 3.5);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 3.5);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 3.5);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 3.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_CONTAINS(g_res.side_effect_note, "guard_cost");
    CHECK_CONTAINS(g_res.side_effect_note, "under_cost=1");

    /* Darkening band luma to shrink amplitude is a cost even if underexposure is flat. */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 70.0, 1.0, 30.0, 2.0);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 72.0, 1.0, 30.0, 2.0);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 70.0, 1.0, 30.0, 2.0);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 72.0, 1.0, 30.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_CONTAINS(g_res.side_effect_note, "drop_cost=1");
}

static void test_positive_stable_flag_and_synthetic(void)
{
    env_init_default();
    add_standard_pairs();
    {
        size_t i;
        for (i = 0u; i < g_doc.frame_count; ++i) {
            g_frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
        }
    }
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");

    /* Same A/B observations with stable=yes -> no significant change. */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 100.0, 4.0, 80.0, 2.0);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 140.0, 4.0, 80.0, 2.0);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 100.0, 4.0, 80.0, 2.0);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 140.0, 4.0, 80.0, 2.0);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

/* ---------------------------------------------------------------------- */
/* negative suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_negative_reference_cases(void)
{
    /* Missing reference declaration. */
    env_reset();
    add_event("flicker_on", "stimulus", 1000.0, "both");
    env_add_default_values();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference:flicker_source");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "no source");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_present:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "invalid");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_valid:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "self derived");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_not_independent:flicker_source");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.references[0].missing_reason, sizeof(g_doc.references[0].missing_reason), "stale");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_missing_reason:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].has_value = false;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference_value:flicker_source");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.references[0].unit, sizeof(g_doc.references[0].unit), "ms");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_unit_mismatch:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].value = 0.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:flicker_source");
    env_init_default();
    add_standard_pairs();
    g_doc.references[0].value = -50.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "invalid_reference_value:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].has_time_ms = false;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_reference_time:flicker_source");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].time_ms = 1300.0; /* event at 1000, tolerance 100 */
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_time_unaligned:flicker_source");
}

static void test_negative_illumination_coverage(void)
{
    /* 100 Hz requires >= 20 ms span (2 periods). */
    env_init_default();
    g_doc.references[0].value = 100.0;
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1005.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1010.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1015.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "insufficient_illumination_coverage");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();

    env_init_default();
    g_doc.references[0].value = 100.0;
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1005.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1010.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1020.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_negative_sequence_event_and_observations(void)
{
    /* Short sequence: 3 post pairs (< 4). */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "short_sequence");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* No anchor inside event window. */
    env_init_default();
    add_pair(0u, 1500.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1550.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1600.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1650.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Same frame_index but A/B time offset > tolerance. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            isp_eval_trace_frame *fa = append_frame('A', i, 1000.0 + 100.0 * (double)i);
            isp_eval_trace_frame *fb = append_frame('B', i, 1250.0 + 100.0 * (double)i);
            fa->values[0] = 120.0;
            fa->values[1] = 4.0;
            fa->values[2] = 80.0;
            fa->values[3] = 2.0;
            fb->values[0] = 120.0;
            fb->values[1] = 1.0;
            fb->values[2] = 30.0;
            fb->values[3] = 2.5;
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");

    /* Missing required observation column. */
    env_reset();
    add_event("flicker_on", "stimulus", 1000.0, "both");
    env_add_flicker_reference(50.0);
    add_value_def("ae_flicker_band_luma", "code8");
    add_value_def("ae_flicker_stripe_delta", "code8");
    add_value_def("ae_flicker_update_latency_ms", "ms");
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            isp_eval_trace_frame *fa = append_frame('A', i, t);
            isp_eval_trace_frame *fb = append_frame('B', i, t);
            fa->values[0] = 120.0;
            fa->values[1] = 4.0;
            fa->values[2] = 80.0;
            fb->values[0] = 120.0;
            fb->values[1] = 1.0;
            fb->values[2] = 30.0;
        }
    }
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_column:ae_flicker_underexposure_pct");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Unit mismatch, missing value, missing_fields, frame reference flags. */
    env_init_default();
    copy_str(g_doc.values[1].unit, sizeof(g_doc.values[1].unit), "%");
    add_standard_pairs();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_unit_mismatch:ae_flicker_stripe_delta");

    env_init_default();
    add_standard_pairs();
    g_frames[3].value_valid[2] = false;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_observation_value:ae_flicker_update_latency_ms");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[4].missing_fields, sizeof(g_frames[4].missing_fields), "ae_flicker_band_luma");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "missing_fields");
    check_all_metrics_invalid();

    env_init_default();
    add_standard_pairs();
    g_frames[2].reference_independent = ISP_EVAL_TRACE_TRI_NO;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_not_independent");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].reference_missing, sizeof(g_frames[0].reference_missing), "missing");
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "frame_reference_missing");
}

static void test_negative_degenerate_band(void)
{
    /* Mean band luma below 4.0 code8: relative amplitude would be gamed by darkening. */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 1.0, 0.0, 30.0, 2.0);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 2.0, 0.0, 30.0, 2.0);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 1.0, 0.0, 30.0, 2.0);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 2.0, 0.0, 30.0, 2.0);
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "degenerate_flicker_band:arm=B");
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_all_metrics_invalid();
}

static void test_negative_format_checks(void)
{
    env_init_default();
    add_standard_pairs();
    g_doc.module = ISP_EVAL_TRACE_MODULE_AE_CONTROL;
    check_format_invalid("module_mismatch");

    env_init_default();
    add_standard_pairs();
    g_doc.trace_schema = 3u;
    check_format_invalid("invalid_trace_schema");

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.time_basis, sizeof(g_doc.time_basis), "frame_index");
    check_format_invalid("invalid_time_basis");

    env_init_default();
    add_standard_pairs();
    g_doc.device[0] = '\0';
    check_format_invalid("missing_metadata:device");

    env_init_default();
    add_standard_pairs();
    g_doc.event_count = 0u;
    check_format_invalid("missing_event");

    env_init_default();
    add_standard_pairs();
    g_doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    g_doc.references[0].missing_reason[0] = '\0';
    check_format_invalid("missing_reason_required");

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
    g_doc.values[2].unit[0] = '\0';
    check_format_invalid("missing_value_unit");

    env_init_default();
    add_standard_pairs();
    g_frames[0].arm = 'X';
    check_format_invalid("invalid_frame_arm");

    env_init_default();
    add_standard_pairs();
    g_frames[0].time_valid = false;
    check_format_invalid("invalid_frame_time");

    env_init_default();
    add_standard_pairs();
    g_frames[2].frame_index = g_frames[0].frame_index;
    check_format_invalid("duplicate_frame_index");

    env_init_default();
    add_standard_pairs();
    g_frames[3].time_ms = 900.0;
    check_format_invalid("frame_time_regression");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[1].scene, sizeof(g_frames[1].scene), "other_scene");
    check_format_invalid("frame_metadata_mismatch");

    env_init_default();
    add_standard_pairs();
    copy_str(g_frames[0].event_id, sizeof(g_frames[0].event_id), "flicker_on");
    copy_str(g_frames[0].event_kind, sizeof(g_frames[0].event_kind), "stimulus");
    g_frames[0].event_time_valid = true;
    g_frames[0].event_time_ms = 1000.0;
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

/* ---------------------------------------------------------------------- */
/* boundary suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_boundary_amplitude_and_latency_thresholds(void)
{
    /* Constant band 120 -> amplitude is stripe_delta * 100 / 120.
       A stripe 12 => 10%, B stripe 10.8 => 9.0%: gain 1 pp and 10% -> improved. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 120.0, 12.0, 80.0, 2.0, 120.0, 10.8, 80.0, 2.0);
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       10.0, 9.0);

    /* Gain below min_abs 1.0 pp and below 10% -> no change. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 120.0, 12.0, 80.0, 2.0, 120.0, 10.9, 80.0, 2.0);
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    /* Amplitude equal; latency 100 -> 90 improves. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 120.0, 4.0, 100.0, 2.0, 120.0, 4.0, 90.0, 2.0);
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       4.0 / 120.0 * 100.0, 4.0 / 120.0 * 100.0);
    check_metric_valid("flicker_update_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms",
                       100.0, 90.0);
}

static void test_boundary_mean_band_and_domains(void)
{
    /* Mean band exactly 4.0 code8 accepted; amplitude 0 both -> no change clean. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 4.0, 0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 100.0);
        }
    }
    run_eval();
    CHECK(g_res.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(g_res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    check_metric_valid("flicker_band_amplitude", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "%", 0.0,
                       0.0);
    check_metric_valid("flicker_update_latency_ms", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms",
                       0.0, 0.0);
    check_metric_valid("underexposure_pct", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%",
                       0.0, 100.0);

    /* Mean band just below 4.0 rejected. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 100.0, 4.0, 80.0, 2.0, 3.999, 0.0, 30.0, 2.0);
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "degenerate_flicker_band:arm=B");

    /* Out-of-range observations. */
    env_init_default();
    add_standard_pairs();
    g_frames[0].values[0] = -0.001;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_flicker_band_luma");

    env_init_default();
    add_standard_pairs();
    g_frames[1].values[1] = 255.001;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_flicker_stripe_delta");

    env_init_default();
    add_standard_pairs();
    g_frames[2].values[2] = -1.0;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_flicker_update_latency_ms");

    env_init_default();
    add_standard_pairs();
    g_frames[3].values[3] = 100.001;
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "observation_out_of_range:ae_flicker_underexposure_pct");

    env_init_default();
    add_standard_pairs();
    g_frames[0].values[0] = make_nan();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_flicker_band_luma");

    env_init_default();
    add_standard_pairs();
    g_frames[5].values[2] = make_inf();
    run_eval();
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_observation:ae_flicker_update_latency_ms");

    /* Extreme finite latency overflows aggregation -> unverified. */
    env_init_default();
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            double t = 1000.0 + 50.0 * (double)i;
            add_pair(i, t, 120.0, 4.0, 1e308, 2.0, 120.0, 4.0, 1e308, 2.0);
        }
    }
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "non_finite_metric");
}

static void test_boundary_time_and_reference(void)
{
    /* Anchor exactly event + tolerance accepted. */
    env_init_default();
    add_pair(0u, 1100.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1150.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1200.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1250.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Just beyond event + tolerance -> no anchor. */
    env_init_default();
    add_pair(0u, 1100.001, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1150.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1200.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1250.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "event_not_aligned");

    /* Reference time exactly tolerance away accepted; just over rejected. */
    env_init_default();
    g_doc.references[0].time_ms = 1100.0;
    add_standard_pairs();
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    env_init_default();
    g_doc.references[0].time_ms = 1100.001;
    add_standard_pairs();
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "reference_time_unaligned:flicker_source");

    /* A/B timestamp difference exactly at tolerance pairs. */
    env_init_default();
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1050.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1100.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1150.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    g_frames[1].time_ms = 1100.0;
    g_frames[3].time_ms = 1150.0;
    g_frames[5].time_ms = 1200.0;
    g_frames[7].time_ms = 1250.0;
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Reference frequency boundary: high frequency small span accepted. */
    env_init_default();
    g_doc.references[0].value = 1000.0; /* period 1 ms -> required 2 ms */
    add_pair(0u, 1000.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(1u, 1000.5, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    add_pair(2u, 1001.0, 100.0, 4.0, 80.0, 2.0, 118.0, 1.0, 30.0, 2.5);
    add_pair(3u, 1002.0, 140.0, 4.0, 80.0, 2.0, 122.0, 1.0, 30.0, 2.5);
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

/* ---------------------------------------------------------------------- */
/* hardware suite                                                         */
/* ---------------------------------------------------------------------- */

static void test_hardware_states(void)
{
    env_init_default();
    add_standard_pairs();
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    env_init_default();
    add_standard_pairs();
    copy_str(g_doc.provenance, sizeof(g_doc.provenance), "synthetic_selfcheck");
    run_eval();
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "provenance_not_device_record");

    env_init_default();
    add_standard_pairs();
    set_all_frames_effective(ISP_EVAL_TRACE_TRI_NO, ISP_EVAL_TRACE_TRI_YES);
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(g_res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_CONTAINS(g_res.controlled_ab_reason, "execution_evidence_not_effective");

    env_init_default();
    add_standard_pairs();
    g_doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    {
        size_t i;
        for (i = 0u; i < g_doc.frame_count; ++i) {
            if (g_frames[i].arm == 'B') {
                g_frames[i].readback_ok = ISP_EVAL_TRACE_TRI_NO;
            }
        }
    }
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "effective_without_readback");

    env_init_default();
    add_standard_pairs();
    g_frames[0].config_applied[0] = '\0';
    run_eval();
    CHECK(g_res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_CONTAINS(g_res.hardware_evidence_reason, "missing_config_applied");

    /* Missing reference blocks controlled_ab but not device hardware evidence. */
    env_reset();
    add_event("flicker_on", "stimulus", 1000.0, "both");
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
        test_positive_improved();
        test_positive_no_change();
        test_positive_worse();
        test_positive_stripe_amplitude();
        test_positive_side_effect_costs();
        test_positive_stable_flag_and_synthetic();
    } else if (strcmp(name, "negative") == 0) {
        test_negative_reference_cases();
        test_negative_illumination_coverage();
        test_negative_sequence_event_and_observations();
        test_negative_degenerate_band();
        test_negative_format_checks();
    } else if (strcmp(name, "boundary") == 0) {
        test_boundary_amplitude_and_latency_thresholds();
        test_boundary_mean_band_and_domains();
        test_boundary_time_and_reference();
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
        (void)fprintf(stderr, "trace_ae_flicker %s: %d/%d checks failed\n", suite, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_ae_flicker %s: %d checks passed\n", suite, g_checks);
    return 0;
}
