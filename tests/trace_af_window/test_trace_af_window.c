/*
 * In-memory self-tests for A08 af_window trace evaluator.
 * No files, no IO, no device: pure struct fixtures exercising positive,
 * negative, no-change, side-effect cost, wrong-window, timing/alignment,
 * missing-evidence, contradiction, boundary and log-format cases.
 */
#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                                            \
    } while (0)

#define CHECK_STR_CONTAINS(actual, needle)                                                           \
    do {                                                                                             \
        const char *a_ = (actual);                                                                   \
        const char *n_ = (needle);                                                                   \
        ++g_checks;                                                                                  \
        if (a_ == NULL || n_ == NULL || strstr(a_, n_) == NULL) {                                    \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: '%s' does not contain '%s'\n", __FILE__, __LINE__,    \
                          a_ != NULL ? a_ : "(null)", n_ != NULL ? n_ : "(null)");                    \
        }                                                                                            \
    } while (0)

#define MAX_TEST_FRAMES 16u

static const char *const VALUE_NAMES[6] = {
    "af_window_start_steps", "af_window_end_steps",       "af_window_in_peak",
    "af_window_total_peak",  "af_window_out_energy",      "af_window_total_energy"};
static const char *const VALUE_UNITS[6] = {"steps", "steps", "ratio", "ratio", "ratio", "ratio"};

typedef struct fixture {
    isp_eval_trace_document doc;
    isp_eval_trace_frame frames[MAX_TEST_FRAMES];
    size_t frame_count;
} fixture;

static void copy_str(char *dst, size_t cap, const char *src)
{
    (void)snprintf(dst, cap, "%s", src != NULL ? src : "");
}

static void set_arm(isp_eval_trace_arm_config *arm, const char *requested, const char *readback,
                    const char *applied, isp_eval_trace_tri_state effective,
                    isp_eval_trace_tri_state readback_ok)
{
    copy_str(arm->config_requested, sizeof(arm->config_requested), requested);
    copy_str(arm->config_readback, sizeof(arm->config_readback), readback);
    copy_str(arm->config_applied, sizeof(arm->config_applied), applied);
    arm->effective = effective;
    arm->readback_ok = readback_ok;
}

static void add_values(isp_eval_trace_document *doc, const char *const *names, const char *const *units,
                       size_t count)
{
    size_t i;

    doc->value_count = count;
    for (i = 0u; i < count; ++i) {
        copy_str(doc->values[i].name, sizeof(doc->values[i].name), names[i]);
        copy_str(doc->values[i].unit, sizeof(doc->values[i].unit), units[i]);
    }
}

static void add_event(isp_eval_trace_document *doc, const char *id, const char *kind, double time_ms,
                      const char *arm)
{
    isp_eval_trace_event *event = &doc->events[doc->event_count];

    memset(event, 0, sizeof(*event));
    copy_str(event->id, sizeof(event->id), id);
    copy_str(event->kind, sizeof(event->kind), kind);
    event->time_ms = time_ms;
    event->time_valid = true;
    copy_str(event->arm, sizeof(event->arm), arm);
    ++doc->event_count;
}

static void add_reference(isp_eval_trace_document *doc, const char *name, const char *kind,
                          isp_eval_trace_tri_state present, isp_eval_trace_tri_state valid,
                          isp_eval_trace_tri_state independent, const char *source, bool has_value,
                          double value, const char *unit, const char *expected, const char *missing_reason)
{
    isp_eval_trace_reference *ref = &doc->references[doc->reference_count];

    memset(ref, 0, sizeof(*ref));
    copy_str(ref->name, sizeof(ref->name), name);
    copy_str(ref->kind, sizeof(ref->kind), kind);
    ref->present = present;
    ref->valid = valid;
    ref->independent = independent;
    copy_str(ref->source, sizeof(ref->source), source);
    ref->has_value = has_value;
    ref->value = value;
    copy_str(ref->unit, sizeof(ref->unit), unit);
    copy_str(ref->expected, sizeof(ref->expected), expected);
    copy_str(ref->missing_reason, sizeof(ref->missing_reason), missing_reason);
    ++doc->reference_count;
}

static void base_init(fixture *fx)
{
    isp_eval_trace_document *doc = &fx->doc;

    memset(fx, 0, sizeof(*fx));
    doc->trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    doc->module = ISP_EVAL_TRACE_MODULE_AF_WINDOW;
    copy_str(doc->trace_id, sizeof(doc->trace_id), "trace_af_window_test");
    copy_str(doc->source, sizeof(doc->source), "synthetic_af_window/logs");
    copy_str(doc->device, sizeof(doc->device), "af-device-fw-0.2");
    copy_str(doc->scene, sizeof(doc->scene), "af_window_disturb_plan");
    copy_str(doc->provenance, sizeof(doc->provenance), "synthetic_selfcheck");
    copy_str(doc->time_basis, sizeof(doc->time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    doc->sync_tolerance_ms = 100u;
    copy_str(doc->frames_csv, sizeof(doc->frames_csv), "frames.csv");
    copy_str(doc->description, sizeof(doc->description), "in-memory af_window test fixture");
    set_arm(&doc->arm_a, "af_window=wide", "af_window=wide", "af_window=wide", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    set_arm(&doc->arm_b, "af_window=narrow", "af_window=narrow", "af_window=narrow", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    add_values(doc, VALUE_NAMES, VALUE_UNITS, 6u);
    add_event(doc, "disturb", "perturbation", 1000.0, "both");
    add_reference(doc, "af_target", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/af_target_distance_2m", true, 100.0, "steps",
                  "target_distance=2m;window_ref", "");
}

static int column_index(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static isp_eval_trace_frame *add_frame(fixture *fx, char arm, unsigned long long frame_index, double time_ms)
{
    isp_eval_trace_document *doc = &fx->doc;
    isp_eval_trace_frame *frame = &fx->frames[fx->frame_count];
    const isp_eval_trace_arm_config *arm_cfg = arm == 'A' ? &doc->arm_a : &doc->arm_b;

    memset(frame, 0, sizeof(*frame));
    frame->frame_index = (uint64_t)frame_index;
    frame->time_ms = time_ms;
    frame->time_valid = true;
    frame->arm = arm;
    copy_str(frame->source, sizeof(frame->source), doc->source);
    copy_str(frame->device, sizeof(frame->device), doc->device);
    copy_str(frame->scene, sizeof(frame->scene), doc->scene);
    copy_str(frame->config_requested, sizeof(frame->config_requested), arm_cfg->config_requested);
    copy_str(frame->config_readback, sizeof(frame->config_readback), arm_cfg->config_readback);
    copy_str(frame->config_applied, sizeof(frame->config_applied), arm_cfg->config_applied);
    frame->effective = arm_cfg->effective;
    frame->readback_ok = arm_cfg->readback_ok;
    frame->stable = ISP_EVAL_TRACE_TRI_NO;
    frame->perturbation = ISP_EVAL_TRACE_TRI_NO;
    frame->reference_present = ISP_EVAL_TRACE_TRI_YES;
    frame->reference_valid = ISP_EVAL_TRACE_TRI_YES;
    frame->reference_independent = ISP_EVAL_TRACE_TRI_YES;
    ++fx->frame_count;
    doc->frames = fx->frames;
    doc->frame_count = fx->frame_count;
    return frame;
}

static void set_value(const fixture *fx, isp_eval_trace_frame *frame, const char *name, double value)
{
    int idx = column_index(&fx->doc, name);

    if (idx >= 0) {
        frame->value_valid[idx] = true;
        frame->values[idx] = value;
    }
}

static void set_window_values(const fixture *fx, isp_eval_trace_frame *frame, double start_steps,
                              double end_steps, double in_peak, double total_peak, double out_energy,
                              double total_energy)
{
    set_value(fx, frame, "af_window_start_steps", start_steps);
    set_value(fx, frame, "af_window_end_steps", end_steps);
    set_value(fx, frame, "af_window_in_peak", in_peak);
    set_value(fx, frame, "af_window_total_peak", total_peak);
    set_value(fx, frame, "af_window_out_energy", out_energy);
    set_value(fx, frame, "af_window_total_energy", total_energy);
}

static void build_valid_fixture(fixture *fx)
{
    isp_eval_trace_frame *frame;

    base_init(fx);
    /* Pre-event rows carry stale statistics and must be ignored. */
    frame = add_frame(fx, 'A', 0u, 900.0);
    set_window_values(fx, frame, 0.0, 200.0, 1.0, 100.0, 0.9, 1.0);
    frame = add_frame(fx, 'A', 1u, 1075.0);
    set_window_values(fx, frame, 0.0, 200.0, 5.0, 10.0, 4.0, 10.0);
    frame = add_frame(fx, 'B', 4u, 900.0);
    set_window_values(fx, frame, 0.0, 200.0, 1.0, 100.0, 0.9, 1.0);
    frame = add_frame(fx, 'B', 7u, 1030.0);
    set_window_values(fx, frame, 0.0, 200.0, 9.0, 10.0, 1.0, 10.0);
}

static const isp_eval_metric_result *find_metric(const isp_eval_trace_result *result, const char *id)
{
    size_t i;

    for (i = 0u; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static void test_positive_improved_synthetic(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *m_peak;
    const isp_eval_metric_result *m_latency;
    const isp_eval_metric_result *m_leak;
    isp_eval_status status;

    build_valid_fixture(&fx);
    memset(&result, 0, sizeof(result));
    status = isp_eval_trace_eval_af_window(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_TRACE_MODULE_AF_WINDOW);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "improved");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "provenance_not_device_record");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_clean");
    CHECK(result.metric_count == 3u);
    m_peak = find_metric(&result, "af_window_peak_ratio");
    m_latency = find_metric(&result, "af_window_latency_ms");
    m_leak = find_metric(&result, "af_window_leak_ratio");
    CHECK(m_peak != NULL && m_peak->valid);
    CHECK(m_latency != NULL && m_latency->valid);
    CHECK(m_leak != NULL && m_leak->valid);
    if (m_peak != NULL && m_latency != NULL && m_leak != NULL) {
        CHECK(m_peak->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m_peak->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
        CHECK(strcmp(m_peak->unit, "ratio") == 0);
        CHECK(m_latency->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m_latency->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m_latency->unit, "ms") == 0);
        CHECK(m_leak->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(strcmp(m_leak->unit, "ratio") == 0);
        CHECK(m_peak->a_value > 0.499 && m_peak->a_value < 0.501);
        CHECK(m_peak->b_value > 0.899 && m_peak->b_value < 0.901);
        CHECK(m_latency->a_value == 75.0 && m_latency->b_value == 30.0);
        CHECK(m_leak->a_value > 0.399 && m_leak->a_value < 0.401);
        CHECK(m_leak->b_value > 0.099 && m_leak->b_value < 0.101);
    }
}

static void test_no_change_and_worse(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.frames[3].time_ms = 1075.0;
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 5.0, 10.0, 4.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "no_significant_change");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    build_valid_fixture(&fx);
    /* B worse peak ratio and slower latency. */
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 2.0, 10.0, 8.0, 10.0);
    fx.frames[3].time_ms = 1090.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "worse");
}

static void test_side_effect_leak_cost(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[1], 0.0, 200.0, 5.0, 10.0, 2.0, 10.0);
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 9.0, 10.0, 5.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_cost");
    CHECK(find_metric(&result, "af_window_leak_ratio")->valid);
    CHECK(find_metric(&result, "af_window_leak_ratio")->a_value > 0.199 &&
          find_metric(&result, "af_window_leak_ratio")->a_value < 0.201);
    CHECK(find_metric(&result, "af_window_leak_ratio")->b_value > 0.499 &&
          find_metric(&result, "af_window_leak_ratio")->b_value < 0.501);
}

static void test_wrong_window_and_config_mismatch(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[3], 120.0, 200.0, 9.0, 10.0, 1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "wrong_window:target_outside_window:arm=B");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(find_metric(&result, "af_window_peak_ratio")->valid == false);

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[1], 200.0, 200.0, 5.0, 10.0, 4.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_config:start_ge_end:arm=A");

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[3], 0.0, 210.0, 9.0, 10.0, 1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "window_config_mismatch");
}

static void test_invalid_window_stats(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 9.0, 0.0, 1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_stats:total_peak_nonpositive");

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 12.0, 10.0, 1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_stats:in_peak_exceeds_total_peak");

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[1], 0.0, 200.0, 5.0, 10.0, -1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_stats:out_energy_negative");

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[1], 0.0, 200.0, 5.0, 10.0, 4.0, 0.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_stats:total_energy_nonpositive");

    build_valid_fixture(&fx);
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 9.0, 10.0, 11.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_window_stats:out_energy_exceeds_total_energy");
}

static void test_missing_reference_variants(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.reference_count = 0u;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_reference:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "no_distance_ref");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_present:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    fx.doc.references[0].missing_reason[0] = '\0';
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "reference_missing_reason_required");

    build_valid_fixture(&fx);
    fx.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "stale_ref");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_valid:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_independent:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].has_value = false;
    fx.doc.references[0].unit[0] = '\0';
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_value_missing:af_target");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "diopters");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_unit_mismatch:af_target");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "occluded");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_declared_missing:af_target");
}

static void test_events_and_alignment(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].kind, sizeof(fx.doc.events[0].kind), "settle");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_perturbation_event");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_perturbation_event");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].arm, sizeof(fx.doc.events[0].arm), "A");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_perturbation_event");

    build_valid_fixture(&fx);
    add_event(&fx.doc, "disturb_second", "stimulus", 2000.0, "both");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "ambiguous_perturbation_event");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    build_valid_fixture(&fx);
    fx.frames[1].time_ms = 1200.0;
    fx.frames[3].time_ms = 1200.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_window_row:arm=A");
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_frames:arm=A");

    /* Same frame_index but B outside tolerance must not align by frame number. */
    build_valid_fixture(&fx);
    fx.frames[1].frame_index = 3u;
    fx.frames[3].frame_index = 3u;
    fx.frames[3].time_ms = 1200.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_window_row:arm=B");

    /* Exact boundary and zero tolerance. */
    build_valid_fixture(&fx);
    fx.frames[1].time_ms = 1100.0;
    fx.frames[3].time_ms = 1100.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    fx.frames[1].time_ms = 1000.0;
    fx.frames[3].time_ms = 1000.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    fx.frames[1].time_ms = 1000.0;
    fx.frames[3].time_ms = 1000.001;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_window_row:arm=B");
}

static void test_missing_values_and_columns(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    /* Rename a required column out of the declared observation set. */
    copy_str(fx.doc.values[0].name, sizeof(fx.doc.values[0].name), "unused_column");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value_column:af_window_start_steps");

    build_valid_fixture(&fx);
    fx.frames[3].value_valid[column_index(&fx.doc, "af_window_total_energy")] = false;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value:af_window_total_energy:arm=B");

    build_valid_fixture(&fx);
    copy_str(fx.frames[3].missing_fields, sizeof(fx.frames[3].missing_fields), "af_window_in_peak");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_fields:");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_valid_fixture(&fx);
    fx.frames[0].reference_valid = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    fx.frames[0].reference_independent = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    copy_str(fx.frames[2].reference_missing, sizeof(fx.frames[2].reference_missing), "target_occluded");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_missing");

    /* Pre-event row missing observation values is not used for response metrics. */
    build_valid_fixture(&fx);
    fx.frames[0].value_valid[column_index(&fx.doc, "af_window_start_steps")] = false;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_stable_not_proof(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    size_t i;

    build_valid_fixture(&fx);
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    set_window_values(&fx, &fx.frames[3], 120.0, 200.0, 9.0, 10.0, 1.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "wrong_window");
    CHECK(result.controlled_ab != ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    fx.doc.reference_count = 0u;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_reference:af_target");

    build_valid_fixture(&fx);
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    fx.frames[3].time_ms = 1075.0;
    set_window_values(&fx, &fx.frames[3], 0.0, 200.0, 5.0, 10.0, 4.0, 10.0);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
}

static void test_hardware_evidence(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    size_t i;

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_evidence_confirmed");

    build_valid_fixture(&fx);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "provenance_not_device_record");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_a.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_field");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'B') {
            fx.frames[i].effective = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_not_confirmed");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_a.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'A') {
            fx.frames[i].readback_ok = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_contradiction");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    copy_str(fx.doc.arm_a.config_applied, sizeof(fx.doc.arm_a.config_applied), "af_window=other");
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'A') {
            copy_str(fx.frames[i].config_applied, sizeof(fx.frames[i].config_applied), "af_window=other");
        }
    }
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "config_readback!=config_applied");

    build_valid_fixture(&fx);
    copy_str(fx.frames[3].config_requested, sizeof(fx.frames[3].config_requested), "af_window=conflict");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_config_conflict");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "log_format_invalid");
}

static void test_log_format_violations(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.module = ISP_EVAL_TRACE_MODULE_AF_QUERY;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "module_mismatch");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_valid_fixture(&fx);
    fx.doc.trace_schema = 3u;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_trace_schema");

    build_valid_fixture(&fx);
    copy_str(fx.doc.time_basis, sizeof(fx.doc.time_basis), "absolute_ms");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_time_basis");

    build_valid_fixture(&fx);
    fx.doc.scene[0] = '\0';
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_trace_metadata");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].arm, sizeof(fx.doc.events[0].arm), "C");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_arm");

    build_valid_fixture(&fx);
    copy_str(fx.frames[2].device, sizeof(fx.frames[2].device), "other_device");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_metadata_mismatch");

    build_valid_fixture(&fx);
    fx.frames[3].frame_index = fx.frames[2].frame_index;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_frame");

    build_valid_fixture(&fx);
    fx.frames[1].time_ms = 850.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_time_order_invalid");

    build_valid_fixture(&fx);
    fx.frames[0].time_valid = false;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_time");

    build_valid_fixture(&fx);
    fx.frames[0].values[2] = 1.0 / 0.0;
    fx.frames[0].value_valid[2] = true;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_value_not_finite");

    build_valid_fixture(&fx);
    copy_str(fx.frames[0].event_id, sizeof(fx.frames[0].event_id), "no_such_event");
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_event_unknown");

    build_valid_fixture(&fx);
    copy_str(fx.frames[1].event_id, sizeof(fx.frames[1].event_id), "disturb");
    copy_str(fx.frames[1].event_kind, sizeof(fx.frames[1].event_kind), "settle");
    fx.frames[1].event_time_valid = true;
    fx.frames[1].event_time_ms = 1000.0;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_event_kind_mismatch");

    build_valid_fixture(&fx);
    fx.doc.arm_b.config_readback[0] = '\0';
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_arm_config");

    build_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].unit[0] = '\0';
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_reference_unit");

    build_valid_fixture(&fx);
    copy_str(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), fx.doc.values[0].name);
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_value_column");

    build_valid_fixture(&fx);
    fx.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_state_conflict");

    build_valid_fixture(&fx);
    fx.frames[0].perturbation = (isp_eval_trace_tri_state)99;
    CHECK(isp_eval_trace_eval_af_window(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_tri_state");
}

static void test_empty_frames_and_api(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    isp_eval_status status;

    base_init(&fx);
    fx.doc.frames = NULL;
    fx.doc.frame_count = 0u;
    status = isp_eval_trace_eval_af_window(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_window_row");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_frames");
    CHECK(result.metric_count == 3u);

    status = isp_eval_trace_eval_af_window(&fx.doc, NULL, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    status = isp_eval_trace_eval_af_window(NULL, &result, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(result.metric_count == 0u);
}

int main(void)
{
    test_positive_improved_synthetic();
    test_no_change_and_worse();
    test_side_effect_leak_cost();
    test_wrong_window_and_config_mismatch();
    test_invalid_window_stats();
    test_missing_reference_variants();
    test_events_and_alignment();
    test_missing_values_and_columns();
    test_stable_not_proof();
    test_hardware_evidence();
    test_log_format_violations();
    test_empty_frames_and_api();
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace af_window test: %d/%d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace af_window test: %d checks passed\n", g_checks);
    return 0;
}
