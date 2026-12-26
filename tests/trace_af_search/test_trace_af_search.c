/*
 * In-memory self-tests for A09 af_search trace evaluator.
 * No files, no IO, no device: pure struct fixtures exercising positive,
 * negative, no-change, hunting/loss-of-lock cost, convergence, near/far
 * reference/event variants, alignment, missing evidence, stable self-proof,
 * hardware evidence, log format and boundary cases.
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

#define MAX_TEST_FRAMES 24u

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
    static const char *const names[1] = {"af_motor_position_steps"};
    static const char *const units[1] = {"steps"};

    memset(fx, 0, sizeof(*fx));
    doc->trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    doc->module = ISP_EVAL_TRACE_MODULE_AF_SEARCH;
    copy_str(doc->trace_id, sizeof(doc->trace_id), "trace_af_search_test");
    copy_str(doc->source, sizeof(doc->source), "synthetic_af_search/logs");
    copy_str(doc->device, sizeof(doc->device), "af-device-fw-0.3");
    copy_str(doc->scene, sizeof(doc->scene), "af_near_far_search_plan");
    copy_str(doc->provenance, sizeof(doc->provenance), "synthetic_selfcheck");
    copy_str(doc->time_basis, sizeof(doc->time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    doc->sync_tolerance_ms = 100u;
    copy_str(doc->frames_csv, sizeof(doc->frames_csv), "frames.csv");
    copy_str(doc->description, sizeof(doc->description), "in-memory af_search test fixture");
    set_arm(&doc->arm_a, "af=search_legacy", "af=search_legacy", "af=search_legacy", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    set_arm(&doc->arm_b, "af=search_new", "af=search_new", "af=search_new", ISP_EVAL_TRACE_TRI_YES,
            ISP_EVAL_TRACE_TRI_YES);
    add_values(doc, names, units, 1u);
    add_event(doc, "near_target", "perturbation", 1000.0, "both");
    add_event(doc, "far_target", "perturbation", 3000.0, "both");
    add_reference(doc, "af_target", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/af_near_far_target", false, 0.0, "",
                  "near_steps=100;far_steps=400", "");
}

static isp_eval_trace_frame *add_frame(fixture *fx, char arm, unsigned long long frame_index, double time_ms,
                                       double position_steps)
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
    frame->value_valid[0] = true;
    frame->values[0] = position_steps;
    ++fx->frame_count;
    doc->frames = fx->frames;
    doc->frame_count = fx->frame_count;
    return frame;
}

static void build_base_arms(fixture *fx)
{
    /* Arm A: slower near/far convergence with residual 1 step; arm B: immediate exact lock. */
    add_frame(fx, 'A', 0u, 1000.0, 0.0);
    add_frame(fx, 'A', 1u, 1100.0, 101.0);
    add_frame(fx, 'A', 2u, 1200.0, 101.0);
    add_frame(fx, 'A', 3u, 3000.0, 101.0);
    add_frame(fx, 'A', 4u, 3200.0, 399.0);
    add_frame(fx, 'A', 5u, 3300.0, 399.0);
    add_frame(fx, 'B', 10u, 1000.0, 100.0);
    add_frame(fx, 'B', 11u, 1100.0, 100.0);
    add_frame(fx, 'B', 12u, 3000.0, 400.0);
    add_frame(fx, 'B', 13u, 3100.0, 400.0);
}

static void build_valid_fixture(fixture *fx)
{
    base_init(fx);
    build_base_arms(fx);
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

static void set_all_stable(fixture *fx)
{
    size_t i;

    for (i = 0u; i < fx->frame_count; ++i) {
        fx->frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
    }
}

static void test_positive_improved_synthetic(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *m_time;
    const isp_eval_metric_result *m_error;
    const isp_eval_metric_result *m_hunting;
    isp_eval_status status;

    build_valid_fixture(&fx);
    memset(&result, 0, sizeof(result));
    status = isp_eval_trace_eval_af_search(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_TRACE_MODULE_AF_SEARCH);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "improved");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "provenance_not_device_record");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_clean");
    CHECK(result.metric_count == 3u);
    m_time = find_metric(&result, "af_focus_time_ms");
    m_error = find_metric(&result, "af_focus_error");
    m_hunting = find_metric(&result, "af_hunting_count");
    CHECK(m_time != NULL && m_time->valid);
    CHECK(m_error != NULL && m_error->valid);
    CHECK(m_hunting != NULL && m_hunting->valid);
    if (m_time != NULL && m_error != NULL && m_hunting != NULL) {
        CHECK(m_time->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m_time->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m_time->unit, "ms") == 0);
        CHECK(m_error->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m_error->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m_error->unit, "steps") == 0);
        CHECK(m_hunting->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(strcmp(m_hunting->unit, "count") == 0);
        CHECK(m_time->a_value == 200.0 && m_time->b_value == 0.0);
        CHECK(m_error->a_value == 1.0 && m_error->b_value == 0.0);
        CHECK(m_hunting->a_value == 0.0 && m_hunting->b_value == 0.0);
    }
}

static void test_no_change_and_worse(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    /* Identical arms. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 0.0);
    add_frame(&fx, 'B', 11u, 1100.0, 101.0);
    add_frame(&fx, 'B', 12u, 1200.0, 101.0);
    add_frame(&fx, 'B', 13u, 3000.0, 101.0);
    add_frame(&fx, 'B', 14u, 3200.0, 399.0);
    add_frame(&fx, 'B', 15u, 3300.0, 399.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "no_significant_change");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* B slower convergence and larger residual. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 0.0);
    add_frame(&fx, 'B', 11u, 1500.0, 100.0);
    add_frame(&fx, 'B', 12u, 3000.0, 0.0);
    add_frame(&fx, 'B', 13u, 3500.0, 398.0);
    add_frame(&fx, 'B', 14u, 3600.0, 398.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "worse");
}

static void test_hunting_cost_and_loss_of_lock(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    /* A slow (400ms near); B faster but oscillates and loses lock -> cost. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1400.0, 101.0);
    add_frame(&fx, 'A', 2u, 1500.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 0.0);
    add_frame(&fx, 'B', 11u, 1030.0, 100.0);
    add_frame(&fx, 'B', 12u, 1040.0, 60.0);
    add_frame(&fx, 'B', 13u, 1050.0, 100.0);
    add_frame(&fx, 'B', 14u, 3000.0, 400.0);
    add_frame(&fx, 'B', 15u, 3100.0, 400.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK_STR_CONTAINS(result.side_effect_note, "side_effect_cost");
    CHECK(find_metric(&result, "af_hunting_count")->b_value == 3.0);
    CHECK(find_metric(&result, "af_focus_time_ms")->a_value == 400.0);
    CHECK(find_metric(&result, "af_focus_time_ms")->b_value == 50.0);

    /* B locks then loses lock at the end and never re-converges -> unverified. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 100.0);
    add_frame(&fx, 'B', 11u, 1100.0, 100.0);
    add_frame(&fx, 'B', 12u, 2000.0, 50.0);
    add_frame(&fx, 'B', 13u, 3000.0, 400.0);
    add_frame(&fx, 'B', 14u, 3100.0, 400.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "not_converged:arm=B:phase=near");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(find_metric(&result, "af_focus_time_ms")->valid == false);

    /* Transient lock then unlock then relock: convergence at final lock, hunting counts both. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 100.0);
    add_frame(&fx, 'B', 11u, 1100.0, 50.0);
    add_frame(&fx, 'B', 12u, 1200.0, 100.0);
    add_frame(&fx, 'B', 13u, 1300.0, 100.0);
    add_frame(&fx, 'B', 14u, 3000.0, 400.0);
    add_frame(&fx, 'B', 15u, 3100.0, 400.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "af_focus_error");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(find_metric(&result, "af_hunting_count")->b_value == 2.0);
    CHECK(find_metric(&result, "af_focus_time_ms")->a_value == 200.0);
    CHECK(find_metric(&result, "af_focus_time_ms")->b_value == 200.0);
}

static void test_near_far_reference_variants(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.reference_count = 0u;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_reference:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "no_near_far_ref");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_present:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    fx.doc.references[0].missing_reason[0] = '\0';
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "reference_missing_reason_required");

    build_valid_fixture(&fx);
    fx.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_str(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "stale");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_valid:af_target");

    build_valid_fixture(&fx);
    fx.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_independent:af_target");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "near_steps=100");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_near_far_reference:expected_partial_near_far_keys");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "near_steps=100;far_steps=100");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_near_far_reference:identical_near_far_steps");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_near_far_reference:af_target_near");

    /* Separate near/far reference sections are accepted as alternate encoding. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "");
    add_reference(&fx.doc, "af_target_near", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/near_target", true, 100.0, "steps", "", "");
    add_reference(&fx.doc, "af_target_far", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/far_target", true, 400.0, "steps", "", "");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(find_metric(&result, "af_focus_time_ms")->a_value == 200.0);

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "");
    add_reference(&fx.doc, "af_target_near", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/near_target", true, 100.0, "steps", "", "");
    add_reference(&fx.doc, "af_target_far", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_NO, "synthetic_reference/far_target", true, 400.0, "steps", "", "");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "reference_not_independent:af_target_far");

    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "near=100; far=400");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Partial expected keys can be completed by the primary reference value. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "near_steps=100");
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 400.0;
    copy_str(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "steps");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* One extra reference section can be completed by the primary reference value. */
    build_valid_fixture(&fx);
    copy_str(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected), "");
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 100.0;
    copy_str(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "steps");
    add_reference(&fx.doc, "af_target_far", "af_target", ISP_EVAL_TRACE_TRI_YES, ISP_EVAL_TRACE_TRI_YES,
                  ISP_EVAL_TRACE_TRI_YES, "synthetic_reference/far_target", true, 400.0, "steps", "", "");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_events_and_alignment(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].id, sizeof(fx.doc.events[0].id), "switch_target");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_near_far_event:phase=near");

    build_valid_fixture(&fx);
    add_event(&fx.doc, "far_target_again", "stimulus", 4000.0, "both");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "ambiguous_near_far_events:phase=far");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].id, sizeof(fx.doc.events[0].id), "near_far_switch");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "ambiguous_near_far_event");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].arm, sizeof(fx.doc.events[0].arm), "A");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_near_far_event:phase=near");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].kind, sizeof(fx.doc.events[0].kind), "settle");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_near_far_event:phase=near");

    build_valid_fixture(&fx);
    fx.doc.events[0].time_ms = 3000.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "invalid_timing:near_far_events_same_time");

    /* Phase start outside tolerance -> unverified. */
    build_valid_fixture(&fx);
    fx.frames[0].time_ms = 1200.0;
    fx.frames[1].time_ms = 1300.0;
    fx.frames[2].time_ms = 1400.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_phase_start:arm=A:phase=near");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "unaligned_phase_start");

    /* Frame-number coincidence: B rows with far frame indexes but before far event time. */
    build_valid_fixture(&fx);
    fx.frames[8].time_ms = 2900.0;
    fx.frames[8].frame_index = 3u;
    fx.frames[8].values[0] = 100.0;
    fx.frames[9].time_ms = 2950.0;
    fx.frames[9].frame_index = 4u;
    fx.frames[9].values[0] = 100.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_phase_frames:arm=B:phase=far");

    /* Exact tolerance boundary accepted. */
    build_valid_fixture(&fx);
    fx.frames[0].time_ms = 1100.0;
    fx.frames[1].time_ms = 1100.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    /* Zero tolerance accepts exact event-time phase starts. */
    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    build_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    fx.frames[6].time_ms = 1000.001;
    fx.frames[7].time_ms = 1000.001;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "unaligned_phase_start:arm=B:phase=near");
}

static void test_far_then_near_phase_order(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    base_init(&fx);
    fx.doc.events[0].time_ms = 3000.0; /* near later */
    fx.doc.events[1].time_ms = 1000.0; /* far earlier */
    add_frame(&fx, 'A', 0u, 1000.0, 400.0);
    add_frame(&fx, 'A', 1u, 1100.0, 400.0);
    add_frame(&fx, 'A', 2u, 3000.0, 50.0);
    add_frame(&fx, 'A', 3u, 3100.0, 100.0);
    add_frame(&fx, 'A', 4u, 3200.0, 100.0);
    add_frame(&fx, 'B', 10u, 1000.0, 400.0);
    add_frame(&fx, 'B', 11u, 1100.0, 400.0);
    add_frame(&fx, 'B', 12u, 3000.0, 100.0);
    add_frame(&fx, 'B', 13u, 3100.0, 100.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(find_metric(&result, "af_focus_time_ms")->a_value == 100.0);
    CHECK(find_metric(&result, "af_focus_time_ms")->b_value == 0.0);
}

static void test_missing_values_and_fields(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    copy_str(fx.doc.values[0].name, sizeof(fx.doc.values[0].name), "other_column");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value_column:af_motor_position_steps");

    build_valid_fixture(&fx);
    fx.frames[7].value_valid[0] = false;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_value:af_motor_position_steps:arm=B");

    /* Extra pre-phase frame missing motor position breaks side-effect evidence only. */
    base_init(&fx);
    {
        isp_eval_trace_frame *frame = add_frame(&fx, 'A', 20u, 900.0, 0.0);
        frame->value_valid[0] = false;
    }
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 100.0);
    add_frame(&fx, 'B', 11u, 1100.0, 100.0);
    add_frame(&fx, 'B', 12u, 3000.0, 400.0);
    add_frame(&fx, 'B', 13u, 3100.0, 400.0);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(find_metric(&result, "af_focus_time_ms")->valid);
    CHECK(find_metric(&result, "af_focus_error")->valid);
    CHECK(find_metric(&result, "af_hunting_count")->valid == false);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "side_effect_unmeasured");

    build_valid_fixture(&fx);
    copy_str(fx.frames[2].missing_fields, sizeof(fx.frames[2].missing_fields), "af_motor_position_steps");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_fields:");

    build_valid_fixture(&fx);
    fx.frames[6].reference_valid = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    fx.frames[6].reference_present = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_not_usable");

    build_valid_fixture(&fx);
    copy_str(fx.frames[6].reference_missing, sizeof(fx.frames[6].reference_missing), "target_occluded");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "frame_reference_missing");
}

static void test_stable_not_proof(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    set_all_stable(&fx);
    fx.frames[6].values[0] = 0.0;
    fx.frames[7].values[0] = 0.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "not_converged:arm=B:phase=near");

    /* Identical trajectories with stable=yes stay no_significant_change, never improved. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1100.0, 101.0);
    add_frame(&fx, 'A', 2u, 1200.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 0.0);
    add_frame(&fx, 'B', 11u, 1100.0, 101.0);
    add_frame(&fx, 'B', 12u, 1200.0, 101.0);
    add_frame(&fx, 'B', 13u, 3000.0, 101.0);
    add_frame(&fx, 'B', 14u, 3200.0, 399.0);
    add_frame(&fx, 'B', 15u, 3300.0, 399.0);
    set_all_stable(&fx);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    /* stable=yes does not erase hunting/loss-of-lock cost. */
    base_init(&fx);
    add_frame(&fx, 'A', 0u, 1000.0, 0.0);
    add_frame(&fx, 'A', 1u, 1400.0, 101.0);
    add_frame(&fx, 'A', 2u, 1500.0, 101.0);
    add_frame(&fx, 'A', 3u, 3000.0, 101.0);
    add_frame(&fx, 'A', 4u, 3200.0, 399.0);
    add_frame(&fx, 'A', 5u, 3300.0, 399.0);
    add_frame(&fx, 'B', 10u, 1000.0, 0.0);
    add_frame(&fx, 'B', 11u, 1030.0, 100.0);
    add_frame(&fx, 'B', 12u, 1040.0, 60.0);
    add_frame(&fx, 'B', 13u, 1050.0, 100.0);
    add_frame(&fx, 'B', 14u, 3000.0, 400.0);
    add_frame(&fx, 'B', 15u, 3100.0, 400.0);
    set_all_stable(&fx);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(find_metric(&result, "af_hunting_count")->b_value == 3.0);
}

static void test_hardware_evidence(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    size_t i;

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_evidence_confirmed");

    build_valid_fixture(&fx);
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "provenance_not_device_record");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.frames[7].value_valid[0] = false;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_motor_readback");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'B') {
            fx.frames[i].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
            fx.frames[i].stable = ISP_EVAL_TRACE_TRI_YES;
        }
    }
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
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
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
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
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "execution_contradiction");

    build_valid_fixture(&fx);
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    copy_str(fx.doc.arm_a.config_applied, sizeof(fx.doc.arm_a.config_applied), "af=search_other");
    for (i = 0u; i < fx.frame_count; ++i) {
        if (fx.frames[i].arm == 'A') {
            copy_str(fx.frames[i].config_applied, sizeof(fx.frames[i].config_applied), "af=search_other");
        }
    }
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "config_readback!=config_applied");

    build_valid_fixture(&fx);
    copy_str(fx.frames[7].config_requested, sizeof(fx.frames[7].config_requested), "af=conflict");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_config_conflict");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[0].id, sizeof(fx.doc.events[0].id), "other_event");
    copy_str(fx.doc.provenance, sizeof(fx.doc.provenance), "device_record");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_near_far_event");
}

static void test_log_format_violations(void)
{
    fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    build_valid_fixture(&fx);
    fx.doc.module = ISP_EVAL_TRACE_MODULE_AF_QUERY;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "module_mismatch");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    build_valid_fixture(&fx);
    fx.doc.trace_schema = 4u;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_trace_schema");

    build_valid_fixture(&fx);
    copy_str(fx.doc.time_basis, sizeof(fx.doc.time_basis), "frame_count");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "unsupported_time_basis");

    build_valid_fixture(&fx);
    fx.doc.provenance[0] = '\0';
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_trace_metadata");

    build_valid_fixture(&fx);
    fx.doc.events[0].time_valid = false;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_time");

    build_valid_fixture(&fx);
    copy_str(fx.doc.events[1].kind, sizeof(fx.doc.events[1].kind), "bogus");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_event_kind");

    build_valid_fixture(&fx);
    copy_str(fx.frames[3].scene, sizeof(fx.frames[3].scene), "other_scene");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_metadata_mismatch");

    build_valid_fixture(&fx);
    fx.frames[7].frame_index = fx.frames[6].frame_index;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_frame");

    build_valid_fixture(&fx);
    fx.frames[1].time_ms = 900.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_time_order_invalid");

    build_valid_fixture(&fx);
    fx.frames[0].values[0] = 0.0 / 0.0;
    fx.frames[0].value_valid[0] = true;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_value_not_finite");

    build_valid_fixture(&fx);
    copy_str(fx.frames[0].event_id, sizeof(fx.frames[0].event_id), "near_target");
    fx.frames[0].event_time_valid = true;
    fx.frames[0].event_time_ms = 2000.0;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_event_time_mismatch");

    build_valid_fixture(&fx);
    fx.doc.arm_a.config_readback[0] = '\0';
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "missing_arm_config");

    build_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].unit[0] = '\0';
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_reference_unit");

    build_valid_fixture(&fx);
    fx.doc.value_count = 2u;
    copy_str(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), "af_motor_position_steps");
    copy_str(fx.doc.values[1].unit, sizeof(fx.doc.values[1].unit), "steps");
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "duplicate_value_column");

    build_valid_fixture(&fx);
    fx.frames[0].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "frame_state_conflict");

    build_valid_fixture(&fx);
    fx.frames[0].arm = '?';
    CHECK(isp_eval_trace_eval_af_search(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK_STR_CONTAINS(result.log_format_reason, "invalid_frame_arm");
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
    status = isp_eval_trace_eval_af_search(&fx.doc, &result, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_CONTAINS(result.controlled_ab_reason, "missing_phase_frames");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_CONTAINS(result.hardware_evidence_reason, "missing_execution_frames");
    CHECK(result.metric_count == 3u);

    status = isp_eval_trace_eval_af_search(&fx.doc, NULL, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    status = isp_eval_trace_eval_af_search(NULL, &result, &err);
    CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(result.metric_count == 0u);
}

int main(void)
{
    test_positive_improved_synthetic();
    test_no_change_and_worse();
    test_hunting_cost_and_loss_of_lock();
    test_near_far_reference_variants();
    test_events_and_alignment();
    test_far_then_near_phase_order();
    test_missing_values_and_fields();
    test_stable_not_proof();
    test_hardware_evidence();
    test_log_format_violations();
    test_empty_frames_and_api();
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace af_search test: %d/%d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace af_search test: %d checks passed\n", g_checks);
    return 0;
}
