/*
 * A03 AE anti-flicker trace evaluator (trace schema 1).
 *
 * Pure in-memory, C11, no device/SDK/IO access. Evaluates temporal flicker
 * band fluctuation and spatial stripe contrast as flicker_band_amplitude (%),
 * flicker update latency and the protected-zone underexposure side effect.
 * Requires an independent flicker-source frequency reference with an aligned
 * timestamp and enough post-event coverage for at least two flicker periods.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AE_FLICKER_MIN_POST_PAIRS 4u
#define AE_FLICKER_MIN_MEAN_BAND_LUMA 4.0
#define AE_FLICKER_MIN_COVERAGE_PERIODS 2.0
#define AE_FLICKER_AMPLITUDE_MIN_ABS 1.0
#define AE_FLICKER_AMPLITUDE_MIN_REL 0.10
#define AE_FLICKER_LATENCY_MIN_ABS 1.0
#define AE_FLICKER_LATENCY_MIN_REL 0.10
#define AE_FLICKER_UNDEREXPOSURE_COST_PP 1.0
#define AE_FLICKER_BAND_DROP_ABS 8.0
#define AE_FLICKER_BAND_DROP_REL 0.20
#define AE_FLICKER_EPS 1e-9

enum {
    M_FLICKER_BAND_AMPLITUDE = 0,
    M_FLICKER_UPDATE_LATENCY_MS = 1,
    M_UNDEREXPOSURE_PCT = 2,
    METRIC_COUNT = 3
};

enum {
    OBS_BAND_LUMA = 0,
    OBS_STRIPE_DELTA = 1,
    OBS_UPDATE_LATENCY_MS = 2,
    OBS_UNDEREXPOSURE_PCT = 3,
    OBS_COUNT = 4
};

typedef struct ae_flicker_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} ae_flicker_metric_desc;

typedef struct ae_flicker_obs_desc {
    const char *name;
    const char *unit;
} ae_flicker_obs_desc;

static const ae_flicker_metric_desc k_metrics[METRIC_COUNT] = {
    {"flicker_band_amplitude", "AE flicker band amplitude (temporal + stripe)", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "%"},
    {"flicker_update_latency_ms", "AE anti-flicker update latency", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "ms"},
    {"underexposure_pct", "AE protected-zone underexposed pixel percentage", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "%"}
};

static const ae_flicker_obs_desc k_obs[OBS_COUNT] = {
    {"ae_flicker_band_luma", "code8"},
    {"ae_flicker_stripe_delta", "code8"},
    {"ae_flicker_update_latency_ms", "ms"},
    {"ae_flicker_underexposure_pct", "%"}
};

typedef struct ae_flicker_align {
    size_t matched;
    size_t anchor_post;
    size_t post_pairs;
    double first_post_time;
    double last_post_time;
} ae_flicker_align;

typedef enum ae_flicker_exec_state {
    AE_FLICKER_EXEC_OK = 0,
    AE_FLICKER_EXEC_MISSING = 1,
    AE_FLICKER_EXEC_NOT_EFFECTIVE = 2,
    AE_FLICKER_EXEC_CONTRADICTED = 3
} ae_flicker_exec_state;

typedef struct ae_flicker_exec {
    ae_flicker_exec_state state;
    char reason[ISP_EVAL_REASON_MAX];
} ae_flicker_exec;

typedef struct ae_flicker_exec_acc {
    bool contradicted;
    char contradiction[ISP_EVAL_REASON_MAX];
    bool missing;
    char missing_reason[ISP_EVAL_REASON_MAX];
    bool not_effective;
    char not_effective_reason[ISP_EVAL_REASON_MAX];
} ae_flicker_exec_acc;

static bool ae_flicker_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double ae_flicker_abs(double v)
{
    return v < 0.0 ? -v : v;
}

static void ae_flicker_copy(char *dst, size_t cap, const char *src)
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

static void ae_flicker_fmt(char *buf, size_t cap, const char *fmt, ...)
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

static void ae_flicker_set_flag(bool *flag, char *dst, size_t cap, const char *fmt, ...)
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

static bool ae_flicker_str_eq(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static bool ae_flicker_valid_tristate(isp_eval_trace_tri_state s)
{
    return s == ISP_EVAL_TRACE_TRI_UNKNOWN || s == ISP_EVAL_TRACE_TRI_YES || s == ISP_EVAL_TRACE_TRI_NO;
}

static bool ae_flicker_valid_event_kind(const char *kind)
{
    static const char *const allowed[] = {"perturbation", "stimulus", "restore", "settle",
                                          "capability",   "query",    "reference"};
    size_t i;

    for (i = 0u; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (ae_flicker_str_eq(kind, allowed[i])) {
            return true;
        }
    }
    return false;
}

static bool ae_flicker_valid_event_arm(const char *arm)
{
    return ae_flicker_str_eq(arm, "A") || ae_flicker_str_eq(arm, "B") || ae_flicker_str_eq(arm, "both") ||
           ae_flicker_str_eq(arm, "none");
}

static bool ae_flicker_select_event_allowed(const char *kind)
{
    return ae_flicker_str_eq(kind, "perturbation") || ae_flicker_str_eq(kind, "stimulus") ||
           ae_flicker_str_eq(kind, "reference");
}

static isp_eval_status ae_flicker_init_metrics(isp_eval_trace_result *out, isp_eval_error *err)
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_result *m =
            isp_eval_trace_result_add_metric(out, k_metrics[i].id, k_metrics[i].label, k_metrics[i].role,
                                             k_metrics[i].direction, k_metrics[i].unit);
        if (m == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to append ae_flicker metric");
        }
        isp_eval_metric_set_invalid(m, "not_evaluated");
    }
    return ISP_EVAL_OK;
}

static void ae_flicker_invalidate_metrics(isp_eval_trace_result *out, const char *reason)
{
    size_t i;
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    for (i = 0u; i < out->metric_count; ++i) {
        isp_eval_metric_set_invalid(&out->metrics[i], text);
    }
}

static void ae_flicker_set_side_unmeasured(isp_eval_trace_result *out, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    ae_flicker_fmt(out->side_effect_note, sizeof(out->side_effect_note), "not_measured:%s", text);
}

static void ae_flicker_finish_format_invalid(isp_eval_trace_result *out, const char *reason)
{
    out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
    ae_flicker_copy(out->log_format_reason, sizeof(out->log_format_reason), reason);
    ae_flicker_invalidate_metrics(out, reason);
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    ae_flicker_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "log_format_invalid:%s", reason);
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                 "log_format_invalid:%s", reason);
    ae_flicker_set_side_unmeasured(out, reason);
}

static void ae_flicker_fail_controlled(isp_eval_trace_result *out, const char *reason)
{
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";

    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    ae_flicker_copy(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), text);
    ae_flicker_invalidate_metrics(out, text);
    ae_flicker_set_side_unmeasured(out, text);
}

static const isp_eval_trace_event *ae_flicker_find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (ae_flicker_str_eq(doc->events[i].id, id)) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static bool ae_flicker_validate_document(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;
    size_t j;
    bool seen_a = false;
    bool seen_b = false;
    double last_a = 0.0;
    double last_b = 0.0;

    if (doc->module != ISP_EVAL_TRACE_MODULE_AE_FLICKER) {
        ae_flicker_fmt(reason, cap, "module_mismatch:expected=ae_flicker:got=%s",
                     isp_eval_trace_module_name(doc->module));
        return false;
    }
    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        ae_flicker_fmt(reason, cap, "invalid_trace_schema:%u", (unsigned int)doc->trace_schema);
        return false;
    }
    if (!ae_flicker_str_eq(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS)) {
        ae_flicker_fmt(reason, cap, "invalid_time_basis:%s", doc->time_basis[0] != '\0' ? doc->time_basis : "(empty)");
        return false;
    }
    if (doc->trace_id[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:trace_id");
        return false;
    }
    if (doc->source[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:source");
        return false;
    }
    if (doc->device[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:device");
        return false;
    }
    if (doc->scene[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:scene");
        return false;
    }
    if (doc->provenance[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:provenance");
        return false;
    }
    if (doc->frames_csv[0] == '\0') {
        ae_flicker_copy(reason, cap, "missing_metadata:frames_csv");
        return false;
    }
    if (doc->event_count == 0u) {
        ae_flicker_copy(reason, cap, "missing_event");
        return false;
    }
    if (doc->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        ae_flicker_fmt(reason, cap, "too_many_events:%llu", (unsigned long long)doc->event_count);
        return false;
    }
    if (doc->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        ae_flicker_fmt(reason, cap, "too_many_references:%llu", (unsigned long long)doc->reference_count);
        return false;
    }
    if (doc->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        ae_flicker_fmt(reason, cap, "too_many_values:%llu", (unsigned long long)doc->value_count);
        return false;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (ev->id[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_event_id:index=%llu", (unsigned long long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_flicker_str_eq(doc->events[j].id, ev->id)) {
                ae_flicker_fmt(reason, cap, "duplicate_event_id:%s", ev->id);
                return false;
            }
        }
        if (!ae_flicker_valid_event_kind(ev->kind)) {
            ae_flicker_fmt(reason, cap, "invalid_event_kind:%s:%s", ev->id,
                         ev->kind[0] != '\0' ? ev->kind : "(empty)");
            return false;
        }
        if (!ev->time_valid || !ae_flicker_finite(ev->time_ms)) {
            ae_flicker_fmt(reason, cap, "invalid_event_time:%s", ev->id);
            return false;
        }
        if (!ae_flicker_valid_event_arm(ev->arm)) {
            ae_flicker_fmt(reason, cap, "invalid_event_arm:%s:%s", ev->id, ev->arm[0] != '\0' ? ev->arm : "(empty)");
            return false;
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        if (ref->name[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_reference_name:index=%llu", (unsigned long long)i);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_flicker_str_eq(doc->references[j].name, ref->name)) {
                ae_flicker_fmt(reason, cap, "duplicate_reference_name:%s", ref->name);
                return false;
            }
        }
        if (ref->kind[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_reference_kind:%s", ref->name);
            return false;
        }
        if (ref->source[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_reference_source:%s", ref->name);
            return false;
        }
        if (!ae_flicker_valid_tristate(ref->present) || !ae_flicker_valid_tristate(ref->valid) ||
            !ae_flicker_valid_tristate(ref->independent)) {
            ae_flicker_fmt(reason, cap, "invalid_reference_state:%s", ref->name);
            return false;
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            ref->missing_reason[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_reason_required:reference.%s", ref->name);
            return false;
        }
        if (ref->has_time_ms && !ae_flicker_finite(ref->time_ms)) {
            ae_flicker_fmt(reason, cap, "invalid_reference_time:%s", ref->name);
            return false;
        }
        if (ref->has_value) {
            if (ref->unit[0] == '\0') {
                ae_flicker_fmt(reason, cap, "missing_reference_unit:%s", ref->name);
                return false;
            }
            if (!ae_flicker_finite(ref->value)) {
                ae_flicker_fmt(reason, cap, "invalid_reference_value:%s", ref->name);
                return false;
            }
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *def = &doc->values[i];

        if (def->name[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_value_name:index=%llu", (unsigned long long)i);
            return false;
        }
        if (def->unit[0] == '\0') {
            ae_flicker_fmt(reason, cap, "missing_value_unit:%s", def->name);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (ae_flicker_str_eq(doc->values[j].name, def->name)) {
                ae_flicker_fmt(reason, cap, "duplicate_value_name:%s", def->name);
                return false;
            }
        }
    }

    if (doc->frame_count == 0u) {
        ae_flicker_copy(reason, cap, "no_frames");
        return false;
    }
    if (doc->frames == NULL) {
        ae_flicker_copy(reason, cap, "missing_frames");
        return false;
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->arm != 'A' && f->arm != 'B') {
            ae_flicker_fmt(reason, cap, "invalid_frame_arm:index=%llu", (unsigned long long)i);
            return false;
        }
        if (!f->time_valid || !ae_flicker_finite(f->time_ms)) {
            ae_flicker_fmt(reason, cap, "invalid_frame_time:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (!ae_flicker_valid_tristate(f->effective) || !ae_flicker_valid_tristate(f->readback_ok) ||
            !ae_flicker_valid_tristate(f->stable) || !ae_flicker_valid_tristate(f->perturbation) ||
            !ae_flicker_valid_tristate(f->reference_present) || !ae_flicker_valid_tristate(f->reference_valid) ||
            !ae_flicker_valid_tristate(f->reference_independent)) {
            ae_flicker_fmt(reason, cap, "invalid_frame_tristate:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (!ae_flicker_str_eq(f->source, doc->source) || !ae_flicker_str_eq(f->device, doc->device) ||
            !ae_flicker_str_eq(f->scene, doc->scene)) {
            ae_flicker_fmt(reason, cap, "frame_metadata_mismatch:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        if (f->event_id[0] != '\0') {
            const isp_eval_trace_event *ev = ae_flicker_find_event(doc, f->event_id);

            if (ev == NULL) {
                ae_flicker_fmt(reason, cap, "unknown_event_id:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
            if (!ae_flicker_str_eq(f->event_kind, ev->kind)) {
                ae_flicker_fmt(reason, cap, "event_kind_mismatch:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
            if (!f->event_time_valid || !ae_flicker_finite(f->event_time_ms) ||
                ae_flicker_abs(f->event_time_ms - ev->time_ms) > AE_FLICKER_EPS) {
                ae_flicker_fmt(reason, cap, "event_time_mismatch:arm=%c:frame_index=%llu:%s", f->arm,
                             (unsigned long long)f->frame_index, f->event_id);
                return false;
            }
        } else if (f->event_kind[0] != '\0' || f->event_time_valid) {
            ae_flicker_fmt(reason, cap, "event_fields_without_id:arm=%c:frame_index=%llu", f->arm,
                         (unsigned long long)f->frame_index);
            return false;
        }
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == f->arm && doc->frames[j].frame_index == f->frame_index) {
                ae_flicker_fmt(reason, cap, "duplicate_frame_index:arm=%c:frame_index=%llu", f->arm,
                             (unsigned long long)f->frame_index);
                return false;
            }
        }
        if (f->arm == 'A') {
            if (seen_a && f->time_ms < last_a - AE_FLICKER_EPS) {
                ae_flicker_fmt(reason, cap, "frame_time_regression:arm=A:frame_index=%llu",
                             (unsigned long long)f->frame_index);
                return false;
            }
            last_a = f->time_ms;
            seen_a = true;
        } else {
            if (seen_b && f->time_ms < last_b - AE_FLICKER_EPS) {
                ae_flicker_fmt(reason, cap, "frame_time_regression:arm=B:frame_index=%llu",
                             (unsigned long long)f->frame_index);
                return false;
            }
            last_b = f->time_ms;
            seen_b = true;
        }
    }
    return true;
}

static const isp_eval_trace_event *ae_flicker_select_event(const isp_eval_trace_document *doc, char *detail,
                                                         size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        if (ae_flicker_select_event_allowed(ev->kind) && ae_flicker_str_eq(ev->arm, "both")) {
            return ev;
        }
    }
    ae_flicker_fmt(detail, cap, "missing_required_event:kind=perturbation|stimulus|reference:arm=both");
    return NULL;
}

static bool ae_flicker_next_frame(const isp_eval_trace_document *doc, char arm, size_t *cursor,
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

static void ae_flicker_scan_alignment(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                    double tol, ae_flicker_align *out)
{
    size_t ca = 0u;
    size_t cb = 0u;
    const isp_eval_trace_frame *fa = NULL;
    const isp_eval_trace_frame *fb = NULL;
    bool ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
    bool hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);

    memset(out, 0, sizeof(*out));
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_flicker_abs(ta - tb) <= tol + AE_FLICKER_EPS) {
            double tp = 0.5 * (ta + tb);

            ++out->matched;
            if (tp >= ev->time_ms - AE_FLICKER_EPS) {
                ++out->post_pairs;
                if (out->post_pairs == 1u) {
                    out->first_post_time = tp;
                }
                out->last_post_time = tp;
                if (tp - ev->time_ms <= tol + AE_FLICKER_EPS) {
                    ++out->anchor_post;
                }
            }
            ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
            hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
        } else {
            hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);
        }
    }
}

static void ae_flicker_arm_snapshot(ae_flicker_exec_acc *acc, const char *label, const char *requested,
                                  const char *readback, const char *applied, isp_eval_trace_tri_state effective,
                                  isp_eval_trace_tri_state readback_ok)
{
    if (readback[0] != '\0' && applied[0] != '\0' && !ae_flicker_str_eq(readback, applied)) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "readback_applied_conflict:%s", label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_YES && readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "effective_without_readback:%s", label);
    }
    if (requested[0] == '\0') {
        ae_flicker_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_requested:%s", label);
    }
    if (readback[0] == '\0') {
        ae_flicker_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_readback:%s", label);
    }
    if (applied[0] == '\0') {
        ae_flicker_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason),
                          "missing_config_applied:%s", label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        ae_flicker_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason), "missing_effective:%s",
                          label);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
        ae_flicker_set_flag(&acc->missing, acc->missing_reason, sizeof(acc->missing_reason), "missing_readback_ok:%s",
                          label);
    }
    if (effective == ISP_EVAL_TRACE_TRI_NO) {
        ae_flicker_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "effective_no:%s", label);
    }
    if (readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        ae_flicker_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "readback_ok_no:%s", label);
    }
    if (requested[0] != '\0' && applied[0] != '\0' && !ae_flicker_str_eq(applied, requested)) {
        ae_flicker_set_flag(&acc->not_effective, acc->not_effective_reason, sizeof(acc->not_effective_reason),
                          "applied_differs_requested:%s", label);
    }
}

static void ae_flicker_compare_with_manifest(ae_flicker_exec_acc *acc, const char *label,
                                           const isp_eval_trace_arm_config *cfg,
                                           const isp_eval_trace_frame *f)
{
    if (cfg->config_requested[0] != '\0' && f->config_requested[0] != '\0' &&
        !ae_flicker_str_eq(cfg->config_requested, f->config_requested)) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_requested", label);
    }
    if (cfg->config_readback[0] != '\0' && f->config_readback[0] != '\0' &&
        !ae_flicker_str_eq(cfg->config_readback, f->config_readback)) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_readback", label);
    }
    if (cfg->config_applied[0] != '\0' && f->config_applied[0] != '\0' &&
        !ae_flicker_str_eq(cfg->config_applied, f->config_applied)) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "config_conflict:%s:config_applied", label);
    }
    if (cfg->effective != ISP_EVAL_TRACE_TRI_UNKNOWN && f->effective != ISP_EVAL_TRACE_TRI_UNKNOWN &&
        cfg->effective != f->effective) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "state_conflict:%s:effective", label);
    }
    if (cfg->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN && f->readback_ok != ISP_EVAL_TRACE_TRI_UNKNOWN &&
        cfg->readback_ok != f->readback_ok) {
        ae_flicker_set_flag(&acc->contradicted, acc->contradiction, sizeof(acc->contradiction),
                          "state_conflict:%s:readback_ok", label);
    }
}

static void ae_flicker_check_execution(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                     double tol, ae_flicker_exec *out)
{
    ae_flicker_exec_acc acc;
    size_t ca = 0u;
    size_t cb = 0u;
    const isp_eval_trace_frame *fa = NULL;
    const isp_eval_trace_frame *fb = NULL;
    bool ha;
    bool hb;

    memset(&acc, 0, sizeof(acc));
    memset(out, 0, sizeof(*out));

    ae_flicker_arm_snapshot(&acc, "arm_a", doc->arm_a.config_requested, doc->arm_a.config_readback,
                          doc->arm_a.config_applied, doc->arm_a.effective, doc->arm_a.readback_ok);
    ae_flicker_arm_snapshot(&acc, "arm_b", doc->arm_b.config_requested, doc->arm_b.config_readback,
                          doc->arm_b.config_applied, doc->arm_b.effective, doc->arm_b.readback_ok);

    ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
    hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_flicker_abs(ta - tb) <= tol + AE_FLICKER_EPS) {
            double tp = 0.5 * (ta + tb);

            if (tp >= ev->time_ms - AE_FLICKER_EPS) {
                char label_a[64];
                char label_b[64];

                ae_flicker_fmt(label_a, sizeof(label_a), "frame:A:%llu", (unsigned long long)fa->frame_index);
                ae_flicker_fmt(label_b, sizeof(label_b), "frame:B:%llu", (unsigned long long)fb->frame_index);
                ae_flicker_arm_snapshot(&acc, label_a, fa->config_requested, fa->config_readback, fa->config_applied,
                                      fa->effective, fa->readback_ok);
                ae_flicker_arm_snapshot(&acc, label_b, fb->config_requested, fb->config_readback, fb->config_applied,
                                      fb->effective, fb->readback_ok);
                ae_flicker_compare_with_manifest(&acc, label_a, &doc->arm_a, fa);
                ae_flicker_compare_with_manifest(&acc, label_b, &doc->arm_b, fb);
            }
            ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
            hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_flicker_next_frame(doc, 'A', &ca, &fa);
        } else {
            hb = ae_flicker_next_frame(doc, 'B', &cb, &fb);
        }
    }

    if (acc.contradicted) {
        out->state = AE_FLICKER_EXEC_CONTRADICTED;
        ae_flicker_copy(out->reason, sizeof(out->reason), acc.contradiction);
    } else if (acc.missing) {
        out->state = AE_FLICKER_EXEC_MISSING;
        ae_flicker_copy(out->reason, sizeof(out->reason), acc.missing_reason);
    } else if (acc.not_effective) {
        out->state = AE_FLICKER_EXEC_NOT_EFFECTIVE;
        ae_flicker_copy(out->reason, sizeof(out->reason), acc.not_effective_reason);
    } else {
        out->state = AE_FLICKER_EXEC_OK;
        ae_flicker_copy(out->reason, sizeof(out->reason), "readback_applied_effective_ok");
    }
}

static bool ae_flicker_check_flicker_reference(const isp_eval_trace_document *doc,
                                               const isp_eval_trace_event *ev, double tol,
                                               double *frequency_hz, char *reason, size_t cap)
{
    size_t i;
    const isp_eval_trace_reference *ref = NULL;

    for (i = 0u; i < doc->reference_count; ++i) {
        if (ae_flicker_str_eq(doc->references[i].name, "flicker_source")) {
            ref = &doc->references[i];
            break;
        }
    }
    if (ref == NULL) {
        ae_flicker_copy(reason, cap, "missing_reference:flicker_source");
        return false;
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        ae_flicker_fmt(reason, cap, "reference_not_present:flicker_source:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        ae_flicker_fmt(reason, cap, "reference_not_valid:flicker_source:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        ae_flicker_fmt(reason, cap, "reference_not_independent:flicker_source:%s",
                     ref->missing_reason[0] != '\0' ? ref->missing_reason : "unspecified");
        return false;
    }
    if (ref->missing_reason[0] != '\0') {
        ae_flicker_fmt(reason, cap, "reference_missing_reason:flicker_source:%s", ref->missing_reason);
        return false;
    }
    if (!ref->has_value) {
        ae_flicker_copy(reason, cap, "missing_reference_value:flicker_source");
        return false;
    }
    if (!ae_flicker_str_eq(ref->unit, "Hz")) {
        ae_flicker_fmt(reason, cap, "reference_unit_mismatch:flicker_source:expected=Hz:got=%s",
                     ref->unit[0] != '\0' ? ref->unit : "(empty)");
        return false;
    }
    if (!ae_flicker_finite(ref->value) || ref->value <= 0.0) {
        ae_flicker_fmt(reason, cap, "invalid_reference_value:flicker_source:frequency_must_be_positive_hz");
        return false;
    }
    if (!ref->has_time_ms || !ae_flicker_finite(ref->time_ms)) {
        ae_flicker_copy(reason, cap, "missing_reference_time:flicker_source");
        return false;
    }
    if (ev == NULL || ae_flicker_abs(ref->time_ms - ev->time_ms) > tol + AE_FLICKER_EPS) {
        ae_flicker_fmt(reason, cap,
                       "reference_time_unaligned:flicker_source:time_ms=%.6g:event_time_ms=%.6g:tolerance_ms=%.0f",
                       ref->time_ms, ev != NULL ? ev->time_ms : 0.0, tol);
        return false;
    }
    *frequency_hz = ref->value;
    return true;
}

static bool ae_flicker_check_frame_references(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->reference_present != ISP_EVAL_TRACE_TRI_YES || f->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
            f->reference_independent != ISP_EVAL_TRACE_TRI_YES) {
            ae_flicker_fmt(reason, cap,
                         "frame_reference_not_independent:arm=%c:frame_index=%llu:present=%s:valid=%s:independent=%s",
                         f->arm, (unsigned long long)f->frame_index,
                         isp_eval_trace_tri_state_name(f->reference_present),
                         isp_eval_trace_tri_state_name(f->reference_valid),
                         isp_eval_trace_tri_state_name(f->reference_independent));
            return false;
        }
        if (f->reference_missing[0] != '\0') {
            ae_flicker_fmt(reason, cap, "frame_reference_missing:arm=%c:frame_index=%llu:%s", f->arm,
                         (unsigned long long)f->frame_index, f->reference_missing);
            return false;
        }
    }
    return true;
}

static bool ae_flicker_check_missing_fields(const isp_eval_trace_document *doc, char *reason, size_t cap)
{
    size_t i;

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *f = &doc->frames[i];

        if (f->missing_fields[0] != '\0') {
            ae_flicker_fmt(reason, cap, "missing_fields:arm=%c:frame_index=%llu:%s", f->arm,
                         (unsigned long long)f->frame_index, f->missing_fields);
            return false;
        }
    }
    return true;
}

static bool ae_flicker_resolve_observations(const isp_eval_trace_document *doc, int idx[OBS_COUNT], char *reason,
                                          size_t cap)
{
    size_t k;
    size_t i;

    for (k = 0u; k < (size_t)OBS_COUNT; ++k) {
        idx[k] = -1;
        for (i = 0u; i < doc->value_count; ++i) {
            if (ae_flicker_str_eq(doc->values[i].name, k_obs[k].name)) {
                if (!ae_flicker_str_eq(doc->values[i].unit, k_obs[k].unit)) {
                    ae_flicker_fmt(reason, cap, "observation_unit_mismatch:%s:expected=%s:got=%s", k_obs[k].name,
                                 k_obs[k].unit, doc->values[i].unit);
                    return false;
                }
                idx[k] = (int)i;
                break;
            }
        }
        if (idx[k] < 0) {
            ae_flicker_fmt(reason, cap, "missing_observation_column:%s", k_obs[k].name);
            return false;
        }
    }
    return true;
}

static bool ae_flicker_read_obs(const isp_eval_trace_frame *f, int idx, int obs_id, double min_value,
                              double max_value, double *out, char *reason, size_t cap)
{
    double v;

    if (idx < 0 || idx >= (int)ISP_EVAL_TRACE_MAX_VALUES) {
        ae_flicker_fmt(reason, cap, "missing_observation_column:%s", k_obs[obs_id].name);
        return false;
    }
    if (!f->value_valid[idx]) {
        ae_flicker_fmt(reason, cap, "missing_observation_value:%s:arm=%c:frame_index=%llu", k_obs[obs_id].name, f->arm,
                     (unsigned long long)f->frame_index);
        return false;
    }
    v = f->values[idx];
    if (!ae_flicker_finite(v)) {
        ae_flicker_fmt(reason, cap, "non_finite_observation:%s:arm=%c:frame_index=%llu", k_obs[obs_id].name, f->arm,
                     (unsigned long long)f->frame_index);
        return false;
    }
    if (v < min_value || v > max_value) {
        ae_flicker_fmt(reason, cap, "observation_out_of_range:%s:arm=%c:frame_index=%llu:value=%.6g", k_obs[obs_id].name,
                     f->arm, (unsigned long long)f->frame_index, v);
        return false;
    }
    *out = v;
    return true;
}

enum ae_flicker_change {
    AE_FLICKER_CHANGE_NONE = 0,
    AE_FLICKER_CHANGE_IMPROVED = 1,
    AE_FLICKER_CHANGE_WORSE = 2
};

static enum ae_flicker_change ae_flicker_classify_lower(double a, double b, double min_abs, double min_rel)
{
    double gain = a - b;
    double loss = b - a;

    if (gain >= min_abs - AE_FLICKER_EPS && (a <= 1e-12 ? false : gain / a >= min_rel - AE_FLICKER_EPS)) {
        return AE_FLICKER_CHANGE_IMPROVED;
    }
    if (loss >= min_abs - AE_FLICKER_EPS && (a <= 1e-12 ? true : loss / a >= min_rel - AE_FLICKER_EPS)) {
        return AE_FLICKER_CHANGE_WORSE;
    }
    return AE_FLICKER_CHANGE_NONE;
}

static void ae_flicker_evaluate_hardware(const isp_eval_trace_document *doc, const isp_eval_trace_event *ev,
                                       const char *event_detail, const ae_flicker_align *al,
                                       const ae_flicker_exec *ex, isp_eval_trace_result *out)
{
    if (!ae_flicker_str_eq(doc->provenance, "device_record")) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "provenance_not_device_record:%s", doc->provenance);
        return;
    }
    if (ev == NULL) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_flicker_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), event_detail);
        return;
    }
    if (al->anchor_post == 0u || al->post_pairs == 0u) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "event_not_aligned:event=%s:time_ms=%.6g:tolerance_ms=%.0f", ev->id, ev->time_ms,
                     (double)doc->sync_tolerance_ms);
        return;
    }
    switch (ex->state) {
    case AE_FLICKER_EXEC_OK:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
        ae_flicker_copy(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                      "hardware_execution_confirmed:readback_applied_effective_ok");
        break;
    case AE_FLICKER_EXEC_MISSING:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "missing_execution_evidence:%s", ex->reason);
        break;
    case AE_FLICKER_EXEC_NOT_EFFECTIVE:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "execution_not_confirmed:%s", ex->reason);
        break;
    case AE_FLICKER_EXEC_CONTRADICTED:
    default:
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        ae_flicker_fmt(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
                     "execution_contradicted:%s", ex->reason);
        break;
    }
}

typedef struct ae_flicker_accum {
    double band_sum;
    double band_min;
    double band_max;
    bool have_band;
    double stripe_sum;
    double latency_sum;
    double under_sum;
} ae_flicker_accum;

static void ae_flicker_accum_add(ae_flicker_accum *acc, double band, double stripe, double latency,
                                 double underexposure)
{
    acc->band_sum += band;
    if (!acc->have_band) {
        acc->band_min = band;
        acc->band_max = band;
        acc->have_band = true;
    } else {
        if (band < acc->band_min) {
            acc->band_min = band;
        }
        if (band > acc->band_max) {
            acc->band_max = band;
        }
    }
    acc->stripe_sum += stripe;
    acc->latency_sum += latency;
    acc->under_sum += underexposure;
}

isp_eval_status isp_eval_trace_eval_ae_flicker(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                               isp_eval_error *err)
{
    char reason[ISP_EVAL_REASON_MAX];
    char event_detail[ISP_EVAL_REASON_MAX];
    const isp_eval_trace_event *ev;
    ae_flicker_align al;
    ae_flicker_exec ex;
    isp_eval_status status;
    double tol;
    double frequency_hz = 0.0;
    int obs_idx[OBS_COUNT];
    size_t ca;
    size_t cb;
    const isp_eval_trace_frame *fa;
    const isp_eval_trace_frame *fb;
    bool ha;
    bool hb;
    size_t n = 0u;
    ae_flicker_accum acc_a;
    ae_flicker_accum acc_b;
    double mean_band_a;
    double mean_band_b;
    double amp_a;
    double amp_b;
    double lat_a;
    double lat_b;
    double under_a;
    double under_b;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_AE_FLICKER);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }
    status = ae_flicker_init_metrics(out, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    reason[0] = '\0';
    if (!ae_flicker_validate_document(document, reason, sizeof(reason))) {
        ae_flicker_finish_format_invalid(out, reason);
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    ae_flicker_copy(out->log_format_reason, sizeof(out->log_format_reason), "format_ok:trace_schema=1");

    event_detail[0] = '\0';
    ev = ae_flicker_select_event(document, event_detail, sizeof(event_detail));
    tol = (double)document->sync_tolerance_ms;
    memset(&al, 0, sizeof(al));
    memset(&ex, 0, sizeof(ex));
    if (ev != NULL) {
        ae_flicker_scan_alignment(document, ev, tol, &al);
        ae_flicker_check_execution(document, ev, tol, &ex);
    }
    ae_flicker_evaluate_hardware(document, ev, event_detail, &al, &ex, out);

    if (ev == NULL) {
        ae_flicker_fail_controlled(out, event_detail);
        return ISP_EVAL_OK;
    }
    if (al.anchor_post == 0u) {
        ae_flicker_fmt(reason, sizeof(reason),
                       "event_not_aligned:event=%s:time_ms=%.6g:tolerance_ms=%.0f", ev->id, ev->time_ms, tol);
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (al.post_pairs < (size_t)AE_FLICKER_MIN_POST_PAIRS) {
        ae_flicker_fmt(reason, sizeof(reason), "short_sequence:post_pairs=%llu:min=%u",
                       (unsigned long long)al.post_pairs, AE_FLICKER_MIN_POST_PAIRS);
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_flicker_check_flicker_reference(document, ev, tol, &frequency_hz, reason, sizeof(reason))) {
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    {
        double span_ms = al.last_post_time - al.first_post_time;
        double required_ms = AE_FLICKER_MIN_COVERAGE_PERIODS * 1000.0 / frequency_hz;

        if (!ae_flicker_finite(span_ms) || !ae_flicker_finite(required_ms) || span_ms < required_ms - AE_FLICKER_EPS) {
            ae_flicker_fmt(reason, sizeof(reason),
                           "insufficient_illumination_coverage:span_ms=%.6g:required_ms=%.6g:frequency_hz=%.6g",
                           span_ms, required_ms, frequency_hz);
            ae_flicker_fail_controlled(out, reason);
            return ISP_EVAL_OK;
        }
    }
    if (!ae_flicker_check_frame_references(document, reason, sizeof(reason))) {
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_flicker_check_missing_fields(document, reason, sizeof(reason))) {
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (ex.state != AE_FLICKER_EXEC_OK) {
        ae_flicker_fmt(reason, sizeof(reason), "execution_evidence_%s:%s",
                       ex.state == AE_FLICKER_EXEC_MISSING
                           ? "missing"
                           : (ex.state == AE_FLICKER_EXEC_NOT_EFFECTIVE ? "not_effective" : "contradicted"),
                       ex.reason);
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!ae_flicker_resolve_observations(document, obs_idx, reason, sizeof(reason))) {
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }

    memset(&acc_a, 0, sizeof(acc_a));
    memset(&acc_b, 0, sizeof(acc_b));
    ca = 0u;
    cb = 0u;
    fa = NULL;
    fb = NULL;
    ha = ae_flicker_next_frame(document, 'A', &ca, &fa);
    hb = ae_flicker_next_frame(document, 'B', &cb, &fb);
    while (ha && hb) {
        double ta = fa->time_ms;
        double tb = fb->time_ms;

        if (ae_flicker_abs(ta - tb) <= tol + AE_FLICKER_EPS) {
            double tp = 0.5 * (ta + tb);

            if (tp >= ev->time_ms - AE_FLICKER_EPS) {
                double band_a;
                double stripe_a;
                double lat_a_frame;
                double under_a_frame;
                double band_b;
                double stripe_b;
                double lat_b_frame;
                double under_b_frame;

                if (!ae_flicker_read_obs(fa, obs_idx[OBS_BAND_LUMA], OBS_BAND_LUMA, 0.0, 255.0, &band_a, reason,
                                         sizeof(reason)) ||
                    !ae_flicker_read_obs(fa, obs_idx[OBS_STRIPE_DELTA], OBS_STRIPE_DELTA, 0.0, 255.0, &stripe_a,
                                         reason, sizeof(reason)) ||
                    !ae_flicker_read_obs(fa, obs_idx[OBS_UPDATE_LATENCY_MS], OBS_UPDATE_LATENCY_MS, 0.0, DBL_MAX,
                                         &lat_a_frame, reason, sizeof(reason)) ||
                    !ae_flicker_read_obs(fa, obs_idx[OBS_UNDEREXPOSURE_PCT], OBS_UNDEREXPOSURE_PCT, 0.0, 100.0,
                                         &under_a_frame, reason, sizeof(reason)) ||
                    !ae_flicker_read_obs(fb, obs_idx[OBS_BAND_LUMA], OBS_BAND_LUMA, 0.0, 255.0, &band_b, reason,
                                         sizeof(reason)) ||
                    !ae_flicker_read_obs(fb, obs_idx[OBS_STRIPE_DELTA], OBS_STRIPE_DELTA, 0.0, 255.0, &stripe_b,
                                         reason, sizeof(reason)) ||
                    !ae_flicker_read_obs(fb, obs_idx[OBS_UPDATE_LATENCY_MS], OBS_UPDATE_LATENCY_MS, 0.0, DBL_MAX,
                                         &lat_b_frame, reason, sizeof(reason)) ||
                    !ae_flicker_read_obs(fb, obs_idx[OBS_UNDEREXPOSURE_PCT], OBS_UNDEREXPOSURE_PCT, 0.0, 100.0,
                                         &under_b_frame, reason, sizeof(reason))) {
                    ae_flicker_fail_controlled(out, reason);
                    return ISP_EVAL_OK;
                }
                ae_flicker_accum_add(&acc_a, band_a, stripe_a, lat_a_frame, under_a_frame);
                ae_flicker_accum_add(&acc_b, band_b, stripe_b, lat_b_frame, under_b_frame);
                ++n;
            }
            ha = ae_flicker_next_frame(document, 'A', &ca, &fa);
            hb = ae_flicker_next_frame(document, 'B', &cb, &fb);
        } else if (ta < tb) {
            ha = ae_flicker_next_frame(document, 'A', &ca, &fa);
        } else {
            hb = ae_flicker_next_frame(document, 'B', &cb, &fb);
        }
    }
    if (n < (size_t)AE_FLICKER_MIN_POST_PAIRS) {
        ae_flicker_fmt(reason, sizeof(reason), "short_sequence:observed_pairs=%llu:min=%u", (unsigned long long)n,
                       AE_FLICKER_MIN_POST_PAIRS);
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    if (!acc_a.have_band || !acc_b.have_band) {
        ae_flicker_fail_controlled(out, "missing_observation_value:ae_flicker_band_luma");
        return ISP_EVAL_OK;
    }
    mean_band_a = acc_a.band_sum / (double)n;
    mean_band_b = acc_b.band_sum / (double)n;
    lat_a = acc_a.latency_sum / (double)n;
    lat_b = acc_b.latency_sum / (double)n;
    under_a = acc_a.under_sum / (double)n;
    under_b = acc_b.under_sum / (double)n;
    if (!ae_flicker_finite(mean_band_a) || !ae_flicker_finite(mean_band_b) || !ae_flicker_finite(lat_a) ||
        !ae_flicker_finite(lat_b) || !ae_flicker_finite(under_a) || !ae_flicker_finite(under_b)) {
        ae_flicker_fail_controlled(out, "non_finite_metric:observation_aggregation_overflow");
        return ISP_EVAL_OK;
    }
    if (mean_band_a < AE_FLICKER_MIN_MEAN_BAND_LUMA - AE_FLICKER_EPS ||
        mean_band_b < AE_FLICKER_MIN_MEAN_BAND_LUMA - AE_FLICKER_EPS) {
        ae_flicker_fmt(reason, sizeof(reason),
                       "degenerate_flicker_band:arm=%c:mean_band_luma=%.6g:min=%.3g",
                       mean_band_a < AE_FLICKER_MIN_MEAN_BAND_LUMA - AE_FLICKER_EPS ? 'A' : 'B',
                       mean_band_a < AE_FLICKER_MIN_MEAN_BAND_LUMA - AE_FLICKER_EPS ? mean_band_a : mean_band_b,
                       AE_FLICKER_MIN_MEAN_BAND_LUMA);
        ae_flicker_fail_controlled(out, reason);
        return ISP_EVAL_OK;
    }
    {
        double temporal_a = (acc_a.band_max - acc_a.band_min) / mean_band_a * 100.0;
        double temporal_b = (acc_b.band_max - acc_b.band_min) / mean_band_b * 100.0;
        double stripe_a = (acc_a.stripe_sum / (double)n) / mean_band_a * 100.0;
        double stripe_b = (acc_b.stripe_sum / (double)n) / mean_band_b * 100.0;

        amp_a = temporal_a > stripe_a ? temporal_a : stripe_a;
        amp_b = temporal_b > stripe_b ? temporal_b : stripe_b;
    }
    if (!ae_flicker_finite(amp_a) || !ae_flicker_finite(amp_b)) {
        ae_flicker_fail_controlled(out, "non_finite_metric:flicker_band_amplitude");
        return ISP_EVAL_OK;
    }

    isp_eval_metric_set_valid(&out->metrics[M_FLICKER_BAND_AMPLITUDE], amp_a, amp_b);
    isp_eval_metric_set_valid(&out->metrics[M_FLICKER_UPDATE_LATENCY_MS], lat_a, lat_b);
    isp_eval_metric_set_valid(&out->metrics[M_UNDEREXPOSURE_PCT], under_a, under_b);

    {
        bool cost_under = (under_b - under_a) >= AE_FLICKER_UNDEREXPOSURE_COST_PP - AE_FLICKER_EPS;
        double drop_abs = mean_band_a - mean_band_b;
        double drop_rel = (mean_band_a - mean_band_b) / mean_band_a;
        bool cost_band_drop =
            drop_abs >= AE_FLICKER_BAND_DROP_ABS - AE_FLICKER_EPS && drop_rel >= AE_FLICKER_BAND_DROP_REL - AE_FLICKER_EPS;

        if (cost_under || cost_band_drop) {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_COST;
            ae_flicker_fmt(out->side_effect_note, sizeof(out->side_effect_note),
                           "guard_cost:underexposure_pct=%.3f->%.3f:delta=%.3fpp:under_cost=%d;"
                           "band_luma=%.3f->%.3f:drop=%.3f:drop_cost=%d",
                           under_a, under_b, under_b - under_a, cost_under ? 1 : 0, mean_band_a, mean_band_b,
                           drop_abs, cost_band_drop ? 1 : 0);
        } else {
            out->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
            ae_flicker_fmt(out->side_effect_note, sizeof(out->side_effect_note),
                           "guard_clean:underexposure_pct=%.3f->%.3f:delta=%.3fpp;band_luma=%.3f->%.3f",
                           under_a, under_b, under_b - under_a, mean_band_a, mean_band_b);
        }
    }

    {
        enum ae_flicker_change c_amp =
            ae_flicker_classify_lower(amp_a, amp_b, AE_FLICKER_AMPLITUDE_MIN_ABS, AE_FLICKER_AMPLITUDE_MIN_REL);
        enum ae_flicker_change c_lat =
            ae_flicker_classify_lower(lat_a, lat_b, AE_FLICKER_LATENCY_MIN_ABS, AE_FLICKER_LATENCY_MIN_REL);

        if (c_amp == AE_FLICKER_CHANGE_WORSE || c_lat == AE_FLICKER_CHANGE_WORSE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            ae_flicker_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                           "target_worse:flicker_band_amplitude=%.3f->%.3f;flicker_update_latency_ms=%.3f->%.3f",
                           amp_a, amp_b, lat_a, lat_b);
        } else if (c_amp == AE_FLICKER_CHANGE_IMPROVED || c_lat == AE_FLICKER_CHANGE_IMPROVED) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
            ae_flicker_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                           "target_improved:flicker_band_amplitude=%.3f->%.3f;flicker_update_latency_ms=%.3f->%.3f",
                           amp_a, amp_b, lat_a, lat_b);
        } else {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            ae_flicker_fmt(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
                           "target_no_significant_change:flicker_band_amplitude=%.3f->%.3f;"
                           "flicker_update_latency_ms=%.3f->%.3f",
                           amp_a, amp_b, lat_a, lat_b);
        }
    }
    return ISP_EVAL_OK;
}
