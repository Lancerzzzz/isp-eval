/*
 * A05 AWB statistics trace evaluator (`isp_eval_trace_eval_awb_stats`).
 *
 * Pure C11, in-memory evaluation of a parsed trace schema 1 document. The
 * evaluator never reads files, drives hardware, or uses AWB's own estimates or
 * `stable` for scoring. It relies on independent neutral-target chroma error,
 * independently logged stats latency, and neutral cast side-effect columns,
 * aligned by actual scene-event relative time (never by frame-index equality).
 *
 * See docs/trace_awb_stats.md for the frozen module-level definitions.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define AWBS_RESPONSE_WINDOW_MS 5000.0
#define AWBS_TIME_EPS_MS 1e-6
#define AWBS_REL_EPS 1e-12
#define AWBS_TARGET_MIN_ABS_CHROMA 0.5
#define AWBS_TARGET_MIN_REL 0.10
#define AWBS_TARGET_MIN_ABS_LATENCY_MS 10.0
#define AWBS_CAST_COST_ABS_CODE8 0.5
#define AWBS_CAST_COST_REL 0.10

enum {
    AWBS_M_CHROMA = 0,
    AWBS_M_LATENCY = 1,
    AWBS_M_CAST = 2,
    AWBS_M_COUNT = 3
};

typedef struct awbs_format_result {
    isp_eval_trace_format_outcome outcome;
    char reason[ISP_EVAL_REASON_MAX];
} awbs_format_result;

typedef struct awbs_event_sel {
    bool found_kind;
    bool found_shared;
    size_t event_index;
    double event_time_ms;
    char event_id[ISP_EVAL_NAME_MAX];
    bool has_next_event;
    double next_event_ms;
} awbs_event_sel;

typedef struct awbs_alignment {
    bool pre_a;
    bool post_a;
    bool pre_b;
    bool post_b;
    char reason[ISP_EVAL_REASON_MAX];
} awbs_alignment;

typedef enum awbs_exec_status {
    AWBS_EXEC_OK = 0,
    AWBS_EXEC_UNVERIFIED = 1,
    AWBS_EXEC_NOT_CONFIRMED = 2,
    AWBS_EXEC_CONTRADICTED = 3
} awbs_exec_status;

typedef enum awbs_cls {
    AWBS_CLS_NO_CHANGE = 0,
    AWBS_CLS_IMPROVED = 1,
    AWBS_CLS_WORSE = 2
} awbs_cls;

static const char *const g_awbs_core_columns[ISP_EVAL_TRACE_CSV_CORE_COLUMNS] = {
    "trace_schema", "frame_index", "time_ms", "arm", "source", "device", "scene",
    "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
    "stable", "event_id", "event_kind", "event_time_ms", "perturbation",
    "reference_present", "reference_valid", "reference_independent", "reference_missing",
    "missing_fields"};

static const char *const g_awbs_metric_names[AWBS_M_COUNT] = {"awb_chroma_error",
                                                              "awb_stats_latency_ms",
                                                              "neutral_cast_error"};
static const char *const g_awbs_metric_units[AWBS_M_COUNT] = {"code8", "ms", "code8"};

static bool awbs_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double awbs_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static void awbs_copy(char *dst, size_t cap, const char *src)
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

static void awbs_fmt_text(char *dst, size_t cap, const char *fmt, ...)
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

static bool awbs_bad_format(awbs_format_result *fr, isp_eval_trace_format_outcome outcome, const char *fmt, ...)
{
    va_list args;

    fr->outcome = outcome;
    va_start(args, fmt);
    (void)vsnprintf(fr->reason, sizeof(fr->reason), fmt, args);
    va_end(args);
    fr->reason[sizeof(fr->reason) - 1u] = '\0';
    return false;
}

static bool awbs_nonempty(const char *s)
{
    return s != NULL && s[0] != '\0';
}

static bool awbs_trim_nonempty(const char *s)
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

static bool awbs_tri_valid(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool awbs_event_kind_valid(const char *kind)
{
    return strcmp(kind, "perturbation") == 0 || strcmp(kind, "stimulus") == 0 ||
           strcmp(kind, "restore") == 0 || strcmp(kind, "settle") == 0 ||
           strcmp(kind, "capability") == 0 || strcmp(kind, "query") == 0 ||
           strcmp(kind, "reference") == 0;
}

static bool awbs_event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 ||
           strcmp(arm, "none") == 0;
}

/*
 * Frame configs may refine the manifest arm config (add detail after a
 * separator) but must not contradict it. There is no frozen mini-language for
 * config strings, so the rule is deliberately lexical and documented.
 */
static bool awbs_config_refines(const char *detail, const char *base)
{
    size_t n;

    if (!awbs_nonempty(detail) || !awbs_nonempty(base)) {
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

static bool awbs_config_related(const char *a, const char *b)
{
    return awbs_config_refines(a, b) || awbs_config_refines(b, a);
}

static bool awbs_is_core_column(const char *name)
{
    size_t i;

    for (i = 0u; i < (size_t)ISP_EVAL_TRACE_CSV_CORE_COLUMNS; ++i) {
        if (strcmp(g_awbs_core_columns[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static const isp_eval_trace_event *awbs_find_event(const isp_eval_trace_document *doc, const char *id,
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

static bool awbs_validate_arm_config(const isp_eval_trace_arm_config *arm, const char *label,
                                     awbs_format_result *fr)
{
    if (!awbs_nonempty(arm->config_requested)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_requested_empty", label);
    }
    if (!awbs_nonempty(arm->config_readback)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_readback_empty", label);
    }
    if (!awbs_nonempty(arm->config_applied)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:config_applied_empty", label);
    }
    if (!awbs_tri_valid(arm->effective)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:effective_tri_state", label);
    }
    if (!awbs_tri_valid(arm->readback_ok)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:%s:readback_ok_tri_state", label);
    }
    return true;
}

static bool awbs_validate_format(const isp_eval_trace_document *doc, isp_eval_trace_module expected_module,
                                const char *expected_token, awbs_format_result *fr)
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
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:trace_schema:expected=%u:got=%u",
                               (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION, doc->trace_schema);
    }
    if (doc->module != expected_module) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:module_mismatch:expected=%s:got=%s",
                               expected_token, isp_eval_trace_module_name(doc->module));
    }
    if (!awbs_nonempty(doc->time_basis) || strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:time_basis:expected=%s:got=%s",
                               ISP_EVAL_TRACE_TIME_BASIS,
                               awbs_nonempty(doc->time_basis) ? doc->time_basis : "(empty)");
    }
    if (!awbs_nonempty(doc->trace_id)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:trace_id");
    }
    if (!awbs_nonempty(doc->source)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:source");
    }
    if (!awbs_nonempty(doc->device)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:device");
    }
    if (!awbs_nonempty(doc->scene)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:scene");
    }
    if (!awbs_nonempty(doc->provenance)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:provenance");
    }
    if (!awbs_nonempty(doc->frames_csv)) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:missing_metadata:frames_csv");
    }

    if (doc->event_count == 0u) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:no_events");
    }
    if (doc->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_events:count=%lu",
                               (unsigned long)doc->event_count);
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (!awbs_nonempty(ev->id)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_id_empty:index=%lu",
                                   (unsigned long)i);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, ev->id) == 0) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_duplicate:%s", ev->id);
            }
        }
        if (!awbs_event_kind_valid(ev->kind)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_kind:%s:%s", ev->id, ev->kind);
        }
        if (!awbs_event_arm_valid(ev->arm)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_arm:%s:%s", ev->id, ev->arm);
        }
        if (!ev->time_valid || !awbs_finite(ev->time_ms)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:event_time:%s", ev->id);
        }
    }

    if (!awbs_validate_arm_config(&doc->arm_a, "arm_a", fr)) {
        return false;
    }
    if (!awbs_validate_arm_config(&doc->arm_b, "arm_b", fr)) {
        return false;
    }

    if (doc->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_references:count=%lu",
                               (unsigned long)doc->reference_count);
    }
    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (!awbs_nonempty(ref->name)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_name_empty:index=%lu",
                                   (unsigned long)i);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_duplicate:%s",
                                       ref->name);
            }
        }
        if (!awbs_nonempty(ref->kind)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_kind:%s", ref->name);
        }
        if (!awbs_tri_valid(ref->present) || !awbs_tri_valid(ref->valid) ||
            !awbs_tri_valid(ref->independent)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_tri_state:%s", ref->name);
        }
        if (ref->has_value) {
            if (!awbs_finite(ref->value)) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_value:%s", ref->name);
            }
            if (!awbs_nonempty(ref->unit)) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_unit_required:%s",
                                       ref->name);
            }
        }
        if (ref->has_time_ms && !awbs_finite(ref->time_ms)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_time:%s", ref->name);
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            !awbs_trim_nonempty(ref->missing_reason)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:reference_missing_reason_required:%s", ref->name);
        }
        if ((ref->present == ISP_EVAL_TRACE_TRI_YES || ref->valid == ISP_EVAL_TRACE_TRI_YES) &&
            !awbs_nonempty(ref->source)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:reference_source_missing:%s",
                                   ref->name);
        }
    }

    if (doc->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:too_many_values:count=%lu",
                               (unsigned long)doc->value_count);
    }
    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *vd = &doc->values[i];

        if (!awbs_nonempty(vd->name)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_name_empty:index=%lu",
                                   (unsigned long)i);
        }
        if (!awbs_nonempty(vd->unit)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_unit_empty:%s", vd->name);
        }
        if (awbs_is_core_column(vd->name)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_core_column_collision:%s",
                                   vd->name);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, vd->name) == 0) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:value_duplicate:%s", vd->name);
            }
        }
    }

    if (doc->frame_count == 0u) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_UNVERIFIED, "unverified:no_frames");
    }
    if (doc->frames == NULL) {
        return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frames_null:frame_count=%lu",
                               (unsigned long)doc->frame_count);
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        const isp_eval_trace_arm_config *arm_cfg;
        size_t ev_index = 0u;

        if (f->arm != 'A' && f->arm != 'B') {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frame_arm:row=%lu:arm=%c",
                                   (unsigned long)i, f->arm != '\0' ? f->arm : '?');
        }
        if (!f->time_valid || !awbs_finite(f->time_ms)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID, "invalid:frame_time:arm=%c:frame=%llu",
                                   f->arm, (unsigned long long)f->frame_index);
        }
        if (f->arm == 'A') {
            if (have_prev_a && f->time_ms < prev_a) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_time_regression:arm=A:frame=%llu",
                                       (unsigned long long)f->frame_index);
            }
            have_prev_a = true;
            prev_a = f->time_ms;
        } else {
            if (have_prev_b && f->time_ms < prev_b) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_time_regression:arm=B:frame=%llu",
                                       (unsigned long long)f->frame_index);
            }
            have_prev_b = true;
            prev_b = f->time_ms;
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == f->arm && doc->frames[j].frame_index == f->frame_index) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:duplicate_frame:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
        }

        if (strcmp(f->source, doc->source) != 0 || strcmp(f->device, doc->device) != 0 ||
            strcmp(f->scene, doc->scene) != 0) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_identity_mismatch:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }

        arm_cfg = f->arm == 'A' ? &doc->arm_a : &doc->arm_b;
        if (!awbs_nonempty(f->config_requested)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_requested", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbs_nonempty(f->config_readback)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_readback", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbs_nonempty(f->config_applied)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_missing:arm=%c:frame=%llu:field=config_applied", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbs_config_refines(f->config_requested, arm_cfg->config_requested) ||
            !awbs_config_refines(f->config_readback, arm_cfg->config_readback) ||
            !awbs_config_refines(f->config_applied, arm_cfg->config_applied)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_config_conflict:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }
        if (!awbs_tri_valid(f->effective) || !awbs_tri_valid(f->readback_ok) ||
            !awbs_tri_valid(f->stable) || !awbs_tri_valid(f->perturbation) ||
            !awbs_tri_valid(f->reference_present) || !awbs_tri_valid(f->reference_valid) ||
            !awbs_tri_valid(f->reference_independent)) {
            return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                   "invalid:frame_tri_state:arm=%c:frame=%llu", f->arm,
                                   (unsigned long long)f->frame_index);
        }

        if (f->event_id[0] != '\0') {
            const isp_eval_trace_event *ev = awbs_find_event(doc, f->event_id, &ev_index);

            if (ev == NULL) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_unknown:arm=%c:frame=%llu:event=%s", f->arm,
                                       (unsigned long long)f->frame_index, f->event_id);
            }
            if (f->event_kind[0] != '\0' && strcmp(f->event_kind, ev->kind) != 0) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_kind_mismatch:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
            if (f->event_time_valid) {
                if (!awbs_finite(f->event_time_ms) ||
                    awbs_abs(f->event_time_ms - ev->time_ms) > AWBS_TIME_EPS_MS) {
                    return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                           "invalid:frame_event_time_mismatch:arm=%c:frame=%llu", f->arm,
                                           (unsigned long long)f->frame_index);
                }
            }
        } else {
            if (f->event_kind[0] != '\0') {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_kind_without_id:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
            if (f->event_time_valid) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:frame_event_time_without_id:arm=%c:frame=%llu", f->arm,
                                       (unsigned long long)f->frame_index);
            }
        }

        for (j = 0u; j < doc->value_count; ++j) {
            if (f->value_valid[j] && !awbs_finite(f->values[j])) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:nonfinite_observation:arm=%c:frame=%llu:column=%s", f->arm,
                                       (unsigned long long)f->frame_index, doc->values[j].name);
            }
        }
        for (j = doc->value_count; j < (size_t)ISP_EVAL_TRACE_MAX_VALUES; ++j) {
            if (f->value_valid[j]) {
                return awbs_bad_format(fr, ISP_EVAL_TRACE_FORMAT_INVALID,
                                       "invalid:extra_observation_value:arm=%c:frame=%llu:index=%lu", f->arm,
                                       (unsigned long long)f->frame_index, (unsigned long)j);
            }
        }
    }

    fr->outcome = ISP_EVAL_TRACE_FORMAT_VALID;
    awbs_copy(fr->reason, sizeof(fr->reason),
              "schema=1:time_basis=relative_ms:metadata_events_references_frames_consistent");
    return true;
}

static void awbs_select_event(const isp_eval_trace_document *doc, awbs_event_sel *sel)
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
                awbs_copy(sel->event_id, sizeof(sel->event_id), ev->id);
            }
        }
    }
    if (!sel->found_shared) {
        return;
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (i == sel->event_index || !ev->time_valid || !awbs_finite(ev->time_ms)) {
            continue;
        }
        if (strcmp(ev->kind, "perturbation") != 0 && strcmp(ev->kind, "stimulus") != 0 &&
            strcmp(ev->kind, "restore") != 0) {
            continue;
        }
        if (ev->time_ms > sel->event_time_ms + AWBS_TIME_EPS_MS &&
            (!sel->has_next_event || ev->time_ms < sel->next_event_ms)) {
            sel->has_next_event = true;
            sel->next_event_ms = ev->time_ms;
        }
    }
}

static bool awbs_time_in_range(double t, double lo, double hi)
{
    return t >= lo - AWBS_TIME_EPS_MS && t <= hi + AWBS_TIME_EPS_MS;
}

static bool awbs_check_alignment(const isp_eval_trace_document *doc, const awbs_event_sel *sel,
                                 uint32_t sync_tolerance_ms, awbs_alignment *al)
{
    size_t i;
    double tol = (double)sync_tolerance_ms;
    double e = sel->event_time_ms;

    memset(al, 0, sizeof(*al));
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->arm == 'A') {
            if (awbs_time_in_range(f->time_ms, e - tol, e)) {
                al->pre_a = true;
            }
            if (awbs_time_in_range(f->time_ms, e, e + tol)) {
                al->post_a = true;
            }
        } else if (f->arm == 'B') {
            if (awbs_time_in_range(f->time_ms, e - tol, e)) {
                al->pre_b = true;
            }
            if (awbs_time_in_range(f->time_ms, e, e + tol)) {
                al->post_b = true;
            }
        }
    }
    if (!al->pre_a) {
        awbs_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=A:missing_pre_anchor");
        return false;
    }
    if (!al->post_a) {
        awbs_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=A:missing_post_anchor");
        return false;
    }
    if (!al->pre_b) {
        awbs_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=B:missing_pre_anchor");
        return false;
    }
    if (!al->post_b) {
        awbs_fmt_text(al->reason, sizeof(al->reason), "event_not_aligned:arm=B:missing_post_anchor");
        return false;
    }
    return true;
}

static bool awbs_frame_in_post_window(const isp_eval_trace_frame *f, const awbs_event_sel *sel)
{
    double t = f->time_ms;

    if (t < sel->event_time_ms - AWBS_TIME_EPS_MS) {
        return false;
    }
    if (t > sel->event_time_ms + AWBS_RESPONSE_WINDOW_MS + AWBS_TIME_EPS_MS) {
        return false;
    }
    if (sel->has_next_event && t >= sel->next_event_ms - AWBS_TIME_EPS_MS) {
        return false;
    }
    return true;
}

static bool awbs_reference_usable(const isp_eval_trace_document *doc, char *reason, size_t cap)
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
        awbs_fmt_text(reason, cap, "missing_reference:neutral_target");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        awbs_fmt_text(reason, cap, "reference_not_present:neutral_target:%s",
                      awbs_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        awbs_fmt_text(reason, cap, "reference_invalid:neutral_target:%s",
                      awbs_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        awbs_fmt_text(reason, cap, "reference_not_independent:neutral_target:%s",
                      awbs_trim_nonempty(ref->missing_reason) ? ref->missing_reason : "unspecified");
        return false;
    }
    if (awbs_trim_nonempty(ref->missing_reason)) {
        awbs_fmt_text(reason, cap, "reference_missing_reason:neutral_target:%s", ref->missing_reason);
        return false;
    }
    if (!awbs_nonempty(ref->source)) {
        awbs_fmt_text(reason, cap, "reference_source_missing:neutral_target");
        return false;
    }
    return true;
}

static bool awbs_find_column(const isp_eval_trace_document *doc, const char *name, const char *expected_unit,
                             int *index_out, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->value_count; ++i) {
        if (strcmp(doc->values[i].name, name) == 0) {
            if (strcmp(doc->values[i].unit, expected_unit) != 0) {
                awbs_fmt_text(reason, cap, "observation_unit_mismatch:%s:expected=%s:got=%s", name,
                              expected_unit, doc->values[i].unit);
                return false;
            }
            *index_out = (int)i;
            return true;
        }
    }
    awbs_fmt_text(reason, cap, "missing_observation_column:%s", name);
    return false;
}

static bool awbs_post_frames_have_reference(const isp_eval_trace_document *doc, const awbs_event_sel *sel,
                                            char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if ((f->arm != 'A' && f->arm != 'B') || !awbs_frame_in_post_window(f, sel)) {
            continue;
        }
        if (f->reference_present != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            awbs_fmt_text(reason, cap, "reference_not_confirmed_in_frames:arm=%c:frame=%llu", f->arm,
                          (unsigned long long)f->frame_index);
            return false;
        }
        if (awbs_trim_nonempty(f->reference_missing)) {
            awbs_fmt_text(reason, cap, "reference_missing_in_frames:arm=%c:frame=%llu", f->arm,
                          (unsigned long long)f->frame_index);
            return false;
        }
    }
    return true;
}

static bool awbs_exec_record_contradiction(const char *label, const char *requested, const char *readback,
                                           const char *applied, isp_eval_trace_tri_state effective,
                                           isp_eval_trace_tri_state readback_ok, char *detail, size_t cap)
{
    if (readback_ok == ISP_EVAL_TRACE_TRI_YES && !awbs_config_related(requested, readback)) {
        awbs_fmt_text(detail, cap, "%s:readback_ok=yes:readback!=requested", label);
        return true;
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_YES && !awbs_config_related(readback, applied)) {
        awbs_fmt_text(detail, cap, "%s:readback_ok=yes:applied!=readback", label);
        return true;
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbs_fmt_text(detail, cap, "%s:effective=yes:readback_ok=no", label);
        return true;
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES &&
        (!awbs_config_related(applied, requested) || !awbs_config_related(applied, readback))) {
        awbs_fmt_text(detail, cap, "%s:effective=yes:applied!=requested_or_readback", label);
        return true;
    }
    return false;
}

static awbs_exec_status awbs_check_execution(const isp_eval_trace_document *doc, char *detail, size_t cap)
{
    size_t i;
    char label[96];

    /* 1. Contradictions in known evidence. */
    if (awbs_exec_record_contradiction("manifest:arm=A", doc->arm_a.config_requested, doc->arm_a.config_readback,
                                       doc->arm_a.config_applied, doc->arm_a.effective, doc->arm_a.readback_ok,
                                       detail, cap)) {
        return AWBS_EXEC_CONTRADICTED;
    }
    if (awbs_exec_record_contradiction("manifest:arm=B", doc->arm_b.config_requested, doc->arm_b.config_readback,
                                       doc->arm_b.config_applied, doc->arm_b.effective, doc->arm_b.readback_ok,
                                       detail, cap)) {
        return AWBS_EXEC_CONTRADICTED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        const isp_eval_trace_arm_config *m = f->arm == 'A' ? &doc->arm_a : &doc->arm_b;

        awbs_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (awbs_exec_record_contradiction(label, f->config_requested, f->config_readback, f->config_applied,
                                           f->effective, f->readback_ok, detail, cap)) {
            return AWBS_EXEC_CONTRADICTED;
        }
        if (f->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && m->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
            f->effective != m->effective) {
            awbs_fmt_text(detail, cap, "%s:effective_conflicts_manifest", label);
            return AWBS_EXEC_CONTRADICTED;
        }
        if (f->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN && m->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
            f->readback_ok != m->readback_ok) {
            awbs_fmt_text(detail, cap, "%s:readback_ok_conflicts_manifest", label);
            return AWBS_EXEC_CONTRADICTED;
        }
    }

    /* 2. Explicitly not executed / not effective. */
    if (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_NO) {
        awbs_fmt_text(detail, cap, "manifest:arm=A:effective=no");
        return AWBS_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbs_fmt_text(detail, cap, "manifest:arm=A:readback_ok=no");
        return AWBS_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_NO) {
        awbs_fmt_text(detail, cap, "manifest:arm=B:effective=no");
        return AWBS_EXEC_NOT_CONFIRMED;
    }
    if (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        awbs_fmt_text(detail, cap, "manifest:arm=B:readback_ok=no");
        return AWBS_EXEC_NOT_CONFIRMED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        awbs_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (f->effective == ISP_EVAL_TRACE_TRI_NO) {
            awbs_fmt_text(detail, cap, "%s:effective=no", label);
            return AWBS_EXEC_NOT_CONFIRMED;
        }
        if (f->readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            awbs_fmt_text(detail, cap, "%s:readback_ok=no", label);
            return AWBS_EXEC_NOT_CONFIRMED;
        }
    }

    /* 3. Missing or unknown fields: never upgraded to confirmed. */
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (awbs_trim_nonempty(f->missing_fields)) {
            awbs_fmt_text(detail, cap, "frame:arm=%c:index=%llu:missing_fields_nonempty", f->arm,
                          (unsigned long long)f->frame_index);
            return AWBS_EXEC_UNVERIFIED;
        }
    }
    if (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbs_fmt_text(detail, cap, "manifest:arm=A:effective=unknown");
        return AWBS_EXEC_UNVERIFIED;
    }
    if (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbs_fmt_text(detail, cap, "manifest:arm=A:readback_ok=unknown");
        return AWBS_EXEC_UNVERIFIED;
    }
    if (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbs_fmt_text(detail, cap, "manifest:arm=B:effective=unknown");
        return AWBS_EXEC_UNVERIFIED;
    }
    if (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        awbs_fmt_text(detail, cap, "manifest:arm=B:readback_ok=unknown");
        return AWBS_EXEC_UNVERIFIED;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        awbs_fmt_text(label, sizeof(label), "frame:arm=%c:index=%llu", f->arm,
                      (unsigned long long)f->frame_index);
        if (f->effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            awbs_fmt_text(detail, cap, "%s:effective=unknown", label);
            return AWBS_EXEC_UNVERIFIED;
        }
        if (f->readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            awbs_fmt_text(detail, cap, "%s:readback_ok=unknown", label);
            return AWBS_EXEC_UNVERIFIED;
        }
    }
    return AWBS_EXEC_OK;
}

static bool awbs_column_mean(const isp_eval_trace_document *doc, const awbs_event_sel *sel, char arm,
                             int col_index, const char *col_name, double *mean_out, char *reason, size_t cap)
{
    size_t i;
    bool saw_frame = false;
    bool bad = false;
    double sum = 0.0;
    size_t count = 0u;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];
        double v;

        if (f->arm != arm || !awbs_frame_in_post_window(f, sel)) {
            continue;
        }
        saw_frame = true;
        if (!f->value_valid[col_index]) {
            if (!bad) {
                awbs_fmt_text(reason, cap, "missing_observation_value:%s:arm=%c:frame=%llu", col_name, arm,
                              (unsigned long long)f->frame_index);
            }
            bad = true;
            continue;
        }
        v = f->values[col_index];
        if (!awbs_finite(v)) {
            if (!bad) {
                awbs_fmt_text(reason, cap, "invalid_observation_value:%s:arm=%c:frame=%llu:nonfinite", col_name,
                              arm, (unsigned long long)f->frame_index);
            }
            bad = true;
            continue;
        }
        if (v < 0.0) {
            if (!bad) {
                awbs_fmt_text(reason, cap, "invalid_observation_value:%s:arm=%c:frame=%llu:negative", col_name,
                              arm, (unsigned long long)f->frame_index);
            }
            bad = true;
            continue;
        }
        sum += v;
        ++count;
    }
    if (!saw_frame) {
        awbs_fmt_text(reason, cap, "no_post_event_frames:arm=%c", arm);
        return false;
    }
    if (bad) {
        return false;
    }
    if (count == 0u || !awbs_finite(sum)) {
        awbs_fmt_text(reason, cap, "missing_observation_value:%s:arm=%c", col_name, arm);
        return false;
    }
    *mean_out = sum / (double)count;
    if (!awbs_finite(*mean_out)) {
        awbs_fmt_text(reason, cap, "nonfinite_observation_mean:%s:arm=%c", col_name, arm);
        return false;
    }
    return true;
}

static awbs_cls awbs_classify_lower(double a, double b, double min_abs, double min_rel)
{
    if (b < a) {
        double gain = a - b;

        if (gain >= min_abs - AWBS_REL_EPS &&
            (a <= 0.0 || gain >= min_rel * a - AWBS_REL_EPS)) {
            return AWBS_CLS_IMPROVED;
        }
    } else if (b > a) {
        double loss = b - a;

        if (loss >= min_abs - AWBS_REL_EPS &&
            (a <= 0.0 || loss >= min_rel * a - AWBS_REL_EPS)) {
            return AWBS_CLS_WORSE;
        }
    }
    return AWBS_CLS_NO_CHANGE;
}

static isp_eval_status awbs_add_metrics(isp_eval_trace_result *out, isp_eval_error *err)
{
    if (isp_eval_trace_result_add_metric(out, "awb_chroma_error", "AWB neutral chroma error",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "code8") == NULL ||
        isp_eval_trace_result_add_metric(out, "awb_stats_latency_ms", "AWB stats response latency",
                                         ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "ms") == NULL ||
        isp_eval_trace_result_add_metric(out, "neutral_cast_error", "Neutral cast error",
                                         ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                         "code8") == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add awb_stats metrics");
    }
    return ISP_EVAL_OK;
}

static void awbs_invalidate_all(isp_eval_trace_result *out, const char *reason)
{
    size_t i;

    for (i = 0u; i < out->metric_count; ++i) {
        isp_eval_metric_set_invalid(&out->metrics[i], reason);
    }
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    awbs_fmt_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s", reason);
}

static void awbs_set_unverified_both(isp_eval_trace_result *out, const char *reason)
{
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), reason);
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    awbs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), reason);
}

isp_eval_status isp_eval_trace_eval_awb_stats(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    awbs_format_result fr;
    awbs_event_sel sel;
    awbs_alignment al;
    awbs_exec_status exec;
    char exec_detail[ISP_EVAL_REASON_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    char ctrl_reason[ISP_EVAL_REASON_MAX];
    char col_reason[AWBS_M_COUNT][2][ISP_EVAL_REASON_MAX];
    int col_index[AWBS_M_COUNT];
    double arm_values[AWBS_M_COUNT][2];
    bool metric_ok[AWBS_M_COUNT];
    size_t k;
    isp_eval_status status;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AWB_STATS);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    status = awbs_add_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    if (!awbs_validate_format(document, ISP_EVAL_TRACE_MODULE_AWB_STATS, "awb_stats", &fr)) {
        out->log_format = fr.outcome;
        awbs_copy(out->log_format_reason, sizeof(out->log_format_reason), fr.reason);
        awbs_invalidate_all(out, fr.reason);
        if (fr.outcome == ISP_EVAL_TRACE_FORMAT_INVALID) {
            awbs_set_unverified_both(out, "log_format_invalid");
        } else {
            awbs_set_unverified_both(out, "log_format_unverified");
        }
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    awbs_copy(out->log_format_reason, sizeof(out->log_format_reason), fr.reason);

    awbs_select_event(document, &sel);
    if (!sel.found_shared) {
        awbs_copy(reason, sizeof(reason),
                  sel.found_kind ? "event_not_shared_by_ab" : "missing_perturbation_event");
        awbs_invalidate_all(out, reason);
        awbs_set_unverified_both(out, reason);
        return ISP_EVAL_OK;
    }
    if (!awbs_check_alignment(document, &sel, document->sync_tolerance_ms, &al)) {
        awbs_invalidate_all(out, al.reason);
        awbs_set_unverified_both(out, al.reason);
        return ISP_EVAL_OK;
    }

    exec = awbs_check_execution(document, exec_detail, sizeof(exec_detail));
    if (exec == AWBS_EXEC_OK) {
        if (strcmp(document->provenance, "device_record") == 0) {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
            awbs_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                          "execution_evidence_confirmed:event=%s:arms=A,B", sel.event_id);
        } else {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
            if (strcmp(document->provenance, "synthetic_selfcheck") == 0) {
                awbs_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                          "synthetic_selfcheck:cannot_confirm_hardware");
            } else {
                awbs_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                              "provenance_not_device_record:%s:cannot_confirm_hardware", document->provenance);
            }
        }
    } else if (exec == AWBS_EXEC_CONTRADICTED) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        awbs_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_evidence_contradicted:%s", exec_detail);
    } else if (exec == AWBS_EXEC_NOT_CONFIRMED) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        awbs_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_not_confirmed:%s", exec_detail);
    } else {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        awbs_fmt_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "execution_evidence_missing:%s", exec_detail);
    }

    ctrl_reason[0] = '\0';
    if (!awbs_reference_usable(document, ctrl_reason, sizeof(ctrl_reason))) {
        awbs_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }
    for (k = 0u; k < AWBS_M_COUNT; ++k) {
        if (!awbs_find_column(document, g_awbs_metric_names[k], g_awbs_metric_units[k], &col_index[k],
                              ctrl_reason, sizeof(ctrl_reason))) {
            awbs_invalidate_all(out, ctrl_reason);
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
            awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
            return ISP_EVAL_OK;
        }
    }
    if (!awbs_post_frames_have_reference(document, &sel, ctrl_reason, sizeof(ctrl_reason))) {
        awbs_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }
    if (exec != AWBS_EXEC_OK) {
        awbs_fmt_text(ctrl_reason, sizeof(ctrl_reason), "execution_evidence_not_complete:%s", exec_detail);
        awbs_invalidate_all(out, ctrl_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctrl_reason);
        return ISP_EVAL_OK;
    }

    for (k = 0u; k < AWBS_M_COUNT; ++k) {
        bool ok_a;
        bool ok_b;

        col_reason[k][0][0] = '\0';
        col_reason[k][1][0] = '\0';
        ok_a = awbs_column_mean(document, &sel, 'A', col_index[k], g_awbs_metric_names[k], &arm_values[k][0],
                                col_reason[k][0], sizeof(col_reason[k][0]));
        ok_b = awbs_column_mean(document, &sel, 'B', col_index[k], g_awbs_metric_names[k], &arm_values[k][1],
                                col_reason[k][1], sizeof(col_reason[k][1]));
        if (ok_a && ok_b) {
            isp_eval_metric_set_valid(&out->metrics[k], arm_values[k][0], arm_values[k][1]);
            metric_ok[k] = true;
        } else {
            isp_eval_metric_set_invalid(&out->metrics[k], !ok_a ? col_reason[k][0] : col_reason[k][1]);
            metric_ok[k] = false;
        }
    }

    if (metric_ok[AWBS_M_CAST]) {
        double cast_a = arm_values[AWBS_M_CAST][0];
        double cast_b = arm_values[AWBS_M_CAST][1];
        double delta = cast_b - cast_a;
        bool cost = delta >= AWBS_CAST_COST_ABS_CODE8 - AWBS_REL_EPS &&
                    (cast_a <= 0.0 || delta >= AWBS_CAST_COST_REL * cast_a - AWBS_REL_EPS);

        if (cost) {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
            awbs_fmt_text(out->side_effect_note, sizeof(out->side_effect_note),
                          "neutral_cast_cost:cast_a=%.3f:cast_b=%.3f:delta=%.3f", cast_a, cast_b, delta);
        } else {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
            awbs_fmt_text(out->side_effect_note, sizeof(out->side_effect_note),
                          "neutral_cast_clean:cast_a=%.3f:cast_b=%.3f:delta=%.3f", cast_a, cast_b, delta);
        }
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        awbs_fmt_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s",
                      out->metrics[AWBS_M_CAST].invalid_reason);
    }

    if (!metric_ok[AWBS_M_CHROMA]) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_metric_invalid:%s:%s", g_awbs_metric_names[AWBS_M_CHROMA],
                      out->metrics[AWBS_M_CHROMA].invalid_reason);
        return ISP_EVAL_OK;
    }
    if (!metric_ok[AWBS_M_LATENCY]) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_metric_invalid:%s:%s", g_awbs_metric_names[AWBS_M_LATENCY],
                      out->metrics[AWBS_M_LATENCY].invalid_reason);
        return ISP_EVAL_OK;
    }
    if (out->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        awbs_fmt_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "side_effect_not_measured:%s", out->metrics[AWBS_M_CAST].invalid_reason);
        return ISP_EVAL_OK;
    }
    {
        awbs_cls chroma_cls = awbs_classify_lower(arm_values[AWBS_M_CHROMA][0], arm_values[AWBS_M_CHROMA][1],
                                                  AWBS_TARGET_MIN_ABS_CHROMA, AWBS_TARGET_MIN_REL);
        awbs_cls latency_cls = awbs_classify_lower(arm_values[AWBS_M_LATENCY][0],
                                                  arm_values[AWBS_M_LATENCY][1],
                                                  AWBS_TARGET_MIN_ABS_LATENCY_MS, AWBS_TARGET_MIN_REL);

        if (chroma_cls == AWBS_CLS_WORSE || latency_cls == AWBS_CLS_WORSE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "target_outcome_worse");
        } else if (chroma_cls == AWBS_CLS_IMPROVED || latency_cls == AWBS_CLS_IMPROVED) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
            awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "target_improved");
        } else if (out->side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "side_effect_cost_without_target_improvement");
        } else {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            awbs_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                      "target_no_significant_change");
        }
    }
    return ISP_EVAL_OK;
}
