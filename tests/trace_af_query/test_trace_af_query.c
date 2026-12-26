/*
 * In-memory self-tests for A07 af_query trace evaluator.
 * No files, no IO, no device: pure struct fixtures exercising positive,
 * negative, no-change, side-effect cost, evidence gaps, contradictions,
 * boundary and log-format cases.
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

static const char *const VALUE_NAMES[4] = {"af_query_request_ms", "af_query_response_ms",
                                           "af_position_reported_steps", "af_motor_position_steps"};
static const char *const VALUE_UNITS[4] = {"ms", "ms", "steps", "steps"};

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
                          double value, const char *unit, const char *expected, const char *missing_reason,
                          bool has_time, double time_ms)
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
    ref->has_time_ms = has_time;
    ref->time_ms = time_ms;
    ++doc->reference_count;
}

static void base_init(fixture *fx)
{
    isp_eval_trace_document *doc = &fx->doc;

    memset(fx, 0, sizeof(*fx));
    doc->trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    doc->module = ISP_EVAL_TRACE_MODULE_AF_QUERY;
    copy_str(doc->trace_id, sizeof(doc->trace_id), "trace_af_query_test");
    copy_str(doc->source, sizeof(doc->source), "synthetic_af_query/logs");
    copy_str(doc->device, sizeof(doc->device), "af-device-fw-0.1");
    copy_str(doc->scene, sizeof(doc->scene), "af_target_query_plan");
    copy_str(doc->provenance, sizeof(doc->provenance), "synthetic_selfcheck");
    copy_str(doc->time_basis, sizeof(doc->time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    doc->sync_tolerance_ms = 100u;
    copy_str(doc->frames_csv, sizeof(doc->frames_csv), "frames.csv");
    copy_str(doc->description, sizeof(doc->description), "in-memory af_query test fixture");
    set_arm(&doc->arm_a, "af=query_a", "af=query_a", "af=query_a", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    set_arm(&doc->arm_b, "af=query_b", "af=query_b", "af=query_b", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    add_values(doc, VALUE_NAMES, VALUE_UNITS, 4u);
    add_event(doc, "query_after_target", "query", 1000.0, "both");
    add_reference(doc, "af_target", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/af_target_distance_2m", true, 100.0, "steps",
                  "target_distance=2m", "", false, 0.0);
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

static void set_query_values(const fixture *fx, isp_eval_trace_frame *frame, double request_ms,
                             double response_ms, double reported_steps, double actual_steps)
{
    set_value(fx, frame, "af_query_request_ms", request_ms);
    set_value(fx, frame, "af_query_response_ms", response_ms);
    set_value(fx, frame, "af_position_reported_steps", reported_steps);
    set_value(fx, frame, "af_motor_position_steps", actual_steps);
}

static void build_valid_fixture(fixture *fx)
{
    isp_eval_trace_frame *frame;

    base_init(fx);
    frame = add_frame(fx, 'A', 0u, 950.0);
    set_query_values(fx, frame, 900.0, 1000.0, 104.0, 100.0);
    frame = add_frame(fx, 'A', 1u, 1050.0);
    set_query_values(fx, frame, 950.0, 1050.0, 104.0, 100.0);
    frame = add_frame(fx, 'B', 7u, 950.0);
    set_query_values(fx, frame, 900.0, 950.0, 101.0, 100.0);
    frame = add_frame(fx, 'B', 8u, 1050.0);
    set_query_values(fx, frame, 900.0, 950.0, 101.0, 100.0);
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
    const isp_eval_metric_result *m_latency;
    const isp_eval_metric_result *m_error;
    const isp_eval_metric_result *m_moves;
    isp_eval_status status;

    build_valid_fixture(&fx);
    memset(&result, 0, sizeof(result));
    status = isp_eval_trace_eval_af_query(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_TRACE_MODULE_AF_QUERY);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "valid");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "improved");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "synthetic");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_clean");
    CHECK(result.metric_count == 3u);
    m_latency = find_metric(&result, "af_query_latency_ms");
    m_error = find_metric(&result, "af_position_report_error");
    m_moves = find_metric(&result, "af_unexpected_move_count");
    CHECK(m_latency != NULL && m_latency->valid);
    CHECK(m_error != NULL && m_error->valid);
    CHECK(m_moves != NULL && m_moves->valid);
    if (m_latency != NULL && m_error != NULL && m_moves != NULL) {
        CHECK(m_latency->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m_latency->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m_latency->unit, "ms") == 0);
        CHECK(m_error->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(strcmp(m_error->unit, "steps") == 0);
        CHECK(m_moves->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(strcmp(m_moves->unit, "count") == 0);
        CHECK(m_latency->a_value == 100.0 && m_latency->b_value == 50.0);
        CHECK(m_error->a_value == 4.0 && m_error->b_value == 1.0);
        CHECK(m_moves->a_value == 0.0 && m_moves->b_value == 0.0);
    }
}

static void test_no_change_and_worse(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    isp_eval_trace_frame *frame;

    build_valid_fixture(&fx);
    /* Make B identical to A. */
    set_query_values(&fx, &fx.frames[2], 900.0, 1000.0, 104.0, 100.0);
    set_query_values(&fx, &fx.frames[3], 950.0, 1050.0, 104.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "no_significant_change");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    build_valid_fixture(&fx);
    /* B fails to converge to target and reports worse position. */
    set_query_values(&fx, &fx.frames[0], 900.0, 900.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[1], 900.0, 900.0, 100.0, 100.0);
    frame = &fx.frames[2];
    set_query_values(&fx, frame, 900.0, 1300.0, 120.0, 100.0);
    frame = &fx.frames[3];
    set_query_values(&fx, frame, 900.0, 1300.0, 120.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "worse");
}

static void test_positive_report_error_only(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_query_values(&fx, &fx.frames[0], 900.0, 950.0, 115.0, 100.0);
    set_query_values(&fx, &fx.frames[1], 900.0, 950.0, 115.0, 100.0);
    set_query_values(&fx, &fx.frames[2], 900.0, 950.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[3], 900.0, 950.0, 100.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "af_position_report_error");
    CHECK(find_metric(&result, "af_position_report_error")->a_value == 15.0);
    CHECK(find_metric(&result, "af_position_report_error")->b_value == 0.0);
}

static void test_multiple_aligned_means(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    isp_eval_trace_frame *frame;

    base_init(&fx);
    add_event(&fx.doc, "query_second", "query", 2000.0, "both");
    frame = add_frame(&fx, 'A', 0u, 1000.0);
    set_query_values(&fx, frame, 900.0, 1000.0, 104.0, 100.0);
    frame = add_frame(&fx, 'A', 1u, 2000.0);
    set_query_values(&fx, frame, 1800.0, 2000.0, 106.0, 100.0);
    frame = add_frame(&fx, 'B', 0u, 1000.0);
    set_query_values(&fx, frame, 900.0, 950.0, 102.0, 100.0);
    frame = add_frame(&fx, 'B', 1u, 2000.0);
    set_query_values(&fx, frame, 1800.0, 1900.0, 100.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(find_metric(&result, "af_query_latency_ms")->a_value == 150.0);
    CHECK(find_metric(&result, "af_query_latency_ms")->b_value == 75.0);
    CHECK(find_metric(&result, "af_position_report_error")->a_value == 5.0);
    CHECK(find_metric(&result, "af_position_report_error")->b_value == 1.0);
}

static void test_side_effect_cost_and_justified_move(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    isp_eval_trace_frame *frame;

    base_init(&fx);
    add_event(&fx.doc, "query_second", "query", 2000.0, "both");
    frame = add_frame(&fx, 'A', 0u, 1000.0);
    set_query_values(&fx, frame, 900.0, 1000.0, 104.0, 100.0);
    frame = add_frame(&fx, 'A', 1u, 2000.0);
    set_query_values(&fx, frame, 1800.0, 2000.0, 104.0, 100.0);
    frame = add_frame(&fx, 'B', 0u, 1000.0);
    set_query_values(&fx, frame, 900.0, 950.0, 101.0, 100.0);
    frame = add_frame(&fx, 'B', 1u, 1500.0);
    set_query_values(&fx, frame, 0.0, 0.0, 0.0, 105.0);
    frame->value_valid[column_index(&fx.doc, "af_query_request_ms")] = false;
    frame->value_valid[column_index(&fx.doc, "af_query_response_ms")] = false;
    frame->value_valid[column_index(&fx.doc, "af_position_reported_steps")] = false;
    frame = add_frame(&fx, 'B', 2u, 2000.0);
    set_query_values(&fx, frame, 1800.0, 1850.0, 101.0, 100.0);

    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_cost");
    CHECK(find_metric(&result, "af_unexpected_move_count")->a_value == 0.0);
    CHECK(find_metric(&result, "af_unexpected_move_count")->b_value == 2.0);

    /* A perturbation event between the two B samples justifies the movement. */
    add_event(&fx.doc, "scene_disturb", "perturbation", 1500.0, "both");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(find_metric(&result, "af_unexpected_move_count")->b_value == 0.0);
}

static void test_missing_reference_variants(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.reference_count = 0u;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_reference:af_target");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(find_metric(&result, "af_query_latency_ms")->valid == false);

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "target_blocked");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_present:af_target");
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "target_blocked");

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    fx.doc.references[0].missing_reason[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "reference_missing_reason_required");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "log_format_invalid");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(find_metric(&result, "af_query_latency_ms")->valid == false);
    CHECK_STR_CONTAINS(find_metric(&result, "af_query_latency_ms")->invalid_reason, "log_format_invalid");

    build_valid_fixture(&fx);
    fx.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "blurred");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_valid:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_independent:af_target");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "occluded");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_declared_missing:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].has_value = false;
    fx.doc.references[0].unit[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_value_missing:af_target");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "mm");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_unit_mismatch:af_target");
}

static void test_events_and_alignment(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.events[0].kind[0] = '\0';
    copy_str(fx.doc.events[0].kind, sizeof(fx.doc.events[0].kind), "perturbation");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_query_event");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_frames");

    /* Same frame_index for A/B but A time outside tolerance -> unverified. */
    build_valid_fixture(&fx);
    fx.frames[0].time_ms = 1200.0;
    fx.frames[1].time_ms = 1300.0;
    fx.frames[2].frame_index = 0u;
    fx.frames[3].frame_index = 1u;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_query_frame:arm=A");

    /* Exact boundary and zero tolerance. */
    build_valid_fixture(&fx);
    fx.frames[0].time_ms = 900.0;
    fx.frames[1].time_ms = 1100.0;
    fx.frames[2].time_ms = 900.0;
    fx.frames[3].time_ms = 1100.0;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    fx.frames[0].time_ms = 1000.0;
    fx.frames[1].time_ms = 1000.0;
    fx.frames[2].time_ms = 1000.0;
    fx.frames[3].time_ms = 1000.0;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    fx.frames[0].time_ms = 1000.0;
    fx.frames[1].time_ms = 1000.0;
    fx.frames[2].time_ms = 1000.001;
    fx.frames[3].time_ms = 1000.001;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_query_frame:arm=B");
}

static void test_missing_values_and_fields(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    /* Drop af_query_request_ms column declaration and clear value indices. */
    fx.doc.value_count = 3u;
    copy_str(fx.doc.values[0].name, sizeof(fx.doc.values[0].name), "af_query_response_ms");
    copy_str(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), "af_position_reported_steps");
    copy_str(fx.doc.values[2].name, sizeof(fx.doc.values[2].name), "af_motor_position_steps");
    {
        size_t i;
        size_t j;
        for (i = 0u; i < fx.frame_count; ++i) {
            isp_eval_trace_frame *frame = &fx.frames[i];
            double saved[4];
            bool saved_valid[4];
            for (j = 0u; j < 4u; ++j) {
                saved[j] = frame->values[j];
                saved_valid[j] = frame->value_valid[j];
            }
            memset(frame->values, 0, sizeof(frame->values));
            memset(frame->value_valid, 0, sizeof(frame->value_valid));
            frame->value_valid[0] = saved_valid[1];
            frame->values[0] = saved[1];
            frame->value_valid[1] = saved_valid[2];
            frame->values[1] = saved[2];
            frame->value_valid[2] = saved_valid[3];
            frame->values[2] = saved[3];
        }
    }
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value_column:af_query_request_ms");

    build_valid_fixture(&fx);
    fx.frames[2].value_valid[column_index(&fx.doc, "af_query_request_ms")] = false;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value:af_query_request_ms:arm=B");

    build_valid_fixture(&fx);
    copy_str(fx.frames[3].missing_fields, sizeof(fx.frames[3].missing_fields),
             "af_position_reported_steps;af_motor_position_steps");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_fields:");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_valid_fixture(&fx);
    fx.frames[2].reference_valid = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    fx.frames[2].reference_present = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    copy_str(fx.frames[0].reference_missing, sizeof(fx.frames[0].reference_missing), "target_occluded");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_missing");
}

static void test_invalid_timing(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_query_values(&fx, &fx.frames[2], 1000.0, 900.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[3], 1000.0, 900.0, 100.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_timing:response_before_request:arm=B");
    CHECK(find_metric(&result, "af_query_latency_ms")->valid == false);

    /* Zero latency is valid timing. */
    build_valid_fixture(&fx);
    set_query_values(&fx, &fx.frames[0], 1000.0, 1000.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[1], 1000.0, 1000.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[2], 1000.0, 1000.0, 100.0, 100.0);
    set_query_values(&fx, &fx.frames[3], 1000.0, 1000.0, 100.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(find_metric(&result, "af_query_latency_ms")->valid);
    CHECK(find_metric(&result, "af_query_latency_ms")->a_value == 0.0);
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
    /* B reports target while actual motor is far from target: stable claim false. */
    set_query_values(&fx, &fx.frames[2], 900.0, 950.0, 100.0, 112.0);
    set_query_values(&fx, &fx.frames[3], 900.0, 950.0, 100.0, 112.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "stable_flag_contradicted_by_actual_position");
    CHECK(result.controlled_ab != ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* stable=yes alone without actual position is missing evidence. */
    build_valid_fixture(&fx);
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    fx.frames[2].value_valid[column_index(&fx.doc, "af_motor_position_steps")] = false;
    fx.frames[3].value_valid[column_index(&fx.doc, "af_motor_position_steps")] = false;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value:af_motor_position_steps:arm=B");

    /* Identical data with stable=yes is still no change, never improved. */
    build_valid_fixture(&fx);
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    set_query_values(&fx, &fx.frames[2], 900.0, 1000.0, 104.0, 100.0);
    set_query_values(&fx, &fx.frames[3], 950.0, 1050.0, 104.0, 100.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    /* Actual not locked without stable claim is still unverified. */
    build_valid_fixture(&fx);
    set_query_values(&fx, &fx.frames[2], 900.0, 950.0, 120.0, 120.0);
    set_query_values(&fx, &fx.frames[3], 900.0, 950.0, 120.0, 120.0);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "not_locked:arm=B");
}

static void test_hardware_evidence(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    size_t i;

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_evidence_confirmed");

    /* Synthetic provenance can never confirm hardware even with complete fields. */
    build_valid_fixture(&fx);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "provenance_not_device_record");

    /* readback_ok=yes/stable=yes alone, effective=unknown -> unverified. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_a.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < fx.frame_count; ++i) {
        fx.frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
        fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_field");
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "effective=unknown");

    /* Explicit non-execution -> not_confirmed. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'B') {
            fx.frames[i].effective = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_not_confirmed");

    /* effective=yes with readback_ok=no -> contradicted. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'B') {
            fx.frames[i].readback_ok = ISP_EVAL_TRACE_TRI_NO;
        }
    }
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_contradiction");

    /* readback != applied with effective=yes -> contradicted. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    copy_str(fx.doc.arm_b.config_applied, sizeof(fx.doc.arm_b.config_applied), "af=other");
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'B') {
            copy_str(fx.frames[i].config_applied, sizeof(fx.frames[i].config_applied), "af=other");
        }
    }
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "config_readback!=config_applied");

    /* Frame config conflicting with manifest arm is a log-format violation. */
    build_valid_fixture(&fx);
    copy_str(fx.frames[2].config_applied, sizeof(fx.frames[2].config_applied), "af=conflict");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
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
    fx.doc.module = ISP_EVAL_TRACE_MODULE_AF_WINDOW;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "module_mismatch");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_valid_fixture(&fx);
    fx.doc.trace_schema = 2u;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_trace_schema");

    build_valid_fixture(&fx);
    copy_str(fx.doc.time_basis, sizeof(fx.doc.time_basis), "frame_index");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_time_basis");

    build_valid_fixture(&fx);
    fx.doc.source[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_trace_metadata");

    build_valid_fixture(&fx);
    fx.doc.events[0].kind[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_kind");

    build_valid_fixture(&fx);
    fx.doc.events[0].time_valid = false;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_time");

    build_valid_fixture(&fx);
    copy_str(fx.frames[2].source, sizeof(fx.frames[2].source), "other_source");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_metadata_mismatch");

    build_valid_fixture(&fx);
    fx.frames[0].arm = '?';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_arm");

    build_valid_fixture(&fx);
    fx.frames[1].frame_index = fx.frames[0].frame_index;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_frame");

    build_valid_fixture(&fx);
    fx.frames[1].time_ms = 800.0;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_time_order_invalid");

    build_valid_fixture(&fx);
    fx.frames[0].time_valid = false;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_time");

    build_valid_fixture(&fx);
    fx.frames[0].values[0] = 0.0 / 0.0;
    fx.frames[0].value_valid[0] = true;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_value_not_finite");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].id, sizeof(fx.doc.events[0].id), "q");
    add_event(&fx.doc, "q", "query", 1500.0, "both");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_event_id");

    build_valid_fixture(&fx);
    copy_str(fx.frames[0].event_id, sizeof(fx.frames[0].event_id), "missing_event");
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_event_unknown");

    build_valid_fixture(&fx);
    copy_str(fx.frames[0].event_id, sizeof(fx.frames[0].event_id), "query_after_target");
    fx.frames[0].event_time_valid = false;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_event_time_mismatch");

    build_valid_fixture(&fx);
    fx.doc.arm_a.config_requested[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_arm_config");

    build_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].unit[0] = '\0';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_reference_unit");

    build_valid_fixture(&fx);
    copy_str(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), fx.doc.values[0].name);
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_value_column");

    build_valid_fixture(&fx);
    fx.doc.events[0].arm[0] = 'C';
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_arm");

    build_valid_fixture(&fx);
    fx.frames[0].stable = (isp_eval_trace_tri_state)77;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_tri_state");

    build_valid_fixture(&fx);
    fx.frames[2].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_query(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_state_conflict");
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
    status = isp_eval_trace_eval_af_query(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_query_frame");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_frames");
    CHECK(result.metric_count == 3u);

    status = isp_eval_trace_eval_af_query(&fx.doc, NULL, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    status = isp_eval_trace_eval_af_query(NULL, &result, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(result.metric_count == 0u);
}

int main(void)
{
    test_positive_improved_synthetic();
    test_no_change_and_worse();
    test_positive_report_error_only();
    test_multiple_aligned_means();
    test_side_effect_cost_and_justified_move();
    test_missing_reference_variants();
    test_events_and_alignment();
    test_missing_values_and_fields();
    test_invalid_timing();
    test_stable_not_proof();
    test_hardware_evidence();
    test_log_format_violations();
    test_empty_frames_and_api();
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace af_query test: %d/%d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace af_query test: %d checks passed\n", g_checks);
    return 0;
}
