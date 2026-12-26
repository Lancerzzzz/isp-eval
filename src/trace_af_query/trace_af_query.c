/*
 * A07 AF query trace evaluator (trace schema 1, contract section 13.5).
 *
 * Pure C11, in-memory document evaluation only: no SDK, no device, no IO.
 * Separates three conclusions (log_format / controlled_ab / hardware_evidence)
 * and one side-effect axis; all default to UNVERIFIED/UNMEASURED.
 *
 * Scope: AF query latency and position-report error against an independent
 * af_target reference (target motor position in steps) plus an independent
 * motor position log; side effect counts unexpected motor moves. A reported
 * stable=yes flag is never treated as proof of lock.
 *
 * Definitions and empirical thresholds are frozen in docs/trace_af_query.md.
 */
#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/trace.h"
#include "isp_eval/types.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AFQ_EPS 1.0e-9
#define AFQ_LOCK_TOL_STEPS 2.0
#define AFQ_MOVE_TOL_STEPS 0.5
#define AFQ_LATENCY_TOL_ABS_MS 1.0
#define AFQ_LATENCY_TOL_REL 0.05
#define AFQ_POSITION_TOL_ABS_STEPS 0.5
#define AFQ_POSITION_TOL_REL 0.05

#define AFQ_COL_REQUEST "af_query_request_ms"
#define AFQ_COL_RESPONSE "af_query_response_ms"
#define AFQ_COL_REPORTED "af_position_reported_steps"
#define AFQ_COL_ACTUAL "af_motor_position_steps"

static bool afq_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double afq_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double afq_max(double a, double b)
{
    return a > b ? a : b;
}

static void afq_copy(char *dst, size_t cap, const char *src)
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

static void afq_reasonf(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    dst[cap - 1u] = '\0';
}

static bool afq_tri_valid(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool afq_event_kind_valid(const char *kind)
{
    return strcmp(kind, "perturbation") == 0 || strcmp(kind, "stimulus") == 0 || strcmp(kind, "restore") == 0 ||
           strcmp(kind, "settle") == 0 || strcmp(kind, "capability") == 0 || strcmp(kind, "query") == 0 ||
           strcmp(kind, "reference") == 0;
}

static bool afq_event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 || strcmp(arm, "none") == 0;
}

static bool afq_event_arm_applies(const isp_eval_trace_event *event, char arm)
{
    if (strcmp(event->arm, "both") == 0) {
        return true;
    }
    if (arm == 'A') {
        return strcmp(event->arm, "A") == 0;
    }
    return strcmp(event->arm, "B") == 0;
}

static const isp_eval_trace_event *afq_find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static const isp_eval_trace_reference *afq_find_reference(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (strcmp(doc->references[i].name, name) == 0) {
            return &doc->references[i];
        }
    }
    return NULL;
}

static bool afq_validate_arm(const isp_eval_trace_arm_config *arm, const char *name, char *reason,
                             size_t reason_cap)
{
    if (arm->config_requested[0] == '\0') {
        afq_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_requested", name);
        return false;
    }
    if (arm->config_readback[0] == '\0') {
        afq_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_readback", name);
        return false;
    }
    if (arm->config_applied[0] == '\0') {
        afq_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_applied", name);
        return false;
    }
    if (!afq_tri_valid(arm->effective)) {
        afq_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=effective", name);
        return false;
    }
    if (!afq_tri_valid(arm->readback_ok)) {
        afq_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=readback_ok", name);
        return false;
    }
    return true;
}

static bool afq_validate_document(const isp_eval_trace_document *doc, isp_eval_trace_module expected,
                                  char *reason, size_t reason_cap)
{
    size_t i;
    size_t j;
    bool have_prev_time[2] = {false, false};
    double prev_time[2] = {0.0, 0.0};

    if (doc->module != expected) {
        afq_reasonf(reason, reason_cap, "module_mismatch:expected=%s:got=%s",
                    isp_eval_trace_module_name(expected), isp_eval_trace_module_name(doc->module));
        return false;
    }
    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        afq_reasonf(reason, reason_cap, "unsupported_trace_schema:expected=%u:got=%u",
                    (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION, (unsigned int)doc->trace_schema);
        return false;
    }
    if (strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        afq_reasonf(reason, reason_cap, "unsupported_time_basis:expected=%s:got=%s",
                    ISP_EVAL_TRACE_TIME_BASIS, doc->time_basis[0] != '\0' ? doc->time_basis : "(empty)");
        return false;
    }
    if (doc->trace_id[0] == '\0' || doc->source[0] == '\0' || doc->device[0] == '\0' ||
        doc->scene[0] == '\0' || doc->provenance[0] == '\0' || doc->frames_csv[0] == '\0') {
        afq_reasonf(reason, reason_cap, "missing_trace_metadata:one_of_trace_id/source/device/scene/provenance/frames_csv");
        return false;
    }
    if (!afq_validate_arm(&doc->arm_a, "A", reason, reason_cap)) {
        return false;
    }
    if (!afq_validate_arm(&doc->arm_b, "B", reason, reason_cap)) {
        return false;
    }
    if (doc->event_count == 0u || doc->event_count > ISP_EVAL_TRACE_MAX_EVENTS) {
        afq_reasonf(reason, reason_cap, "invalid_event_count:got=%lu:min=1:max=%u",
                    (unsigned long)doc->event_count, (unsigned int)ISP_EVAL_TRACE_MAX_EVENTS);
        return false;
    }
    if (doc->reference_count > ISP_EVAL_TRACE_MAX_REFERENCES) {
        afq_reasonf(reason, reason_cap, "invalid_reference_count:got=%lu:max=%u",
                    (unsigned long)doc->reference_count, (unsigned int)ISP_EVAL_TRACE_MAX_REFERENCES);
        return false;
    }
    if (doc->value_count > ISP_EVAL_TRACE_MAX_VALUES) {
        afq_reasonf(reason, reason_cap, "invalid_value_count:got=%lu:max=%u",
                    (unsigned long)doc->value_count, (unsigned int)ISP_EVAL_TRACE_MAX_VALUES);
        return false;
    }
    if (doc->frame_count > 0u && doc->frames == NULL) {
        afq_reasonf(reason, reason_cap, "missing_frames:frame_count=%lu:frames=null",
                    (unsigned long)doc->frame_count);
        return false;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if (event->id[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_event:index=%lu:id_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, event->id) == 0) {
                afq_reasonf(reason, reason_cap, "duplicate_event_id:id=%s", event->id);
                return false;
            }
        }
        if (!afq_event_kind_valid(event->kind)) {
            afq_reasonf(reason, reason_cap, "invalid_event_kind:event=%s:kind=%s", event->id,
                        event->kind[0] != '\0' ? event->kind : "(empty)");
            return false;
        }
        if (!event->time_valid || !afq_finite(event->time_ms)) {
            afq_reasonf(reason, reason_cap, "invalid_event_time:event=%s", event->id);
            return false;
        }
        if (!afq_event_arm_valid(event->arm)) {
            afq_reasonf(reason, reason_cap, "invalid_event_arm:event=%s:arm=%s", event->id,
                        event->arm[0] != '\0' ? event->arm : "(empty)");
            return false;
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (ref->name[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_reference:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                afq_reasonf(reason, reason_cap, "duplicate_reference_name:name=%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_reference:name=%s:kind_empty", ref->name);
            return false;
        }
        if (!afq_tri_valid(ref->present) || !afq_tri_valid(ref->valid) || !afq_tri_valid(ref->independent)) {
            afq_reasonf(reason, reason_cap, "invalid_reference_state:name=%s", ref->name);
            return false;
        }
        if (ref->has_value && !afq_finite(ref->value)) {
            afq_reasonf(reason, reason_cap, "invalid_reference_value:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->has_value && ref->unit[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_reference_unit:name=%s:unit_missing_with_value", ref->name);
            return false;
        }
        if (ref->has_time_ms && !afq_finite(ref->time_ms)) {
            afq_reasonf(reason, reason_cap, "invalid_reference_time:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) {
            if (ref->missing_reason[0] == '\0') {
                afq_reasonf(reason, reason_cap, "reference_missing_reason_required:name=%s:present=%s:valid=%s",
                            ref->name, isp_eval_trace_tri_state_name(ref->present),
                            isp_eval_trace_tri_state_name(ref->valid));
                return false;
            }
        } else if (ref->source[0] == '\0') {
            afq_reasonf(reason, reason_cap, "reference_source_missing:name=%s", ref->name);
            return false;
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *value = &doc->values[i];

        if (value->name[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_value_definition:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        if (value->unit[0] == '\0') {
            afq_reasonf(reason, reason_cap, "invalid_value_definition:name=%s:unit_empty", value->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, value->name) == 0) {
                afq_reasonf(reason, reason_cap, "duplicate_value_column:name=%s", value->name);
                return false;
            }
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        const isp_eval_trace_arm_config *arm_cfg;
        int arm_slot;

        if (frame->arm != 'A' && frame->arm != 'B') {
            afq_reasonf(reason, reason_cap, "invalid_frame_arm:frame_index=%llu",
                        (unsigned long long)frame->frame_index);
            return false;
        }
        arm_slot = frame->arm == 'A' ? 0 : 1;
        arm_cfg = frame->arm == 'A' ? &doc->arm_a : &doc->arm_b;
        if (!frame->time_valid || !afq_finite(frame->time_ms)) {
            afq_reasonf(reason, reason_cap, "invalid_frame_time:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (strcmp(frame->source, doc->source) != 0 || strcmp(frame->device, doc->device) != 0 ||
            strcmp(frame->scene, doc->scene) != 0) {
            afq_reasonf(reason, reason_cap,
                        "frame_metadata_mismatch:arm=%c:frame_index=%llu:source_device_scene_must_match_manifest",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if ((frame->config_requested[0] != '\0' &&
             strcmp(frame->config_requested, arm_cfg->config_requested) != 0) ||
            (frame->config_readback[0] != '\0' &&
             strcmp(frame->config_readback, arm_cfg->config_readback) != 0) ||
            (frame->config_applied[0] != '\0' &&
             strcmp(frame->config_applied, arm_cfg->config_applied) != 0)) {
            afq_reasonf(reason, reason_cap,
                        "frame_config_conflict:arm=%c:frame_index=%llu:frame_config_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (!afq_tri_valid(frame->effective) || !afq_tri_valid(frame->readback_ok) ||
            !afq_tri_valid(frame->stable) || !afq_tri_valid(frame->perturbation) ||
            !afq_tri_valid(frame->reference_present) || !afq_tri_valid(frame->reference_valid) ||
            !afq_tri_valid(frame->reference_independent)) {
            afq_reasonf(reason, reason_cap, "invalid_frame_tri_state:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if ((frame->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && frame->effective != arm_cfg->effective) ||
            (frame->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             frame->readback_ok != arm_cfg->readback_ok)) {
            afq_reasonf(reason, reason_cap,
                        "frame_state_conflict:arm=%c:frame_index=%llu:frame_state_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->event_id[0] != '\0') {
            const isp_eval_trace_event *event = afq_find_event(doc, frame->event_id);

            if (event == NULL) {
                afq_reasonf(reason, reason_cap,
                            "frame_event_unknown:arm=%c:frame_index=%llu:event_id=%s", frame->arm,
                            (unsigned long long)frame->frame_index, frame->event_id);
                return false;
            }
            if (frame->event_kind[0] != '\0' && strcmp(frame->event_kind, event->kind) != 0) {
                afq_reasonf(reason, reason_cap,
                            "frame_event_kind_mismatch:event=%s:frame_kind=%s:manifest_kind=%s",
                            event->id, frame->event_kind, event->kind);
                return false;
            }
            if (!frame->event_time_valid || !afq_finite(frame->event_time_ms) ||
                afq_abs(frame->event_time_ms - event->time_ms) > 1.0e-6) {
                afq_reasonf(reason, reason_cap,
                            "frame_event_time_mismatch:event=%s:arm=%c:frame_index=%llu", event->id,
                            frame->arm, (unsigned long long)frame->frame_index);
                return false;
            }
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == frame->arm && doc->frames[j].frame_index == frame->frame_index) {
                afq_reasonf(reason, reason_cap,
                            "duplicate_frame:arm=%c:frame_index=%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
        if (have_prev_time[arm_slot] && frame->time_ms < prev_time[arm_slot] - AFQ_EPS) {
            afq_reasonf(reason, reason_cap,
                        "frame_time_order_invalid:arm=%c:frame_index=%llu:time_ms=%.3f:previous=%.3f",
                        frame->arm, (unsigned long long)frame->frame_index, frame->time_ms,
                        prev_time[arm_slot]);
            return false;
        }
        prev_time[arm_slot] = frame->time_ms;
        have_prev_time[arm_slot] = true;
        for (j = 0u; j < doc->value_count; ++j) {
            if (frame->value_valid[j] && !afq_finite(frame->values[j])) {
                afq_reasonf(reason, reason_cap,
                            "frame_value_not_finite:arm=%c:frame_index=%llu:column=%s", frame->arm,
                            (unsigned long long)frame->frame_index, doc->values[j].name);
                return false;
            }
        }
    }
    return true;
}

static bool afq_check_evidence_declarations(const isp_eval_trace_document *doc, char *reason, size_t reason_cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];

        if (frame->missing_fields[0] != '\0') {
            afq_reasonf(reason, reason_cap, "missing_fields:%s:arm=%c:frame_index=%llu", frame->missing_fields,
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_missing[0] != '\0') {
            afq_reasonf(reason, reason_cap, "frame_reference_missing:%s:arm=%c:frame_index=%llu",
                        frame->reference_missing, frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            afq_reasonf(reason, reason_cap,
                        "frame_reference_not_usable:arm=%c:frame_index=%llu:present=%s:valid=%s:independent=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(frame->reference_present),
                        isp_eval_trace_tri_state_name(frame->reference_valid),
                        isp_eval_trace_tri_state_name(frame->reference_independent));
            return false;
        }
    }
    return true;
}

static bool afq_required_reference(const isp_eval_trace_document *doc, const isp_eval_trace_reference **out_ref,
                                   char *reason, size_t reason_cap)
{
    const isp_eval_trace_reference *ref = afq_find_reference(doc, "af_target");

    if (ref == NULL) {
        afq_reasonf(reason, reason_cap, "missing_reference:af_target");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        afq_reasonf(reason, reason_cap, "reference_not_present:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        afq_reasonf(reason, reason_cap, "reference_not_valid:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        afq_reasonf(reason, reason_cap, "reference_not_independent:af_target");
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        afq_reasonf(reason, reason_cap, "reference_declared_missing:af_target:%s", ref->missing_reason);
        return false;
    }
    if (!ref->has_value || !afq_finite(ref->value)) {
        afq_reasonf(reason, reason_cap, "reference_value_missing:af_target:expected_target_steps");
        return false;
    }
    if (strcmp(ref->unit, "steps") != 0) {
        afq_reasonf(reason, reason_cap, "reference_unit_mismatch:af_target:expected=steps:got=%s",
                    ref->unit[0] != '\0' ? ref->unit : "(empty)");
        return false;
    }
    *out_ref = ref;
    return true;
}

static int afq_find_column(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool afq_get_value(const isp_eval_trace_frame *frame, int column, const char *name, double *out,
                          char *reason, size_t reason_cap)
{
    if (column < 0) {
        afq_reasonf(reason, reason_cap, "missing_value_column:%s", name);
        return false;
    }
    if (!frame->value_valid[column]) {
        afq_reasonf(reason, reason_cap, "missing_value:%s:arm=%c:frame_index=%llu", name, frame->arm,
                    (unsigned long long)frame->frame_index);
        return false;
    }
    if (!afq_finite(frame->values[column])) {
        afq_reasonf(reason, reason_cap, "invalid_value:%s:not_finite:arm=%c:frame_index=%llu", name,
                    frame->arm, (unsigned long long)frame->frame_index);
        return false;
    }
    *out = frame->values[column];
    return true;
}

static bool afq_event_applies_to_query(const isp_eval_trace_event *event, char arm)
{
    return strcmp(event->kind, "query") == 0 && afq_event_arm_applies(event, arm);
}

static bool afq_has_query_event(const isp_eval_trace_document *doc, char arm)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (afq_event_applies_to_query(&doc->events[i], arm)) {
            return true;
        }
    }
    return false;
}

static bool afq_frame_aligned(const isp_eval_trace_document *doc, const isp_eval_trace_frame *frame, char arm)
{
    size_t i;

    if (frame->arm != arm || !frame->time_valid) {
        return false;
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if (!afq_event_applies_to_query(event, arm)) {
            continue;
        }
        if (afq_abs(frame->time_ms - event->time_ms) <= (double)doc->sync_tolerance_ms + AFQ_EPS) {
            return true;
        }
    }
    return false;
}

static size_t afq_count_aligned(const isp_eval_trace_document *doc, char arm)
{
    size_t i;
    size_t count = 0u;

    for (i = 0u; i < doc->frame_count; ++i) {
        if (afq_frame_aligned(doc, &doc->frames[i], arm)) {
            ++count;
        }
    }
    return count;
}

static bool afq_process_aligned(const isp_eval_trace_document *doc, int col_request, int col_response,
                                int col_reported, int col_actual, const isp_eval_trace_reference *ref,
                                double latency_mean[2], double report_error_mean[2], char *reason,
                                size_t reason_cap)
{
    static const char *const arms = "AB";
    double latency_sum[2] = {0.0, 0.0};
    double error_sum[2] = {0.0, 0.0};
    size_t counts[2] = {0u, 0u};
    size_t i;
    int a;

    for (a = 0; a < 2; ++a) {
        char arm = arms[a];

        for (i = 0u; i < doc->frame_count; ++i) {
            const isp_eval_trace_frame *frame = &doc->frames[i];
            double request_ms;
            double response_ms;
            double reported_steps;
            double actual_steps;
            double latency;
            double lock_delta;

            if (!afq_frame_aligned(doc, frame, arm)) {
                continue;
            }
            if (!afq_get_value(frame, col_request, AFQ_COL_REQUEST, &request_ms, reason, reason_cap) ||
                !afq_get_value(frame, col_response, AFQ_COL_RESPONSE, &response_ms, reason, reason_cap) ||
                !afq_get_value(frame, col_reported, AFQ_COL_REPORTED, &reported_steps, reason, reason_cap) ||
                !afq_get_value(frame, col_actual, AFQ_COL_ACTUAL, &actual_steps, reason, reason_cap)) {
                return false;
            }
            if (response_ms + AFQ_EPS < request_ms) {
                afq_reasonf(reason, reason_cap,
                            "invalid_timing:response_before_request:arm=%c:frame_index=%llu:request_ms=%.3f:response_ms=%.3f",
                            arm, (unsigned long long)frame->frame_index, request_ms, response_ms);
                return false;
            }
            latency = response_ms - request_ms;
            if (latency < 0.0) {
                latency = 0.0;
            }
            lock_delta = afq_abs(actual_steps - ref->value);
            if (lock_delta > AFQ_LOCK_TOL_STEPS + AFQ_EPS) {
                if (frame->stable == ISP_EVAL_TRACE_TRI_YES) {
                    afq_reasonf(reason, reason_cap,
                                "stable_flag_contradicted_by_actual_position:arm=%c:frame_index=%llu:actual_steps=%.3f:target_steps=%.3f:tol_steps=%.1f",
                                arm, (unsigned long long)frame->frame_index, actual_steps, ref->value,
                                AFQ_LOCK_TOL_STEPS);
                } else {
                    afq_reasonf(reason, reason_cap,
                                "not_locked:arm=%c:frame_index=%llu:actual_steps=%.3f:target_steps=%.3f:tol_steps=%.1f",
                                arm, (unsigned long long)frame->frame_index, actual_steps, ref->value,
                                AFQ_LOCK_TOL_STEPS);
                }
                return false;
            }
            latency_sum[a] += latency;
            error_sum[a] += afq_abs(reported_steps - actual_steps);
            ++counts[a];
        }
        if (counts[a] == 0u) {
            afq_reasonf(reason, reason_cap, "unaligned_query_frame:arm=%c:tol_ms=%u", arm,
                        (unsigned int)doc->sync_tolerance_ms);
            return false;
        }
    }
    for (a = 0; a < 2; ++a) {
        latency_mean[a] = latency_sum[a] / (double)counts[a];
        report_error_mean[a] = error_sum[a] / (double)counts[a];
    }
    return true;
}

static bool afq_event_justifies_move(const isp_eval_trace_document *doc, const isp_eval_trace_frame *previous,
                                     const isp_eval_trace_frame *current)
{
    size_t i;

    if (previous->perturbation == ISP_EVAL_TRACE_TRI_YES || current->perturbation == ISP_EVAL_TRACE_TRI_YES) {
        return true;
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if (strcmp(event->kind, "perturbation") != 0 && strcmp(event->kind, "stimulus") != 0 &&
            strcmp(event->kind, "restore") != 0) {
            continue;
        }
        if (!afq_event_arm_applies(event, current->arm)) {
            continue;
        }
        if (event->time_ms >= previous->time_ms - AFQ_EPS && event->time_ms <= current->time_ms + AFQ_EPS) {
            return true;
        }
    }
    return false;
}

static bool afq_compute_unexpected_moves(const isp_eval_trace_document *doc, int col_actual, double moves[2],
                                         char *reason, size_t reason_cap)
{
    static const char *const arms = "AB";
    int a;

    for (a = 0; a < 2; ++a) {
        char arm = arms[a];
        bool have_previous = false;
        double previous_steps = 0.0;
        const isp_eval_trace_frame *previous_frame = NULL;
        size_t i;
        size_t arm_frames = 0u;

        moves[a] = 0.0;
        for (i = 0u; i < doc->frame_count; ++i) {
            const isp_eval_trace_frame *frame = &doc->frames[i];
            double actual_steps;

            if (frame->arm != arm) {
                continue;
            }
            ++arm_frames;
            if (!afq_get_value(frame, col_actual, AFQ_COL_ACTUAL, &actual_steps, reason, reason_cap)) {
                return false;
            }
            if (have_previous && afq_abs(actual_steps - previous_steps) > AFQ_MOVE_TOL_STEPS) {
                if (!afq_event_justifies_move(doc, previous_frame, frame)) {
                    moves[a] += 1.0;
                }
            }
            previous_steps = actual_steps;
            previous_frame = frame;
            have_previous = true;
        }
        if (arm_frames == 0u) {
            afq_reasonf(reason, reason_cap, "missing_side_effect_frames:arm=%c", arm);
            return false;
        }
    }
    return true;
}

typedef struct afq_exec_state {
    bool contradicted;
    bool not_confirmed;
    bool missing;
    char contradicted_detail[ISP_EVAL_REASON_MAX];
    char not_confirmed_detail[ISP_EVAL_REASON_MAX];
    char missing_detail[ISP_EVAL_REASON_MAX];
} afq_exec_state;

static void afq_exec_note_contradiction(afq_exec_state *state, const char *detail)
{
    if (!state->contradicted) {
        state->contradicted = true;
        afq_copy(state->contradicted_detail, sizeof(state->contradicted_detail), detail);
    }
}

static void afq_exec_note_not_confirmed(afq_exec_state *state, const char *detail)
{
    if (!state->not_confirmed) {
        state->not_confirmed = true;
        afq_copy(state->not_confirmed_detail, sizeof(state->not_confirmed_detail), detail);
    }
}

static void afq_exec_note_missing(afq_exec_state *state, const char *detail)
{
    if (!state->missing) {
        state->missing = true;
        afq_copy(state->missing_detail, sizeof(state->missing_detail), detail);
    }
}

static void afq_exec_check_frame(const isp_eval_trace_document *doc, const isp_eval_trace_frame *frame,
                                 afq_exec_state *state)
{
    const isp_eval_trace_arm_config *arm_cfg = frame->arm == 'A' ? &doc->arm_a : &doc->arm_b;
    const char *requested = frame->config_requested[0] != '\0' ? frame->config_requested : arm_cfg->config_requested;
    const char *readback = frame->config_readback[0] != '\0' ? frame->config_readback : arm_cfg->config_readback;
    const char *applied = frame->config_applied[0] != '\0' ? frame->config_applied : arm_cfg->config_applied;
    isp_eval_trace_tri_state effective =
        frame->effective != ISP_EVAL_TRACE_TRI_UNKNOWN ? frame->effective : arm_cfg->effective;
    isp_eval_trace_tri_state readback_ok =
        frame->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN ? frame->readback_ok : arm_cfg->readback_ok;
    char detail[ISP_EVAL_REASON_MAX];

    if (requested[0] == '\0' || readback[0] == '\0' || applied[0] == '\0') {
        afq_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:config_requested/readback/applied_empty",
                    frame->arm, (unsigned long long)frame->frame_index);
        afq_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN || readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        afq_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:effective=%s:readback_ok=%s", frame->arm,
                    (unsigned long long)frame->frame_index, isp_eval_trace_tri_state_name(effective),
                    isp_eval_trace_tri_state_name(readback_ok));
        afq_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afq_reasonf(detail, sizeof(detail),
                    "execution_contradiction:arm=%c:frame_index=%llu:effective=yes:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afq_exec_note_contradiction(state, detail);
    }
    if (readback[0] != '\0' && applied[0] != '\0' && strcmp(readback, applied) != 0) {
        if (effective == ISP_EVAL_TRACE_TRI_YES || readback_ok == ISP_EVAL_TRACE_TRI_YES) {
            afq_reasonf(detail, sizeof(detail),
                        "execution_contradiction:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afq_exec_note_contradiction(state, detail);
        } else if (effective == ISP_EVAL_TRACE_TRI_NO || readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            afq_reasonf(detail, sizeof(detail),
                        "execution_not_confirmed:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afq_exec_note_not_confirmed(state, detail);
        }
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        afq_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:effective=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afq_exec_note_not_confirmed(state, detail);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afq_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afq_exec_note_not_confirmed(state, detail);
    }
}

static void afq_eval_hardware(const isp_eval_trace_document *doc, isp_eval_trace_result *out)
{
    static const char *const arms = "AB";
    afq_exec_state state;
    int a;
    char detail[ISP_EVAL_REASON_MAX];

    memset(&state, 0, sizeof(state));
    for (a = 0; a < 2; ++a) {
        char arm = arms[a];
        size_t i;
        size_t selected = 0u;

        for (i = 0u; i < doc->frame_count; ++i) {
            const isp_eval_trace_frame *frame = &doc->frames[i];

            if (!afq_frame_aligned(doc, frame, arm)) {
                continue;
            }
            ++selected;
            afq_exec_check_frame(doc, frame, &state);
        }
        if (selected == 0u) {
            afq_reasonf(detail, sizeof(detail),
                        "missing_execution_frames:arm=%c:no_frame_within_query_event_tolerance", arm);
            afq_exec_note_missing(&state, detail);
        }
    }

    if (state.contradicted) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        afq_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.contradicted_detail);
        return;
    }
    if (state.not_confirmed) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        afq_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.not_confirmed_detail);
        return;
    }
    if (state.missing) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afq_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), state.missing_detail);
        return;
    }
    if (strcmp(doc->provenance, "device_record") != 0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afq_reasonf(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                    "provenance_not_device_record:%s:synthetic_or_non_device_cannot_confirm_hardware",
                    doc->provenance);
        return;
    }
    out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    afq_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
             "execution_evidence_confirmed:both_arms:event_aligned:readback_applied_effective_ok");
}

static isp_eval_status afq_fail_unverified(isp_eval_trace_result *out, isp_eval_metric_result *latency,
                                           isp_eval_metric_result *position_error,
                                           isp_eval_metric_result *unexpected_moves, const char *reason)
{
    isp_eval_metric_set_invalid(latency, reason);
    isp_eval_metric_set_invalid(position_error, reason);
    isp_eval_metric_set_invalid(unexpected_moves, reason);
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    afq_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    afq_reasonf(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:%s", reason);
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_trace_eval_af_query(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                             isp_eval_error *err)
{
    isp_eval_metric_result *m_latency;
    isp_eval_metric_result *m_position_error;
    isp_eval_metric_result *m_unexpected_moves;
    char detail[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    const isp_eval_trace_reference *ref = NULL;
    int col_request;
    int col_response;
    int col_reported;
    int col_actual;
    double latency_mean[2] = {0.0, 0.0};
    double report_error_mean[2] = {0.0, 0.0};
    double moves[2] = {0.0, 0.0};
    double latency_tol;
    double position_tol;
    double latency_delta;
    double position_delta;
    bool latency_improved;
    bool latency_worse;
    bool position_improved;
    bool position_worse;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AF_QUERY);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    m_latency = isp_eval_trace_result_add_metric(out, "af_query_latency_ms", "AF query latency",
                                                 ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms");
    m_position_error =
        isp_eval_trace_result_add_metric(out, "af_position_report_error", "AF position report error",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "steps");
    m_unexpected_moves =
        isp_eval_trace_result_add_metric(out, "af_unexpected_move_count", "AF unexpected move count",
                                         ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "count");
    if (m_latency == NULL || m_position_error == NULL || m_unexpected_moves == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add af_query metric entries");
    }

    if (!afq_validate_document(document, ISP_EVAL_TRACE_MODULE_AF_QUERY, detail, sizeof(detail))) {
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        afq_reasonf(out->log_format_reason, sizeof(out->log_format_reason), "invalid:%s", detail);
        afq_reasonf(reason, sizeof(reason), "log_format_invalid:%s", detail);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        afq_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afq_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), reason);
        isp_eval_metric_set_invalid(m_latency, reason);
        isp_eval_metric_set_invalid(m_position_error, reason);
        isp_eval_metric_set_invalid(m_unexpected_moves, reason);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        afq_copy(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:log_format_invalid");
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    afq_copy(out->log_format_reason, sizeof(out->log_format_reason), "valid");
    afq_eval_hardware(document, out);

    if (!afq_check_evidence_declarations(document, detail, sizeof(detail))) {
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }
    if (!afq_required_reference(document, &ref, detail, sizeof(detail))) {
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }
    if (!afq_has_query_event(document, 'A')) {
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves,
                                   "missing_query_event:arm=A");
    }
    if (!afq_has_query_event(document, 'B')) {
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves,
                                   "missing_query_event:arm=B");
    }
    if (afq_count_aligned(document, 'A') == 0u || afq_count_aligned(document, 'B') == 0u) {
        afq_reasonf(detail, sizeof(detail),
                    "unaligned_query_frame:arm=%c:tol_ms=%u:no_frame_within_query_event_window",
                    afq_count_aligned(document, 'A') == 0u ? 'A' : 'B', (unsigned int)document->sync_tolerance_ms);
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }

    col_request = afq_find_column(document, AFQ_COL_REQUEST);
    col_response = afq_find_column(document, AFQ_COL_RESPONSE);
    col_reported = afq_find_column(document, AFQ_COL_REPORTED);
    col_actual = afq_find_column(document, AFQ_COL_ACTUAL);
    if (col_request < 0) {
        afq_reasonf(detail, sizeof(detail), "missing_value_column:%s", AFQ_COL_REQUEST);
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }
    if (col_response < 0) {
        afq_reasonf(detail, sizeof(detail), "missing_value_column:%s", AFQ_COL_RESPONSE);
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }
    if (col_reported < 0) {
        afq_reasonf(detail, sizeof(detail), "missing_value_column:%s", AFQ_COL_REPORTED);
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }
    if (col_actual < 0) {
        afq_reasonf(detail, sizeof(detail), "missing_value_column:%s", AFQ_COL_ACTUAL);
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }

    if (!afq_process_aligned(document, col_request, col_response, col_reported, col_actual, ref, latency_mean,
                             report_error_mean, detail, sizeof(detail))) {
        return afq_fail_unverified(out, m_latency, m_position_error, m_unexpected_moves, detail);
    }

    isp_eval_metric_set_valid(m_latency, latency_mean[0], latency_mean[1]);
    isp_eval_metric_set_valid(m_position_error, report_error_mean[0], report_error_mean[1]);

    if (!afq_compute_unexpected_moves(document, col_actual, moves, detail, sizeof(detail))) {
        isp_eval_metric_set_invalid(m_unexpected_moves, detail);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        afq_reasonf(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:%s", detail);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        afq_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "side_effect_unmeasured:%s",
                    detail);
        return ISP_EVAL_OK;
    }
    isp_eval_metric_set_valid(m_unexpected_moves, moves[0], moves[1]);
    if (moves[1] > 0.0) {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
        afq_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_cost:unexpected_move_count:A=%.0f;B=%.0f;threshold_steps=%.1f", moves[0],
                    moves[1], AFQ_MOVE_TOL_STEPS);
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
        afq_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_clean:unexpected_move_count:A=%.0f;B=%.0f;threshold_steps=%.1f", moves[0],
                    moves[1], AFQ_MOVE_TOL_STEPS);
    }

    latency_tol = afq_max(AFQ_LATENCY_TOL_ABS_MS, AFQ_LATENCY_TOL_REL * afq_abs(latency_mean[0]));
    position_tol = afq_max(AFQ_POSITION_TOL_ABS_STEPS, AFQ_POSITION_TOL_REL * afq_abs(report_error_mean[0]));
    latency_delta = latency_mean[1] - latency_mean[0];
    position_delta = report_error_mean[1] - report_error_mean[0];
    latency_improved = -latency_delta >= latency_tol;
    latency_worse = latency_delta >= latency_tol;
    position_improved = -position_delta >= position_tol;
    position_worse = position_delta >= position_tol;

    if (latency_worse || position_worse) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
        afq_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "worse:af_query_latency_ms_delta=%.3f:tol=%.3f:af_position_report_error_delta=%.3f:tol=%.3f",
                    latency_delta, latency_tol, position_delta, position_tol);
    } else if (latency_improved || position_improved) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
        afq_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "improved:af_query_latency_ms_delta=%.3f:tol=%.3f:af_position_report_error_delta=%.3f:tol=%.3f",
                    latency_delta, latency_tol, position_delta, position_tol);
    } else {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
        afq_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "no_significant_change:af_query_latency_ms_delta=%.3f:tol=%.3f:af_position_report_error_delta=%.3f:tol=%.3f",
                    latency_delta, latency_tol, position_delta, position_tol);
    }
    return ISP_EVAL_OK;
}
