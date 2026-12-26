/*
 * A04 AE policy/HDR/stabilizer trace evaluator (trace schema 1).
 *
 * Pure in-memory, C11, no device/SDK/IO access. Evaluates backlight subject
 * error and strategy settle time against an independent target-luma reference
 * (target), plus highlight clip percentage and protected highlight-luma crush
 * (side effect). Control metadata and stable=yes are never quality proof;
 * darkening highlights to lower clipping is recorded as a cost.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AE_POLICY_MIN_POST_PAIRS 3u
#define AE_POLICY_SETTLE_ERROR_MAX_CODE8 8.0
#define AE_POLICY_SETTLE_CONSECUTIVE 2u
#define AE_POLICY_SUBJECT_MIN_ABS 1.0
#define AE_POLICY_SUBJECT_MIN_REL 0.10
#define AE_POLICY_SETTLE_MIN_ABS_MS 20.0
#define AE_POLICY_SETTLE_MIN_REL 0.10
#define AE_POLICY_CLIP_COST_PP 1.0
#define AE_POLICY_HIGHLIGHT_DROP_ABS 8.0
#define AE_POLICY_HIGHLIGHT_DROP_REL 0.10
#define AE_POLICY_EPS 1e-9

enum {
    M_BACKLIGHT_SUBJECT_ERROR = 0,
    M_STRATEGY_SETTLE_TIME_MS = 1,
    M_HIGHLIGHT_CLIP_PCT = 2,
    METRIC_COUNT = 3
};

enum {
    OBS_SUBJECT_LUMA = 0,
    OBS_HIGHLIGHT_LUMA = 1,
    OBS_HIGHLIGHT_CLIP_PCT = 2,
    OBS_COUNT = 3
};

typedef struct ae_policy_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} ae_policy_metric_desc;

typedef struct ae_policy_obs_desc {
    const char *name;
    const char *unit;
} ae_policy_obs_desc;

static const ae_policy_metric_desc k_metrics[METRIC_COUNT] = {
    {"backlight_subject_error", "AE policy backlight subject luma error vs target",
     ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8"},
    {"strategy_settle_time_ms", "AE backlight strategy settle time", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "ms"},
    {"highlight_clip_pct", "AE protected highlight-zone clipped pixel percentage",
     ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER, "%"}
};

static const ae_policy_obs_desc k_obs[OBS_COUNT] = {
    {"ae_policy_subject_luma", "code8"},
    {"ae_policy_highlight_luma", "code8"},
    {"ae_policy_highlight_clip_pct", "%"}
};

typedef struct ae_policy_align {
    size_t matched;
    size_t anchor_post;
    size_t post_pairs;
    double first_post_time;
    double last_post_time;
} ae_policy_align;

typedef enum ae_policy_exec_state {
    AE_POLICY_EXEC_OK = 0,
    AE_POLICY_EXEC_MISSING = 1,
    AE_POLICY_EXEC_NOT_EFFECTIVE = 2,
    AE_POLICY_EXEC_CONTRADICTED = 3
} ae_policy_exec_state;

typedef struct ae_policy_exec {
    ae_policy_exec_state state;
    char reason[ISP_EVAL_REASON_MAX];
} ae_policy_exec;

typedef struct ae_policy_exec_acc {
    bool contradicted;
    char contradiction[ISP_EVAL_REASON_MAX];
    bool missing;
    char missing_reason[ISP_EVAL_REASON_MAX];
    bool not_effective;
    char not_effective_reason[ISP_EVAL_REASON_MAX];
} ae_policy_exec_acc;

static bool ae_policy_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double ae_policy_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static void ae_policy_copy(char *dst, size_t cap, const char *src)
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

static void ae_policy_fmt(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (buf == NULL || cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    buf[cap - 1u] = '\0';
}

static void ae_policy_set_flag(bool *flag, char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (*flag) {
        return;
    }
    *flag = true;
    va_start(ap, fmt);
    (void)vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    dst[cap - 1u] = '\0';
}

static bool ae_policy_str_eq(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static bool ae_policy_valid_tristate(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool ae_policy_valid_event_kind(const char *kind)
{
    static const char *const allowed[] = {"perturbation", "stimulus", "restore", "settle",
                                          "capability",   "query",    "reference"};
    size_t i;

    for (i = 0u; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (ae_policy_str_eq(kind, allowed[i])) {
            return true;
        }
    }
    return false;
}

static bool ae_policy_valid_event_arm(const char *arm)
{
    return ae_policy_str_eq(arm, "A") || ae_policy_str_eq(arm, "B") || ae_policy_str_eq(arm, "both") ||
           ae_policy_str_eq(arm, "none");
}

static bool ae_policy_select_event_allowed(const char *kind)
{
    return ae_policy_str_eq(kind, "perturbation") || ae_policy_str_eq(kind, "stimulus");
}

static isp_eval_status ae_policy_init_metrics(isp_eval_trace_result *out, isp_eval_error *err)
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_result *m =
            isp_eval_trace_result_add_metric(out, k_metrics[i].id, k_metrics[i].label, k_metrics[i].role,
                                             k_metrics[i].direction, k_metrics[i].unit);
        if (m == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append ae_policy metric");
        }
        isp_eval_metric_set_invalid(m, "not_evaluated");
    }
    return ISP_EVAL_OK;
}

static void ae_policy_invalidate_metrics(isp_eval_trace_result *out, const char *reason)
{
    size_t i;
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    for (i = 0u; i < out->metric_count; ++i) {
        isp_eval_metric_set_invalid(&out->metrics[i], text);
    }
}

static void ae_policy_set_side_unmeasured(isp_eval_trace_result *out, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    ae_policy_fmt(out->side_effect_note, sizeof(out->side_effect_note), "not_measured:%s", text);
}

static void ae_policy_finish_format_invalid(isp_eval_trace_result *out, const char *reason)
{
    out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
    ae_policy_copy(out->log_format_reason, sizeof(out->log_format_reason), reason);
    ae_policy_invalidate_metrics(out, reason);
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    ae_policy_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "log_format_invalid:%s", reason);
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 "log_format_invalid:%s", reason);
    ae_policy_set_side_unmeasured(out, reason);
}

static void ae_policy_fail_controlled(isp_eval_trace_result *out, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    ae_policy_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), text);
    ae_policy_invalidate_metrics(out, text);
    ae_policy_set_side_unmeasured(out, text);
}

static const isp_eval_trace_event *ae_policy_find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (ae_policy_str_eq(doc->events[i].id, id)) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static bool ae_policy_validate_document(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;
    size_t j;
    bool seen_a = false;
    bool seen_b = false;
    double last_a = 0.0;
    double last_b = 0.0;

    if (doc->module != ISP_EVAL_TRACE_MODULE_AE_POLICY) {
        ae_policy_fmt(reason, cap, "module_mismatch:expected=ae_policy:got=%s",
                     isp_eval_trace_module_name(doc->module));
        return false;
    }
    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        ae_policy_fmt(reason, cap, "invalid_trace_schema:%u", (unsigned int)doc->trace_schema);
        return false;
    }
    if (!ae_policy_str_eq(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS)) {
        ae_policy_fmt(reason, cap, "invalid_time_basis:%s", doc->time_basis[0] != '\0' ? doc->time_basis : "(empty)");
        return false;
    }
    if (doc->trace_id[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:trace_id");
        return false;
    }
    if (doc->source[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:source");
        return false;
    }
    if (doc->device[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:device");
        return false;
    }
    if (doc->scene[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:scene");
        return false;
    }
    if (doc->provenance[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:provenance");
        return false;
    }
    if (doc->frames_csv[0] == '\0') {
        ae_policy_copy(reason, cap, "missing_metadata:frames_csv");
        return false;
    }
    if (doc->event_count == 0u) {
        ae_policy_copy(reason, cap, "missing_event");
        return false;
    }
    if (doc->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        ae_policy_fmt(reason, cap, "too_many_events:%llu", (unsigned long long)doc->event_count);
        return false;
    }
    if (doc->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        ae_policy_fmt(reason, cap, "too_many_references:%llu", (unsigned long long)doc->reference_count);
        return false;
    }
    if (doc->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        ae_policy_fmt(reason, cap, "too_many_values:%llu", (unsigned long long)doc->value_count);
        return false;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (ev->id[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_event_id:index=%llu", (unsigned long long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_policy_str_eq(doc->events[j].id, ev->id)) {
                ae_policy_fmt(reason, cap, "duplicate_event_id:%s", ev->id);
                return false;
            }
        }
        if (!ae_policy_valid_event_kind(ev->kind)) {
            ae_policy_fmt(reason, cap, "invalid_event_kind:%s:%s", ev->id,
                         ev->kind[0] != '\0' ? ev->kind : "(empty)");
            return false;
        }
        if (!ev->time_valid || !ae_policy_finite(ev->time_ms)) {
            ae_policy_fmt(reason, cap, "invalid_event_time:%s", ev->id);
            return false;
        }
        if (!ae_policy_valid_event_arm(ev->arm)) {
            ae_policy_fmt(reason, cap, "invalid_event_arm:%s:%s", ev->id, ev->arm[0] != '\0' ? ev->arm : "(empty)");
            return false;
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (ref->name[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_reference_name:index=%llu", (unsigned long long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_policy_str_eq(doc->references[j].name, ref->name)) {
                ae_policy_fmt(reason, cap, "duplicate_reference_name:%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_reference_kind:%s", ref->name);
            return false;
        }
        if (ref->source[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_reference_source:%s", ref->name);
            return false;
        }
        if (!ae_policy_valid_tristate(ref->present) || !ae_policy_valid_tristate(ref->valid) ||
            !ae_policy_valid_tristate(ref->independent)) {
            ae_policy_fmt(reason, cap, "invalid_reference_state:%s", ref->name);
            return false;
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            ref->missing_reason[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_reason_required:reference.%s", ref->name);
            return false;
        }
        if (ref->has_time_ms && !ae_policy_finite(ref->time_ms)) {
            ae_policy_fmt(reason, cap, "invalid_reference_time:%s", ref->name);
            return false;
        }
        if (ref->has_value) {
            if (ref->unit[0] == '\0') {
                ae_policy_fmt(reason, cap, "missing_reference_unit:%s", ref->name);
                return false;
            }
            if (!ae_policy_finite(ref->value)) {
                ae_policy_fmt(reason, cap, "invalid_reference_value:%s", ref->name);
                return false;
            }
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *def = &doc->values[i];

        if (def->name[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_value_name:index=%llu", (unsigned long long)i);
            return false;
        }
        if (def->unit[0] == '\0') {
            ae_policy_fmt(reason, cap, "missing_value_unit:%s", def->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_policy_str_eq(doc->values[j].name, def->name)) {
                ae_policy_fmt(reason, cap, "duplicate_value_name:%s", def->name);
                return false;
            }
        }
    }

    if (doc->frame_count == 0u) {
        ae_policy_copy(reason, cap, "no_frames");
        return false;
    }
    if (doc->frames == NULL) {
        ae_policy_copy(reason, cap, "missing_frames");
        return false;
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->arm != 'A' && f->arm != 'B') {
            ae_policy_fmt(reason, cap, "invalid_frame_arm:index=%llu", (unsigned long long)i);
            return false;
        }
        if (!f->time_valid || !ae_policy_finite(f->time_ms)) {
            ae_policy_fmt(reason, cap, "invalid_frame_time:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (!ae_policy_valid_tristate(f->effective) || !ae_policy_valid_tristate(f->readback_ok) ||
            !ae_policy_valid_tristate(f->stable) || !ae_policy_valid_tristate(f->perturbation) ||
            !ae_policy_valid_tristate(f->reference_present) || !ae_policy_valid_tristate(f->reference_valid) ||
            !ae_policy_valid_tristate(f->reference_independent)) {
            ae_policy_fmt(reason, cap, "invalid_frame_tristate:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (!ae_policy_str_eq(f->source, doc->source) || !ae_policy_str_eq(f->device, doc->device) ||
            !ae_policy_str_eq(f->scene, doc->scene)) {
            ae_policy_fmt(reason, cap, "frame_metadata_mismatch:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (f->event_id[0] != '\0') {
            const isp_eval_trace_event *ev = ae_policy_find_event(doc, f->event_id);

            if (ev == NULL) {
                ae_policy_fmt(reason, cap, "unknown_event_id:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
            if (!ae_policy_str_eq(f->event_kind, ev->kind)) {
                ae_policy_fmt(reason, cap, "event_kind_mismatch:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
            if (!f->event_time_valid || !ae_policy_finite(f->event_time_ms) ||
                ae_policy_abs(f->event_time_ms - ev->time_ms) > AE_POLICY_EPS) {
                ae_policy_fmt(reason, cap, "event_time_mismatch:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
        } else if (f->event_kind[0] != '\0' || f->event_time_valid) {
            ae_policy_fmt(reason, cap, "event_fields_without_id:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == f->arm && doc->frames[j].frame_index == f->frame_index) {
                ae_policy_fmt(reason, cap, "duplicate_frame_index:arm=%c:frame_index=%llu", f->arm,
                             (unsigned long long)f->frame_index);
                return false;
            }
        }
        if (f->arm == 'A') {
            if (seen_a && f->time_ms < last_a - AE_POLICY_EPS) {
                ae_policy_fmt(reason, cap, "frame_time_regression:arm=A:frame_index=%llu",
                             (unsigned long long)f->frame_index);
                return false;
            }
            last_a = f->time_ms;
            seen_a = true;
        } else {
            if (seen_b && f->time_ms < last_b - AE_POLICY_EPS) {
                ae_policy_fmt(reason, cap, "frame_time_regression:arm=B:frame_index=%llu",
                             (unsigned long long)f->frame_index);
                return false;
            }
            last_b = f->time_ms;
            seen_b = true;
        }
    }
    return true;
}

static const isp_eval_trace_event *ae_policy_select_event(const isp_eval_trace_document *doc, char *detail,
                                                         size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (ae_policy_select_event_allowed(ev->kind) && ae_policy_str_eq(ev->arm, "both")) {
            return ev;
        }
    }
    ae_policy_fmt(detail, cap, "missing_required_event:kind=perturbation|stimulus:arm=both");
    return NULL;
}

static bool ae_policy_next_frame(const isp_eval_trace_document *doc, char arm, size_t *cursor,
                                const isp_eval_trace_frame **out)
{
    while (*cursor < doc->frame_count) {
        const isp_eval_trace_frame *f = &doc->frames[(*cursor)++];

        if (f->arm == arm) {
            *out = f;
            return true;
        }
    }
    return false;
}

static void ae_policy_scan_alignment(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                    double tol, ae_policy_align *out)
{
    size_t ca = 0u;
    size_t cb = 0u;
    const isp_eval_trace_frame *fa = NULL;
    const isp_eval_trace_frame *fb = NULL;
    bool ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
    bool hb = ae_policy_next_frame(doc, 'B', &cb, &fb);

    memset(out, 0, sizeof(*out));
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_policy_abs(ta - tb) <= tol + AE_POLICY_EPS) {
            double tp = 0.5 * (ta + tb);

            ++out->matched;
            if (tp >= ev->time_ms - AE_POLICY_EPS) {
                ++out->post_pairs;
                if (out->post_pairs == 1u) {
                    out->first_post_time = tp;
                }
                out->last_post_time = tp;
                if (tp - ev->time_ms <= tol + AE_POLICY_EPS) {
                    ++out->anchor_post;
                }
            }
            ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
            hb = ae_policy_next_frame(doc, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
        } else {
            hb = ae_policy_next_frame(doc, 'B', &cb, &fb);
        }
    }
}

static void ae_policy_arm_snapshot(ae_policy_exec_acc *acc, const char *label, const char *requested,
                                  const char *readback, const char *applied, isp_eval_trace_tri_state effective,
                                  isp_eval_trace_tri_state readback_ok)
{
    if (readback[0] != '\0' && applied[0] != '\0' && !ae_policy_str_eq(readback, applied)) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "readback_applied_conflict:%s", label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "effective_without_readback:%s", label);
    }
    if (requested[0] == '\0') {
        ae_policy_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_requested:%s", label);
    }
    if (readback[0] == '\0') {
        ae_policy_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_readback:%s", label);
    }
    if (applied[0] == '\0') {
        ae_policy_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_applied:%s", label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        ae_policy_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason), "missing_effective:%s",
                          label);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        ae_policy_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason), "missing_readback_ok:%s",
                          label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        ae_policy_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "effective_no:%s", label);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        ae_policy_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "readback_ok_no:%s", label);
    }
    if (requested[0] != '\0' && applied[0] != '\0' && !ae_policy_str_eq(applied, requested)) {
        ae_policy_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "applied_differs_requested:%s", label);
    }
}

static void ae_policy_compare_with_manifest(ae_policy_exec_acc *acc, const char *label,
                                           const isp_eval_trace_arm_config *cfg,
                                           const isp_eval_trace_frame *f)
{
    if (cfg->config_requested[0] != '\0' && f->config_requested[0] != '\0' &&
        !ae_policy_str_eq(cfg->config_requested, f->config_requested)) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_requested", label);
    }
    if (cfg->config_readback[0] != '\0' && f->config_readback[0] != '\0' &&
        !ae_policy_str_eq(cfg->config_readback, f->config_readback)) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_readback", label);
    }
    if (cfg->config_applied[0] != '\0' && f->config_applied[0] != '\0' &&
        !ae_policy_str_eq(cfg->config_applied, f->config_applied)) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_applied", label);
    }
    if (cfg->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && f->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
        cfg->effective != f->effective) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "state_conflict:%s:effective", label);
    }
    if (cfg->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN && f->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
        cfg->readback_ok != f->readback_ok) {
        ae_policy_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "state_conflict:%s:readback_ok", label);
    }
}

static void ae_policy_check_execution(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                     double tol, ae_policy_exec *out)
{
    ae_policy_exec_acc acc;
    size_t ca = 0u;
    size_t cb = 0u;
    const isp_eval_trace_frame *fa = NULL;
    const isp_eval_trace_frame *fb = NULL;
    bool ha;
    bool hb;

    memset(&acc, 0, sizeof(acc));
    memset(out, 0, sizeof(*out));

    ae_policy_arm_snapshot(&acc, "arm_a", doc->arm_a.config_requested, doc->arm_a.config_readback,
                          doc->arm_a.config_applied, doc->arm_a.effective, doc->arm_a.readback_ok);
    ae_policy_arm_snapshot(&acc, "arm_b", doc->arm_b.config_requested, doc->arm_b.config_readback,
                          doc->arm_b.config_applied, doc->arm_b.effective, doc->arm_b.readback_ok);

    ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
    hb = ae_policy_next_frame(doc, 'B', &cb, &fb);
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_policy_abs(ta - tb) <= tol + AE_POLICY_EPS) {
            double tp = 0.5 * (ta + tb);

            if (tp >= ev->time_ms - AE_POLICY_EPS) {
                char label_a[64];
                char label_b[64];

                ae_policy_fmt(label_a, sizeof(label_a), "frame:A:%llu", (unsigned long long)fa->frame_index);
                ae_policy_fmt(label_b, sizeof(label_b), "frame:B:%llu", (unsigned long long)fb->frame_index);
                ae_policy_arm_snapshot(&acc, label_a, fa->config_requested, fa->config_readback, fa->config_applied,
                                      fa->effective, fa->readback_ok);
                ae_policy_arm_snapshot(&acc, label_b, fb->config_requested, fb->config_readback, fb->config_applied,
                                      fb->effective, fb->readback_ok);
                ae_policy_compare_with_manifest(&acc, label_a, &doc->arm_a, fa);
                ae_policy_compare_with_manifest(&acc, label_b, &doc->arm_b, fb);
            }
            ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
            hb = ae_policy_next_frame(doc, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_policy_next_frame(doc, 'A', &ca, &fa);
        } else {
            hb = ae_policy_next_frame(doc, 'B', &cb, &fb);
        }
    }

    if (acc.contradicted) {
        out->state = AE_POLICY_EXEC_CONTRADICTED;
        ae_policy_copy(out->reason, sizeof(out->reason), acc.contradiction);
    } else if (acc.missing) {
        out->state = AE_POLICY_EXEC_MISSING;
        ae_policy_copy(out->reason, sizeof(out->reason), acc.missing_reason);
    } else if (acc.not_effective) {
        out->state = AE_POLICY_EXEC_NOT_EFFECTIVE;
        ae_policy_copy(out->reason, sizeof(out->reason), acc.not_effective_reason);
    } else {
        out->state = AE_POLICY_EXEC_OK;
        ae_policy_copy(out->reason, sizeof(out->reason), "readback_applied_effective_ok");
    }
}

static bool ae_policy_check_target_reference(const isp_eval_trace_document *doc, double *target,
                                            char *reason, size_t cap)
{
    size_t i;
    const isp_eval_trace_reference *ref = NULL;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (ae_policy_str_eq(doc->references[i].name, "target_luma")) {
            ref = &doc->references[i];
            break;
        }
    }
    if (ref == NULL) {
        ae_policy_copy(reason, cap, "missing_reference:target_luma");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        ae_policy_fmt(reason, cap, "reference_not_present:target_luma:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        ae_policy_fmt(reason, cap, "reference_not_valid:target_luma:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        ae_policy_fmt(reason, cap, "reference_not_independent:target_luma:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        ae_policy_fmt(reason, cap, "reference_missing_reason:target_luma:%s", ref->missing_reason);
        return false;
    }
    if (!ref->has_value) {
        ae_policy_copy(reason, cap, "missing_reference_value:target_luma");
        return false;
    }
    if (!ae_policy_str_eq(ref->unit, "code8")) {
        ae_policy_fmt(reason, cap, "reference_unit_mismatch:target_luma:expected=code8:got=%s",
                     ref->unit[0] != '\0' ? ref->unit : "(empty)");
        return false;
    }
    if (!ae_policy_finite(ref->value) || ref->value < 0.0 || ref->value > 255.0) {
        ae_policy_fmt(reason, cap, "invalid_reference_value:target_luma:must_be_code8_0..255");
        return false;
    }
    *target = ref->value;
    return true;
}

static bool ae_policy_check_frame_references(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->reference_present != ISP_EVAL_TRACE_TRI_YES || f->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            ae_policy_fmt(reason, cap,
                         "frame_reference_not_independent:arm=%c:frame_index=%llu:present=%s:valid=%s:independent=%s",
                         f->arm, (unsigned long long)f->frame_index,
                         isp_eval_trace_tri_state_name(f->reference_present),
                         isp_eval_trace_tri_state_name(f->reference_valid),
                         isp_eval_trace_tri_state_name(f->reference_independent));
            return false;
        }
        if (f->reference_missing[0] != '\0') {
            ae_policy_fmt(reason, cap, "frame_reference_missing:arm=%c:frame_index=%llu:%s", f->arm,
                         (unsigned long long)f->frame_index, f->reference_missing);
            return false;
        }
    }
    return true;
}

static bool ae_policy_check_missing_fields(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->missing_fields[0] != '\0') {
            ae_policy_fmt(reason, cap, "missing_fields:arm=%c:frame_index=%llu:%s", f->arm,
                         (unsigned long long)f->frame_index, f->missing_fields);
            return false;
        }
    }
    return true;
}

static bool ae_policy_resolve_observations(const isp_eval_trace_document *doc, int idx[OBS_COUNT], char *reason,
                                          size_t cap)
{
    size_t k;
    size_t i;

    for (k = 0u; k < (size_t)OBS_COUNT; ++k) {
        idx[k] = -1;
        for (i = 0u; i < doc->value_count; ++i) {
            if (ae_policy_str_eq(doc->values[i].name, k_obs[k].name)) {
                if (!ae_policy_str_eq(doc->values[i].unit, k_obs[k].unit)) {
                    ae_policy_fmt(reason, cap, "observation_unit_mismatch:%s:expected=%s:got=%s", k_obs[k].name,
                                 k_obs[k].unit, doc->values[i].unit);
                    return false;
                }
                idx[k] = (int)i;
                break;
            }
        }
        if (idx[k] < 0) {
            ae_policy_fmt(reason, cap, "missing_observation_column:%s", k_obs[k].name);
            return false;
        }
    }
    return true;
}

static bool ae_policy_read_obs(const isp_eval_trace_frame *f, int idx, int obs_id, double min_value,
                              double max_value, double *out, char *reason, size_t cap)
{
    double v;

    if (idx < 0 || idx >= (int)ISP_EVAL_TRACE_MAX_VALUES) {
        ae_policy_fmt(reason, cap, "missing_observation_column:%s", k_obs[obs_id].name);
        return false;
    }
    if (!f->value_valid[idx]) {
        ae_policy_fmt(reason, cap, "missing_observation_value:%s:arm=%c:frame_index=%llu", k_obs[obs_id].name, f->arm,
                     (unsigned long long)f->frame_index);
        return false;
    }
    v = f->values[idx];
    if (!ae_policy_finite(v)) {
        ae_policy_fmt(reason, cap, "non_finite_observation:%s:arm=%c:frame_index=%llu", k_obs[obs_id].name, f->arm,
                     (unsigned long long)f->frame_index);
        return false;
    }
    if (v < min_value || v > max_value) {
        ae_policy_fmt(reason, cap, "observation_out_of_range:%s:arm=%c:frame_index=%llu:value=%.6g", k_obs[obs_id].name,
                     f->arm, (unsigned long long)f->frame_index, v);
        return false;
    }
    *out = v;
    return true;
}

enum ae_policy_change {
    AE_POLICY_CHANGE_NONE = 0,
    AE_POLICY_CHANGE_IMPROVED = 1,
    AE_POLICY_CHANGE_WORSE = 2
};

static enum ae_policy_change ae_policy_classify_lower(double a, double b, double min_abs, double min_rel)
{
    double gain = a - b;
    double loss = b - a;

    if (gain >= min_abs - AE_POLICY_EPS && (a <= 1e-12 ? false : gain / a >= min_rel - AE_POLICY_EPS)) {
        return AE_POLICY_CHANGE_IMPROVED;
    }
    if (loss >= min_abs - AE_POLICY_EPS && (a <= 1e-12 ? true : loss / a >= min_rel - AE_POLICY_EPS)) {
        return AE_POLICY_CHANGE_WORSE;
    }
    return AE_POLICY_CHANGE_NONE;
}

static void ae_policy_evaluate_hardware(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                       const char *event_detail, const ae_policy_align *al,
                                       const ae_policy_exec *ex, isp_eval_trace_result *out)
{
    if (!ae_policy_str_eq(doc->provenance, "device_record")) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "provenance_not_device_record:%s", doc->provenance);
        return;
    }
    if (ev == NULL) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_policy_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), event_detail);
        return;
    }
    if (al->anchor_post == 0u || al->post_pairs == 0u) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "event_not_aligned:event=%s:time_ms=%.6g:tolerance_ms=%.0f", ev->id, ev->time_ms,
                     (double)doc->sync_tolerance_ms);
        return;
    }
    switch (ex->state) {
    case AE_POLICY_EXEC_OK:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
        ae_policy_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "hardware_execution_confirmed:readback_applied_effective_ok");
        break;
    case AE_POLICY_EXEC_MISSING:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "missing_execution_evidence:%s", ex->reason);
        break;
    case AE_POLICY_EXEC_NOT_EFFECTIVE:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "execution_not_confirmed:%s", ex->reason);
        break;
    case AE_POLICY_EXEC_CONTRADICTED:
    default:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        ae_policy_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "execution_contradicted:%s", ex->reason);
        break;
    }
}

typedef struct ae_policy_state {
    double err_sum;
    bool settled;
    double settle_time_ms;
    bool settle_candidate;
    double candidate_time_ms;
    size_t consecutive;
} ae_policy_state;

static void ae_policy_update_state(ae_policy_state *st, double subject_luma, double target, double pair_time_ms,
                                   double event_time_ms)
{
    double abs_error = ae_policy_abs(subject_luma - target);

    st->err_sum += abs_error;
    if (!st->settled) {
        if (abs_error <= AE_POLICY_SETTLE_ERROR_MAX_CODE8 + AE_POLICY_EPS) {
            if (!st->settle_candidate) {
                st->settle_candidate = true;
                st->candidate_time_ms = pair_time_ms;
                st->consecutive = 1u;
            } else {
                ++st->consecutive;
            }
            if (st->consecutive >= (size_t)AE_POLICY_SETTLE_CONSECUTIVE) {
                st->settled = true;
                st->settle_time_ms = st->candidate_time_ms - event_time_ms;
                if (st->settle_time_ms < 0.0) {
                    st->settle_time_ms = 0.0;
                }
            }
        } else {
            st->settle_candidate = false;
            st->consecutive = 0u;
        }
    }
}

isp_eval_status isp_eval_trace_eval_ae_policy(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err)
{
    char reason[ISP_EVAL_REASON_MAX];
    char event_detail[ISP_EVAL_REASON_MAX];
    const isp_eval_trace_event *ev;
    ae_policy_align al;
    ae_policy_exec ex;
    isp_eval_status status;
    double tol;
    double target = 0.0;
    int obs_idx[OBS_COUNT];
    size_t ca;
    size_t cb;
    const isp_eval_trace_frame *fa;
    const isp_eval_trace_frame *fb;
    bool ha;
    bool hb;
    size_t n = 0u;
    ae_policy_state st_a;
    ae_policy_state st_b;
    double highlight_sum_a = 0.0;
    double highlight_sum_b = 0.0;
    double clip_sum_a = 0.0;
    double clip_sum_b = 0.0;
    double err_a;
    double err_b;
    double highlight_a;
    double highlight_b;
    double clip_a;
    double clip_b;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AE_POLICY);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    status = ae_policy_init_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    reason[0] = '\0';
    if (!ae_policy_validate_document(document, reason, sizeof(reason))) {
        ae_policy_finish_format_invalid(out, reason);
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    ae_policy_copy(out->log_format_reason, sizeof(out->log_format_reason), "format_ok:trace_schema=1");

    event_detail[0] = '\0';
    ev = ae_policy_select_event(document, event_detail, sizeof(event_detail));
    tol = (double)document->sync_tolerance_ms;
    memset(&al, 0, sizeof(al));
    memset(&ex, 0, sizeof(ex));
    if (ev != NULL) {
        ae_policy_scan_alignment(document, ev, tol, &al);
        ae_policy_check_execution(document, ev, tol, &ex);
    }
    ae_policy_evaluate_hardware(document, ev, event_detail, &al, &ex, out);

    if (ev == NULL) {
        ae_policy_fail_controlled(out, event_detail);
        return ISP_EVAL_OK;
    }
    if (al.anchor_post == 0u) {
        ae_policy_fmt(reason, sizeof(reason),
                      "event_not_aligned:event=%s:time_ms=%.6g:tolerance_ms=%.0f", ev->id, ev->time_ms, tol);
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (al.post_pairs < (size_t)AE_POLICY_MIN_POST_PAIRS) {
        ae_policy_fmt(reason, sizeof(reason), "short_sequence:post_pairs=%llu:min=%u",
                      (unsigned long long)al.post_pairs, AE_POLICY_MIN_POST_PAIRS);
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_policy_check_target_reference(document, &target, reason, sizeof(reason))) {
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_policy_check_frame_references(document, reason, sizeof(reason))) {
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_policy_check_missing_fields(document, reason, sizeof(reason))) {
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (ex.state != AE_POLICY_EXEC_OK) {
        ae_policy_fmt(reason, sizeof(reason), "execution_evidence_%s:%s",
                      ex.state == AE_POLICY_EXEC_MISSING
                          ? "missing"
                          : (ex.state == AE_POLICY_EXEC_NOT_EFFECTIVE ? "not_effective" : "contradicted"),
                      ex.reason);
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_policy_resolve_observations(document, obs_idx, reason, sizeof(reason))) {
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }

    memset(&st_a, 0, sizeof(st_a));
    memset(&st_b, 0, sizeof(st_b));
    ca = 0u;
    cb = 0u;
    fa = NULL;
    fb = NULL;
    ha = ae_policy_next_frame(document, 'A', &ca, &fa);
    hb = ae_policy_next_frame(document, 'B', &cb, &fb);
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_policy_abs(ta - tb) <= tol + AE_POLICY_EPS) {
            double tp = 0.5 * (ta + tb);

            if (tp >= ev->time_ms - AE_POLICY_EPS) {
                double subject_a;
                double highlight_a_frame;
                double clip_a_frame;
                double subject_b;
                double highlight_b_frame;
                double clip_b_frame;

                if (!ae_policy_read_obs(fa, obs_idx[OBS_SUBJECT_LUMA], OBS_SUBJECT_LUMA, 0.0, 255.0, &subject_a,
                                        reason, sizeof(reason)) ||
                    !ae_policy_read_obs(fa, obs_idx[OBS_HIGHLIGHT_LUMA], OBS_HIGHLIGHT_LUMA, 0.0, 255.0,
                                        &highlight_a_frame, reason, sizeof(reason)) ||
                    !ae_policy_read_obs(fa, obs_idx[OBS_HIGHLIGHT_CLIP_PCT], OBS_HIGHLIGHT_CLIP_PCT, 0.0, 100.0,
                                        &clip_a_frame, reason, sizeof(reason)) ||
                    !ae_policy_read_obs(fb, obs_idx[OBS_SUBJECT_LUMA], OBS_SUBJECT_LUMA, 0.0, 255.0, &subject_b,
                                        reason, sizeof(reason)) ||
                    !ae_policy_read_obs(fb, obs_idx[OBS_HIGHLIGHT_LUMA], OBS_HIGHLIGHT_LUMA, 0.0, 255.0,
                                        &highlight_b_frame, reason, sizeof(reason)) ||
                    !ae_policy_read_obs(fb, obs_idx[OBS_HIGHLIGHT_CLIP_PCT], OBS_HIGHLIGHT_CLIP_PCT, 0.0, 100.0,
                                        &clip_b_frame, reason, sizeof(reason))) {
                    ae_policy_fail_controlled(out, reason);
                    return ISP_EVAL_OK;
                }
                ae_policy_update_state(&st_a, subject_a, target, tp, ev->time_ms);
                ae_policy_update_state(&st_b, subject_b, target, tp, ev->time_ms);
                highlight_sum_a += highlight_a_frame;
                highlight_sum_b += highlight_b_frame;
                clip_sum_a += clip_a_frame;
                clip_sum_b += clip_b_frame;
                ++n;
            }
            ha = ae_policy_next_frame(document, 'A', &ca, &fa);
            hb = ae_policy_next_frame(document, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_policy_next_frame(document, 'A', &ca, &fa);
        } else {
            hb = ae_policy_next_frame(document, 'B', &cb, &fb);
        }
    }
    if (n < (size_t)AE_POLICY_MIN_POST_PAIRS) {
        ae_policy_fmt(reason, sizeof(reason), "short_sequence:observed_pairs=%llu:min=%u", (unsigned long long)n,
                      AE_POLICY_MIN_POST_PAIRS);
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!st_a.settled || !st_b.settled) {
        ae_policy_fmt(reason, sizeof(reason),
                      "target_metric_invalid:strategy_settle_time_ms:not_settled_within_log:arm_%c",
                      !st_a.settled ? 'a' : 'b');
        ae_policy_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }

    err_a = st_a.err_sum / (double)n;
    err_b = st_b.err_sum / (double)n;
    highlight_a = highlight_sum_a / (double)n;
    highlight_b = highlight_sum_b / (double)n;
    clip_a = clip_sum_a / (double)n;
    clip_b = clip_sum_b / (double)n;
    if (!ae_policy_finite(err_a) || !ae_policy_finite(err_b) || !ae_policy_finite(st_a.settle_time_ms) ||
        !ae_policy_finite(st_b.settle_time_ms) || !ae_policy_finite(highlight_a) || !ae_policy_finite(highlight_b) ||
        !ae_policy_finite(clip_a) || !ae_policy_finite(clip_b)) {
        ae_policy_fail_controlled(out, "non_finite_metric:observation_aggregation_overflow");
        return ISP_EVAL_OK;
    }

    isp_eval_metric_set_valid(&out->metrics[M_BACKLIGHT_SUBJECT_ERROR], err_a, err_b);
    isp_eval_metric_set_valid(&out->metrics[M_STRATEGY_SETTLE_TIME_MS], st_a.settle_time_ms, st_b.settle_time_ms);
    isp_eval_metric_set_valid(&out->metrics[M_HIGHLIGHT_CLIP_PCT], clip_a, clip_b);

    {
        bool cost_clip = (clip_b - clip_a) >= AE_POLICY_CLIP_COST_PP - AE_POLICY_EPS;
        double drop_abs = highlight_a - highlight_b;
        double drop_rel = highlight_a > 1e-9 ? drop_abs / highlight_a : 0.0;
        bool cost_crush = drop_abs >= AE_POLICY_HIGHLIGHT_DROP_ABS - AE_POLICY_EPS &&
                          drop_rel >= AE_POLICY_HIGHLIGHT_DROP_REL - AE_POLICY_EPS;

        if (cost_clip || cost_crush) {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
            ae_policy_fmt(out->side_effect_note, sizeof(out->side_effect_note),
                          "guard_cost:highlight_clip_pct=%.3f->%.3f:delta=%.3fpp:clip_cost=%d;"
                          "highlight_luma=%.3f->%.3f:drop=%.3f:crush_cost=%d",
                          clip_a, clip_b, clip_b - clip_a, cost_clip ? 1 : 0, highlight_a, highlight_b, drop_abs,
                          cost_crush ? 1 : 0);
        } else {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
            ae_policy_fmt(out->side_effect_note, sizeof(out->side_effect_note),
                          "guard_clean:highlight_clip_pct=%.3f->%.3f:delta=%.3fpp;highlight_luma=%.3f->%.3f",
                          clip_a, clip_b, clip_b - clip_a, highlight_a, highlight_b);
        }
    }

    {
        enum ae_policy_change c_err =
            ae_policy_classify_lower(err_a, err_b, AE_POLICY_SUBJECT_MIN_ABS, AE_POLICY_SUBJECT_MIN_REL);
        enum ae_policy_change c_settle = ae_policy_classify_lower(
            st_a.settle_time_ms, st_b.settle_time_ms, AE_POLICY_SETTLE_MIN_ABS_MS, AE_POLICY_SETTLE_MIN_REL);

        if (c_err == AE_POLICY_CHANGE_WORSE || c_settle == AE_POLICY_CHANGE_WORSE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            ae_policy_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                          "target_worse:backlight_subject_error=%.3f->%.3f;strategy_settle_time_ms=%.3f->%.3f",
                          err_a, err_b, st_a.settle_time_ms, st_b.settle_time_ms);
        } else if (c_err == AE_POLICY_CHANGE_IMPROVED || c_settle == AE_POLICY_CHANGE_IMPROVED) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
            ae_policy_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                          "target_improved:backlight_subject_error=%.3f->%.3f;strategy_settle_time_ms=%.3f->%.3f",
                          err_a, err_b, st_a.settle_time_ms, st_b.settle_time_ms);
        } else {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            ae_policy_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                          "target_no_significant_change:backlight_subject_error=%.3f->%.3f;"
                          "strategy_settle_time_ms=%.3f->%.3f",
                          err_a, err_b, st_a.settle_time_ms, st_b.settle_time_ms);
        }
    }
    return ISP_EVAL_OK;
}
