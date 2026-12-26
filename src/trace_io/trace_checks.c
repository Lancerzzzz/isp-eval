/*
 * Runner-side log_format / event-time alignment / reference / critical-value
 * checks and execution-evidence audit, plus fail-safe result gating.
 *
 * These checks never use frame_index coincidence or the reported `stable`
 * flag as proof. Missing/invalid references, missing critical values,
 * non-aligned event times and incomplete/contradictory readback/applied/
 * effective evidence can never produce improved/confirmed conclusions.
 */
#include "trace_io_internal.h"

#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void set_reason(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (dst == NULL || cap == 0 || fmt == NULL) {
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    if (written < 0) {
        dst[0] = '\0';
    } else {
        dst[cap - 1] = '\0';
    }
}

static bool reason_empty(const char *text)
{
    return text == NULL || text[0] == '\0';
}

static double abs_double(double value)
{
    return value < 0.0 ? -value : value;
}

static bool within_tolerance(double a, double b, uint32_t tolerance)
{
    return abs_double(a - b) <= (double)tolerance + 1e-9;
}

static const isp_eval_trace_event *find_event_by_id(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static void check_alignment(const trace_io_owned *owned, trace_io_checks *checks)
{
    const isp_eval_trace_document *doc = &owned->document;
    bool event_a[ISP_EVAL_TRACE_MAX_EVENTS];
    bool event_b[ISP_EVAL_TRACE_MAX_EVENTS];
    bool aligned_pair = false;
    bool failed = false;
    char failure[ISP_EVAL_REASON_MAX];
    size_t i;
    size_t e;

    failure[0] = '\0';
    memset(event_a, 0, sizeof(event_a));
    memset(event_b, 0, sizeof(event_b));

    if (doc->frame_count == 0u) {
        failed = true;
        set_reason(failure, sizeof(failure), "no_frame_rows");
    }
    if (doc->event_count == 0u && !failed) {
        failed = true;
        set_reason(failure, sizeof(failure), "no_events_declared");
    }
    for (i = 0; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        uint32_t line = owned->frame_lines != NULL ? owned->frame_lines[i] : 0u;

        if (!frame->time_valid) {
            if (!failed) {
                failed = true;
                set_reason(failure, sizeof(failure), "frame_time_missing:line=%lu", (unsigned long)line);
            }
            continue;
        }
        if (!failed && frame->event_id[0] != '\0') {
            const isp_eval_trace_event *ev = find_event_by_id(doc, frame->event_id);
            if (ev == NULL) {
                failed = true;
                set_reason(failure, sizeof(failure), "unknown_event_id:event=%s:line=%lu", frame->event_id,
                           (unsigned long)line);
            } else {
                double lower =
                    ev->time_ms - (double)doc->sync_tolerance_ms - 1e-9;
                bool has_next = false;
                double next_time = 0.0;
                size_t j;
                bool aligned;

                for (j = 0; j < doc->event_count; ++j) {
                    if (doc->events[j].time_ms > ev->time_ms &&
                        (!has_next || doc->events[j].time_ms < next_time)) {
                        has_next = true;
                        next_time = doc->events[j].time_ms;
                    }
                }
                /* Module-documented event windows may extend from an event to
                   the next phase event (e.g. A09 near/far); with no following
                   event the window remains event +/- tolerance. */
                if (has_next) {
                    aligned = frame->time_ms >= lower && frame->time_ms < next_time;
                } else {
                    aligned = frame->time_ms >= lower &&
                              frame->time_ms <= ev->time_ms + (double)doc->sync_tolerance_ms + 1e-9;
                }
                if (!aligned) {
                    failed = true;
                    set_reason(failure, sizeof(failure),
                               "event_time_out_of_tolerance:event=%s:arm=%c:line=%lu", ev->id, frame->arm,
                               (unsigned long)line);
                }
            }
        }
        if (frame->arm != 'A' && frame->arm != 'B') {
            continue;
        }
        for (e = 0; e < doc->event_count; ++e) {
            if (within_tolerance(frame->time_ms, doc->events[e].time_ms, doc->sync_tolerance_ms)) {
                if (frame->arm == 'A') {
                    event_a[e] = true;
                } else {
                    event_b[e] = true;
                }
            }
        }
    }
    for (e = 0; e < doc->event_count; ++e) {
        if (event_a[e] && event_b[e]) {
            aligned_pair = true;
            break;
        }
    }
    if (!failed && !aligned_pair) {
        failed = true;
        set_reason(failure, sizeof(failure), "no_event_time_aligned_A_B_pair_within_tolerance");
    }
    checks->alignment_ok = !failed;
    if (failed) {
        set_reason(checks->alignment_reason, sizeof(checks->alignment_reason), "%s", failure);
    } else {
        set_reason(checks->alignment_reason, sizeof(checks->alignment_reason),
                   "frames_aligned_by_event_relative_time");
    }
}

static const isp_eval_trace_reference *find_reference(const isp_eval_trace_document *doc, const char *name)
{
    size_t i;

    for (i = 0; i < doc->reference_count; ++i) {
        if (strcmp(doc->references[i].name, name) == 0) {
            return &doc->references[i];
        }
    }
    return NULL;
}

/* Module table required_reference is stored as "reference.<name>"; strip the
   legal prefix exactly once to the bare name used by document.references and
   module evaluators. No repeated stripping or fuzzy/prefix fallback. */
static const char *required_reference_bare_name(const char *required)
{
    if (required != NULL && strncmp(required, "reference.", 10) == 0 && required[10] != '\0') {
        return required + 10;
    }
    return required;
}

static void check_reference(const trace_io_owned *owned, const isp_eval_trace_module_info *info,
                            trace_io_checks *checks)
{
    const isp_eval_trace_document *doc = &owned->document;
    const char *required_full = info->required_reference;
    const char *required;
    const isp_eval_trace_reference *ref;
    char reason[ISP_EVAL_REASON_MAX];
    size_t i;

    reason[0] = '\0';
    if (required_full == NULL) {
        checks->reference_ok = true;
        set_reason(checks->reference_reason, sizeof(checks->reference_reason), "no_independent_reference_required");
        return;
    }
    required = required_reference_bare_name(required_full);
    ref = find_reference(doc, required);
    if (ref == NULL) {
        checks->reference_ok = false;
        set_reason(checks->reference_reason, sizeof(checks->reference_reason), "missing_reference:%s", required);
        return;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            set_reason(reason, sizeof(reason), "reference_not_present:%s:%s", required, ref->missing_reason);
        } else {
            set_reason(reason, sizeof(reason), "reference_not_present:%s", required);
        }
    } else if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            set_reason(reason, sizeof(reason), "reference_not_valid:%s:%s", required, ref->missing_reason);
        } else {
            set_reason(reason, sizeof(reason), "reference_not_valid:%s", required);
        }
    } else if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            set_reason(reason, sizeof(reason), "reference_not_independent:%s:%s", required, ref->missing_reason);
        } else {
            set_reason(reason, sizeof(reason), "reference_not_independent:%s", required);
        }
    } else if (ref->missing_reason[0] != '\0') {
        set_reason(reason, sizeof(reason), "reference_missing_reason:%s:%s", required, ref->missing_reason);
    }
    if (reason[0] != '\0') {
        checks->reference_ok = false;
        set_reason(checks->reference_reason, sizeof(checks->reference_reason), "%s", reason);
        return;
    }
    for (i = 0; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        uint32_t line = owned->frame_lines != NULL ? owned->frame_lines[i] : 0u;
        if (frame->reference_missing[0] != '\0') {
            checks->reference_ok = false;
            set_reason(checks->reference_reason, sizeof(checks->reference_reason),
                       "frame_reference_missing:line=%lu:%s", (unsigned long)line, frame->reference_missing);
            return;
        }
        if (frame->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            frame->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            checks->reference_ok = false;
            set_reason(checks->reference_reason, sizeof(checks->reference_reason),
                       "frame_reference_unavailable:line=%lu", (unsigned long)line);
            return;
        }
    }
    checks->reference_ok = true;
    set_reason(checks->reference_reason, sizeof(checks->reference_reason),
               "required_reference_present_valid_independent");
}

static void check_values(const trace_io_owned *owned, trace_io_checks *checks)
{
    const isp_eval_trace_document *doc = &owned->document;
    size_t i;
    size_t j;

    for (i = 0; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        uint32_t line = owned->frame_lines != NULL ? owned->frame_lines[i] : 0u;
        if (frame->missing_fields[0] != '\0') {
            checks->values_ok = false;
            set_reason(checks->values_reason, sizeof(checks->values_reason), "missing_fields:line=%lu:%s",
                       (unsigned long)line, frame->missing_fields);
            return;
        }
        for (j = 0; j < doc->value_count; ++j) {
            if (!frame->value_valid[j]) {
                checks->values_ok = false;
                set_reason(checks->values_reason, sizeof(checks->values_reason),
                           "missing_value_column:%s:line=%lu", doc->values[j].name, (unsigned long)line);
                return;
            }
        }
    }
    checks->values_ok = true;
    set_reason(checks->values_reason, sizeof(checks->values_reason), "all_declared_values_present");
}

static bool hardware_missing_token(const char *token, size_t len)
{
    static const char *const names[] = {"config_requested", "config_readback", "config_applied", "effective",
                                        "readback_ok"};
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strlen(names[i]) == len && strncmp(names[i], token, len) == 0) {
            return true;
        }
    }
    if (len >= 8u && (strstr(token, "readback") != NULL || strstr(token, "applied") != NULL ||
                      strstr(token, "effective") != NULL || strstr(token, "config_") != NULL)) {
        return true;
    }
    return false;
}

static void check_hardware_missing_fields(const trace_io_owned *owned, trace_io_checks *checks)
{
    const isp_eval_trace_document *doc = &owned->document;
    size_t i;

    for (i = 0; i < doc->frame_count; ++i) {
        const char *p = doc->frames[i].missing_fields;
        uint32_t line = owned->frame_lines != NULL ? owned->frame_lines[i] : 0u;

        while (*p != '\0') {
            const char *end = strchr(p, ';');
            size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
            char token[64];

            if (len > 0u && len < sizeof(token)) {
                memcpy(token, p, len);
                token[len] = '\0';
                if (hardware_missing_token(token, len)) {
                    checks->hardware_fields_ok = false;
                    set_reason(checks->hardware_fields_reason, sizeof(checks->hardware_fields_reason),
                               "reported_missing_hardware_field:%s:line=%lu", token, (unsigned long)line);
                    return;
                }
            }
            if (end == NULL) {
                break;
            }
            p = end + 1;
        }
    }
    checks->hardware_fields_ok = true;
    set_reason(checks->hardware_fields_reason, sizeof(checks->hardware_fields_reason),
               "no_hardware_fields_reported_missing");
}

/* ------------------------------------------------------------------------- */
/* hardware execution-evidence audit                                         */
/* ------------------------------------------------------------------------- */

typedef struct arm_audit {
    bool contradicted;
    char contradiction_reason[ISP_EVAL_REASON_MAX];
    bool not_confirmed;
    char not_confirmed_reason[ISP_EVAL_REASON_MAX];
    bool missing;
    char missing_reason[ISP_EVAL_REASON_MAX];
    bool has_frame;
} arm_audit;

static void set_once_reason(bool *flag, char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (*flag) {
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    if (written < 0) {
        dst[0] = '\0';
    } else {
        dst[cap - 1] = '\0';
    }
    *flag = true;
}

static void audit_fields(arm_audit *audit, char arm, const char *requested, const char *readback,
                         const char *applied, isp_eval_trace_tri_state effective,
                         isp_eval_trace_tri_state readback_ok)
{
    if (requested[0] == '\0') {
        set_once_reason(&audit->missing, audit->missing_reason, sizeof(audit->missing_reason),
                        "missing_config_requested:arm_%c", arm);
    }
    if (readback[0] == '\0') {
        set_once_reason(&audit->missing, audit->missing_reason, sizeof(audit->missing_reason),
                        "missing_config_readback:arm_%c", arm);
    }
    if (applied[0] == '\0') {
        set_once_reason(&audit->missing, audit->missing_reason, sizeof(audit->missing_reason),
                        "missing_config_applied:arm_%c", arm);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        set_once_reason(&audit->missing, audit->missing_reason, sizeof(audit->missing_reason),
                        "missing_effective:arm_%c", arm);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        set_once_reason(&audit->missing, audit->missing_reason, sizeof(audit->missing_reason),
                        "missing_readback_ok:arm_%c", arm);
    }
    if (readback[0] != '\0' && applied[0] != '\0' && !trace_io_config_compatible(readback, applied)) {
        set_once_reason(&audit->contradicted, audit->contradiction_reason, sizeof(audit->contradiction_reason),
                        "arm_%c config_readback conflicts with config_applied", arm);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_YES && requested[0] != '\0' && readback[0] != '\0' &&
        !trace_io_config_compatible(requested, readback)) {
        set_once_reason(&audit->contradicted, audit->contradiction_reason, sizeof(audit->contradiction_reason),
                        "arm_%c readback_ok=yes but config_readback conflicts with config_requested", arm);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && requested[0] != '\0' && applied[0] != '\0' &&
        !trace_io_config_compatible(requested, applied)) {
        set_once_reason(&audit->contradicted, audit->contradiction_reason, sizeof(audit->contradiction_reason),
                        "arm_%c effective=yes but config_applied conflicts with config_requested", arm);
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        set_once_reason(&audit->not_confirmed, audit->not_confirmed_reason, sizeof(audit->not_confirmed_reason),
                        "arm_%c effective=no", arm);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        set_once_reason(&audit->not_confirmed, audit->not_confirmed_reason, sizeof(audit->not_confirmed_reason),
                        "arm_%c readback_ok=no", arm);
    }
}

static void audit_hardware(const trace_io_owned *owned, trace_io_checks *checks)
{
    const isp_eval_trace_document *doc = &owned->document;
    arm_audit audits[2];
    char arm_reason[2][ISP_EVAL_REASON_MAX];
    isp_eval_trace_hw_outcome arm_outcome[2];
    size_t i;
    int a;

    memset(audits, 0, sizeof(audits));
    memset(arm_reason, 0, sizeof(arm_reason));
    audit_fields(&audits[0], 'A', doc->arm_a.config_requested, doc->arm_a.config_readback, doc->arm_a.config_applied,
                 doc->arm_a.effective, doc->arm_a.readback_ok);
    audit_fields(&audits[1], 'B', doc->arm_b.config_requested, doc->arm_b.config_readback, doc->arm_b.config_applied,
                 doc->arm_b.effective, doc->arm_b.readback_ok);
    for (i = 0; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &doc->frames[i];
        int idx = (frame->arm == 'A') ? 0 : 1;
        audit_fields(&audits[idx], frame->arm, frame->config_requested, frame->config_readback,
                     frame->config_applied, frame->effective, frame->readback_ok);
        audits[idx].has_frame = true;
    }
    for (a = 0; a < 2; ++a) {
        arm_audit *audit = &audits[a];
        char arm_char = (a == 0) ? 'A' : 'B';
        if (audit->contradicted) {
            arm_outcome[a] = ISP_EVAL_TRACE_HW_CONTRADICTED;
            set_reason(arm_reason[a], sizeof(arm_reason[a]), "%s", audit->contradiction_reason);
        } else if (audit->not_confirmed) {
            arm_outcome[a] = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
            set_reason(arm_reason[a], sizeof(arm_reason[a]), "%s", audit->not_confirmed_reason);
        } else if (audit->missing) {
            arm_outcome[a] = ISP_EVAL_TRACE_HW_UNVERIFIED;
            set_reason(arm_reason[a], sizeof(arm_reason[a]), "%s", audit->missing_reason);
        } else if (!audit->has_frame) {
            arm_outcome[a] = ISP_EVAL_TRACE_HW_UNVERIFIED;
            set_reason(arm_reason[a], sizeof(arm_reason[a]), "arm_%c has no frame rows", arm_char);
        } else {
            arm_outcome[a] = ISP_EVAL_TRACE_HW_CONFIRMED;
            set_reason(arm_reason[a], sizeof(arm_reason[a]), "arm_%c execution evidence consistent", arm_char);
        }
    }
    if (arm_outcome[0] == ISP_EVAL_TRACE_HW_CONTRADICTED ||
        arm_outcome[1] == ISP_EVAL_TRACE_HW_CONTRADICTED) {
        checks->hardware_audit = ISP_EVAL_TRACE_HW_CONTRADICTED;
        set_reason(checks->hardware_audit_reason, sizeof(checks->hardware_audit_reason), "%s",
                   arm_outcome[0] == ISP_EVAL_TRACE_HW_CONTRADICTED ? arm_reason[0] : arm_reason[1]);
    } else if (arm_outcome[0] == ISP_EVAL_TRACE_HW_NOT_CONFIRMED ||
               arm_outcome[1] == ISP_EVAL_TRACE_HW_NOT_CONFIRMED) {
        checks->hardware_audit = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        set_reason(checks->hardware_audit_reason, sizeof(checks->hardware_audit_reason), "%s",
                   arm_outcome[0] == ISP_EVAL_TRACE_HW_NOT_CONFIRMED ? arm_reason[0] : arm_reason[1]);
    } else if (arm_outcome[0] == ISP_EVAL_TRACE_HW_UNVERIFIED ||
               arm_outcome[1] == ISP_EVAL_TRACE_HW_UNVERIFIED) {
        checks->hardware_audit = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(checks->hardware_audit_reason, sizeof(checks->hardware_audit_reason), "%s",
                   arm_outcome[0] == ISP_EVAL_TRACE_HW_UNVERIFIED ? arm_reason[0] : arm_reason[1]);
    } else {
        checks->hardware_audit = ISP_EVAL_TRACE_HW_CONFIRMED;
        set_reason(checks->hardware_audit_reason, sizeof(checks->hardware_audit_reason),
                   "readback_applied_effective_consistent_for_both_arms");
    }
}

void trace_io_compute_checks(const trace_io_owned *owned, trace_io_checks *checks)
{
    const isp_eval_trace_module_info *info;

    if (owned == NULL || checks == NULL) {
        return;
    }
    memset(checks, 0, sizeof(*checks));
    if (owned->diag.has_invalid) {
        checks->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        set_reason(checks->log_format_reason, sizeof(checks->log_format_reason), "%s",
                   owned->diag.invalid_reason);
    } else if (owned->diag.has_unverified) {
        checks->log_format = ISP_EVAL_TRACE_FORMAT_UNVERIFIED;
        set_reason(checks->log_format_reason, sizeof(checks->log_format_reason), "%s",
                   owned->diag.unverified_reason);
    } else {
        checks->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
        set_reason(checks->log_format_reason, sizeof(checks->log_format_reason), "all_format_checks_passed");
    }
    if (reason_empty(checks->log_format_reason)) {
        set_reason(checks->log_format_reason, sizeof(checks->log_format_reason), "unspecified");
    }

    info = isp_eval_trace_module_find(owned->document.module);
    if (info == NULL) {
        checks->reference_ok = false;
        set_reason(checks->reference_reason, sizeof(checks->reference_reason), "unknown_module");
    } else {
        check_reference(owned, info, checks);
    }
    check_alignment(owned, checks);
    check_values(owned, checks);
    check_hardware_missing_fields(owned, checks);
    audit_hardware(owned, checks);
}

/* ------------------------------------------------------------------------- */
/* Result normalisation and safety gating                                    */
/* ------------------------------------------------------------------------- */

static void ensure_nul(char *text, size_t cap)
{
    if (text == NULL || cap == 0) {
        return;
    }
    if (memchr(text, '\0', cap) == NULL) {
        text[cap - 1u] = '\0';
    }
}

static bool finite_double(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

static void set_metric_invalid(isp_eval_metric_result *metric, const char *reason)
{
    metric->valid = false;
    metric->a_value = 0.0;
    metric->b_value = 0.0;
    set_reason(metric->invalid_reason, sizeof(metric->invalid_reason), "%s",
               reason_empty(reason) ? "unspecified" : reason);
    ensure_nul(metric->invalid_reason, sizeof(metric->invalid_reason));
}

static void normalize_result(isp_eval_trace_result *result)
{
    size_t i;

    ensure_nul(result->log_format_reason, sizeof(result->log_format_reason));
    ensure_nul(result->controlled_ab_reason, sizeof(result->controlled_ab_reason));
    ensure_nul(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason));
    ensure_nul(result->side_effect_note, sizeof(result->side_effect_note));
    if (result->metric_count > (size_t)ISP_EVAL_MAX_METRICS) {
        result->metric_count = (size_t)ISP_EVAL_MAX_METRICS;
    }
    for (i = 0; i < result->metric_count; ++i) {
        isp_eval_metric_result *metric = &result->metrics[i];
        ensure_nul(metric->id, sizeof(metric->id));
        ensure_nul(metric->label, sizeof(metric->label));
        ensure_nul(metric->unit, sizeof(metric->unit));
        ensure_nul(metric->invalid_reason, sizeof(metric->invalid_reason));
        if (metric->role != ISP_EVAL_METRIC_ROLE_TARGET && metric->role != ISP_EVAL_METRIC_ROLE_SIDE_EFFECT) {
            set_metric_invalid(metric, "invalid_metric_role");
            continue;
        }
        if (metric->direction != ISP_EVAL_DIR_HIGHER_IS_BETTER &&
            metric->direction != ISP_EVAL_DIR_LOWER_IS_BETTER && metric->direction != ISP_EVAL_DIR_NONE) {
            set_metric_invalid(metric, "invalid_metric_direction");
            continue;
        }
        if (metric->valid) {
            if (!finite_double(metric->a_value) || !finite_double(metric->b_value)) {
                set_metric_invalid(metric, "non_finite_value");
            } else {
                metric->invalid_reason[0] = '\0';
            }
        } else {
            if (metric->invalid_reason[0] == '\0') {
                set_reason(metric->invalid_reason, sizeof(metric->invalid_reason), "unspecified");
            }
            metric->a_value = 0.0;
            metric->b_value = 0.0;
        }
    }
    if (result->side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED &&
        result->side_effect_status != ISP_EVAL_SIDE_EFFECT_CLEAN &&
        result->side_effect_status != ISP_EVAL_SIDE_EFFECT_COST) {
        result->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        result->side_effect_note[0] = '\0';
    }
    if (result->side_effect_note[0] == '\0') {
        set_reason(result->side_effect_note, sizeof(result->side_effect_note),
                   result->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED ? "not_measured" : "unspecified");
    }
}

void trace_io_finalize_result(const trace_io_owned *owned, const isp_eval_trace_module_info *info,
                              const trace_io_checks *checks, isp_eval_trace_result *result)
{
    bool is_dummy;
    bool is_synthetic;
    bool supports_ab;
    bool capability_only;
    char reason[ISP_EVAL_REASON_MAX];

    if (owned == NULL || info == NULL || checks == NULL || result == NULL) {
        return;
    }
    result->module = owned->document.module;
    normalize_result(result);
    result->log_format = checks->log_format;
    set_reason(result->log_format_reason, sizeof(result->log_format_reason), "%s",
               reason_empty(checks->log_format_reason) ? "unspecified" : checks->log_format_reason);

    if (result->log_format != ISP_EVAL_TRACE_FORMAT_VALID) {
        size_t i;
        set_reason(reason, sizeof(reason), "log_format_not_valid:%s", result->log_format_reason);
        result->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason), "%s", reason);
        result->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "%s", reason);
        for (i = 0; i < result->metric_count; ++i) {
            set_metric_invalid(&result->metrics[i], "log_format_not_valid");
        }
        return;
    }

    is_dummy = (owned->document.module == ISP_EVAL_TRACE_MODULE_DUMMY);
    is_synthetic = strcmp(owned->document.provenance, "synthetic_selfcheck") == 0;
    supports_ab = (info->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) != 0u;
    capability_only = (info->flags & ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY) != 0u;

    /* ---- controlled_ab gate ---- */
    if (is_dummy || !supports_ab) {
        result->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason), "%s",
                   capability_only || is_dummy ? "capability_only_unverified" : "controlled_ab_not_applicable");
    } else {
        bool gate_fail = false;
        char gate_reason[ISP_EVAL_REASON_MAX];
        gate_reason[0] = '\0';
        if (!checks->alignment_ok) {
            gate_fail = true;
            set_reason(gate_reason, sizeof(gate_reason), "alignment_unverified:%s", checks->alignment_reason);
        } else if (!checks->reference_ok) {
            gate_fail = true;
            set_reason(gate_reason, sizeof(gate_reason), "reference_unavailable:%s", checks->reference_reason);
        } else if (!checks->values_ok) {
            gate_fail = true;
            set_reason(gate_reason, sizeof(gate_reason), "critical_values_missing:%s", checks->values_reason);
        } else if (result->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
            gate_fail = true;
            set_reason(gate_reason, sizeof(gate_reason), "side_effect_not_measured");
        } else if (checks->hardware_audit != ISP_EVAL_TRACE_HW_CONFIRMED) {
            gate_fail = true;
            set_reason(gate_reason, sizeof(gate_reason), "effective_readback_evidence_required:%s",
                       checks->hardware_audit_reason);
        }
        if (result->controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED) {
            if (gate_fail) {
                result->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
                set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason), "%s", gate_reason);
            } else if (result->controlled_ab_reason[0] == '\0') {
                set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason),
                           "controlled_ab_evaluated");
            }
        } else if (result->controlled_ab_reason[0] == '\0') {
            set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason), "%s",
                       gate_fail ? gate_reason : "unverified");
        }
    }

    /* ---- hardware_evidence gate ---- */
    if (is_dummy) {
        result->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "%s",
                   "capability_only_unverified");
    } else if (is_synthetic) {
        /* Synthetic self-check logs can never establish real hardware evidence or
           hardware acceptance, regardless of reported readback/applied fields. */
        result->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "%s",
                   "synthetic_selfcheck_hardware_evidence_unverified");
    } else if (result->hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED) {
        isp_eval_trace_hw_outcome outcome = ISP_EVAL_TRACE_HW_UNVERIFIED;
        char hw_reason[ISP_EVAL_REASON_MAX];
        hw_reason[0] = '\0';
        if (checks->hardware_audit == ISP_EVAL_TRACE_HW_CONTRADICTED) {
            outcome = ISP_EVAL_TRACE_HW_CONTRADICTED;
            set_reason(hw_reason, sizeof(hw_reason), "hardware_contradicted:%s", checks->hardware_audit_reason);
        } else if (checks->hardware_audit == ISP_EVAL_TRACE_HW_NOT_CONFIRMED) {
            outcome = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
            set_reason(hw_reason, sizeof(hw_reason), "hardware_not_confirmed:%s",
                       checks->hardware_audit_reason);
        } else if (!checks->alignment_ok) {
            outcome = ISP_EVAL_TRACE_HW_UNVERIFIED;
            set_reason(hw_reason, sizeof(hw_reason), "alignment_unverified:%s", checks->alignment_reason);
        } else if (!checks->hardware_fields_ok) {
            outcome = ISP_EVAL_TRACE_HW_UNVERIFIED;
            set_reason(hw_reason, sizeof(hw_reason), "missing_fields_reported:%s",
                       checks->hardware_fields_reason);
        } else if (checks->hardware_audit == ISP_EVAL_TRACE_HW_UNVERIFIED) {
            outcome = ISP_EVAL_TRACE_HW_UNVERIFIED;
            set_reason(hw_reason, sizeof(hw_reason), "hardware_evidence_incomplete:%s",
                       checks->hardware_audit_reason);
        } else {
            outcome = ISP_EVAL_TRACE_HW_CONFIRMED;
            if (reason_empty(result->hardware_evidence_reason)) {
                set_reason(hw_reason, sizeof(hw_reason), "hardware_evidence_confirmed");
            } else {
                set_reason(hw_reason, sizeof(hw_reason), "%s", result->hardware_evidence_reason);
            }
        }
        result->hardware_evidence = outcome;
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "%s", hw_reason);
    } else if (result->hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED) {
        if (checks->hardware_audit == ISP_EVAL_TRACE_HW_CONTRADICTED) {
            result->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
            set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                       "hardware_contradicted:%s", checks->hardware_audit_reason);
        } else if (checks->hardware_audit == ISP_EVAL_TRACE_HW_NOT_CONFIRMED) {
            result->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
            set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                       "hardware_not_confirmed:%s", checks->hardware_audit_reason);
        } else if (reason_empty(result->hardware_evidence_reason)) {
            if (!checks->alignment_ok) {
                set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                           "alignment_unverified:%s", checks->alignment_reason);
            } else if (!checks->hardware_fields_ok) {
                set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                           "missing_fields_reported:%s", checks->hardware_fields_reason);
            } else if (checks->hardware_audit == ISP_EVAL_TRACE_HW_UNVERIFIED) {
                set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                           "hardware_evidence_incomplete:%s", checks->hardware_audit_reason);
            } else {
                set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                           "unverified");
            }
        }
    } else if (result->hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED) {
        if (checks->hardware_audit == ISP_EVAL_TRACE_HW_CONTRADICTED) {
            result->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
            set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                       "hardware_contradicted:%s", checks->hardware_audit_reason);
        } else if (reason_empty(result->hardware_evidence_reason)) {
            set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "not_confirmed");
        }
    } else if (result->hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED) {
        if (reason_empty(result->hardware_evidence_reason)) {
            set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "contradicted");
        }
    } else {
        result->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason),
                   "invalid_hardware_evidence_outcome");
    }
    if (reason_empty(result->controlled_ab_reason)) {
        set_reason(result->controlled_ab_reason, sizeof(result->controlled_ab_reason), "unverified");
    }
    if (reason_empty(result->hardware_evidence_reason)) {
        set_reason(result->hardware_evidence_reason, sizeof(result->hardware_evidence_reason), "unverified");
    }
}
