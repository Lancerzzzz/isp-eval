/*
 * A09 AF search/tracking trace evaluator (trace schema 1, contract section
 * 13.5).
 *
 * Pure C11, in-memory document evaluation only: no SDK, no device, no IO.
 * Separates log_format / controlled_ab / hardware_evidence and side_effect;
 * all default to UNVERIFIED/UNMEASURED.
 *
 * Scope: near/far target focus time, residual focus error and hunting/loss-of-
 * lock count against independent near/far target reference values (steps) and
 * an actual motor position log. `stable=yes` and hunting are never accepted as
 * self-proof of successful focus.
 *
 * Definitions and empirical thresholds are frozen in docs/trace_af_search.md.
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
#include <stdlib.h>
#include <string.h>

#define AFS_EPS 1.0e-9
#define AFS_LOCK_TOL_STEPS 2.0
#define AFS_MOVE_TOL_STEPS 0.5
#define AFS_FOCUS_TIME_TOL_ABS_MS 5.0
#define AFS_FOCUS_TIME_TOL_REL 0.05
#define AFS_FOCUS_ERROR_TOL_ABS_STEPS 0.5
#define AFS_FOCUS_ERROR_TOL_REL 0.05

#define AFS_COL_POSITION "af_motor_position_steps"

static bool afs_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double afs_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static double afs_max(double a, double b)
{
    return a > b ? a : b;
}

static void afs_copy(char *dst, size_t cap, const char *src)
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

static void afs_reasonf(char *dst, size_t cap, const char *fmt, ...)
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

static bool afs_tri_valid(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool afs_event_kind_valid(const char *kind)
{
    return strcmp(kind, "perturbation") == 0 || strcmp(kind, "stimulus") == 0 || strcmp(kind, "restore") == 0 ||
           strcmp(kind, "settle") == 0 || strcmp(kind, "capability") == 0 || strcmp(kind, "query") == 0 ||
           strcmp(kind, "reference") == 0;
}

static bool afs_event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 || strcmp(arm, "none") == 0;
}

static char afs_lower_char(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static bool afs_char_ident(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static bool afs_starts_with_ci(const char *text, const char *prefix)
{
    size_t i;

    for (i = 0u; prefix[i] != '\0'; ++i) {
        if (text[i] == '\0' || afs_lower_char(text[i]) != afs_lower_char(prefix[i])) {
            return false;
        }
    }
    return true;
}

static bool afs_contains_ci(const char *haystack, const char *needle)
{
    size_t i;

    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    for (i = 0u; haystack[i] != '\0'; ++i) {
        if (afs_starts_with_ci(&haystack[i], needle)) {
            return true;
        }
    }
    return false;
}

static const isp_eval_trace_event *afs_find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static const isp_eval_trace_reference *afs_find_reference(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (strcmp(doc->references[i].name, name) == 0) {
            return &doc->references[i];
        }
    }
    return NULL;
}

static bool afs_validate_arm(const isp_eval_trace_arm_config *arm, const char *name, char *reason,
                             size_t reason_cap)
{
    if (arm->config_requested[0] == '\0') {
        afs_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_requested", name);
        return false;
    }
    if (arm->config_readback[0] == '\0') {
        afs_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_readback", name);
        return false;
    }
    if (arm->config_applied[0] == '\0') {
        afs_reasonf(reason, reason_cap, "missing_arm_config:arm=%s:field=config_applied", name);
        return false;
    }
    if (!afs_tri_valid(arm->effective)) {
        afs_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=effective", name);
        return false;
    }
    if (!afs_tri_valid(arm->readback_ok)) {
        afs_reasonf(reason, reason_cap, "invalid_arm_state:arm=%s:field=readback_ok", name);
        return false;
    }
    return true;
}

static bool afs_validate_document(const isp_eval_trace_document *doc, isp_eval_trace_module expected,
                                  char *reason, size_t reason_cap)
{
    size_t i;
    size_t j;
    bool have_prev_time[2] = {false, false};
    double prev_time[2] = {0.0, 0.0};

    if (doc->module != expected) {
        afs_reasonf(reason, reason_cap, "module_mismatch:expected=%s:got=%s",
                    isp_eval_trace_module_name(expected), isp_eval_trace_module_name(doc->module));
        return false;
    }
    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        afs_reasonf(reason, reason_cap, "unsupported_trace_schema:expected=%u:got=%u",
                    (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION, (unsigned int)doc->trace_schema);
        return false;
    }
    if (strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        afs_reasonf(reason, reason_cap, "unsupported_time_basis:expected=%s:got=%s",
                    ISP_EVAL_TRACE_TIME_BASIS, doc->time_basis[0] != '\0' ? doc->time_basis : "(empty)");
        return false;
    }
    if (doc->trace_id[0] == '\0' || doc->source[0] == '\0' || doc->device[0] == '\0' ||
        doc->scene[0] == '\0' || doc->provenance[0] == '\0' || doc->frames_csv[0] == '\0') {
        afs_reasonf(reason, reason_cap,
                    "missing_trace_metadata:one_of_trace_id/source/device/scene/provenance/frames_csv");
        return false;
    }
    if (!afs_validate_arm(&doc->arm_a, "A", reason, reason_cap)) {
        return false;
    }
    if (!afs_validate_arm(&doc->arm_b, "B", reason, reason_cap)) {
        return false;
    }
    if (doc->event_count == 0u || doc->event_count > ISP_EVAL_TRACE_MAX_EVENTS) {
        afs_reasonf(reason, reason_cap, "invalid_event_count:got=%lu:min=1:max=%u",
                    (unsigned long)doc->event_count, (unsigned int)ISP_EVAL_TRACE_MAX_EVENTS);
        return false;
    }
    if (doc->reference_count > ISP_EVAL_TRACE_MAX_REFERENCES) {
        afs_reasonf(reason, reason_cap, "invalid_reference_count:got=%lu:max=%u",
                    (unsigned long)doc->reference_count, (unsigned int)ISP_EVAL_TRACE_MAX_REFERENCES);
        return false;
    }
    if (doc->value_count > ISP_EVAL_TRACE_MAX_VALUES) {
        afs_reasonf(reason, reason_cap, "invalid_value_count:got=%lu:max=%u",
                    (unsigned long)doc->value_count, (unsigned int)ISP_EVAL_TRACE_MAX_VALUES);
        return false;
    }
    if (doc->frame_count > 0u && doc->frames == NULL) {
        afs_reasonf(reason, reason_cap, "missing_frames:frame_count=%lu:frames=null",
                    (unsigned long)doc->frame_count);
        return false;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];

        if (event->id[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_event:index=%lu:id_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, event->id) == 0) {
                afs_reasonf(reason, reason_cap, "duplicate_event_id:id=%s", event->id);
                return false;
            }
        }
        if (!afs_event_kind_valid(event->kind)) {
            afs_reasonf(reason, reason_cap, "invalid_event_kind:event=%s:kind=%s", event->id,
                        event->kind[0] != '\0' ? event->kind : "(empty)");
            return false;
        }
        if (!event->time_valid || !afs_finite(event->time_ms)) {
            afs_reasonf(reason, reason_cap, "invalid_event_time:event=%s", event->id);
            return false;
        }
        if (!afs_event_arm_valid(event->arm)) {
            afs_reasonf(reason, reason_cap, "invalid_event_arm:event=%s:arm=%s", event->id,
                        event->arm[0] != '\0' ? event->arm : "(empty)");
            return false;
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (ref->name[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_reference:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                afs_reasonf(reason, reason_cap, "duplicate_reference_name:name=%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_reference:name=%s:kind_empty", ref->name);
            return false;
        }
        if (!afs_tri_valid(ref->present) || !afs_tri_valid(ref->valid) || !afs_tri_valid(ref->independent)) {
            afs_reasonf(reason, reason_cap, "invalid_reference_state:name=%s", ref->name);
            return false;
        }
        if (ref->has_value && !afs_finite(ref->value)) {
            afs_reasonf(reason, reason_cap, "invalid_reference_value:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->has_value && ref->unit[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_reference_unit:name=%s:unit_missing_with_value", ref->name);
            return false;
        }
        if (ref->has_time_ms && !afs_finite(ref->time_ms)) {
            afs_reasonf(reason, reason_cap, "invalid_reference_time:name=%s:not_finite", ref->name);
            return false;
        }
        if (ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) {
            if (ref->missing_reason[0] == '\0') {
                afs_reasonf(reason, reason_cap, "reference_missing_reason_required:name=%s:present=%s:valid=%s",
                            ref->name, isp_eval_trace_tri_state_name(ref->present),
                            isp_eval_trace_tri_state_name(ref->valid));
                return false;
            }
        } else if (ref->source[0] == '\0') {
            afs_reasonf(reason, reason_cap, "reference_source_missing:name=%s", ref->name);
            return false;
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *value = &doc->values[i];

        if (value->name[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_value_definition:index=%lu:name_empty", (unsigned long)i);
            return false;
        }
        if (value->unit[0] == '\0') {
            afs_reasonf(reason, reason_cap, "invalid_value_definition:name=%s:unit_empty", value->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, value->name) == 0) {
                afs_reasonf(reason, reason_cap, "duplicate_value_column:name=%s", value->name);
                return false;
            }
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        const isp_eval_trace_arm_config *arm_cfg;
        int arm_slot;

        if (frame->arm != 'A' && frame->arm != 'B') {
            afs_reasonf(reason, reason_cap, "invalid_frame_arm:frame_index=%llu",
                        (unsigned long long)frame->frame_index);
            return false;
        }
        arm_slot = frame->arm == 'A' ? 0 : 1;
        arm_cfg = frame->arm == 'A' ? &doc->arm_a : &doc->arm_b;
        if (!frame->time_valid || !afs_finite(frame->time_ms)) {
            afs_reasonf(reason, reason_cap, "invalid_frame_time:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (strcmp(frame->source, doc->source) != 0 || strcmp(frame->device, doc->device) != 0 ||
            strcmp(frame->scene, doc->scene) != 0) {
            afs_reasonf(reason, reason_cap,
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
            afs_reasonf(reason, reason_cap,
                        "frame_config_conflict:arm=%c:frame_index=%llu:frame_config_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (!afs_tri_valid(frame->effective) || !afs_tri_valid(frame->readback_ok) ||
            !afs_tri_valid(frame->stable) || !afs_tri_valid(frame->perturbation) ||
            !afs_tri_valid(frame->reference_present) || !afs_tri_valid(frame->reference_valid) ||
            !afs_tri_valid(frame->reference_independent)) {
            afs_reasonf(reason, reason_cap, "invalid_frame_tri_state:arm=%c:frame_index=%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if ((frame->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && frame->effective != arm_cfg->effective) ||
            (frame->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             arm_cfg->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
             frame->readback_ok != arm_cfg->readback_ok)) {
            afs_reasonf(reason, reason_cap,
                        "frame_state_conflict:arm=%c:frame_index=%llu:frame_state_differs_from_manifest_arm",
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->event_id[0] != '\0') {
            const isp_eval_trace_event *event = afs_find_event(doc, frame->event_id);

            if (event == NULL) {
                afs_reasonf(reason, reason_cap,
                            "frame_event_unknown:arm=%c:frame_index=%llu:event_id=%s", frame->arm,
                            (unsigned long long)frame->frame_index, frame->event_id);
                return false;
            }
            if (frame->event_kind[0] != '\0' && strcmp(frame->event_kind, event->kind) != 0) {
                afs_reasonf(reason, reason_cap,
                            "frame_event_kind_mismatch:event=%s:frame_kind=%s:manifest_kind=%s",
                            event->id, frame->event_kind, event->kind);
                return false;
            }
            if (!frame->event_time_valid || !afs_finite(frame->event_time_ms) ||
                afs_abs(frame->event_time_ms - event->time_ms) > 1.0e-6) {
                afs_reasonf(reason, reason_cap,
                            "frame_event_time_mismatch:event=%s:arm=%c:frame_index=%llu", event->id,
                            frame->arm, (unsigned long long)frame->frame_index);
                return false;
            }
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == frame->arm && doc->frames[j].frame_index == frame->frame_index) {
                afs_reasonf(reason, reason_cap,
                            "duplicate_frame:arm=%c:frame_index=%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
        if (have_prev_time[arm_slot] && frame->time_ms < prev_time[arm_slot] - AFS_EPS) {
            afs_reasonf(reason, reason_cap,
                        "frame_time_order_invalid:arm=%c:frame_index=%llu:time_ms=%.3f:previous=%.3f",
                        frame->arm, (unsigned long long)frame->frame_index, frame->time_ms,
                        prev_time[arm_slot]);
            return false;
        }
        prev_time[arm_slot] = frame->time_ms;
        have_prev_time[arm_slot] = true;
        for (j = 0u; j < doc->value_count; ++j) {
            if (frame->value_valid[j] && !afs_finite(frame->values[j])) {
                afs_reasonf(reason, reason_cap,
                            "frame_value_not_finite:arm=%c:frame_index=%llu:column=%s", frame->arm,
                            (unsigned long long)frame->frame_index, doc->values[j].name);
                return false;
            }
        }
    }
    return true;
}

static bool afs_check_evidence_declarations(const isp_eval_trace_document *doc, char *reason, size_t reason_cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];

        if (frame->missing_fields[0] != '\0') {
            afs_reasonf(reason, reason_cap, "missing_fields:%s:arm=%c:frame_index=%llu", frame->missing_fields,
                        frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_missing[0] != '\0') {
            afs_reasonf(reason, reason_cap, "frame_reference_missing:%s:arm=%c:frame_index=%llu",
                        frame->reference_missing, frame->arm, (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            afs_reasonf(reason, reason_cap,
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

static int afs_find_column(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool afs_get_value(const isp_eval_trace_frame *frame, int column, const char *name, double *out,
                          char *reason, size_t reason_cap)
{
    if (column < 0) {
        afs_reasonf(reason, reason_cap, "missing_value_column:%s", name);
        return false;
    }
    if (!frame->value_valid[column]) {
        afs_reasonf(reason, reason_cap, "missing_value:%s:arm=%c:frame_index=%llu", name, frame->arm,
                    (unsigned long long)frame->frame_index);
        return false;
    }
    if (!afs_finite(frame->values[column])) {
        afs_reasonf(reason, reason_cap, "invalid_value:%s:not_finite:arm=%c:frame_index=%llu", name,
                    frame->arm, (unsigned long long)frame->frame_index);
        return false;
    }
    *out = frame->values[column];
    return true;
}

static bool afs_parse_key_value(const char *text, const char *key, double *out)
{
    size_t key_len;
    size_t i;

    if (text == NULL || key == NULL || key[0] == '\0') {
        return false;
    }
    key_len = strlen(key);
    for (i = 0u; text[i] != '\0'; ++i) {
        size_t j;
        char *end = NULL;
        double value;

        if (i > 0u && afs_char_ident(text[i - 1u])) {
            continue;
        }
        if (!afs_starts_with_ci(&text[i], key)) {
            continue;
        }
        if (afs_char_ident(text[i + key_len])) {
            continue;
        }
        j = i + key_len;
        while (text[j] == ' ' || text[j] == '\t') {
            ++j;
        }
        if (text[j] != '=' && text[j] != ':') {
            continue;
        }
        ++j;
        while (text[j] == ' ' || text[j] == '\t') {
            ++j;
        }
        value = strtod(&text[j], &end);
        if (end == &text[j] || !afs_finite(value)) {
            continue;
        }
        *out = value;
        return true;
    }
    return false;
}

static bool afs_primary_reference(const isp_eval_trace_document *doc, const isp_eval_trace_reference **out_ref,
                                  char *reason, size_t reason_cap)
{
    const isp_eval_trace_reference *ref = afs_find_reference(doc, "af_target");

    if (ref == NULL) {
        afs_reasonf(reason, reason_cap, "missing_reference:af_target");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_present:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_valid:af_target:missing_reason=%s",
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_independent:af_target");
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        afs_reasonf(reason, reason_cap, "reference_declared_missing:af_target:%s", ref->missing_reason);
        return false;
    }
    *out_ref = ref;
    return true;
}

static bool afs_extra_target_reference(const isp_eval_trace_document *doc, const char *name, double *out_steps,
                                       char *reason, size_t reason_cap)
{
    const isp_eval_trace_reference *ref = afs_find_reference(doc, name);

    if (ref == NULL) {
        afs_reasonf(reason, reason_cap, "missing_near_far_reference:%s", name);
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_present:%s:missing_reason=%s", name,
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_valid:%s:missing_reason=%s", name,
                    ref->missing_reason[0] != '\0' ? ref->missing_reason : "(empty)");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        afs_reasonf(reason, reason_cap, "reference_not_independent:%s", name);
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        afs_reasonf(reason, reason_cap, "reference_declared_missing:%s:%s", name, ref->missing_reason);
        return false;
    }
    if (!ref->has_value || !afs_finite(ref->value)) {
        afs_reasonf(reason, reason_cap, "reference_value_missing:%s:expected_target_steps", name);
        return false;
    }
    if (strcmp(ref->unit, "steps") != 0) {
        afs_reasonf(reason, reason_cap, "reference_unit_mismatch:%s:expected=steps:got=%s", name,
                    ref->unit[0] != '\0' ? ref->unit : "(empty)");
        return false;
    }
    *out_steps = ref->value;
    return true;
}

typedef struct afs_targets {
    double near_steps;
    double far_steps;
} afs_targets;

static bool afs_resolve_targets(const isp_eval_trace_document *doc, const isp_eval_trace_reference *primary,
                                afs_targets *out, char *reason, size_t reason_cap)
{
    bool found_near = false;
    bool found_far = false;
    double near_steps = 0.0;
    double far_steps = 0.0;

    if (primary->expected[0] != '\0') {
        found_near = afs_parse_key_value(primary->expected, "near_steps", &near_steps);
        if (!found_near) {
            found_near = afs_parse_key_value(primary->expected, "near", &near_steps);
        }
        found_far = afs_parse_key_value(primary->expected, "far_steps", &far_steps);
        if (!found_far) {
            found_far = afs_parse_key_value(primary->expected, "far", &far_steps);
        }
        if (found_near && found_far) {
            if (afs_abs(near_steps - far_steps) <= AFS_EPS) {
                afs_reasonf(reason, reason_cap,
                            "invalid_near_far_reference:identical_near_far_steps:%.3f", near_steps);
                return false;
            }
            out->near_steps = near_steps;
            out->far_steps = far_steps;
            return true;
        }
        if (found_near || found_far) {
            if (primary->has_value && afs_finite(primary->value) && strcmp(primary->unit, "steps") == 0) {
                if (found_near) {
                    far_steps = primary->value;
                } else {
                    near_steps = primary->value;
                }
                if (afs_abs(near_steps - far_steps) <= AFS_EPS) {
                    afs_reasonf(reason, reason_cap,
                                "invalid_near_far_reference:identical_near_far_steps:%.3f", near_steps);
                    return false;
                }
                out->near_steps = near_steps;
                out->far_steps = far_steps;
                return true;
            }
            afs_reasonf(reason, reason_cap,
                        "invalid_near_far_reference:expected_partial_near_far_keys:has_near=%s:has_far=%s",
                        found_near ? "yes" : "no", found_far ? "yes" : "no");
            return false;
        }
    }
    {
        const isp_eval_trace_reference *near_ref = afs_find_reference(doc, "af_target_near");
        const isp_eval_trace_reference *far_ref = afs_find_reference(doc, "af_target_far");
        bool primary_value_usable = primary->has_value && afs_finite(primary->value) &&
                                    strcmp(primary->unit, "steps") == 0;

        if (near_ref != NULL && far_ref != NULL) {
            if (!afs_extra_target_reference(doc, "af_target_near", &near_steps, reason, reason_cap)) {
                return false;
            }
            if (!afs_extra_target_reference(doc, "af_target_far", &far_steps, reason, reason_cap)) {
                return false;
            }
        } else if (primary_value_usable && near_ref != NULL && far_ref == NULL) {
            if (!afs_extra_target_reference(doc, "af_target_near", &near_steps, reason, reason_cap)) {
                return false;
            }
            far_steps = primary->value;
        } else if (primary_value_usable && near_ref == NULL && far_ref != NULL) {
            if (!afs_extra_target_reference(doc, "af_target_far", &far_steps, reason, reason_cap)) {
                return false;
            }
            near_steps = primary->value;
        } else if (near_ref == NULL) {
            afs_reasonf(reason, reason_cap, "missing_near_far_reference:af_target_near");
            return false;
        } else {
            afs_reasonf(reason, reason_cap, "missing_near_far_reference:af_target_far");
            return false;
        }
    }
    if (afs_abs(near_steps - far_steps) <= AFS_EPS) {
        afs_reasonf(reason, reason_cap, "invalid_near_far_reference:identical_near_far_steps:%.3f", near_steps);
        return false;
    }
    out->near_steps = near_steps;
    out->far_steps = far_steps;
    return true;
}

static bool afs_find_phase_events(const isp_eval_trace_document *doc, const isp_eval_trace_event **near_event,
                                  const isp_eval_trace_event **far_event, char *reason, size_t reason_cap)
{
    const isp_eval_trace_event *near_found = NULL;
    const isp_eval_trace_event *far_found = NULL;
    size_t near_count = 0u;
    size_t far_count = 0u;
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *event = &doc->events[i];
        bool match_near;
        bool match_far;

        if ((strcmp(event->kind, "perturbation") != 0 && strcmp(event->kind, "stimulus") != 0) ||
            strcmp(event->arm, "both") != 0) {
            continue;
        }
        match_near = afs_contains_ci(event->id, "near");
        match_far = afs_contains_ci(event->id, "far");
        if (match_near && match_far) {
            afs_reasonf(reason, reason_cap,
                        "ambiguous_near_far_event:event=%s:contains_both_near_and_far", event->id);
            return false;
        }
        if (match_near) {
            if (near_found == NULL) {
                near_found = event;
            }
            ++near_count;
        }
        if (match_far) {
            if (far_found == NULL) {
                far_found = event;
            }
            ++far_count;
        }
    }
    if (near_count == 0u) {
        afs_reasonf(reason, reason_cap,
                    "missing_near_far_event:phase=near:expected=1:kind=perturbation|stimulus:arm=both");
        return false;
    }
    if (near_count > 1u) {
        afs_reasonf(reason, reason_cap, "ambiguous_near_far_events:phase=near:count=%lu:expected=1",
                    (unsigned long)near_count);
        return false;
    }
    if (far_count == 0u) {
        afs_reasonf(reason, reason_cap,
                    "missing_near_far_event:phase=far:expected=1:kind=perturbation|stimulus:arm=both");
        return false;
    }
    if (far_count > 1u) {
        afs_reasonf(reason, reason_cap, "ambiguous_near_far_events:phase=far:count=%lu:expected=1",
                    (unsigned long)far_count);
        return false;
    }
    if (afs_abs(near_found->time_ms - far_found->time_ms) <= AFS_EPS) {
        afs_reasonf(reason, reason_cap, "invalid_timing:near_far_events_same_time:time_ms=%.3f",
                    near_found->time_ms);
        return false;
    }
    *near_event = near_found;
    *far_event = far_found;
    return true;
}

static bool afs_frame_in_phase(const isp_eval_trace_frame *frame, char arm,
                               const isp_eval_trace_event *phase_event, const isp_eval_trace_event *other_event)
{
    if (frame->arm != arm || !frame->time_valid) {
        return false;
    }
    if (phase_event->time_ms < other_event->time_ms) {
        return frame->time_ms >= phase_event->time_ms && frame->time_ms < other_event->time_ms;
    }
    return frame->time_ms >= phase_event->time_ms;
}

typedef struct afs_phase_result {
    bool converged;
    double focus_time_ms;
    double focus_error_steps;
    double last_position_steps;
} afs_phase_result;

static bool afs_eval_phase(const isp_eval_trace_document *doc, char arm, const char *phase_name,
                           const isp_eval_trace_event *phase_event, const isp_eval_trace_event *other_event,
                           int col_position, double target_steps, afs_phase_result *out, char *reason,
                           size_t reason_cap)
{
    bool found_any = false;
    bool in_locked_run = false;
    double first_time_ms = 0.0;
    double run_start_time = 0.0;
    double last_position = 0.0;
    size_t i;

    memset(out, 0, sizeof(*out));
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        double position_steps;

        if (!afs_frame_in_phase(frame, arm, phase_event, other_event)) {
            continue;
        }
        if (!afs_get_value(frame, col_position, AFS_COL_POSITION, &position_steps, reason, reason_cap)) {
            return false;
        }
        if (!found_any) {
            found_any = true;
            first_time_ms = frame->time_ms;
        }
        last_position = position_steps;
        if (afs_abs(position_steps - target_steps) <= AFS_LOCK_TOL_STEPS + AFS_EPS) {
            if (!in_locked_run) {
                in_locked_run = true;
                run_start_time = frame->time_ms;
            }
        } else {
            in_locked_run = false;
        }
    }
    if (!found_any) {
        afs_reasonf(reason, reason_cap, "missing_phase_frames:arm=%c:phase=%s", arm, phase_name);
        return false;
    }
    if (first_time_ms - phase_event->time_ms > (double)doc->sync_tolerance_ms + AFS_EPS) {
        afs_reasonf(reason, reason_cap,
                    "unaligned_phase_start:arm=%c:phase=%s:delay_ms=%.3f:tol_ms=%u", arm, phase_name,
                    first_time_ms - phase_event->time_ms, (unsigned int)doc->sync_tolerance_ms);
        return false;
    }
    if (!in_locked_run) {
        afs_reasonf(reason, reason_cap,
                    "not_converged:arm=%c:phase=%s:last_steps=%.3f:target_steps=%.3f:tol_steps=%.1f", arm,
                    phase_name, last_position, target_steps, AFS_LOCK_TOL_STEPS);
        return false;
    }
    out->converged = true;
    out->focus_time_ms = run_start_time - phase_event->time_ms;
    if (out->focus_time_ms < 0.0) {
        out->focus_time_ms = 0.0;
    }
    out->focus_error_steps = afs_abs(last_position - target_steps);
    out->last_position_steps = last_position;
    return true;
}

static bool afs_compute_hunting(const isp_eval_trace_document *doc, int col_position, const afs_targets *targets,
                                const isp_eval_trace_event *near_event, const isp_eval_trace_event *far_event,
                                double hunting[2], char *reason, size_t reason_cap)
{
    static const char *const arms = "AB";
    const isp_eval_trace_event *phase_events[2];
    const isp_eval_trace_event *other_events[2];
    double phase_targets[2];
    int a;

    phase_events[0] = near_event;
    phase_events[1] = far_event;
    other_events[0] = far_event;
    other_events[1] = near_event;
    phase_targets[0] = targets->near_steps;
    phase_targets[1] = targets->far_steps;

    for (a = 0; a < 2; ++a) {
        char arm = arms[a];
        size_t arm_frames = 0u;
        size_t i;
        int p;

        hunting[a] = 0.0;
        for (i = 0u; i < doc->frame_count; ++i) {
            const isp_eval_trace_frame *frame = &doc->frames[i];
            double position_steps;

            if (frame->arm != arm) {
                continue;
            }
            if (!afs_get_value(frame, col_position, AFS_COL_POSITION, &position_steps, reason, reason_cap)) {
                return false;
            }
            ++arm_frames;
        }
        if (arm_frames == 0u) {
            afs_reasonf(reason, reason_cap, "missing_side_effect_frames:arm=%c", arm);
            return false;
        }
        for (p = 0; p < 2; ++p) {
            bool have_previous = false;
            double previous_position = 0.0;
            int previous_dir = 0;
            double reversals = 0.0;
            double loss_events = 0.0;
            bool seen_locked = false;

            for (i = 0u; i < doc->frame_count; ++i) {
                const isp_eval_trace_frame *frame = &doc->frames[i];
                double position_steps;

                if (!afs_frame_in_phase(frame, arm, phase_events[p], other_events[p])) {
                    continue;
                }
                if (!afs_get_value(frame, col_position, AFS_COL_POSITION, &position_steps, reason,
                                   reason_cap)) {
                    return false;
                }
                if (have_previous) {
                    double delta = position_steps - previous_position;
                    if (afs_abs(delta) > AFS_MOVE_TOL_STEPS) {
                        int dir = delta > 0.0 ? 1 : -1;
                        if (previous_dir != 0 && dir != previous_dir) {
                            reversals += 1.0;
                        }
                        previous_dir = dir;
                    }
                }
                previous_position = position_steps;
                have_previous = true;
                if (afs_abs(position_steps - phase_targets[p]) <= AFS_LOCK_TOL_STEPS + AFS_EPS) {
                    seen_locked = true;
                } else if (seen_locked) {
                    loss_events += 1.0;
                    seen_locked = false;
                }
            }
            hunting[a] += reversals + loss_events;
        }
    }
    return true;
}

typedef struct afs_exec_state {
    bool contradicted;
    bool not_confirmed;
    bool missing;
    char contradicted_detail[ISP_EVAL_REASON_MAX];
    char not_confirmed_detail[ISP_EVAL_REASON_MAX];
    char missing_detail[ISP_EVAL_REASON_MAX];
} afs_exec_state;

static void afs_exec_note_contradiction(afs_exec_state *state, const char *detail)
{
    if (!state->contradicted) {
        state->contradicted = true;
        afs_copy(state->contradicted_detail, sizeof(state->contradicted_detail), detail);
    }
}

static void afs_exec_note_not_confirmed(afs_exec_state *state, const char *detail)
{
    if (!state->not_confirmed) {
        state->not_confirmed = true;
        afs_copy(state->not_confirmed_detail, sizeof(state->not_confirmed_detail), detail);
    }
}

static void afs_exec_note_missing(afs_exec_state *state, const char *detail)
{
    if (!state->missing) {
        state->missing = true;
        afs_copy(state->missing_detail, sizeof(state->missing_detail), detail);
    }
}

static void afs_exec_check_frame(const isp_eval_trace_document *doc, const isp_eval_trace_frame *frame,
                                 afs_exec_state *state)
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
        afs_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:config_requested/readback/applied_empty",
                    frame->arm, (unsigned long long)frame->frame_index);
        afs_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN || readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        afs_reasonf(detail, sizeof(detail),
                    "missing_execution_field:arm=%c:frame_index=%llu:effective=%s:readback_ok=%s", frame->arm,
                    (unsigned long long)frame->frame_index, isp_eval_trace_tri_state_name(effective),
                    isp_eval_trace_tri_state_name(readback_ok));
        afs_exec_note_missing(state, detail);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afs_reasonf(detail, sizeof(detail),
                    "execution_contradiction:arm=%c:frame_index=%llu:effective=yes:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afs_exec_note_contradiction(state, detail);
    }
    if (readback[0] != '\0' && applied[0] != '\0' && strcmp(readback, applied) != 0) {
        if (effective == ISP_EVAL_TRACE_TRI_YES || readback_ok == ISP_EVAL_TRACE_TRI_YES) {
            afs_reasonf(detail, sizeof(detail),
                        "execution_contradiction:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afs_exec_note_contradiction(state, detail);
        } else if (effective == ISP_EVAL_TRACE_TRI_NO || readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            afs_reasonf(detail, sizeof(detail),
                        "execution_not_confirmed:arm=%c:frame_index=%llu:config_readback!=config_applied:effective=%s:readback_ok=%s",
                        frame->arm, (unsigned long long)frame->frame_index,
                        isp_eval_trace_tri_state_name(effective), isp_eval_trace_tri_state_name(readback_ok));
            afs_exec_note_not_confirmed(state, detail);
        }
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        afs_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:effective=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afs_exec_note_not_confirmed(state, detail);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        afs_reasonf(detail, sizeof(detail),
                    "execution_not_confirmed:arm=%c:frame_index=%llu:readback_ok=no", frame->arm,
                    (unsigned long long)frame->frame_index);
        afs_exec_note_not_confirmed(state, detail);
    }
}

static void afs_eval_hardware(const isp_eval_trace_document *doc, isp_eval_trace_result *out)
{
    static const char *const arms = "AB";
    const isp_eval_trace_event *near_event = NULL;
    const isp_eval_trace_event *far_event = NULL;
    const isp_eval_trace_event *phase_events[2];
    const isp_eval_trace_event *other_events[2];
    const char *phase_names[2] = {"near", "far"};
    afs_exec_state state;
    char detail[ISP_EVAL_REASON_MAX];
    int col_position = afs_find_column(doc, AFS_COL_POSITION);
    int a;
    int p;

    memset(&state, 0, sizeof(state));
    if (!afs_find_phase_events(doc, &near_event, &far_event, detail, sizeof(detail))) {
        afs_exec_note_missing(&state, detail);
    } else {
        phase_events[0] = near_event;
        phase_events[1] = far_event;
        other_events[0] = far_event;
        other_events[1] = near_event;
        if (col_position < 0) {
            afs_reasonf(detail, sizeof(detail), "missing_motor_readback:column=%s", AFS_COL_POSITION);
            afs_exec_note_missing(&state, detail);
        }
        for (a = 0; a < 2; ++a) {
            char arm = arms[a];

            for (p = 0; p < 2; ++p) {
                bool found_any = false;
                double first_time_ms = 0.0;
                size_t i;

                for (i = 0u; i < doc->frame_count; ++i) {
                    const isp_eval_trace_frame *frame = &doc->frames[i];

                    if (!afs_frame_in_phase(frame, arm, phase_events[p], other_events[p])) {
                        continue;
                    }
                    if (!found_any) {
                        found_any = true;
                        first_time_ms = frame->time_ms;
                    }
                    if (col_position < 0 || !frame->value_valid[col_position]) {
                        afs_reasonf(detail, sizeof(detail),
                                    "missing_motor_readback:arm=%c:frame_index=%llu:phase=%s:column=%s", arm,
                                    (unsigned long long)frame->frame_index, phase_names[p], AFS_COL_POSITION);
                        afs_exec_note_missing(&state, detail);
                    }
                    afs_exec_check_frame(doc, frame, &state);
                }
                if (!found_any) {
                    afs_reasonf(detail, sizeof(detail),
                                "missing_execution_frames:arm=%c:phase=%s:no_phase_frame", arm,
                                phase_names[p]);
                    afs_exec_note_missing(&state, detail);
                } else if (first_time_ms - phase_events[p]->time_ms >
                           (double)doc->sync_tolerance_ms + AFS_EPS) {
                    afs_reasonf(detail, sizeof(detail),
                                "unaligned_phase_start:arm=%c:phase=%s:delay_ms=%.3f:tol_ms=%u", arm,
                                phase_names[p], first_time_ms - phase_events[p]->time_ms,
                                (unsigned int)doc->sync_tolerance_ms);
                    afs_exec_note_missing(&state, detail);
                }
            }
        }
    }
    if (state.contradicted) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        afs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.contradicted_detail);
        return;
    }
    if (state.not_confirmed) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        afs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 state.not_confirmed_detail);
        return;
    }
    if (state.missing) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), state.missing_detail);
        return;
    }
    if (strcmp(doc->provenance, "device_record") != 0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afs_reasonf(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                    "provenance_not_device_record:%s:synthetic_or_non_device_cannot_confirm_hardware",
                    doc->provenance);
        return;
    }
    out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    afs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
             "execution_evidence_confirmed:both_arms:near_far:event_aligned:motor_readback:readback_applied_effective_ok");
}

static isp_eval_status afs_fail_unverified(isp_eval_trace_result *out, isp_eval_metric_result *focus_time,
                                           isp_eval_metric_result *focus_error,
                                           isp_eval_metric_result *hunting, const char *reason)
{
    isp_eval_metric_set_invalid(focus_time, reason);
    isp_eval_metric_set_invalid(focus_error, reason);
    isp_eval_metric_set_invalid(hunting, reason);
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    afs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    afs_reasonf(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:%s", reason);
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_trace_eval_af_search(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err)
{
    isp_eval_metric_result *m_focus_time;
    isp_eval_metric_result *m_focus_error;
    isp_eval_metric_result *m_hunting;
    char detail[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    const isp_eval_trace_reference *primary = NULL;
    const isp_eval_trace_event *near_event = NULL;
    const isp_eval_trace_event *far_event = NULL;
    afs_targets targets;
    afs_phase_result near_a;
    afs_phase_result far_a;
    afs_phase_result near_b;
    afs_phase_result far_b;
    int col_position;
    double focus_time[2];
    double focus_error[2];
    double hunting[2] = {0.0, 0.0};
    double time_delta;
    double time_tol;
    double error_delta;
    double error_tol;
    bool time_improved;
    bool time_worse;
    bool error_improved;
    bool error_worse;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AF_SEARCH);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    m_focus_time = isp_eval_trace_result_add_metric(out, "af_focus_time_ms", "AF focus time",
                                                    ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "ms");
    m_focus_error = isp_eval_trace_result_add_metric(out, "af_focus_error", "AF focus error",
                                                     ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                                     "steps");
    m_hunting = isp_eval_trace_result_add_metric(out, "af_hunting_count", "AF hunting count",
                                                 ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                                 "count");
    if (m_focus_time == NULL || m_focus_error == NULL || m_hunting == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add af_search metric entries");
    }

    if (!afs_validate_document(document, ISP_EVAL_TRACE_MODULE_AF_SEARCH, detail, sizeof(detail))) {
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        afs_reasonf(out->log_format_reason, sizeof(out->log_format_reason), "invalid:%s", detail);
        afs_reasonf(reason, sizeof(reason), "log_format_invalid:%s", detail);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        afs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        afs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), reason);
        isp_eval_metric_set_invalid(m_focus_time, reason);
        isp_eval_metric_set_invalid(m_focus_error, reason);
        isp_eval_metric_set_invalid(m_hunting, reason);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        afs_copy(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:log_format_invalid");
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    afs_copy(out->log_format_reason, sizeof(out->log_format_reason), "valid");
    afs_eval_hardware(document, out);

    if (!afs_check_evidence_declarations(document, detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_primary_reference(document, &primary, detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_resolve_targets(document, primary, &targets, detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_find_phase_events(document, &near_event, &far_event, detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    col_position = afs_find_column(document, AFS_COL_POSITION);
    if (col_position < 0) {
        afs_reasonf(detail, sizeof(detail), "missing_value_column:%s", AFS_COL_POSITION);
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_eval_phase(document, 'A', "near", near_event, far_event, col_position, targets.near_steps, &near_a,
                        detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_eval_phase(document, 'A', "far", far_event, near_event, col_position, targets.far_steps, &far_a, detail,
                        sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_eval_phase(document, 'B', "near", near_event, far_event, col_position, targets.near_steps, &near_b,
                        detail, sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }
    if (!afs_eval_phase(document, 'B', "far", far_event, near_event, col_position, targets.far_steps, &far_b, detail,
                        sizeof(detail))) {
        return afs_fail_unverified(out, m_focus_time, m_focus_error, m_hunting, detail);
    }

    focus_time[0] = afs_max(near_a.focus_time_ms, far_a.focus_time_ms);
    focus_time[1] = afs_max(near_b.focus_time_ms, far_b.focus_time_ms);
    focus_error[0] = afs_max(near_a.focus_error_steps, far_a.focus_error_steps);
    focus_error[1] = afs_max(near_b.focus_error_steps, far_b.focus_error_steps);
    isp_eval_metric_set_valid(m_focus_time, focus_time[0], focus_time[1]);
    isp_eval_metric_set_valid(m_focus_error, focus_error[0], focus_error[1]);

    if (!afs_compute_hunting(document, col_position, &targets, near_event, far_event, hunting, detail,
                             sizeof(detail))) {
        isp_eval_metric_set_invalid(m_hunting, detail);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        afs_reasonf(out->side_effect_note, sizeof(out->side_effect_note), "unmeasured:%s", detail);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        afs_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "side_effect_unmeasured:%s",
                    detail);
        return ISP_EVAL_OK;
    }
    isp_eval_metric_set_valid(m_hunting, hunting[0], hunting[1]);
    if (hunting[1] > 0.0) {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
        afs_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_cost:af_hunting_count:A=%.0f;B=%.0f;threshold_steps=%.1f", hunting[0],
                    hunting[1], AFS_MOVE_TOL_STEPS);
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
        afs_reasonf(out->side_effect_note, sizeof(out->side_effect_note),
                    "side_effect_clean:af_hunting_count:A=%.0f;B=%.0f;threshold_steps=%.1f", hunting[0],
                    hunting[1], AFS_MOVE_TOL_STEPS);
    }

    time_tol = afs_max(AFS_FOCUS_TIME_TOL_ABS_MS, AFS_FOCUS_TIME_TOL_REL * afs_abs(focus_time[0]));
    error_tol = afs_max(AFS_FOCUS_ERROR_TOL_ABS_STEPS, AFS_FOCUS_ERROR_TOL_REL * afs_abs(focus_error[0]));
    time_delta = focus_time[1] - focus_time[0];
    error_delta = focus_error[1] - focus_error[0];
    time_improved = -time_delta >= time_tol;
    time_worse = time_delta >= time_tol;
    error_improved = -error_delta >= error_tol;
    error_worse = error_delta >= error_tol;

    if (time_worse || error_worse) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
        afs_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "worse:af_focus_time_ms_delta=%.3f:tol=%.3f:af_focus_error_delta=%.3f:tol=%.3f",
                    time_delta, time_tol, error_delta, error_tol);
    } else if (time_improved || error_improved) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
        afs_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "improved:af_focus_time_ms_delta=%.3f:tol=%.3f:af_focus_error_delta=%.3f:tol=%.3f",
                    time_delta, time_tol, error_delta, error_tol);
    } else {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
        afs_reasonf(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                    "no_significant_change:af_focus_time_ms_delta=%.3f:tol=%.3f:af_focus_error_delta=%.3f:tol=%.3f",
                    time_delta, time_tol, error_delta, error_tol);
    }
    return ISP_EVAL_OK;
}
