/*
 * A06 AWB control trace evaluator (`isp_eval_trace_eval_awb_control`).
 *
 * Pure C11, in-memory evaluation of a parsed trace schema 1 document. The
 * evaluator never reads files, drives hardware, or scores from AWB's own
 * estimates, `stable`, frame-index coincidence, or AWB reported oscillation
 * counts. It derives target error, settle time, overshoot/rebound behaviour
 * and oscillation count from independent neutral-target chroma-error
 * measurements aligned to the actual light-switch event relative time.
 *
 * See docs/trace_awb_control.md for the frozen module-level definitions.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define AWBC_RESPONSE_WINDOW_MS 5000.0
#define AWBC_TIME_EPS_MS 1e-6
#define AWBC_REL_EPS 1e-12
#define AWBC_SETTLE_TOL_CODE8 3.0
#define AWBC_OSC_STEP_CODE8 0.5
#define AWBC_TARGET_MIN_ABS_CHROMA 0.5
#define AWBC_TARGET_MIN_REL 0.10
#define AWBC_TARGET_MIN_ABS_SETTLE_MS 10.0

enum {
    AWBC_M_SETTLE = 0,
    AWBC_M_CHROMA = 1,
    AWBC_M_OSC = 2,
    AWBC_M_COUNT = 3
};

typedef struct awbc_format_result {
    isp_eval_trace_format_outcome outcome;
    char reason[ISP_EVAL_REASON_MAX];
} awbc_format_result;

typedef struct awbc_event_sel {
    bool found_kind;
    bool found_shared;
    size_t event_index;
    double event_time_ms;
    char event_id[ISP_EVAL_NAME_MAX];
    bool has_next_event;
    double next_event_ms;
} awbc_event_sel;

typedef struct awbc_alignment {
    bool pre_a;
    bool post_a;
    bool pre_b;
    bool post_b;
    char reason[ISP_EVAL_REASON_MAX];
} awbc_alignment;

typedef enum awbc_exec_status {
    AWBC_EXEC_OK = 0,
    AWBC_EXEC_UNVERIFIED = 1,
    AWBC_EXEC_NOT_CONFIRMED = 2,
    AWBC_EXEC_CONTRADICTED = 3
} awbc_exec_status;

typedef enum awbc_cls {
    AWBC_CLS_NO_CHANGE = 0,
    AWBC_CLS_IMPROVED = 1,
    AWBC_CLS_WORSE = 2
} awbc_cls;

typedef struct awbc_series {
    bool bad;
    char reason[ISP_EVAL_REASON_MAX];
    size_t sample_count;
    double chroma_mean;
    bool settle_ok;
    double settle_ms;
    char settle_reason[ISP_EVAL_REASON_MAX];
    bool osc_ok;
    double osc_count;
    char osc_reason[ISP_EVAL_REASON_MAX];
} awbc_series;

static const char *const g_awbc_core_columns[ISP_EVAL_TRACE_CSV_CORE_COLUMNS] = {
    "trace_schema", "frame_index", "time_ms", "arm", "source", "device", "scene",
    "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
    "stable", "event_id", "event_kind", "event_time_ms", "perturbation",
    "reference_present", "reference_valid", "reference_independent", "reference_missing",
    "missing_fields"};

static const char *const g_awbc_metric_names[AWBC_M_COUNT] = {"awb_settle_time_ms", "awb_chroma_error",
                                                              "awb_oscillation_count"};
static const char *const g_awbc_metric_units[AWBC_M_COUNT] = {"ms", "code8", "count"};

static bool awbc_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double awbc_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static void awbc_copy(char *dst, size_t cap, const char *src)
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

static void awbc_fmt_text(char *dst, size_t cap, const char *fmt, ...)
{
    va_list args;

    if (cap == 0u) {
        return;
    }
    va_start(args, fmt);
    (void)vsnprintf(dst, cap, fmt, args);
    va_end(args);
    dst[cap - 1u] = '\0';
}

static bool awbc_bad_format(awbc_format_result *fr, isp_eval_trace_format_outcome outcome, const char *fmt, ...)
{
    va_list args;

    fr->outcome = outcome;
    va_start(args, fmt);
    (void)vsnprintf(fr->reason, sizeof(fr->reason), fmt, args);
    va_end(args);
    fr->reason[sizeof(fr->reason) - 1u] = '\0';
    return false;
}

static bool awbc_nonempty(const char *s)
{
    return s != NULL && s[0] != '\0';
}

static bool awbc_trim_nonempty(const char *s)
{
    if (s == NULL) {
        return false;
    }
    while (*s != '\0') {
        if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
            return true;
        }
        ++s;
    }
    return false;
}

static bool awbc_tri_valid(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool awbc_event_kind_valid(const char *kind)
{
    return strcmp(kind, "perturbation") == 0 || strcmp(kind, "stimulus") == 0 ||
           strcmp(kind, "restore") == 0 || strcmp(kind, "settle") == 0 ||
           strcmp(kind, "capability") == 0 || strcmp(kind, "query") == 0 ||
           strcmp(kind, "reference") == 0;
}

static bool awbc_event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 ||
           strcmp(arm, "none") == 0;
}

static bool awbc_config_refines(const char *detail, const char *base)
{
    size_t n;

    if (!awbc_nonempty(detail) || !awbc_nonempty(base)) {
        return false;
    }
    if (strcmp(detail, base) == 0) {
        return true;
    }
    n = strlen(base);
    if (strncmp(detail, base, n) != 0) {
        return false;
    }
    switch (detail[n]) {
    case ';':
    case ',':
    case '|':
    case ' ':
    case '\t':
    case '/':
        return true;
    default:
        return false;
    }
}

static bool awbc_config_related(const char *a, const char *b)
{
    return awbc_config_refines(a, b) || awbc_config_refines(b, a);
}

static bool awbc_is_core_column(const char *name)
{
    size_t i;

    for (i = 0u; i < (size_t)ISP_EVAL_TRACE_CSV_CORE_COLUMNS; ++i) {
        if (strcmp(g_awbc_core_columns[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static const isp_eval_trace_event *awbc_find_event(const isp_eval_trace_document *doc, const char *id,
                                                   size_t *index_out)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            if (index_out != NULL) {
                *index_out = i;
            }
            return &doc->events[i];
        }
    }
    return NULL;
}

static bool awbc_validate_arm_config(const isp_eval_trace_arm_config *arm, const char *label,
                                     awbc_format_result *fr)
{
    if (!awbc_nonempty(arm->config_requested)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_requested_empty", label);
    }
    if (!awbc_nonempty(arm->config_readback)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_readback_empty", label);
    }
    if (!awbc_nonempty(arm->config_applied)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_applied_empty", label);
    }
    if (!awbc_tri_valid(arm->effective)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:effective_tri_state", label);
    }
    if (!awbc_tri_valid(arm->readback_ok)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:readback_ok_tri_state", label);
    }
    return true;
}

static bool awbc_validate_format(const isp_eval_trace_document *doc, isp_eval_trace_module expected_module,
                                 const char *expected_token, awbc_format_result *fr)
{
    size_t i;
    size_t j;
    bool have_prev_a = false;
    bool have_prev_b = false;
    double prev_a = 0.0;
    double prev_b = 0.0;

    fr->outcome = ISP_EVAL_TRACE_FORMAT_UNVERIFIED;
    fr->reason[0] = '\0';

    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:trace_schema:expected=%u:got=%u",
                               (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION, doc->trace_schema);
    }
    if (doc->module != expected_module) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:module_mismatch:expected=%s:got=%s",
                               expected_token, isp_eval_trace_module_name(doc->module));
    }
    if (!awbc_nonempty(doc->time_basis) || strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:time_basis:expected=%s:got=%s",
                               ISP_EVAL_TRACE_TIME_BASIS,
                               awbc_nonempty(doc->time_basis) ? doc->time_basis : "(empty)");
    }
    if (!awbc_nonempty(doc->trace_id)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:trace_id");
    }
    if (!awbc_nonempty(doc->source)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:source");
    }
    if (!awbc_nonempty(doc->device)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:device");
    }
    if (!awbc_nonempty(doc->scene)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:scene");
    }
    if (!awbc_nonempty(doc->provenance)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:provenance");
    }
    if (!awbc_nonempty(doc->frames_csv)) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:frames_csv");
    }

    if (doc->event_count == 0u) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:no_events");
    }
    if (doc->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_events:count=%lu",
                               (unsigned long)doc->event_count);
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (!awbc_nonempty(ev->id)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_id_empty:index=%lu",
                                   (unsigned long)i);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, ev->id) == 0) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_duplicate:%s", ev->id);
            }
        }
        if (!awbc_event_kind_valid(ev->kind)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_kind:%s:%s", ev->id, ev->kind);
        }
        if (!awbc_event_arm_valid(ev->arm)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_arm:%s:%s", ev->id, ev->arm);
        }
        if (!ev->time_valid || !awbc_finite(ev->time_ms)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_time:%s", ev->id);
        }
    }

    if (!awbc_validate_arm_config(&doc->arm_a, "arm_a", fr)) {
        return false;
    }
    if (!awbc_validate_arm_config(&doc->arm_b, "arm_b", fr)) {
        return false;
    }

    if (doc->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_references:count=%lu",
                               (unsigned long)doc->reference_count);
    }
    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (!awbc_nonempty(ref->name)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_name_empty:index=%lu",
                                   (unsigned long)i);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_duplicate:%s",
                                       ref->name);
            }
        }
        if (!awbc_nonempty(ref->kind)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_kind:%s", ref->name);
        }
        if (!awbc_tri_valid(ref->present) || !awbc_tri_valid(ref->valid) ||
            !awbc_tri_valid(ref->independent)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_tri_state:%s", ref->name);
        }
        if (ref->has_value) {
            if (!awbc_finite(ref->value)) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_value:%s", ref->name);
            }
            if (!awbc_nonempty(ref->unit)) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_unit_required:%s",
                                       ref->name);
            }
        }
        if (ref->has_time_ms && !awbc_finite(ref->time_ms)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_time:%s", ref->name);
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            !awbc_trim_nonempty(ref->missing_reason)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:reference_missing_reason_required:%s", ref->name);
        }
        if ((ref->present == ISP_EVAL_TRACE_TRI_YES || ref->valid == ISP_EVAL_TRACE_TRI_YES) &&
            !awbc_nonempty(ref->source)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_source_missing:%s",
                                   ref->name);
        }
    }

    if (doc->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_values:count=%lu",
                               (unsigned long)doc->value_count);
    }
    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *vd = &doc->values[i];

        if (!awbc_nonempty(vd->name)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_name_empty:index=%lu",
                                   (unsigned long)i);
        }
        if (!awbc_nonempty(vd->unit)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_unit_empty:%s", vd->name);
        }
        if (awbc_is_core_column(vd->name)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_core_column_collision:%s",
                                   vd->name);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, vd->name) == 0) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_duplicate:%s", vd->name);
            }
        }
    }

    if (doc->frame_count == 0u) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_UNVERIFIED, "unverified:no_frames");
    }
    if (doc->frames == NULL) {
        return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frames_null:frame_count=%lu",
                               (unsigned long)doc->frame_count);
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        const isp_eval_trace_arm_config *arm_cfg;
        size_t ev_index = 0u;

        if (f->arm != 'A' && f->arm != 'B') {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frame_arm:row=%lu:arm=%c",
                                   (unsigned long)i, f->arm != '\0' ? f->arm : '?');
        }
        if (!f->time_valid || !awbc_finite(f->time_ms)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frame_time:arm=%c:frame=%llu",
                                   f->arm, (unsigned long long)f->frame_index);
        }
        if (f->arm == 'A') {
            if (have_prev_a && f->time_ms < prev_a) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_time_regression:arm=A:frame=%llu",
                                       (unsigned long long)f->frame_index);
            }
            have_prev_a = true;
            prev_a = f->time_ms;
        } else {
            if (have_prev_b && f->time_ms < prev_b) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_time_regression:arm=B:frame=%llu",
                                       (unsigned long long)f->frame_index);
            }
            have_prev_b = true;
            prev_b = f->time_ms;
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == f->arm && doc->frames[j].frame_index == f->frame_index) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:duplicate_frame:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
        }

        if (strcmp(f->source, doc->source) != 0 || strcmp(f->device, doc->device) != 0 ||
            strcmp(f->scene, doc->scene) != 0) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_identity_mismatch:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }

        arm_cfg = f->arm == 'A' ? &doc->arm_a : &doc->arm_b;
        if (!awbc_nonempty(f->config_requested)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_requested", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbc_nonempty(f->config_readback)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_readback", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbc_nonempty(f->config_applied)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_applied", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbc_config_refines(f->config_requested, arm_cfg->config_requested) ||
            !awbc_config_refines(f->config_readback, arm_cfg->config_readback) ||
            !awbc_config_refines(f->config_applied, arm_cfg->config_applied)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_conflict:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbc_tri_valid(f->effective) || !awbc_tri_valid(f->readback_ok) ||
            !awbc_tri_valid(f->stable) || !awbc_tri_valid(f->perturbation) ||
            !awbc_tri_valid(f->reference_present) || !awbc_tri_valid(f->reference_valid) ||
            !awbc_tri_valid(f->reference_independent)) {
            return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_tri_state:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }

        if (f->event_id[0] != '\0') {
            const isp_eval_trace_event *ev = awbc_find_event(doc, f->event_id, &ev_index);

            if (ev == NULL) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_unknown:arm=%c:frame=%llu:event=%s", f->arm,
                                       (unsigned long long)f->frame_index, f->event_id);
            }
            if (f->event_kind[0] != '\0' && strcmp(f->event_kind, ev->kind) != 0) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_kind_mismatch:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
            if (f->event_time_valid) {
                if (!awbc_finite(f->event_time_ms) ||
                    awbc_abs(f->event_time_ms - ev->time_ms) > AWBC_TIME_EPS_MS) {
                    return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                           "invalid:frame_event_time_mismatch:arm=%c:frame=%llu", f->arm,
                                           (unsigned long long)f->frame_index);
                }
            }
        } else {
            if (f->event_kind[0] != '\0') {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_kind_without_id:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
            if (f->event_time_valid) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_time_without_id:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
        }

        for (j = 0u; j < doc->value_count; ++j) {
            if (f->value_valid[j] && !awbc_finite(f->values[j])) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:nonfinite_observation:arm=%c:frame=%llu:column=%s", f->arm,
                                       (unsigned long long)f->frame_index, doc->values[j].name);
            }
        }
        for (j = doc->value_count; j < (size_t)ISP_EVAL_TRACE_MAX_VALUES; ++j) {
            if (f->value_valid[j]) {
                return awbc_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:extra_observation_value:arm=%c:frame=%llu:index=%lu", f->arm,
                                       (unsigned long long)f->frame_index, (unsigned long)j);
            }
        }
    }

    fr->outcome = ISP_EVAL_TRACE_FORMAT_VALID;
    awbc_copy(fr->reason, sizeof(fr->reason),
              "schema=1:time_basis=relative_ms:metadata_events_references_frames_consistent");
    return true;
}

static void awbc_select_event(const isp_eval_trace_document *doc, awbc_event_sel *sel)
{
    size_t i;

    memset(sel, 0, sizeof(*sel));
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (strcmp(ev->kind, "perturbation") == 0 || strcmp(ev->kind, "stimulus") == 0) {
            sel->found_kind = true;
            if (!sel->found_shared && strcmp(ev->arm, "both") == 0) {
                sel->found_shared = true;
                sel->event_index = i;
                sel->event_time_ms = ev->time_ms;
                awbc_copy(sel->event_id, sizeof(sel->event_id), ev->id);
            }
        }
    }
    if (!sel->found_shared) {
        return;
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (i == sel->event_index || !ev->time_valid || !awbc_finite(ev->time_ms)) {
            continue;
        }
        if (strcmp(ev->kind, "perturbation") != 0 && strcmp(ev->kind, "stimulus") != 0 &&
            strcmp(ev->kind, "restore") != 0) {
            continue;
        }
        if (ev->time_ms > sel->event_time_ms + AWBC_TIME_EPS_MS &&
            (!sel->has_next_event || ev->time_ms < sel->next_event_ms)) {
            sel->has_next_event = true;
            sel->next_event_ms = ev->time_ms;
        }
    }
}

static bool awbc_time_in_range(double t, double lo, double hi)
{
    return t >= lo - AWBC_TIME_EPS_MS && t <= hi + AWBC_TIME_EPS_MS;
}

static bool awbc_check_alignment(const isp_eval_trace_document *doc, const awbc_event_sel *sel,
                                 uint32_t sync_tolerance_ms, awbc_alignment *al)
{
    size_t i;
    double tol = (double)sync_tolerance_ms;
    double e = sel->event_time_ms;

    memset(al, 0, sizeof(*al));
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->arm == 'A') {
            if (awbc_time_in_range(f->time_ms, e - tol, e)) {
                al->pre_a = true;
            }
            if (awbc_time_in_range(f->time_ms, e, e + tol)) {
                al->post_a = true;
            }
        } else if (f->arm == 'B') {
            if (awbc_time_in_range(f->time_ms, e - tol, e)) {
                al->pre_b = true;
            }
            if (awbc_time_in_range(f->time_ms, e, e + tol)) {
                al->post_b = true;
            }
        }
    }
    if (!al->pre_a) {
        awbc_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=A:missing_pre_anchor");
        return false;
    }
    if (!al->post_a) {
        awbc_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=A:missing_post_anchor");
        return false;
    }
    if (!al->pre_b) {
        awbc_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=B:missing_pre_anchor");
        return false;
    }
    if (!al->post_b) {
        awbc_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=B:missing_post_anchor");
        return false;
    }
    return true;
}

static bool awbc_frame_in_post_window(const isp_eval_trace_frame *f, const awbc_event_sel *sel)
{
    double t = f->time_ms;

    if (t < sel->event_time_ms - AWBC_TIME_EPS_MS) {
        return false;
    }
    if (t > sel->event_time_ms + AWBC_RESPONSE_WINDOW_MS + AWBC_TIME_EPS_MS) {
        return false;
    }
    if (sel->has_next_event && t >= sel->next_event_ms - AWBC_TIME_EPS_MS) {
        return false;
    }
    return true;
}

static bool awbc_reference_usable(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    const isp_eval_trace_reference *ref = NULL;
    size_t i;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (strcmp(doc->references[i].name, "neutral_target") == 0) {
            ref = &doc->references[i];
            break;
        }
    }
    if (ref == NULL) {
        awbc_fmt_text(reason, cap, "missing_reference:neutral_target");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        awbc_fmt_text(reason, cap, "reference_not_present:neutral_target:%s",
                      awbc_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        awbc_fmt_text(reason, cap, "reference_invalid:neutral_target:%s",
                      awbc_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        awbc_fmt_text(reason, cap, "reference_not_independent:neutral_target:%s",
                      awbc_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (awbc_trim_nonempty(ref->missing_reason)) {
        awbc_fmt_text(reason, cap, "reference_missing_reason:neutral_target:%s", ref->missing_reason);
        return false;
    }
    if (!awbc_nonempty(ref->source)) {
        awbc_fmt_text(reason, cap, "reference_source_missing:neutral_target");
        return false;
    }
    return true;
}

static bool awbc_find_column(const isp_eval_trace_document *doc, const char *name, const char *expected_unit,
                             int *index_out, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            if (strcmp(doc->values[i].unit, expected_unit) != 0) {
                awbc_fmt_text(reason, cap, "observation_unit_mismatch:%s:expected=%s:got=%s", name,
                              expected_unit, doc->values[i].unit);
                return false;
            }
            *index_out = (int)i;
            return true;
        }
    }
    awbc_fmt_text(reason, cap, "missing_observation_column:%s", name);
    return false;
}

static bool awbc_post_frames_have_reference(const isp_eval_trace_document *doc, const awbc_event_sel *sel,
                                            char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if ((f->arm != 'A' && f->arm != 'B') || !awbc_frame_in_post_window(f, sel)) {
            continue;
        }
        if (f->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            awbc_fmt_text(reason, cap, "reference_not_confirmed_in_frames:arm=%c:frame=%llu", f->arm,
                          (unsigned long long)f->frame_index);
            return false;
        }
        if (awbc_trim_nonempty(f->reference_missing)) {
            awbc_fmt_text(reason, cap, "reference_missing_in_frames:arm=%c:frame=%llu", f->arm,
                          (unsigned long long)f->frame_index);
            return false;
        }
    }
    return true;
}

static bool awbc_exec_record_contradiction(const char *label, const char *requested, const char *readback,
                                           const char *applied, isp_eval_trace_tri_state effective,
                                           isp_eval_trace_tri_state readback_ok, char *detail, size_t cap)
{
    if (readback_ok == ISP_EVAL_TRACE_TRI_YES && !awbc_config_related(requested, readback)) {
        awbc_fmt_text(detail, cap, "%s:readback_ok=yes:readback!=requested", label);
        return true;
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_YES && !awbc_config_related(readback, applied)) {
        awbc_fmt_text(detail, cap, "%s:readback_ok=yes:applied!=readback", label);
        return true;
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbc_fmt_text(detail, cap, "%s:effective=yes:readback_ok=no", label);
        return true;
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES &&
        (!awbc_config_related(applied, requested) || !awbc_config_related(applied, readback))) {
        awbc_fmt_text(detail, cap, "%s:effective=yes:applied!=requested_or_readback", label);
        return true;
    }
    return false;
}

static awbc_exec_status awbc_check_execution(const isp_eval_trace_document *doc, char *detail, size_t cap)
{
    size_t i;
    char label[96];

    if (awbc_exec_record_contradiction("manifest:arm=A", doc->arm_a.config_requested, doc->arm_a.config_readback,
                                       doc->arm_a.config_applied, doc->arm_a.effective, doc->arm_a.readback_ok,
                                       detail, cap)) {
        return AWBC_EXEC_CONTRADICTED;
    }
    if (awbc_exec_record_contradiction("manifest:arm=B", doc->arm_b.config_requested, doc->arm_b.config_readback,
                                       doc->arm_b.config_applied, doc->arm_b.effective, doc->arm_b.readback_ok,
                                       detail, cap)) {
        return AWBC_EXEC_CONTRADICTED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        const isp_eval_trace_arm_config *m = f->arm == 'A' ? &doc->arm_a : &doc->arm_b;

        awbc_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (awbc_exec_record_contradiction(label, f->config_requested, f->config_readback, f->config_applied,
                                           f->effective, f->readback_ok, detail, cap)) {
            return AWBC_EXEC_CONTRADICTED;
        }
        if (f->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && m->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
            f->effective != m->effective) {
            awbc_fmt_text(detail, cap, "%s:effective_conflicts_manifest", label);
            return AWBC_EXEC_CONTRADICTED;
        }
        if (f->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN && m->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
            f->readback_ok != m->readback_ok) {
            awbc_fmt_text(detail, cap, "%s:readback_ok_conflicts_manifest", label);
            return AWBC_EXEC_CONTRADICTED;
        }
    }

    if (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_NO) {
        awbc_fmt_text(detail, cap, "manifest:arm=A:effective=no");
        return AWBC_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbc_fmt_text(detail, cap, "manifest:arm=A:readback_ok=no");
        return AWBC_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_NO) {
        awbc_fmt_text(detail, cap, "manifest:arm=B:effective=no");
        return AWBC_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbc_fmt_text(detail, cap, "manifest:arm=B:readback_ok=no");
        return AWBC_EXEC_NOT_CONFIRMED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        awbc_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (f->effective == ISP_EVAL_TRACE_TRI_NO) {
            awbc_fmt_text(detail, cap, "%s:effective=no", label);
            return AWBC_EXEC_NOT_CONFIRMED;
        }
        if (f->readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            awbc_fmt_text(detail, cap, "%s:readback_ok=no", label);
            return AWBC_EXEC_NOT_CONFIRMED;
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (awbc_trim_nonempty(f->missing_fields)) {
            awbc_fmt_text(detail, cap, "frame:arm=%c:index=%llu:missing_fields_nonempty", f->arm,
                          (unsigned long long)f->frame_index);
            return AWBC_EXEC_UNVERIFIED;
        }
    }
    if (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbc_fmt_text(detail, cap, "manifest:arm=A:effective=unknown");
        return AWBC_EXEC_UNVERIFIED;
    }
    if (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbc_fmt_text(detail, cap, "manifest:arm=A:readback_ok=unknown");
        return AWBC_EXEC_UNVERIFIED;
    }
    if (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbc_fmt_text(detail, cap, "manifest:arm=B:effective=unknown");
        return AWBC_EXEC_UNVERIFIED;
    }
    if (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbc_fmt_text(detail, cap, "manifest:arm=B:readback_ok=unknown");
        return AWBC_EXEC_UNVERIFIED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        awbc_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (f->effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            awbc_fmt_text(detail, cap, "%s:effective=unknown", label);
            return AWBC_EXEC_UNVERIFIED;
        }
        if (f->readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            awbc_fmt_text(detail, cap, "%s:readback_ok=unknown", label);
            return AWBC_EXEC_UNVERIFIED;
        }
    }
    return AWBC_EXEC_OK;
}

static awbc_cls awbc_classify_lower(double a, double b, double min_abs, double min_rel)
{
    if (b < a) {
        double gain = a - b;

        if (gain >= min_abs - AWBC_REL_EPS &&
            (a <= 0.0 || gain >= min_rel * a - AWBC_REL_EPS)) {
            return AWBC_CLS_IMPROVED;
        }
    } else if (b > a) {
        double loss = b - a;

        if (loss >= min_abs - AWBC_REL_EPS &&
            (a <= 0.0 || loss >= min_rel * a - AWBC_REL_EPS)) {
            return AWBC_CLS_WORSE;
        }
    }
    return AWBC_CLS_NO_CHANGE;
}

static isp_eval_status awbc_add_metrics(isp_eval_trace_result *out, isp_eval_error *err)
{
    if (isp_eval_trace_result_add_metric(out, "awb_settle_time_ms", "AWB settle time",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "ms") == NULL ||
        isp_eval_trace_result_add_metric(out, "awb_chroma_error", "AWB neutral chroma error",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "code8") == NULL ||
        isp_eval_trace_result_add_metric(out, "awb_oscillation_count", "AWB oscillation count",
                                         ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "count") == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add awb_control metrics");
    }
    return ISP_EVAL_OK;
}

static void awbc_invalidate_all(isp_eval_trace_result *out, const char *reason)
{
    size_t i;

    for (i = 0u; i < out->metric_count; ++i) {
        isp_eval_metric_set_invalid(&out->metrics[i], reason);
    }
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    awbc_fmt_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s", reason);
}

static void awbc_set_unverified_both(isp_eval_trace_result *out, const char *reason)
{
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    awbc_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), reason);
}

static void awbc_collect_series(const isp_eval_trace_document *doc, const awbc_event_sel *sel, char arm,
                                int col_index, awbc_series *series)
{
    size_t i;
    bool saw_frame = false;
    bool have_error = false;
    double prev_error = 0.0;
    bool have_prev_trend = false;
    int prev_trend = 0;
    double sum = 0.0;
    bool need_candidate = false;
    bool candidate_valid = false;
    double candidate_ms = 0.0;
    bool first_sample = true;
    size_t osc_reversals = 0u;

    memset(series, 0, sizeof(*series));

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        double err;
        double t_rel;

        if (f->arm != arm || !awbc_frame_in_post_window(f, sel)) {
            continue;
        }
        saw_frame = true;
        if (!f->value_valid[col_index] || !awbc_finite(f->values[col_index]) ||
            f->values[col_index] < 0.0) {
            if (!series->bad) {
                if (!f->value_valid[col_index]) {
                    awbc_fmt_text(series->reason, sizeof(series->reason),
                                  "missing_observation_value:awb_chroma_error:arm=%c:frame=%llu", arm,
                                  (unsigned long long)f->frame_index);
                } else if (!awbc_finite(f->values[col_index])) {
                    awbc_fmt_text(series->reason, sizeof(series->reason),
                                  "invalid_observation_value:awb_chroma_error:arm=%c:frame=%llu:nonfinite",
                                  arm, (unsigned long long)f->frame_index);
                } else {
                    awbc_fmt_text(series->reason, sizeof(series->reason),
                                  "invalid_observation_value:awb_chroma_error:arm=%c:frame=%llu:negative",
                                  arm, (unsigned long long)f->frame_index);
                }
            }
            series->bad = true;
            continue;
        }
        err = f->values[col_index];
        t_rel = f->time_ms - sel->event_time_ms;
        sum += err;
        ++series->sample_count;

        if (have_error) {
            double delta = err - prev_error;
            int trend = 0;

            if (delta >= AWBC_OSC_STEP_CODE8) {
                trend = 1;
            } else if (delta <= -AWBC_OSC_STEP_CODE8) {
                trend = -1;
            }
            if (trend != 0) {
                if (have_prev_trend && trend != prev_trend) {
                    ++osc_reversals;
                }
                prev_trend = trend;
                have_prev_trend = true;
            }
        }
        prev_error = err;
        have_error = true;

        if (err > AWBC_SETTLE_TOL_CODE8) {
            need_candidate = true;
            candidate_valid = false;
        } else if (need_candidate || first_sample) {
            candidate_ms = t_rel;
            candidate_valid = true;
            need_candidate = false;
        }
        first_sample = false;
    }

    if (!saw_frame) {
        series->bad = true;
        awbc_fmt_text(series->reason, sizeof(series->reason), "no_post_event_frames:arm=%c", arm);
        return;
    }
    if (series->bad) {
        return;
    }
    series->chroma_mean = sum / (double)series->sample_count;
    if (!awbc_finite(series->chroma_mean)) {
        series->bad = true;
        awbc_fmt_text(series->reason, sizeof(series->reason), "nonfinite_observation_mean:arm=%c", arm);
        return;
    }

    if (series->sample_count < 2u) {
        series->settle_ok = false;
        awbc_fmt_text(series->settle_reason, sizeof(series->settle_reason),
                      "insufficient_post_event_samples_for_settle:arm=%c:count=%lu", arm,
                      (unsigned long)series->sample_count);
    } else if (!candidate_valid) {
        series->settle_ok = false;
        awbc_fmt_text(series->settle_reason, sizeof(series->settle_reason),
                      "settle_not_reached:arm=%c:threshold=%.3f", arm, AWBC_SETTLE_TOL_CODE8);
    } else {
        series->settle_ok = true;
        series->settle_ms = candidate_ms;
    }

    if (series->sample_count < 3u) {
        series->osc_ok = false;
        awbc_fmt_text(series->osc_reason, sizeof(series->osc_reason),
                      "insufficient_post_event_samples_for_oscillation:arm=%c:count=%lu", arm,
                      (unsigned long)series->sample_count);
    } else {
        series->osc_ok = true;
        series->osc_count = (double)osc_reversals;
    }
}

isp_eval_status isp_eval_trace_eval_awb_control(const isp_eval_trace_document *document,
                                                isp_eval_trace_result *out, isp_eval_error *err)
{
    awbc_format_result fr;
    awbc_event_sel sel;
    awbc_alignment al;
    awbc_exec_status exec;
    awbc_series series_a;
    awbc_series series_b;
    char exec_detail[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    char ctrl_reason[ISP_EVAL_REASON_MAX];
    int chroma_index = -1;
    bool metric_ok[AWBC_M_COUNT];
    isp_eval_status status;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AWB_CONTROL);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    status = awbc_add_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    if (!awbc_validate_format(document, ISP_EVAL_TRACE_MODULE_AWB_CONTROL, "awb_control", &fr)) {
        out->log_format = fr.outcome;
        awbc_copy(out->log_format_reason, sizeof(out->log_format_reason), fr.reason);
        awbc_invalidate_all(out, fr.reason);
        if (fr.outcome == ISP_EVAL_TRACE_FORMAT_INVALID) {
            awbc_set_unverified_both(out, "log_format_invalid");
        } else {
            awbc_set_unverified_both(out, "log_format_unverified");
        }
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    awbc_copy(out->log_format_reason, sizeof(out->log_format_reason), fr.reason);

    awbc_select_event(document, &sel);
    if (!sel.found_shared) {
        awbc_copy(reason, sizeof(reason),
                  sel.found_kind ? "event_not_shared_by_ab" : "missing_perturbation_event");
        awbc_invalidate_all(out, reason);
        awbc_set_unverified_both(out, reason);
        return ISP_EVAL_OK;
    }
    if (!awbc_check_alignment(document, &sel, document->sync_tolerance_ms, &al)) {
        awbc_invalidate_all(out, al.reason);
        awbc_set_unverified_both(out, al.reason);
        return ISP_EVAL_OK;
    }

    exec = awbc_check_execution(document, exec_detail, sizeof(exec_detail));
    if (exec == AWBC_EXEC_OK) {
        if (strcmp(document->provenance, "device_record") == 0) {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
            awbc_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                          "execution_evidence_confirmed:event=%s:arms=A,B", sel.event_id);
        } else {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
            if (strcmp(document->provenance, "synthetic_selfcheck") == 0) {
                awbc_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                          "synthetic_selfcheck:cannot_confirm_hardware");
            } else {
                awbc_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                              "provenance_not_device_record:%s:cannot_confirm_hardware", document->provenance);
            }
        }
    } else if (exec == AWBC_EXEC_CONTRADICTED) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        awbc_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_evidence_contradicted:%s", exec_detail);
    } else if (exec == AWBC_EXEC_NOT_CONFIRMED) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        awbc_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_not_confirmed:%s", exec_detail);
    } else {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        awbc_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_evidence_missing:%s", exec_detail);
    }

    ctrl_reason[0] = '\0';
    if (!awbc_reference_usable(document, ctrl_reason, sizeof(ctrl_reason))) {
        awbc_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }
    if (!awbc_find_column(document, g_awbc_metric_names[AWBC_M_CHROMA], g_awbc_metric_units[AWBC_M_CHROMA],
                          &chroma_index, ctrl_reason, sizeof(ctrl_reason))) {
        awbc_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }
    if (!awbc_post_frames_have_reference(document, &sel, ctrl_reason, sizeof(ctrl_reason))) {
        awbc_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }
    if (exec != AWBC_EXEC_OK) {
        awbc_fmt_text(ctrl_reason, sizeof(ctrl_reason), "execution_evidence_not_complete:%s", exec_detail);
        awbc_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }

    awbc_collect_series(document, &sel, 'A', chroma_index, &series_a);
    awbc_collect_series(document, &sel, 'B', chroma_index, &series_b);
    if (series_a.bad || series_b.bad) {
        awbc_copy(ctrl_reason, sizeof(ctrl_reason), series_a.bad ? series_a.reason : series_b.reason);
        awbc_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }

    /* Target metric 0: settle time. */
    if (series_a.settle_ok && series_b.settle_ok) {
        isp_eval_metric_set_valid(&out->metrics[AWBC_M_SETTLE], series_a.settle_ms, series_b.settle_ms);
        metric_ok[AWBC_M_SETTLE] = true;
    } else {
        const char *sr = !series_a.settle_ok ? series_a.settle_reason : series_b.settle_reason;

        isp_eval_metric_set_invalid(&out->metrics[AWBC_M_SETTLE], sr);
        metric_ok[AWBC_M_SETTLE] = false;
    }
    /* Target metric 1: post-switch mean chroma error. */
    isp_eval_metric_set_valid(&out->metrics[AWBC_M_CHROMA], series_a.chroma_mean, series_b.chroma_mean);
    metric_ok[AWBC_M_CHROMA] = true;

    /* Side-effect metric 2: oscillation count. */
    if (series_a.osc_ok && series_b.osc_ok) {
        isp_eval_metric_set_valid(&out->metrics[AWBC_M_OSC], series_a.osc_count, series_b.osc_count);
        metric_ok[AWBC_M_OSC] = true;
    } else {
        const char *or = !series_a.osc_ok ? series_a.osc_reason : series_b.osc_reason;

        isp_eval_metric_set_invalid(&out->metrics[AWBC_M_OSC], or);
        metric_ok[AWBC_M_OSC] = false;
    }

    if (metric_ok[AWBC_M_OSC]) {
        if (series_b.osc_count > series_a.osc_count) {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
            awbc_fmt_text(out->side_effect_note, sizeof(out->side_effect_note),
                          "oscillation_cost:count_a=%.0f:count_b=%.0f", series_a.osc_count,
                          series_b.osc_count);
        } else {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
            awbc_fmt_text(out->side_effect_note, sizeof(out->side_effect_note),
                          "oscillation_clean:count_a=%.0f:count_b=%.0f", series_a.osc_count,
                          series_b.osc_count);
        }
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        awbc_fmt_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s",
                      out->metrics[AWBC_M_OSC].invalid_reason);
    }

    if (!metric_ok[AWBC_M_SETTLE]) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_metric_invalid:%s:%s", g_awbc_metric_names[AWBC_M_SETTLE],
                      out->metrics[AWBC_M_SETTLE].invalid_reason);
        return ISP_EVAL_OK;
    }
    if (!metric_ok[AWBC_M_CHROMA]) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_metric_invalid:%s:%s", g_awbc_metric_names[AWBC_M_CHROMA],
                      out->metrics[AWBC_M_CHROMA].invalid_reason);
        return ISP_EVAL_OK;
    }
    if (out->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbc_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "side_effect_not_measured:%s", out->metrics[AWBC_M_OSC].invalid_reason);
        return ISP_EVAL_OK;
    }
    {
        awbc_cls settle_cls = awbc_classify_lower(series_a.settle_ms, series_b.settle_ms,
                                                  AWBC_TARGET_MIN_ABS_SETTLE_MS, AWBC_TARGET_MIN_REL);
        awbc_cls chroma_cls = awbc_classify_lower(series_a.chroma_mean, series_b.chroma_mean,
                                                  AWBC_TARGET_MIN_ABS_CHROMA, AWBC_TARGET_MIN_REL);

        if (settle_cls == AWBC_CLS_WORSE || chroma_cls == AWBC_CLS_WORSE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "target_outcome_worse");
        } else if (settle_cls == AWBC_CLS_IMPROVED || chroma_cls == AWBC_CLS_IMPROVED) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
            awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "target_improved");
        } else if (out->side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "side_effect_cost_without_target_improvement");
        } else {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            awbc_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_no_significant_change");
        }
    }
    return ISP_EVAL_OK;
}
