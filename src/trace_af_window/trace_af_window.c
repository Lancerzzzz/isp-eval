/*
 * A08 AF window/filter statistics trace evaluator (trace schema 1, contract
 * section 13.5).
 *
 * Pure C11, in-memory document evaluation only: no SDK, no device, no IO.
 * Separates log_format / controlled_ab / hardware_evidence and side_effect;
 * all default to UNVERIFIED/UNMEASURED.
 *
 * Scope: AF window/filter statistics peak ratio, post-perturbation latency and
 * out-of-window leak ratio against an independent af_target reference (target
 * motor position in steps) and a configured window [start_steps, end_steps].
 * `stable=yes` or frame-number coincidence are never proof of alignment or
 * improvement.
 *
 * Definitions and empirical thresholds are frozen in docs/trace_af_window.md.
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

#define AFW_EPS 1.0e-9
#define AFW_PEAK_RATIO_TOL_ABS 0.02
#define AFW_PEAK_RATIO_TOL_REL 0.05
#define AFW_LATENCY_TOL_ABS_MS 1.0
#define AFW_LATENCY_TOL_REL 0.05
#define AFW_LEAK_RATIO_TOL_ABS 0.02
#define AFW_LEAK_RATIO_TOL_REL 0.05

#define AFW_COL_START "af_window_start_steps"
#define AFW_COL_END "af_window_end_steps"
#define AFW_COL_IN_PEAK "af_window_in_peak"
#define AFW_COL_TOTAL_PEAK "af_window_total_peak"
#define AFW_COL_OUT_ENERGY "af_window_out_energy"
#define AFW_COL_TOTAL_ENERGY "af_window_total_energy"

static bool afw_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double afw_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double afw_max(double a, double b)
{
    return a > b ? a : b;
}

static void afw_copy(char *dst, size_t cap, const char *src)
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

static void afw_reasonf(char *dst, size_t cap, const char *fmt, ...)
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

static bool afw_tri_valid(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool afw_event_kind_valid(const char *kind)
{
    return strcmp(kind, "perturbation") == 0 || strcmp(kind, "stimulus") == 0 || strcmp(kind, "restore") == 0 ||
           strcmp(kind, "settle") == 0 || strcmp(kind, "capability") == 0 || strcmp(kind, "query") == 0 ||
           strcmp(kind, "reference") == 0;
}

static bool afw_event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 || strcmp(arm, "none") == 0;
}

static const isp_eval_trace_event *afw_find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static const isp_eval_trace_reference *afw_find_reference(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (strcmp(doc->references[i].name, name) == 0) {
            return &doc->references[i];
        }
    }
    return NULL;
}

static bool afw_validate_arm(const isp_eval_trace_arm_config *arm, const char *name, char *reason,
                             size_t reason_cap)
{
    if (arm->config_requested[0] == '\0') {
        afw_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_requested", name);
        return false;
    }
    if (arm->config_readback[0] == '\0') {
        afw_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_readback", name);
        return false;
    }
    if (arm->config_applied[0] == '\0') {
        afw_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_applied", name);
        return false;
    }
    if (!afw_tri_valid(arm->effective)) {
        afw_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=effective", name);
        return false;
    }
    if (!afw_tri_valid(arm->readback_ok)) {
        afw_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=readback_ok", name);
        return false;
    }
    return true;
}

static bool afw_validate_document(const isp_eval_trace_document *doc, isp_eval_trace_module expected,
                                  char *reason, size_t reason_cap)
{
    size_t i;
    size_t j;
    bool have_prev_time[2] = {false, false};
    double prev_time[2] = {0.0, 0.0};

    if (doc->module != expected) {
        afw_reasonf(reason, reason_cap, "module_mismatch:expected=%s:got=%s",
                    isp_eval_trace_module_name(expected), isp_eval_trace_module_name(doc->module));
        return false;
    }
    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        afw_reasonf(reason, reason_cap, "unsupported_trace_schema:expected=%u:got=%u",
                    (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION, (unsigned int)doc->trace_schema);
        return false;
    }
    if (strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        afw_reasonf(reason, reason_cap, "unsupported_time_basis:expected=%s:got=%s",
                    ISP_EVAL_TRACE_TIME_BASIS, doc->time_basis[0] != '\0' ? doc->time_basis : "(empty)");
        return false;
    }
    if (doc->trace_id[0] == '\0' || doc->source[0] == '\0' || doc->device[0] == '\0' ||
        doc->scene[0] == '\0' || doc->provenance[0] == '\0' || doc->frames_csv[0] == '\0') {
        afw_reasonf(reason, reason_cap,
                    "missing_trace_metadata:one_of_trace_id/source/device/scene/provenance/frames_csv");
        return false;
    }
    if (!afw_validate_arm(&doc->arm_a, "A", reason, reason_cap)) {
        return false;
    }
    if (!afw_validate_arm(&doc->arm_b, "B", reason, reason_cap)) {
        return false;
    }
    if (doc->event_count == 0u || doc->event_count > ISP_EVAL_TRACE_MAX_EVENTS) {
        afw_reasonf(reason, reason_cap, "invalid_event_count:got=%lu:min=1:max=%u",
                    (unsigned long)doc->event_count, (unsigned int)ISP_EVAL_TRACE_MAX_EVENTS);
        return false;
    }
    if (doc->reference_count > ISP_EVAL_TRACE_MAX_REFERENCES) {
        afw_reasonf(reason, reason_cap, "invalid_reference_count:got=%lu:max=%u",
                    (unsigned long)doc->reference_count, (unsigned int)ISP_EVAL_TRACE_MAX_REFERENCES);
        return false;
    }
    if (doc->value_count > ISP_EVAL_TRACE_MAX_VALUES) {
        afw_reasonf(reason, reason_cap, "invalid_value_count:got=%lu:max=%u",
                    (unsigned long)doc->value_count, (unsigned int)ISP_EVAL_TRACE_MAX_VALUES);
        return false;
    }
    if (doc->frame_count > 0u && doc->frames == NULL) {
        afw_reasonf(reason, reason_cap, "missing_frames:frame_count=%lu:frames=null",
                    (unsigned long)doc->frame_count);
        return false;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if (event->id[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_event:index=%lu:id_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, event->id) == 0) {
                afw_reasonf(reason, reason_cap, "duplicate_event_id:id=%s", event->id);
                return false;
            }
        }
        if (!afw_event_kind_valid(event->kind)) {
            afw_reasonf(reason, reason_cap, "invalid_event_kind:event=%s:kind=%s", event->id,
                        event->kind[0] != '\0' ? event->kind : "(empty)");
            return false;
        }
        if (!event->time_valid || !afw_finite(event->time_ms)) {
            afw_reasonf(reason, reason_cap, "invalid_event_time:event=%s", event->id);
            return false;
        }
        if (!afw_event_arm_valid(event->arm)) {
            afw_reasonf(reason, reason_cap, "invalid_event_arm:event=%s:arm=%s", event->id,
                        event->arm[0] != '\0' ? event->arm : "(empty)");
            return false;
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (ref->name[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_reference:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                afw_reasonf(reason, reason_cap, "duplicate_reference_name:name=%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_reference:name=%s:kind_empty", ref->name);
            return false;
        }
        if (!afw_tri_valid(ref->present) || !afw_tri_valid(ref->valid) || !afw_tri_valid(ref->independent)) {
            afw_reasonf(reason, reason_cap, "invalid_reference_state:name=%s", ref->name);
            return false;
        }
        if (ref->has_value && !afw_finite(ref->value)) {
            afw_reasonf(reason, reason_cap, "invalid_reference_value:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->has_value && ref->unit[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_reference_unit:name=%s:unit_missing_with_value", ref->name);
            return false;
        }
        if (ref->has_time_ms && !afw_finite(ref->time_ms)) {
            afw_reasonf(reason, reason_cap, "invalid_reference_time:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) {
            if (ref->missing_reason[0] == '\0') {
                afw_reasonf(reason, reason_cap, "reference_missing_reason_required:name=%s:present=%s:valid=%s",
                            ref->name, isp_eval_trace_tri_state_name(ref->present),
                            isp_eval_trace_tri_state_name(ref->valid));
                return false;
            }
        } else if (ref->source[0] == '\0') {
            afw_reasonf(reason, reason_cap, "reference_source_missing:name=%s", ref->name);
            return false;
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *value = &doc->values[i];

        if (value->name[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_value_definition:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        if (value->unit[0] == '\0') {
            afw_reasonf(reason, reason_cap, "invalid_value_definition:name=%s:unit_empty", value->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, value->name) == 0) {
                afw_reasonf(reason, reason_cap, "duplicate_value_column:name=%s", value->name);
                return false;
            }
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        const isp_eval_trace_arm_config *arm_cfg;
        int arm_slot;

        if (frame->arm != 'A' && frame->arm != 'B') {
            afw_reasonf(reason, reason_cap, "invalid_frame_arm:frame_index=%llu",
                        (unsigned long long)frame->frame_index);
            return false;
        }
        arm_slot = frame->arm == 'A' ? 0 : 1;
        arm_cfg = frame->arm == 'A' ? &doc->arm_a : &doc->arm_b;
        if (!frame->time_valid || !afw_finite(frame->time_ms)) {
            afw_reasonf(reason, reason_cap, "invalid_frame_time:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (strcmp(frame->source, doc->source) != 0 || strcmp(frame->device, doc->device) != 0 ||
            strcmp(frame->scene, doc->scene) != 0) {
            afw_reasonf(reason, reason_cap,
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
            afw_reasonf(reason, reason_cap,
                        "frame_config_conflict:arm=%c:frame_index=%llu:frame_config_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (!afw_tri_valid(frame->effective) || !afw_tri_valid(frame->readback_ok) ||
            !afw_tri_valid(frame->stable) || !afw_tri_valid(frame->perturbation) ||
            !afw_tri_valid(frame->reference_present) || !afw_tri_valid(frame->reference_valid) ||
            !afw_tri_valid(frame->reference_independent)) {
            afw_reasonf(reason, reason_cap, "invalid_frame_tri_state:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if ((frame->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && frame->effective != arm_cfg->effective) ||
            (frame->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             frame->readback_ok != arm_cfg->readback_ok)) {
            afw_reasonf(reason, reason_cap,
                        "frame_state_conflict:arm=%c:frame_index=%llu:frame_state_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->event_id[0] != '\0') {
            const isp_eval_trace_event *event = afw_find_event(doc, frame->event_id);

            if (event == NULL) {
                afw_reasonf(reason, reason_cap,
                            "frame_event_unknown:arm=%c:frame_index=%llu:event_id=%s", frame->arm,
                            (unsigned long long)frame->frame_index, frame->event_id);
                return false;
            }
            if (frame->event_kind[0] != '\0' && strcmp(frame->event_kind, event->kind) != 0) {
                afw_reasonf(reason, reason_cap,
                            "frame_event_kind_mismatch:event=%s:frame_kind=%s:manifest_kind=%s",
                            event->id, frame->event_kind, event->kind);
                return false;
            }
            if (!frame->event_time_valid || !afw_finite(frame->event_time_ms) ||
                afw_abs(frame->event_time_ms - event->time_ms) > 1.0e-6) {
                afw_reasonf(reason, reason_cap,
                            "frame_event_time_mismatch:event=%s:arm=%c:frame_index=%llu", event->id,
                            frame->arm, (unsigned long long)frame->frame_index);
                return false;
            }
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == frame->arm && doc->frames[j].frame_index == frame->frame_index) {
                afw_reasonf(reason, reason_cap,
                            "duplicate_frame:arm=%c:frame_index=%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
        if (have_prev_time[arm_slot] && frame->time_ms < prev_time[arm_slot] - AFW_EPS) {
            afw_reasonf(reason, reason_cap,
                        "frame_time_order_invalid:arm=%c:frame_index=%llu:time_ms=%.3f:previous=%.3f",
                        frame->arm, (unsigned long long)frame->frame_index, frame->time_ms,
                        prev_time[arm_slot]);
            return false;
        }
        prev_time[arm_slot] = frame->time_ms;
        have_prev_time[arm_slot] = true;
        for (j = 0u; j < doc->value_count; ++j) {
            if (frame->value_valid[j] && !afw_finite(frame->values[j])) {
                afw_reasonf(reason, reason_cap,
                            "frame_value_not_finite:arm=%c:frame_index=%llu:column=%s", frame->arm,
                            (unsigned long long)frame->frame_index, doc->values[j].name);
                return false;
            }
        }
    }
    return true;
}

static bool afw_check_evidence_declarations(const isp_eval_trace_document *doc, char *reason, size_t reason_cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];

        if (frame->missing_fields[0] != '\0') {
            afw_reasonf(reason, reason_cap, "missing_fields:%s:arm=%c:frame_index=%llu", frame->missing_fields,
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_missing[0] != '\0') {
            afw_reasonf(reason, reason_cap, "frame_reference_missing:%s:arm=%c:frame_index=%llu",
                        frame->reference_missing, frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            afw_reasonf(reason, reason_cap,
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

static bool afw_required_reference(const isp_eval_trace_document *doc, const isp_eval_trace_reference **out_ref,
                                   char *reason, size_t reason_cap)
{
    const isp_eval_trace_reference *ref = afw_find_reference(doc, "af_target");

    if (ref == NULL) {
        afw_reasonf(reason, reason_cap, "missing_reference:af_target");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        afw_reasonf(reason, reason_cap, "reference_not_present:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        afw_reasonf(reason, reason_cap, "reference_not_valid:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        afw_reasonf(reason, reason_cap, "reference_not_independent:af_target");
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        afw_reasonf(reason, reason_cap, "reference_declared_missing:af_target:%s", ref->missing_reason);
        return false;
    }
    if (!ref->has_value || !afw_finite(ref->value)) {
        afw_reasonf(reason, reason_cap, "reference_value_missing:af_target:expected_target_steps");
        return false;
    }
    if (strcmp(ref->unit, "steps") != 0) {
        afw_reasonf(reason, reason_cap, "reference_unit_mismatch:af_target:expected=steps:got=%s",
                    ref->unit[0] != '\0' ? ref->unit : "(empty)");
        return false;
    }
    *out_ref = ref;
    return true;
}

static int afw_find_column(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool afw_get_value(const isp_eval_trace_frame *frame, int column, const char *name, double *out,
                          char *reason, size_t reason_cap)
{
    if (column < 0) {
        afw_reasonf(reason, reason_cap, "missing_value_column:%s", name);
        return false;
    }
    if (!frame->value_valid[column]) {
        afw_reasonf(reason, reason_cap, "missing_value:%s:arm=%c:frame_index=%llu", name, frame->arm,
                    (unsigned long long)frame->frame_index);
        return false;
    }
    if (!afw_finite(frame->values[column])) {
        afw_reasonf(reason, reason_cap, "invalid_value:%s:not_finite:arm=%c:frame_index=%llu", name,
                    frame->arm, (unsigned long long)frame->frame_index);
        return false;
    }
    *out = frame->values[column];
    return true;
}

static bool afw_find_disturbance_event(const isp_eval_trace_document *doc, const isp_eval_trace_event **out_event,
                                       char *reason, size_t reason_cap)
{
    const isp_eval_trace_event *found = NULL;
    size_t count = 0u;
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if ((strcmp(event->kind, "perturbation") == 0 || strcmp(event->kind, "stimulus") == 0) &&
            strcmp(event->arm, "both") == 0) {
            if (found == NULL) {
                found = event;
            }
            ++count;
        }
    }
    if (count == 0u) {
        afw_reasonf(reason, reason_cap,
                    "missing_perturbation_event:kind=perturbation|stimulus:arm=both:expected=1");
        return false;
    }
    if (count > 1u) {
        afw_reasonf(reason, reason_cap, "ambiguous_perturbation_event:count=%lu:expected=1",
                    (unsigned long)count);
        return false;
    }
    *out_event = found;
    return true;
}

static const isp_eval_trace_frame *afw_find_response_row(const isp_eval_trace_document *doc,
                                                         const isp_eval_trace_event *event, char arm)
{
    size_t i;
    double low = event->time_ms - AFW_EPS;
    double high = event->time_ms + (double)doc->sync_tolerance_ms + AFW_EPS;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];

        if (frame->arm == arm && frame->time_valid && frame->time_ms >= low && frame->time_ms <= high) {
            return frame;
        }
    }
    return NULL;
}

typedef struct afw_row_values {
    double start_steps;
    double end_steps;
    double peak_ratio;
    double leak_ratio;
    double latency_ms;
} afw_row_values;

static bool afw_process_row(const isp_eval_trace_frame *frame, const isp_eval_trace_event *event,
                            const int cols[6], double target_steps, afw_row_values *out, char *reason,
                            size_t reason_cap)
{
    double start_steps;
    double end_steps;
    double in_peak;
    double total_peak;
    double out_energy;
    double total_energy;
    double latency_ms;

    if (!afw_get_value(frame, cols[0], AFW_COL_START, &start_steps, reason, reason_cap) ||
        !afw_get_value(frame, cols[1], AFW_COL_END, &end_steps, reason, reason_cap) ||
        !afw_get_value(frame, cols[2], AFW_COL_IN_PEAK, &in_peak, reason, reason_cap) ||
        !afw_get_value(frame, cols[3], AFW_COL_TOTAL_PEAK, &total_peak, reason, reason_cap) ||
        !afw_get_value(frame, cols[4], AFW_COL_OUT_ENERGY, &out_energy, reason, reason_cap) ||
        !afw_get_value(frame, cols[5], AFW_COL_TOTAL_ENERGY, &total_energy, reason, reason_cap)) {
        return false;
    }
    if (!(end_steps - start_steps > AFW_EPS)) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_config:start_ge_end:arm=%c:frame_index=%llu:start_steps=%.3f:end_steps=%.3f",
                    frame->arm, (unsigned long long)frame->frame_index, start_steps, end_steps);
        return false;
    }
    if (target_steps < start_steps - AFW_EPS || target_steps > end_steps + AFW_EPS) {
        afw_reasonf(reason, reason_cap,
                    "wrong_window:target_outside_window:arm=%c:frame_index=%llu:target_steps=%.3f:start_steps=%.3f:end_steps=%.3f",
                    frame->arm, (unsigned long long)frame->frame_index, target_steps, start_steps, end_steps);
        return false;
    }
    if (in_peak < -AFW_EPS) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:in_peak_negative:arm=%c:frame_index=%llu:in_peak=%.6f", frame->arm,
                    (unsigned long long)frame->frame_index, in_peak);
        return false;
    }
    if (!(total_peak > AFW_EPS)) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:total_peak_nonpositive:arm=%c:frame_index=%llu:total_peak=%.6f",
                    frame->arm, (unsigned long long)frame->frame_index, total_peak);
        return false;
    }
    if (in_peak > total_peak + AFW_EPS) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:in_peak_exceeds_total_peak:arm=%c:frame_index=%llu:in_peak=%.6f:total_peak=%.6f",
                    frame->arm, (unsigned long long)frame->frame_index, in_peak, total_peak);
        return false;
    }
    if (out_energy < -AFW_EPS) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:out_energy_negative:arm=%c:frame_index=%llu:out_energy=%.6f",
                    frame->arm, (unsigned long long)frame->frame_index, out_energy);
        return false;
    }
    if (!(total_energy > AFW_EPS)) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:total_energy_nonpositive:arm=%c:frame_index=%llu:total_energy=%.6f",
                    frame->arm, (unsigned long long)frame->frame_index, total_energy);
        return false;
    }
    if (out_energy > total_energy + AFW_EPS) {
        afw_reasonf(reason, reason_cap,
                    "invalid_window_stats:out_energy_exceeds_total_energy:arm=%c:frame_index=%llu:out_energy=%.6f:total_energy=%.6f",
                    frame->arm, (unsigned long long)frame->frame_index, out_energy, total_energy);
        return false;
    }
    latency_ms = frame->time_ms - event->time_ms;
    if (latency_ms < 0.0) {
        latency_ms = 0.0;
    }
    out->start_steps = start_steps;
    out->end_steps = end_steps;
    out->peak_ratio = in_peak / total_peak;
    if (out->peak_ratio > 1.0) {
        out->peak_ratio = 1.0;
    }
    if (out->peak_ratio < 0.0) {
        out->peak_ratio = 0.0;
    }
    out->leak_ratio = out_energy / total_energy;
    if (out->leak_ratio > 1.0) {
        out->leak_ratio = 1.0;
    }
    if (out->leak_ratio < 0.0) {
        out->leak_ratio = 0.0;
    }
    out->latency_ms = latency_ms;
    return true;
}

typedef struct afw_exec_state {
    bool contradicted;
    bool not_confirmed;
    bool missing;
    char contradicted_detail[ISP_EVAL_REASON_MAX];
    char not_confirmed_detail[ISP_EVAL_REASON_MAX];
    char missing_detail[ISP_EVAL_REASON_MAX];
} afw_exec_state;

static void afw_exec_note_contradiction(afw_exec_state *state, const char *detail)
{
    if (!state->contradicted) {
        state->contradicted = true;
        afw_copy(state->contradicted_detail, sizeof(state->contradicted_detail), detail);
    }
}

static void afw_exec_note_not_confirmed(afw_exec_state *state, const char *detail)
{
    if (!state->not_confirmed) {
        state->not_confirmed = true;
        afw_copy(state->not_confirmed_detail, sizeof(state->not_confirmed_detail), detail);
    }
}

static void afw_exec_note_missing(afw_exec_state *state, const char *detail)
{
    if (!state->missing) {
        state->missing = true;
        afw_copy(state->missing_detail, sizeof(state->missing_detail), detail);
    }
}

static void afw_exec_check_frame(const isp_eval_trace_document *doc, const isp_eval_trace_frame *frame,
                                 afw_exec_state *state)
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
        afw_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:config_requested/readback/applied_empty",
                    frame->arm, (unsigned long long)frame->frame_index);
        afw_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN || readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        afw_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:effective=%s:readback_ok=%s", frame->arm,
                    (unsigned long long)frame->frame_index, isp_eval_trace_tri_state_name(effective),
                    isp_eval_trace_tri_state_name(readback_ok));
        afw_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afw_reasonf(detail, sizeof(detail),
                    "execution_contradiction:arm=%c:frame_index=%llu:effective=yes:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afw_exec_note_contradiction(state, detail);
    }
    if (readback[0] != '\0' && applied[0] != '\0' && strcmp(readback, applied) != 0) {
        if (effective == ISP_EVAL_TRACE_TRI_YES || readback_ok == ISP_EVAL_TRACE_TRI_YES) {
            afw_reasonf(detail, sizeof(detail),
                        "execution_contradiction:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afw_exec_note_contradiction(state, detail);
        } else if (effective == ISP_EVAL_TRACE_TRI_NO || readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            afw_reasonf(detail, sizeof(detail),
                        "execution_not_confirmed:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afw_exec_note_not_confirmed(state, detail);
        }
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        afw_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:effective=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afw_exec_note_not_confirmed(state, detail);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afw_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afw_exec_note_not_confirmed(state, detail);
    }
}

static void afw_eval_hardware(const isp_eval_trace_document *doc, isp_eval_trace_result *out)
{
    static const char *const arms = "AB";
    afw_exec_state state;
    const isp_eval_trace_event *event = NULL;
    char detail[ISP_EVAL_REASON_MAX];
    int a;

    memset(&state, 0, sizeof(state));
    if (!afw_find_disturbance_event(doc, &event, detail, sizeof(detail))) {
        afw_exec_note_missing(&state, detail);
    } else {
        for (a = 0; a < 2; ++a) {
            const isp_eval_trace_frame *row = afw_find_response_row(doc, event, arms[a]);

            if (row == NULL) {
                afw_reasonf(detail, sizeof(detail),
                            "missing_execution_frames:arm=%c:no_aligned_perturbation_response_row", arms[a]);
                afw_exec_note_missing(&state, detail);
                continue;
            }
            afw_exec_check_frame(doc, row, &state);
        }
    }
    if (state.contradicted) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        afw_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.contradicted_detail);
        return;
    }
    if (state.not_confirmed) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        afw_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.not_confirmed_detail);
        return;
    }
    if (state.missing) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afw_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), state.missing_detail);
        return;
    }
    if (strcmp(doc->provenance, "device_record") != 0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afw_reasonf(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                    "provenance_not_device_record:%s:synthetic_or_non_device_cannot_confirm_hardware",
                    doc->provenance);
        return;
    }
    out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    afw_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
             "execution_evidence_confirmed:both_arms:event_aligned:readback_applied_effective_ok");
}

static isp_eval_status afw_fail_unverified(isp_eval_trace_result *out, isp_eval_metric_result *peak_ratio,
                                           isp_eval_metric_result *latency, isp_eval_metric_result *leak_ratio,
                                           const char *reason)
{
    isp_eval_metric_set_invalid(peak_ratio, reason);
    isp_eval_metric_set_invalid(latency, reason);
    isp_eval_metric_set_invalid(leak_ratio, reason);
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    afw_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    afw_reasonf(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:%s", reason);
    return ISP_EVAL_OK;
}

static isp_eval_status afw_fail_missing_column(isp_eval_trace_result *out, isp_eval_metric_result *peak_ratio,
                                               isp_eval_metric_result *latency, isp_eval_metric_result *leak_ratio,
                                               int cols[6])
{
    static const char *const names[6] = {AFW_COL_START,       AFW_COL_END,        AFW_COL_IN_PEAK,
                                         AFW_COL_TOTAL_PEAK,  AFW_COL_OUT_ENERGY, AFW_COL_TOTAL_ENERGY};
    char detail[ISP_EVAL_REASON_MAX];
    int ci;

    for (ci = 0; ci < 6; ++ci) {
        if (cols[ci] < 0) {
            afw_reasonf(detail, sizeof(detail), "missing_value_column:%s", names[ci]);
            return afw_fail_unverified(out, peak_ratio, latency, leak_ratio, detail);
        }
    }
    return afw_fail_unverified(out, peak_ratio, latency, leak_ratio, "missing_value_column:unknown");
}

isp_eval_status isp_eval_trace_eval_af_window(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err)
{
    isp_eval_metric_result *m_peak_ratio;
    isp_eval_metric_result *m_latency;
    isp_eval_metric_result *m_leak_ratio;
    char detail[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    const isp_eval_trace_reference *ref = NULL;
    const isp_eval_trace_event *event = NULL;
    const isp_eval_trace_frame *row_a;
    const isp_eval_trace_frame *row_b;
    int cols[6];
    afw_row_values values_a;
    afw_row_values values_b;
    double peak_delta;
    double peak_tol;
    double latency_delta;
    double latency_tol;
    double leak_delta;
    double leak_tol;
    bool peak_improved;
    bool peak_worse;
    bool latency_improved;
    bool latency_worse;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AF_WINDOW);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    m_peak_ratio =
        isp_eval_trace_result_add_metric(out, "af_window_peak_ratio", "AF window peak ratio",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_HIGHER_IS_BETTER, "ratio");
    m_latency = isp_eval_trace_result_add_metric(out, "af_window_latency_ms", "AF window latency",
                                                 ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms");
    m_leak_ratio =
        isp_eval_trace_result_add_metric(out, "af_window_leak_ratio", "AF window leak ratio",
                                         ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    if (m_peak_ratio == NULL || m_latency == NULL || m_leak_ratio == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add af_window metric entries");
    }

    if (!afw_validate_document(document, ISP_EVAL_TRACE_MODULE_AF_WINDOW, detail, sizeof(detail))) {
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        afw_reasonf(out->log_format_reason, sizeof(out->log_format_reason), "invalid:%s", detail);
        afw_reasonf(reason, sizeof(reason), "log_format_invalid:%s", detail);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        afw_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afw_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), reason);
        isp_eval_metric_set_invalid(m_peak_ratio, reason);
        isp_eval_metric_set_invalid(m_latency, reason);
        isp_eval_metric_set_invalid(m_leak_ratio, reason);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        afw_copy(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:log_format_invalid");
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    afw_copy(out->log_format_reason, sizeof(out->log_format_reason), "valid");
    afw_eval_hardware(document, out);

    if (!afw_check_evidence_declarations(document, detail, sizeof(detail))) {
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (!afw_required_reference(document, &ref, detail, sizeof(detail))) {
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (!afw_find_disturbance_event(document, &event, detail, sizeof(detail))) {
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    cols[0] = afw_find_column(document, AFW_COL_START);
    cols[1] = afw_find_column(document, AFW_COL_END);
    cols[2] = afw_find_column(document, AFW_COL_IN_PEAK);
    cols[3] = afw_find_column(document, AFW_COL_TOTAL_PEAK);
    cols[4] = afw_find_column(document, AFW_COL_OUT_ENERGY);
    cols[5] = afw_find_column(document, AFW_COL_TOTAL_ENERGY);
    if (cols[0] < 0 || cols[1] < 0 || cols[2] < 0 || cols[3] < 0 || cols[4] < 0 || cols[5] < 0) {
        return afw_fail_missing_column(out, m_peak_ratio, m_latency, m_leak_ratio, cols);
    }
    row_a = afw_find_response_row(document, event, 'A');
    row_b = afw_find_response_row(document, event, 'B');
    if (row_a == NULL) {
        afw_reasonf(detail, sizeof(detail),
                    "unaligned_window_row:arm=A:event=%s:tol_ms=%u:no_post_event_frame_within_sync_tolerance",
                    event->id, (unsigned int)document->sync_tolerance_ms);
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (row_b == NULL) {
        afw_reasonf(detail, sizeof(detail),
                    "unaligned_window_row:arm=B:event=%s:tol_ms=%u:no_post_event_frame_within_sync_tolerance",
                    event->id, (unsigned int)document->sync_tolerance_ms);
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (!afw_process_row(row_a, event, cols, ref->value, &values_a, detail, sizeof(detail))) {
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (!afw_process_row(row_b, event, cols, ref->value, &values_b, detail, sizeof(detail))) {
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }
    if (afw_abs(values_a.start_steps - values_b.start_steps) > AFW_EPS ||
        afw_abs(values_a.end_steps - values_b.end_steps) > AFW_EPS) {
        afw_reasonf(detail, sizeof(detail),
                    "window_config_mismatch:A_start=%.3f:A_end=%.3f:B_start=%.3f:B_end=%.3f",
                    values_a.start_steps, values_a.end_steps, values_b.start_steps, values_b.end_steps);
        return afw_fail_unverified(out, m_peak_ratio, m_latency, m_leak_ratio, detail);
    }

    isp_eval_metric_set_valid(m_peak_ratio, values_a.peak_ratio, values_b.peak_ratio);
    isp_eval_metric_set_valid(m_latency, values_a.latency_ms, values_b.latency_ms);
    isp_eval_metric_set_valid(m_leak_ratio, values_a.leak_ratio, values_b.leak_ratio);

    leak_tol = afw_max(AFW_LEAK_RATIO_TOL_ABS, AFW_LEAK_RATIO_TOL_REL * afw_abs(values_a.leak_ratio));
    leak_delta = values_b.leak_ratio - values_a.leak_ratio;
    if (leak_delta >= leak_tol) {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
        afw_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_cost:af_window_leak_ratio:A=%.4f:B=%.4f:delta=%.4f:tol=%.4f",
                    values_a.leak_ratio, values_b.leak_ratio, leak_delta, leak_tol);
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
        afw_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_clean:af_window_leak_ratio:A=%.4f:B=%.4f:delta=%.4f:tol=%.4f",
                    values_a.leak_ratio, values_b.leak_ratio, leak_delta, leak_tol);
    }

    peak_tol = afw_max(AFW_PEAK_RATIO_TOL_ABS, AFW_PEAK_RATIO_TOL_REL * afw_abs(values_a.peak_ratio));
    latency_tol = afw_max(AFW_LATENCY_TOL_ABS_MS, AFW_LATENCY_TOL_REL * afw_abs(values_a.latency_ms));
    peak_delta = values_b.peak_ratio - values_a.peak_ratio;
    latency_delta = values_b.latency_ms - values_a.latency_ms;
    peak_improved = peak_delta >= peak_tol;
    peak_worse = -peak_delta >= peak_tol;
    latency_improved = -latency_delta >= latency_tol;
    latency_worse = latency_delta >= latency_tol;

    if (peak_worse || latency_worse) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
        afw_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "worse:af_window_peak_ratio_delta=%.4f:tol=%.4f:af_window_latency_ms_delta=%.3f:tol=%.3f",
                    peak_delta, peak_tol, latency_delta, latency_tol);
    } else if (peak_improved || latency_improved) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
        afw_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "improved:af_window_peak_ratio_delta=%.4f:tol=%.4f:af_window_latency_ms_delta=%.3f:tol=%.3f",
                    peak_delta, peak_tol, latency_delta, latency_tol);
    } else {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
        afw_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "no_significant_change:af_window_peak_ratio_delta=%.4f:tol=%.4f:af_window_latency_ms_delta=%.3f:tol=%.3f",
                    peak_delta, peak_tol, latency_delta, latency_tol);
    }
    return ISP_EVAL_OK;
}
