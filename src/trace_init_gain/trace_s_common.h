#ifndef TRACE_S_COMMON_H
#define TRACE_S_COMMON_H

/*
 * Private in-module helpers shared by one S-family trace evaluator.
 * Every S01-S05 module owns its own copy under its exclusive src directory;
 * this header is not a public contract and is not installed or shared across
 * streams. It implements only pure C11, in-memory checks and has no file,
 * hardware, SDK or network dependency.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Project-empirical thresholds frozen in each module's docs/trace_*.md. */
#define TR_MS_SIGNIFICANCE 1.0
#define TR_CODE8_SIGNIFICANCE 0.5
#define TR_TIMEOUT_MS 1000.0

typedef enum tr_value_domain {
    TR_DOM_FLAG = 1,
    TR_DOM_COUNT = 2,
    TR_DOM_MS = 3,
    TR_DOM_CODE8 = 4
} tr_value_domain;

typedef struct tr_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
    tr_value_domain domain;
} tr_metric_desc;

typedef struct tr_metric_obs {
    bool valid;
    double a_value;
    double b_value;
    char reason[ISP_EVAL_REASON_MAX];
} tr_metric_obs;

typedef struct tr_frame_sel {
    const isp_eval_trace_event *event;
    const isp_eval_trace_frame *a;
    const isp_eval_trace_frame *b;
    bool complete_values;
    char reason[ISP_EVAL_REASON_MAX];
} tr_frame_sel;

typedef enum tr_exec_status {
    TR_EXEC_OK = 0,
    TR_EXEC_MISSING = 1,
    TR_EXEC_NOT_CONFIRMED = 2,
    TR_EXEC_CONTRADICTED = 3
} tr_exec_status;

static inline void tr_copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1u] = '\0';
}

static inline void tr_fmt_text(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (dst == NULL || cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    dst[cap - 1u] = '\0';
}

static inline bool tr_is_finite(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

static inline double tr_dabs(double value)
{
    return value < 0.0 ? -value : value;
}

static inline bool tr_str_eq(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static inline bool tr_is_flag_value(double value)
{
    return tr_is_finite(value) && (value == 0.0 || value == 1.0);
}

static inline bool tr_is_count_value(double value)
{
    return tr_is_finite(value) && value >= 0.0 && value <= 1000000000000000.0 &&
           (double)(long long)value == value;
}

static inline bool tr_is_ms_value(double value)
{
    return tr_is_finite(value) && value >= 0.0;
}

static inline bool tr_is_code8_value(double value)
{
    return tr_is_finite(value) && value >= 0.0 && value <= 255.0;
}

static inline bool tr_domain_value_ok(tr_value_domain domain, double value)
{
    switch (domain) {
    case TR_DOM_FLAG:
        return tr_is_flag_value(value);
    case TR_DOM_COUNT:
        return tr_is_count_value(value);
    case TR_DOM_MS:
        return tr_is_ms_value(value);
    case TR_DOM_CODE8:
        return tr_is_code8_value(value);
    default:
        return false;
    }
}

static inline bool tr_tri_valid(isp_eval_trace_tri_state state)
{
    return (int)state >= (int)ISP_EVAL_TRACE_TRI_UNKNOWN && (int)state <= (int)ISP_EVAL_TRACE_TRI_NO;
}

static inline bool tr_event_kind_valid(const char *kind)
{
    return tr_str_eq(kind, "perturbation") || tr_str_eq(kind, "stimulus") || tr_str_eq(kind, "restore") ||
           tr_str_eq(kind, "settle") || tr_str_eq(kind, "capability") || tr_str_eq(kind, "query") ||
           tr_str_eq(kind, "reference");
}

static inline bool tr_event_arm_valid(const char *arm)
{
    return tr_str_eq(arm, "A") || tr_str_eq(arm, "B") || tr_str_eq(arm, "both") || tr_str_eq(arm, "none");
}

static inline bool tr_is_core_column(const char *name)
{
    static const char *const names[ISP_EVAL_TRACE_CSV_CORE_COLUMNS] = {
        "trace_schema", "frame_index", "time_ms", "arm", "source", "device", "scene",
        "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
        "stable", "event_id", "event_kind", "event_time_ms", "perturbation",
        "reference_present", "reference_valid", "reference_independent", "reference_missing",
        "missing_fields"};
    size_t i;

    for (i = 0u; i < (size_t)ISP_EVAL_TRACE_CSV_CORE_COLUMNS; ++i) {
        if (tr_str_eq(name, names[i])) {
            return true;
        }
    }
    return false;
}

static inline bool tr_boundary_char(char c)
{
    return c == '\0' || c == ';' || c == ',' || c == ' ' || c == '\t' || c == '|';
}

static inline bool tr_contains_token(const char *haystack, const char *needle)
{
    size_t needle_len;
    const char *p;

    if (haystack == NULL || needle == NULL) {
        return false;
    }
    needle_len = strlen(needle);
    if (needle_len == 0u) {
        return true;
    }
    p = strstr(haystack, needle);
    while (p != NULL) {
        bool start_ok = (p == haystack) || tr_boundary_char(p[-1]);
        bool end_ok = tr_boundary_char(p[needle_len]);
        if (start_ok && end_ok) {
            return true;
        }
        p = strstr(p + 1, needle);
    }
    return false;
}

static inline bool tr_config_compatible(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    if (strcmp(a, b) == 0) {
        return true;
    }
    if (a[0] == '\0' || b[0] == '\0') {
        return false;
    }
    return tr_contains_token(a, b) || tr_contains_token(b, a);
}

static inline bool tr_time_close(double a, double b)
{
    double diff = tr_dabs(a - b);
    double scale = tr_dabs(a) > tr_dabs(b) ? tr_dabs(a) : tr_dabs(b);

    if (scale < 1.0) {
        scale = 1.0;
    }
    return diff <= 1e-9 * scale;
}

static inline const isp_eval_trace_event *tr_find_event(const isp_eval_trace_document *document,
                                                         const char *id)
{
    size_t i;
    size_t limit = document->event_count;

    if (limit > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        limit = (size_t)ISP_EVAL_TRACE_MAX_EVENTS;
    }
    for (i = 0u; i < limit; ++i) {
        if (tr_str_eq(document->events[i].id, id)) {
            return &document->events[i];
        }
    }
    return NULL;
}

static inline bool tr_log_format_ok(const isp_eval_trace_document *document,
                                    isp_eval_trace_module expected_module, char *reason, size_t cap)
{
    size_t i;
    size_t j;
    double prev_time = 0.0;

    if (document->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        tr_fmt_text(reason, cap, "invalid_trace_schema:%u", (unsigned)document->trace_schema);
        return false;
    }
    if (document->module != expected_module) {
        tr_fmt_text(reason, cap, "module_mismatch:expected_%s:got_%s",
                    isp_eval_trace_module_name(expected_module),
                    isp_eval_trace_module_name(document->module));
        return false;
    }
    if (document->trace_id[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:trace_id");
        return false;
    }
    if (document->source[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:source");
        return false;
    }
    if (document->device[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:device");
        return false;
    }
    if (document->scene[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:scene");
        return false;
    }
    if (document->provenance[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:provenance");
        return false;
    }
    if (document->frames_csv[0] == '\0') {
        tr_copy_text(reason, cap, "missing_metadata:frames_csv");
        return false;
    }
    if (!tr_str_eq(document->time_basis, ISP_EVAL_TRACE_TIME_BASIS)) {
        tr_fmt_text(reason, cap, "invalid_time_basis:%s", document->time_basis);
        return false;
    }
    if (!tr_tri_valid(document->arm_a.effective) || !tr_tri_valid(document->arm_a.readback_ok) ||
        !tr_tri_valid(document->arm_b.effective) || !tr_tri_valid(document->arm_b.readback_ok)) {
        tr_copy_text(reason, cap, "invalid_arm_tristate");
        return false;
    }
    if (document->event_count == 0u) {
        tr_copy_text(reason, cap, "missing_event");
        return false;
    }
    if (document->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        tr_copy_text(reason, cap, "too_many_events");
        return false;
    }
    for (i = 0u; i < document->event_count; ++i) {
        const isp_eval_trace_event *ev = &document->events[i];
        if (ev->id[0] == '\0') {
            tr_copy_text(reason, cap, "event_id_empty");
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (tr_str_eq(document->events[j].id, ev->id)) {
                tr_fmt_text(reason, cap, "duplicate_event_id:%s", ev->id);
                return false;
            }
        }
        if (!tr_event_kind_valid(ev->kind)) {
            tr_fmt_text(reason, cap, "invalid_event_kind:%s", ev->kind);
            return false;
        }
        if (!ev->time_valid || !tr_is_finite(ev->time_ms)) {
            tr_fmt_text(reason, cap, "event_time_invalid:%s", ev->id);
            return false;
        }
        if (!tr_event_arm_valid(ev->arm)) {
            tr_fmt_text(reason, cap, "invalid_event_arm:%s:%s", ev->id, ev->arm);
            return false;
        }
    }
    if (document->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        tr_copy_text(reason, cap, "too_many_references");
        return false;
    }
    for (i = 0u; i < document->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &document->references[i];
        if (ref->name[0] == '\0') {
            tr_copy_text(reason, cap, "reference_name_empty");
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (tr_str_eq(document->references[j].name, ref->name)) {
                tr_fmt_text(reason, cap, "duplicate_reference:%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            tr_fmt_text(reason, cap, "reference_kind_empty:%s", ref->name);
            return false;
        }
        if (!tr_tri_valid(ref->present) || !tr_tri_valid(ref->valid) || !tr_tri_valid(ref->independent)) {
            tr_fmt_text(reason, cap, "invalid_reference_tristate:%s", ref->name);
            return false;
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            ref->missing_reason[0] == '\0') {
            tr_fmt_text(reason, cap, "reference_missing_reason_required:%s", ref->name);
            return false;
        }
        if (ref->has_value && (!tr_is_finite(ref->value) || ref->unit[0] == '\0')) {
            tr_fmt_text(reason, cap, "reference_value_invalid:%s", ref->name);
            return false;
        }
        if (ref->has_time_ms && !tr_is_finite(ref->time_ms)) {
            tr_fmt_text(reason, cap, "reference_time_invalid:%s", ref->name);
            return false;
        }
    }
    if (document->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        tr_copy_text(reason, cap, "too_many_values");
        return false;
    }
    for (i = 0u; i < document->value_count; ++i) {
        const isp_eval_trace_value_def *value = &document->values[i];
        if (value->name[0] == '\0') {
            tr_copy_text(reason, cap, "value_name_empty");
            return false;
        }
        if (value->unit[0] == '\0') {
            tr_fmt_text(reason, cap, "value_unit_empty:%s", value->name);
            return false;
        }
        if (tr_is_core_column(value->name)) {
            tr_fmt_text(reason, cap, "value_column_conflicts_core:%s", value->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (tr_str_eq(document->values[j].name, value->name)) {
                tr_fmt_text(reason, cap, "duplicate_value:%s", value->name);
                return false;
            }
        }
    }
    if (document->frame_count > 0u && document->frames == NULL) {
        tr_copy_text(reason, cap, "missing_frame_rows");
        return false;
    }
    for (i = 0u; i < document->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &document->frames[i];
        const isp_eval_trace_arm_config *meta;
        const isp_eval_trace_event *event = NULL;
        bool meta_conflict = false;

        if (frame->arm != 'A' && frame->arm != 'B') {
            tr_fmt_text(reason, cap, "invalid_frame_arm:%lu", (unsigned long)i);
            return false;
        }
        if (!frame->time_valid || !tr_is_finite(frame->time_ms)) {
            tr_fmt_text(reason, cap, "invalid_frame_time:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (i > 0u && frame->time_ms < prev_time) {
            tr_fmt_text(reason, cap, "frame_time_not_monotonic:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        prev_time = frame->time_ms;
        if (!tr_str_eq(frame->source, document->source)) {
            tr_fmt_text(reason, cap, "frame_source_mismatch:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (!tr_str_eq(frame->device, document->device)) {
            tr_fmt_text(reason, cap, "frame_device_mismatch:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (!tr_str_eq(frame->scene, document->scene)) {
            tr_fmt_text(reason, cap, "frame_scene_mismatch:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (!tr_tri_valid(frame->effective) || !tr_tri_valid(frame->readback_ok) || !tr_tri_valid(frame->stable) ||
            !tr_tri_valid(frame->perturbation) || !tr_tri_valid(frame->reference_present) ||
            !tr_tri_valid(frame->reference_valid) || !tr_tri_valid(frame->reference_independent)) {
            tr_fmt_text(reason, cap, "invalid_frame_tristate:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (document->frames[j].arm == frame->arm &&
                document->frames[j].frame_index == frame->frame_index) {
                tr_fmt_text(reason, cap, "duplicate_frame:%c:%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
        meta = frame->arm == 'A' ? &document->arm_a : &document->arm_b;
        if (meta->config_requested[0] != '\0' && frame->config_requested[0] != '\0' &&
            !tr_config_compatible(meta->config_requested, frame->config_requested)) {
            meta_conflict = true;
        }
        if (meta->config_readback[0] != '\0' && frame->config_readback[0] != '\0' &&
            !tr_config_compatible(meta->config_readback, frame->config_readback)) {
            meta_conflict = true;
        }
        if (meta->config_applied[0] != '\0' && frame->config_applied[0] != '\0' &&
            !tr_config_compatible(meta->config_applied, frame->config_applied)) {
            meta_conflict = true;
        }
        if (meta_conflict) {
            tr_fmt_text(reason, cap, "manifest_frame_conflict:%c:%llu", frame->arm,
                        (unsigned long long)frame->frame_index);
            return false;
        }
        if (frame->event_id[0] != '\0') {
            event = tr_find_event(document, frame->event_id);
            if (event == NULL) {
                tr_fmt_text(reason, cap, "unknown_event_id:%s", frame->event_id);
                return false;
            }
            if (frame->event_kind[0] != '\0' && !tr_str_eq(frame->event_kind, event->kind)) {
                tr_fmt_text(reason, cap, "frame_event_kind_mismatch:%c:%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
            if (frame->event_time_valid) {
                if (!tr_is_finite(frame->event_time_ms) || !tr_time_close(frame->event_time_ms, event->time_ms)) {
                    tr_fmt_text(reason, cap, "frame_event_time_mismatch:%c:%llu", frame->arm,
                                (unsigned long long)frame->frame_index);
                    return false;
                }
            }
        } else if (frame->event_kind[0] != '\0' || frame->event_time_valid) {
            bool matched = false;
            if (frame->event_kind[0] != '\0' && !tr_event_kind_valid(frame->event_kind)) {
                tr_fmt_text(reason, cap, "invalid_frame_event_kind:%s", frame->event_kind);
                return false;
            }
            if (frame->event_time_valid && !tr_is_finite(frame->event_time_ms)) {
                tr_fmt_text(reason, cap, "invalid_frame_event_time:%c:%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
            for (j = 0u; j < document->event_count; ++j) {
                const isp_eval_trace_event *candidate = &document->events[j];
                bool kind_ok = frame->event_kind[0] == '\0' || tr_str_eq(frame->event_kind, candidate->kind);
                bool time_ok = !frame->event_time_valid || tr_time_close(frame->event_time_ms, candidate->time_ms);
                if (kind_ok && time_ok) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                tr_fmt_text(reason, cap, "frame_event_unmatched:%c:%llu", frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
        for (j = 0u; j < document->value_count; ++j) {
            if (frame->value_valid[j] && !tr_is_finite(frame->values[j])) {
                tr_fmt_text(reason, cap, "nonfinite_observation:%s:%c:%llu", document->values[j].name, frame->arm,
                            (unsigned long long)frame->frame_index);
                return false;
            }
        }
    }
    return true;
}

static inline int tr_find_value_col(const isp_eval_trace_document *document, const char *name)
{
    size_t i;
    size_t limit = document->value_count;

    if (limit > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        limit = (size_t)ISP_EVAL_TRACE_MAX_VALUES;
    }
    for (i = 0u; i < limit; ++i) {
        if (tr_str_eq(document->values[i].name, name)) {
            return (int)i;
        }
    }
    return -1;
}

static inline bool tr_pair_values_ok(const isp_eval_trace_frame *a, const isp_eval_trace_frame *b,
                                     const int *cols, const tr_metric_desc *descs, size_t count)
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        int col = cols[m];
        if (col < 0 || col >= (int)ISP_EVAL_TRACE_MAX_VALUES) {
            return false;
        }
        if (!a->value_valid[col] || !b->value_valid[col] || !tr_is_finite(a->values[col]) ||
            !tr_is_finite(b->values[col])) {
            return false;
        }
        if (!tr_domain_value_ok(descs[m].domain, a->values[col]) ||
            !tr_domain_value_ok(descs[m].domain, b->values[col])) {
            return false;
        }
    }
    return true;
}

static inline bool tr_find_aligned_frame(const isp_eval_trace_document *document,
                                         const isp_eval_trace_event *event, char arm,
                                         const isp_eval_trace_frame **out_frame)
{
    size_t i;
    bool found = false;
    double best_abs = 0.0;
    double best_time = 0.0;
    const isp_eval_trace_frame *best = NULL;
    double tolerance = (double)document->sync_tolerance_ms + 1e-9;

    if (document->frames == NULL) {
        return false;
    }
    for (i = 0u; i < document->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &document->frames[i];
        double diff;
        double abs_diff;

        if (frame->arm != arm || !frame->time_valid || !tr_is_finite(frame->time_ms)) {
            continue;
        }
        if (frame->event_id[0] != '\0' && !tr_str_eq(frame->event_id, event->id)) {
            continue;
        }
        if (frame->event_kind[0] != '\0' && !tr_str_eq(frame->event_kind, event->kind)) {
            continue;
        }
        diff = frame->time_ms - event->time_ms;
        abs_diff = tr_dabs(diff);
        if (abs_diff > tolerance) {
            continue;
        }
        if (!found || abs_diff < best_abs || (abs_diff == best_abs && frame->time_ms > best_time)) {
            found = true;
            best = frame;
            best_abs = abs_diff;
            best_time = frame->time_ms;
        }
    }
    if (found) {
        *out_frame = best;
    }
    return found;
}

static inline void tr_select_frames(const isp_eval_trace_document *document, const char *const *priority,
                                    const int *cols, const tr_metric_desc *descs, size_t count,
                                    tr_frame_sel *sel)
{
    size_t p;
    size_t i;
    bool have_fallback = false;
    tr_frame_sel fallback;

    memset(sel, 0, sizeof(*sel));
    memset(&fallback, 0, sizeof(fallback));
    if (document->frame_count == 0u || document->frames == NULL) {
        tr_copy_text(sel->reason, sizeof(sel->reason), "no_frame_rows");
        return;
    }
    for (p = 0u; priority[p] != NULL; ++p) {
        for (i = 0u; i < document->event_count && i < (size_t)ISP_EVAL_TRACE_MAX_EVENTS; ++i) {
            const isp_eval_trace_event *ev = &document->events[i];
            const isp_eval_trace_frame *fa = NULL;
            const isp_eval_trace_frame *fb = NULL;
            bool found_a;
            bool found_b;

            if (!tr_str_eq(ev->kind, priority[p]) || tr_str_eq(ev->arm, "none")) {
                continue;
            }
            found_a = tr_find_aligned_frame(document, ev, 'A', &fa);
            found_b = tr_find_aligned_frame(document, ev, 'B', &fb);
            if (!found_a || !found_b) {
                continue;
            }
            if (!have_fallback) {
                fallback.event = ev;
                fallback.a = fa;
                fallback.b = fb;
                fallback.complete_values = tr_pair_values_ok(fa, fb, cols, descs, count);
                have_fallback = true;
            }
            if (tr_pair_values_ok(fa, fb, cols, descs, count)) {
                sel->event = ev;
                sel->a = fa;
                sel->b = fb;
                sel->complete_values = true;
                sel->reason[0] = '\0';
                return;
            }
        }
    }
    if (have_fallback) {
        *sel = fallback;
        return;
    }
    for (p = 0u; priority[p] != NULL; ++p) {
        for (i = 0u; i < document->event_count && i < (size_t)ISP_EVAL_TRACE_MAX_EVENTS; ++i) {
            const isp_eval_trace_event *ev = &document->events[i];
            const isp_eval_trace_frame *fa = NULL;
            const isp_eval_trace_frame *fb = NULL;
            bool found_a;
            bool found_b;

            if (!tr_str_eq(ev->kind, priority[p]) || tr_str_eq(ev->arm, "none")) {
                continue;
            }
            found_a = tr_find_aligned_frame(document, ev, 'A', &fa);
            found_b = tr_find_aligned_frame(document, ev, 'B', &fb);
            if (found_a && !found_b) {
                tr_fmt_text(sel->reason, sizeof(sel->reason), "event_time_not_aligned:arm=B:%s", ev->id);
            } else if (!found_a && found_b) {
                tr_fmt_text(sel->reason, sizeof(sel->reason), "event_time_not_aligned:arm=A:%s", ev->id);
            } else {
                tr_fmt_text(sel->reason, sizeof(sel->reason), "event_time_not_aligned:%s", ev->id);
            }
            return;
        }
    }
    tr_copy_text(sel->reason, sizeof(sel->reason), "missing_event_for_frame_alignment");
}

static inline void tr_extract_metrics(const isp_eval_trace_document *document, const tr_frame_sel *sel,
                                      const int *cols, const tr_metric_desc *descs, size_t count,
                                      tr_metric_obs *obs)
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        int col = cols[m];
        const char *id = descs[m].id;

        memset(&obs[m], 0, sizeof(obs[m]));
        if (col < 0 || col >= (int)document->value_count) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "missing_value_column:%s", id);
            continue;
        }
        if (!tr_str_eq(document->values[col].unit, descs[m].unit)) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "unit_mismatch:%s:expected_%s:got_%s", id,
                        descs[m].unit, document->values[col].unit);
            continue;
        }
        if (sel->a == NULL || sel->b == NULL) {
            tr_copy_text(obs[m].reason, sizeof(obs[m].reason),
                         sel->reason[0] != '\0' ? sel->reason : "event_time_not_aligned");
            continue;
        }
        if (!sel->a->value_valid[col] || !tr_is_finite(sel->a->values[col])) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "missing_value:%s:arm=A", id);
            continue;
        }
        if (!sel->b->value_valid[col] || !tr_is_finite(sel->b->values[col])) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "missing_value:%s:arm=B", id);
            continue;
        }
        if (!tr_domain_value_ok(descs[m].domain, sel->a->values[col])) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "invalid_value_domain:%s:arm=A", id);
            continue;
        }
        if (!tr_domain_value_ok(descs[m].domain, sel->b->values[col])) {
            tr_fmt_text(obs[m].reason, sizeof(obs[m].reason), "invalid_value_domain:%s:arm=B", id);
            continue;
        }
        obs[m].valid = true;
        obs[m].a_value = sel->a->values[col];
        obs[m].b_value = sel->b->values[col];
        obs[m].reason[0] = '\0';
    }
}

static inline bool tr_add_metrics(isp_eval_trace_result *out, const tr_metric_desc *descs, size_t count,
                                  isp_eval_metric_result *slots[])
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        slots[m] = isp_eval_trace_result_add_metric(out, descs[m].id, descs[m].label, descs[m].role,
                                                    descs[m].direction, descs[m].unit);
        if (slots[m] == NULL) {
            return false;
        }
    }
    return true;
}

static inline void tr_invalidate_all(isp_eval_metric_result *slots[], size_t count, const char *reason)
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        isp_eval_metric_set_invalid(slots[m], reason);
    }
}

static inline void tr_apply_metrics(isp_eval_metric_result *slots[], const tr_metric_obs *obs, size_t count)
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        if (obs[m].valid) {
            isp_eval_metric_set_valid(slots[m], obs[m].a_value, obs[m].b_value);
        } else {
            isp_eval_metric_set_invalid(slots[m], obs[m].reason[0] != '\0' ? obs[m].reason : "missing_value");
        }
    }
}

static inline const char *tr_first_invalid(const tr_metric_obs *obs, size_t count, size_t skip_index)
{
    size_t m;

    for (m = 0u; m < count; ++m) {
        if (m == skip_index) {
            continue;
        }
        if (!obs[m].valid) {
            return obs[m].reason[0] != '\0' ? obs[m].reason : "missing_value";
        }
    }
    return NULL;
}

static inline void tr_compute_side_effect(isp_eval_trace_result *out, const tr_metric_obs *side,
                                          const char *metric_id)
{
    char note[ISP_EVAL_REASON_MAX];

    if (!side->valid) {
        tr_fmt_text(note, sizeof(note), "not_measured:%s",
                    side->reason[0] != '\0' ? side->reason : "missing_value");
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        tr_copy_text(out->side_effect_note, sizeof(out->side_effect_note), note);
        return;
    }
    if (side->b_value > 0.0) {
        tr_fmt_text(note, sizeof(note), "%s=%.6g", metric_id, side->b_value);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
    } else {
        tr_fmt_text(note, sizeof(note), "%s=0", metric_id);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
    }
    tr_copy_text(out->side_effect_note, sizeof(out->side_effect_note), note);
}

static inline bool tr_required_ref_usable(const isp_eval_trace_document *document, const char *expected_name,
                                          char *reason, size_t cap)
{
    const isp_eval_trace_reference *ref = NULL;
    size_t i;
    char full[ISP_EVAL_NAME_MAX + 16u];

    (void)snprintf(full, sizeof(full), "reference.%s", expected_name);
    if (document->reference_count <= (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        for (i = 0u; i < document->reference_count; ++i) {
            const isp_eval_trace_reference *candidate = &document->references[i];
            if (tr_str_eq(candidate->name, expected_name) || tr_str_eq(candidate->name, full)) {
                ref = candidate;
                break;
            }
        }
    }
    if (ref == NULL) {
        tr_fmt_text(reason, cap, "missing_reference:%s", expected_name);
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        tr_fmt_text(reason, cap, "missing_reference:%s", expected_name);
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            tr_fmt_text(reason, cap, "invalid_reference:%s:%s", expected_name, ref->missing_reason);
        } else {
            tr_fmt_text(reason, cap, "invalid_reference:%s:valid_not_yes", expected_name);
        }
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        tr_fmt_text(reason, cap, "non_independent_reference:%s", expected_name);
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        tr_fmt_text(reason, cap, "reference_missing_reason:%s:%s", expected_name, ref->missing_reason);
        return false;
    }
    if (ref->source[0] == '\0') {
        tr_fmt_text(reason, cap, "missing_reference_source:%s", expected_name);
        return false;
    }
    return true;
}

static inline bool tr_frame_refs_ok(const isp_eval_trace_frame *frame, char *reason, size_t cap)
{
    if (frame == NULL) {
        tr_copy_text(reason, cap, "missing_selected_frame");
        return false;
    }
    if (frame->reference_present == ISP_EVAL_TRACE_TRI_NO) {
        tr_fmt_text(reason, cap, "frame_reference_not_present:arm=%c", frame->arm);
        return false;
    }
    if (frame->reference_valid == ISP_EVAL_TRACE_TRI_NO) {
        tr_fmt_text(reason, cap, "frame_reference_invalid:arm=%c", frame->arm);
        return false;
    }
    if (frame->reference_independent == ISP_EVAL_TRACE_TRI_NO) {
        tr_fmt_text(reason, cap, "frame_reference_not_independent:arm=%c", frame->arm);
        return false;
    }
    if (frame->reference_missing[0] != '\0') {
        tr_fmt_text(reason, cap, "frame_reference_missing:arm=%c:%s", frame->arm, frame->reference_missing);
        return false;
    }
    return true;
}

static inline bool tr_selected_frame_refs_ok(const isp_eval_trace_frame *fa, const isp_eval_trace_frame *fb,
                                             char *reason, size_t cap)
{
    if (!tr_frame_refs_ok(fa, reason, cap)) {
        return false;
    }
    return tr_frame_refs_ok(fb, reason, cap);
}

static inline bool tr_missing_fields_reason(const isp_eval_trace_document *document, bool selected_only,
                                            const isp_eval_trace_frame *fa, const isp_eval_trace_frame *fb,
                                            char *reason, size_t cap)
{
    size_t i;

    if (selected_only) {
        const isp_eval_trace_frame *frames[2];
        size_t f;
        frames[0] = fa;
        frames[1] = fb;
        for (f = 0u; f < 2u; ++f) {
            const isp_eval_trace_frame *frame = frames[f];
            if (frame != NULL && frame->missing_fields[0] != '\0') {
                tr_fmt_text(reason, cap, "missing_fields:%c:%llu:%s", frame->arm,
                            (unsigned long long)frame->frame_index, frame->missing_fields);
                return false;
            }
        }
        return true;
    }
    if (document->frames == NULL) {
        return true;
    }
    for (i = 0u; i < document->frame_count; ++i) {
        const isp_eval_trace_frame *frame = &document->frames[i];
        if (frame->missing_fields[0] != '\0') {
            tr_fmt_text(reason, cap, "missing_fields:%c:%llu:%s", frame->arm,
                        (unsigned long long)frame->frame_index, frame->missing_fields);
            return false;
        }
    }
    return true;
}

static inline tr_exec_status tr_arm_exec_status(const isp_eval_trace_arm_config *meta,
                                                const isp_eval_trace_frame *frame, const char *arm_label,
                                                char *reason, size_t cap)
{
    const char *requested;
    const char *readback;
    const char *applied;
    isp_eval_trace_tri_state effective;
    isp_eval_trace_tri_state readback_ok;

    if (frame == NULL) {
        tr_fmt_text(reason, cap, "missing_execution_frame:%s", arm_label);
        return TR_EXEC_MISSING;
    }
    requested = frame->config_requested[0] != '\0' ? frame->config_requested : meta->config_requested;
    readback = frame->config_readback[0] != '\0' ? frame->config_readback : meta->config_readback;
    applied = frame->config_applied[0] != '\0' ? frame->config_applied : meta->config_applied;
    effective = frame->effective != ISP_EVAL_TRACE_TRI_UNKNOWN ? frame->effective : meta->effective;
    readback_ok = frame->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN ? frame->readback_ok : meta->readback_ok;

    if (requested[0] == '\0' || readback[0] == '\0' || applied[0] == '\0' ||
        effective == ISP_EVAL_TRACE_TRI_UNKNOWN || readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        tr_fmt_text(reason, cap, "missing_execution_evidence:%s", arm_label);
        return TR_EXEC_MISSING;
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        tr_fmt_text(reason, cap, "contradiction:effective_yes_but_readback_no:%s", arm_label);
        return TR_EXEC_CONTRADICTED;
    }
    if (!tr_config_compatible(readback, applied)) {
        tr_fmt_text(reason, cap, "contradiction:readback_applied_mismatch:%s", arm_label);
        return TR_EXEC_CONTRADICTED;
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        if (readback_ok == ISP_EVAL_TRACE_TRI_YES) {
            tr_fmt_text(reason, cap, "readback_ok_but_not_effective:%s", arm_label);
        } else {
            tr_fmt_text(reason, cap, "not_effective:%s", arm_label);
        }
        return TR_EXEC_NOT_CONFIRMED;
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        tr_fmt_text(reason, cap, "readback_not_ok:%s", arm_label);
        return TR_EXEC_NOT_CONFIRMED;
    }
    if (!tr_config_compatible(requested, applied)) {
        tr_fmt_text(reason, cap, "contradiction:requested_applied_mismatch:%s", arm_label);
        return TR_EXEC_CONTRADICTED;
    }
    return TR_EXEC_OK;
}

static inline tr_exec_status tr_execution_status(const isp_eval_trace_document *document,
                                                 const isp_eval_trace_frame *fa,
                                                 const isp_eval_trace_frame *fb, char *reason, size_t cap)
{
    char reason_a[ISP_EVAL_REASON_MAX];
    char reason_b[ISP_EVAL_REASON_MAX];
    tr_exec_status sa;
    tr_exec_status sb;

    reason_a[0] = '\0';
    reason_b[0] = '\0';
    sa = tr_arm_exec_status(&document->arm_a, fa, "arm_a", reason_a, sizeof(reason_a));
    sb = tr_arm_exec_status(&document->arm_b, fb, "arm_b", reason_b, sizeof(reason_b));
    if (sa == TR_EXEC_CONTRADICTED) {
        tr_copy_text(reason, cap, reason_a);
        return sa;
    }
    if (sb == TR_EXEC_CONTRADICTED) {
        tr_copy_text(reason, cap, reason_b);
        return sb;
    }
    if (sa == TR_EXEC_NOT_CONFIRMED) {
        tr_copy_text(reason, cap, reason_a);
        return sa;
    }
    if (sb == TR_EXEC_NOT_CONFIRMED) {
        tr_copy_text(reason, cap, reason_b);
        return sb;
    }
    if (sa == TR_EXEC_MISSING) {
        tr_copy_text(reason, cap, reason_a);
        return sa;
    }
    if (sb == TR_EXEC_MISSING) {
        tr_copy_text(reason, cap, reason_b);
        return sb;
    }
    return TR_EXEC_OK;
}

static inline bool tr_device_provenance_ok(const isp_eval_trace_document *document, char *reason, size_t cap)
{
    if (tr_str_eq(document->provenance, "device_record")) {
        return true;
    }
    if (tr_str_eq(document->provenance, "synthetic_selfcheck")) {
        tr_copy_text(reason, cap, "synthetic_selfcheck_not_hardware_evidence");
        return false;
    }
    tr_fmt_text(reason, cap, "non_device_provenance:%s", document->provenance);
    return false;
}

#endif /* TRACE_S_COMMON_H */
