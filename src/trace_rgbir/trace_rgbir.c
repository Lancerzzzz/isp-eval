/*
 * I07 RGBIR trace evaluator (trace schema 1, pure C11).
 *
 * Scope: capability / hardware-evidence trace for dedicated RGBIR sensors and
 * infrared illumination. This evaluator distinguishes a real RGBIR scene from
 * an ordinary Bayer-only record, checks the independent hardware_spec
 * reference, event-relative-time alignment and readback/applied/effective
 * execution evidence, and quantifies independent observation columns when the
 * trace manifest declares them. It is NOT an ISP and never claims image-quality
 * improvement: controlled_ab is ALWAYS UNVERIFIED (capability_only_unverified),
 * and synthetic_selfcheck records can never be marked as hardware evidence.
 *
 * Definitions, order of evidence checks, thresholds and limits are frozen in
 * docs/trace_rgbir.md. Standard C library only; no heap allocation, no I/O.
 */
#include "isp_eval/trace.h"
#include "isp_eval/error.h"
#include "isp_eval/metric.h"

#include <float.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RGBIR_UNIT_FLAG "flag"

#define RGBIR_METRIC_CAP "ir_capability_flag"
#define RGBIR_METRIC_ILLUM "ir_illumination_readback_flag"
#define RGBIR_METRIC_CONTAM "normal_mode_contamination_flag"

#define RGBIR_MAX_METRICS ((size_t)ISP_EVAL_MAX_METRICS)
#define RGBIR_NUM_REQUIRED 3u
#define RGBIR_NUM_EXTRA_MAX (RGBIR_MAX_METRICS - RGBIR_NUM_REQUIRED)

#define RGBIR_TIME_EPS 1.0e-9
#define RGBIR_VALUE_EPS 1.0e-9

/* ------------------------------------------------------------------------- */
/* Small safe text / numeric helpers                                          */
/* ------------------------------------------------------------------------- */

static bool finite_double(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static double abs_double(double v)
{
    return v < 0.0 ? -v : v;
}

static void set_text(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (dst == NULL || cap == 0u) {
        return;
    }
    if (fmt == NULL) {
        dst[0] = '\0';
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    dst[cap - 1u] = '\0';
}

static void append_text(char *dst, size_t cap, const char *fmt, ...)
{
    size_t used;
    va_list ap;

    if (dst == NULL || cap == 0u || fmt == NULL) {
        return;
    }
    used = strlen(dst);
    if (used + 1u >= cap) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(dst + used, cap - used, fmt, ap);
    va_end(ap);
    dst[cap - 1u] = '\0';
}

static bool text_terminated(const char *s, size_t cap)
{
    if (s == NULL || cap == 0u) {
        return false;
    }
    return memchr(s, '\0', cap) != NULL;
}

static bool text_has_control(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;

    if (p == NULL) {
        return false;
    }
    for (; *p != '\0'; ++p) {
        if (*p < 0x20u || *p == 0x7fu) {
            return true;
        }
    }
    return false;
}

static const char *find_ci(const char *hay, const char *needle)
{
    size_t nlen;
    const char *p;

    if (hay == NULL || needle == NULL) {
        return NULL;
    }
    nlen = strlen(needle);
    if (nlen == 0u) {
        return hay;
    }
    for (p = hay; *p != '\0'; ++p) {
        size_t i;
        for (i = 0u; i < nlen; ++i) {
            unsigned char a = (unsigned char)p[i];
            unsigned char b = (unsigned char)needle[i];
            if (a == '\0') {
                break;
            }
            if (a >= 'A' && a <= 'Z') {
                a = (unsigned char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z') {
                b = (unsigned char)(b - 'A' + 'a');
            }
            if (a != b) {
                break;
            }
        }
        if (i == nlen) {
            return p;
        }
    }
    return NULL;
}

static bool contains_ci(const char *hay, const char *needle)
{
    return find_ci(hay, needle) != NULL;
}

static bool starts_ci(const char *s, const char *prefix)
{
    size_t i;
    size_t n;

    if (s == NULL || prefix == NULL) {
        return false;
    }
    n = strlen(prefix);
    for (i = 0u; i < n; ++i) {
        unsigned char a = (unsigned char)s[i];
        unsigned char b = (unsigned char)prefix[i];
        if (a == '\0') {
            return false;
        }
        if (a >= 'A' && a <= 'Z') {
            a = (unsigned char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (unsigned char)(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static bool time_close(double a, double b)
{
    double diff;
    double scale;

    if (!finite_double(a) || !finite_double(b)) {
        return false;
    }
    if (a == b) {
        return true;
    }
    diff = abs_double(a - b);
    if (!finite_double(diff)) {
        return false;
    }
    scale = abs_double(a);
    if (abs_double(b) > scale) {
        scale = abs_double(b);
    }
    if (scale < 1.0) {
        scale = 1.0;
    }
    return diff <= 1.0e-9 * scale;
}

static bool within_tolerance(double frame_time, double event_time, uint32_t tolerance_ms)
{
    double diff;

    if (!finite_double(frame_time) || !finite_double(event_time)) {
        return false;
    }
    diff = abs_double(frame_time - event_time);
    if (!finite_double(diff)) {
        return false;
    }
    return diff <= (double)tolerance_ms + RGBIR_TIME_EPS;
}

/* ------------------------------------------------------------------------- */
/* Fixed vocabulary checks                                                    */
/* ------------------------------------------------------------------------- */

static const char *const k_event_kinds[] = {"perturbation", "stimulus", "restore", "settle",
                                            "capability",   "query",    "reference"};

static const char *const k_core_columns[] = {
    "trace_schema",         "frame_index",     "time_ms",          "arm",
    "source",               "device",          "scene",            "config_requested",
    "config_readback",      "config_applied",  "effective",        "readback_ok",
    "stable",               "event_id",        "event_kind",       "event_time_ms",
    "perturbation",         "reference_present", "reference_valid", "reference_independent",
    "reference_missing",    "missing_fields"};

static bool event_kind_valid(const char *kind)
{
    size_t i;

    for (i = 0u; i < sizeof(k_event_kinds) / sizeof(k_event_kinds[0]); ++i) {
        if (strcmp(kind, k_event_kinds[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool event_arm_valid(const char *arm)
{
    return strcmp(arm, "A") == 0 || strcmp(arm, "B") == 0 || strcmp(arm, "both") == 0 ||
           strcmp(arm, "none") == 0;
}

static bool tri_state_valid(isp_eval_trace_tri_state state)
{
    return state == ISP_EVAL_TRACE_TRI_UNKNOWN || state == ISP_EVAL_TRACE_TRI_YES ||
           state == ISP_EVAL_TRACE_TRI_NO;
}

static bool is_core_column_name(const char *name)
{
    size_t i;

    for (i = 0u; i < sizeof(k_core_columns) / sizeof(k_core_columns[0]); ++i) {
        if (strcmp(name, k_core_columns[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* log_format validation (document-level, parseable semantic violations)      */
/* ------------------------------------------------------------------------- */

static bool validate_document_format(const isp_eval_trace_document *doc, isp_eval_trace_result *out)
{
    size_t i;
    size_t j;
    bool prev_valid_a = false;
    bool prev_valid_b = false;
    double prev_time_a = 0.0;
    double prev_time_b = 0.0;

#define FAIL_FMT(...)                                                                                \
    do {                                                                                             \
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;                                             \
        set_text(out->log_format_reason, sizeof(out->log_format_reason), __VA_ARGS__);               \
        return false;                                                                                \
    } while (0)

#define REQUIRE_TERMINATED(buf, label)                                                               \
    do {                                                                                             \
        if (!text_terminated((buf), sizeof(buf))) {                                                  \
            FAIL_FMT("unterminated_string:%s", (label));                                             \
        }                                                                                            \
    } while (0)

    if (doc->trace_schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
        FAIL_FMT("unsupported_trace_schema:expected=%u:got=%u", (unsigned int)ISP_EVAL_TRACE_SCHEMA_VERSION,
                 (unsigned int)doc->trace_schema);
    }
    if (doc->module != ISP_EVAL_TRACE_MODULE_RGBIR) {
        FAIL_FMT("module_mismatch:expected=rgbir:got=%s", isp_eval_trace_module_name(doc->module));
    }
    if (doc->event_count > (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
        FAIL_FMT("too_many_events:max=%u:got=%lu", (unsigned int)ISP_EVAL_TRACE_MAX_EVENTS,
                 (unsigned long)doc->event_count);
    }
    if (doc->reference_count > (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
        FAIL_FMT("too_many_references:max=%u:got=%lu", (unsigned int)ISP_EVAL_TRACE_MAX_REFERENCES,
                 (unsigned long)doc->reference_count);
    }
    if (doc->value_count > (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        FAIL_FMT("too_many_value_columns:max=%u:got=%lu", (unsigned int)ISP_EVAL_TRACE_MAX_VALUES,
                 (unsigned long)doc->value_count);
    }
    if (doc->frame_count > 0u && doc->frames == NULL) {
        FAIL_FMT("missing_frame_rows");
    }

    REQUIRE_TERMINATED(doc->trace_id, "trace_id");
    REQUIRE_TERMINATED(doc->source, "source");
    REQUIRE_TERMINATED(doc->device, "device");
    REQUIRE_TERMINATED(doc->scene, "scene");
    REQUIRE_TERMINATED(doc->provenance, "provenance");
    REQUIRE_TERMINATED(doc->time_basis, "time_basis");
    REQUIRE_TERMINATED(doc->frames_csv, "frames_csv");
    REQUIRE_TERMINATED(doc->description, "description");
    REQUIRE_TERMINATED(doc->arm_a.config_requested, "arm_a.config_requested");
    REQUIRE_TERMINATED(doc->arm_a.config_readback, "arm_a.config_readback");
    REQUIRE_TERMINATED(doc->arm_a.config_applied, "arm_a.config_applied");
    REQUIRE_TERMINATED(doc->arm_b.config_requested, "arm_b.config_requested");
    REQUIRE_TERMINATED(doc->arm_b.config_readback, "arm_b.config_readback");
    REQUIRE_TERMINATED(doc->arm_b.config_applied, "arm_b.config_applied");

    if (doc->trace_id[0] == '\0') {
        FAIL_FMT("missing_metadata:trace_id");
    }
    if (doc->source[0] == '\0') {
        FAIL_FMT("missing_metadata:source");
    }
    if (doc->device[0] == '\0') {
        FAIL_FMT("missing_metadata:device");
    }
    if (doc->scene[0] == '\0') {
        FAIL_FMT("missing_metadata:scene");
    }
    if (doc->provenance[0] == '\0') {
        FAIL_FMT("missing_metadata:provenance");
    }
    if (doc->time_basis[0] == '\0') {
        FAIL_FMT("missing_metadata:time_basis");
    }
    if (doc->frames_csv[0] == '\0') {
        FAIL_FMT("missing_metadata:frames_csv");
    }
    if (text_has_control(doc->trace_id) || text_has_control(doc->source) || text_has_control(doc->device) ||
        text_has_control(doc->scene) || text_has_control(doc->provenance) || text_has_control(doc->time_basis) ||
        text_has_control(doc->frames_csv)) {
        FAIL_FMT("control_character_in_metadata");
    }
    if (strcmp(doc->time_basis, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
        FAIL_FMT("unsupported_time_basis:%s", doc->time_basis);
    }

    if (doc->arm_a.config_requested[0] == '\0' || doc->arm_a.config_readback[0] == '\0' ||
        doc->arm_a.config_applied[0] == '\0') {
        FAIL_FMT("missing_arm_config:arm_a");
    }
    if (doc->arm_b.config_requested[0] == '\0' || doc->arm_b.config_readback[0] == '\0' ||
        doc->arm_b.config_applied[0] == '\0') {
        FAIL_FMT("missing_arm_config:arm_b");
    }
    if (!tri_state_valid(doc->arm_a.effective)) {
        FAIL_FMT("invalid_arm_tri_state:arm_a:effective");
    }
    if (!tri_state_valid(doc->arm_a.readback_ok)) {
        FAIL_FMT("invalid_arm_tri_state:arm_a:readback_ok");
    }
    if (!tri_state_valid(doc->arm_b.effective)) {
        FAIL_FMT("invalid_arm_tri_state:arm_b:effective");
    }
    if (!tri_state_valid(doc->arm_b.readback_ok)) {
        FAIL_FMT("invalid_arm_tri_state:arm_b:readback_ok");
    }

    if (doc->event_count == 0u) {
        FAIL_FMT("missing_events");
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];

        REQUIRE_TERMINATED(ev->id, "event.id");
        REQUIRE_TERMINATED(ev->kind, "event.kind");
        REQUIRE_TERMINATED(ev->arm, "event.arm");
        REQUIRE_TERMINATED(ev->description, "event.description");
        if (ev->id[0] == '\0') {
            FAIL_FMT("missing_event_id:index=%lu", (unsigned long)i);
        }
        if (text_has_control(ev->id) || text_has_control(ev->kind) || text_has_control(ev->arm)) {
            FAIL_FMT("control_character_in_event:%s", ev->id);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->events[j].id, ev->id) == 0) {
                FAIL_FMT("duplicate_event_id:%s", ev->id);
            }
        }
        if (ev->kind[0] == '\0' || !event_kind_valid(ev->kind)) {
            FAIL_FMT("invalid_event_kind:%s:%s", ev->id, ev->kind);
        }
        if (!ev->time_valid) {
            FAIL_FMT("event_time_missing:%s", ev->id);
        }
        if (!finite_double(ev->time_ms)) {
            FAIL_FMT("event_time_invalid:%s", ev->id);
        }
        if (!event_arm_valid(ev->arm)) {
            FAIL_FMT("invalid_event_arm:%s:%s", ev->id, ev->arm);
        }
    }

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];

        REQUIRE_TERMINATED(ref->name, "reference.name");
        REQUIRE_TERMINATED(ref->kind, "reference.kind");
        REQUIRE_TERMINATED(ref->source, "reference.source");
        REQUIRE_TERMINATED(ref->expected, "reference.expected");
        REQUIRE_TERMINATED(ref->unit, "reference.unit");
        REQUIRE_TERMINATED(ref->missing_reason, "reference.missing_reason");
        if (ref->name[0] == '\0') {
            FAIL_FMT("missing_reference_name:index=%lu", (unsigned long)i);
        }
        if (ref->kind[0] == '\0') {
            FAIL_FMT("missing_reference_kind:%s", ref->name);
        }
        if (text_has_control(ref->name) || text_has_control(ref->kind)) {
            FAIL_FMT("control_character_in_reference:%s", ref->name);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->references[j].name, ref->name) == 0) {
                FAIL_FMT("duplicate_reference_name:%s", ref->name);
            }
        }
        if (!tri_state_valid(ref->present) || ref->present == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            FAIL_FMT("invalid_reference_present:%s", ref->name);
        }
        if (!tri_state_valid(ref->valid)) {
            FAIL_FMT("invalid_reference_valid:%s", ref->name);
        }
        if (!tri_state_valid(ref->independent)) {
            FAIL_FMT("invalid_reference_independent:%s", ref->name);
        }
        if (ref->present == ISP_EVAL_TRACE_TRI_YES && ref->source[0] == '\0') {
            FAIL_FMT("missing_reference_source:%s", ref->name);
        }
        if ((ref->present != ISP_EVAL_TRACE_TRI_YES || ref->valid != ISP_EVAL_TRACE_TRI_YES) &&
            ref->missing_reason[0] == '\0') {
            FAIL_FMT("reference_missing_reason_required:%s", ref->name);
        }
        if (ref->has_value) {
            if (!finite_double(ref->value)) {
                FAIL_FMT("reference_value_invalid:%s", ref->name);
            }
            if (ref->unit[0] == '\0') {
                FAIL_FMT("reference_unit_missing:%s", ref->name);
            }
        }
        if (ref->has_time_ms && !finite_double(ref->time_ms)) {
            FAIL_FMT("reference_time_invalid:%s", ref->name);
        }
    }

    for (i = 0u; i < doc->value_count; ++i) {
        const isp_eval_trace_value_def *vd = &doc->values[i];

        REQUIRE_TERMINATED(vd->name, "value.name");
        REQUIRE_TERMINATED(vd->unit, "value.unit");
        if (vd->name[0] == '\0') {
            FAIL_FMT("missing_value_name:index=%lu", (unsigned long)i);
        }
        if (vd->unit[0] == '\0') {
            FAIL_FMT("missing_value_unit:%s", vd->name);
        }
        if (is_core_column_name(vd->name)) {
            FAIL_FMT("value_column_overrides_core:%s", vd->name);
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(doc->values[j].name, vd->name) == 0) {
                FAIL_FMT("duplicate_value_column:%s", vd->name);
            }
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *fr = &doc->frames[i];
        size_t k;
        bool *prev_valid;
        double *prev_time;

        REQUIRE_TERMINATED(fr->source, "frame.source");
        REQUIRE_TERMINATED(fr->device, "frame.device");
        REQUIRE_TERMINATED(fr->scene, "frame.scene");
        REQUIRE_TERMINATED(fr->config_requested, "frame.config_requested");
        REQUIRE_TERMINATED(fr->config_readback, "frame.config_readback");
        REQUIRE_TERMINATED(fr->config_applied, "frame.config_applied");
        REQUIRE_TERMINATED(fr->event_id, "frame.event_id");
        REQUIRE_TERMINATED(fr->event_kind, "frame.event_kind");
        REQUIRE_TERMINATED(fr->reference_missing, "frame.reference_missing");
        REQUIRE_TERMINATED(fr->missing_fields, "frame.missing_fields");

        if (fr->arm != 'A' && fr->arm != 'B') {
            FAIL_FMT("invalid_frame_arm:frame=%lu:arm=%d", (unsigned long)i, (int)(unsigned char)fr->arm);
        }
        if (fr->source[0] == '\0' || strcmp(fr->source, doc->source) != 0) {
            FAIL_FMT("frame_metadata_mismatch:frame=%lu:field=source", (unsigned long)i);
        }
        if (fr->device[0] == '\0' || strcmp(fr->device, doc->device) != 0) {
            FAIL_FMT("frame_metadata_mismatch:frame=%lu:field=device", (unsigned long)i);
        }
        if (fr->scene[0] == '\0' || strcmp(fr->scene, doc->scene) != 0) {
            FAIL_FMT("frame_metadata_mismatch:frame=%lu:field=scene", (unsigned long)i);
        }
        if (fr->config_requested[0] == '\0' || fr->config_readback[0] == '\0' || fr->config_applied[0] == '\0') {
            FAIL_FMT("empty_frame_config:frame=%lu", (unsigned long)i);
        }
        if (!tri_state_valid(fr->effective)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=effective", (unsigned long)i);
        }
        if (!tri_state_valid(fr->readback_ok)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=readback_ok", (unsigned long)i);
        }
        if (!tri_state_valid(fr->stable)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=stable", (unsigned long)i);
        }
        if (!tri_state_valid(fr->perturbation)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=perturbation", (unsigned long)i);
        }
        if (!tri_state_valid(fr->reference_present)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=reference_present", (unsigned long)i);
        }
        if (!tri_state_valid(fr->reference_valid)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=reference_valid", (unsigned long)i);
        }
        if (!tri_state_valid(fr->reference_independent)) {
            FAIL_FMT("invalid_frame_tri_state:frame=%lu:field=reference_independent", (unsigned long)i);
        }
        if (!fr->time_valid) {
            FAIL_FMT("frame_time_missing:frame=%lu", (unsigned long)i);
        }
        if (!finite_double(fr->time_ms)) {
            FAIL_FMT("frame_time_invalid:frame=%lu", (unsigned long)i);
        }
        prev_valid = (fr->arm == 'A') ? &prev_valid_a : &prev_valid_b;
        prev_time = (fr->arm == 'A') ? &prev_time_a : &prev_time_b;
        if (*prev_valid && fr->time_ms < *prev_time) {
            FAIL_FMT("frame_time_regression:arm=%c:frame=%lu", fr->arm, (unsigned long)i);
        }
        *prev_valid = true;
        *prev_time = fr->time_ms;
        for (j = 0u; j < i; ++j) {
            if (doc->frames[j].arm == fr->arm && doc->frames[j].frame_index == fr->frame_index) {
                FAIL_FMT("duplicate_frame_key:arm=%c:frame_index=%llu", fr->arm,
                         (unsigned long long)fr->frame_index);
            }
        }

        if (fr->event_id[0] != '\0') {
            bool found = false;
            const isp_eval_trace_event *ev = NULL;

            for (j = 0u; j < doc->event_count; ++j) {
                if (strcmp(doc->events[j].id, fr->event_id) == 0) {
                    found = true;
                    ev = &doc->events[j];
                    break;
                }
            }
            if (!found || ev == NULL) {
                FAIL_FMT("unknown_event_id:%s:frame=%lu", fr->event_id, (unsigned long)i);
            }
            if (fr->event_kind[0] != '\0' && strcmp(fr->event_kind, ev->kind) != 0) {
                FAIL_FMT("event_kind_mismatch:frame=%lu:event=%s", (unsigned long)i, fr->event_id);
            }
            if (fr->event_time_valid) {
                if (!finite_double(fr->event_time_ms)) {
                    FAIL_FMT("event_time_invalid:frame=%lu", (unsigned long)i);
                }
                if (!time_close(fr->event_time_ms, ev->time_ms)) {
                    FAIL_FMT("event_time_mismatch:frame=%lu:event=%s", (unsigned long)i, fr->event_id);
                }
            }
        } else {
            if (fr->event_time_valid && !finite_double(fr->event_time_ms)) {
                FAIL_FMT("event_time_invalid:frame=%lu", (unsigned long)i);
            }
            if (fr->event_kind[0] != '\0' || fr->event_time_valid) {
                bool matched = false;
                bool kind_matched = fr->event_kind[0] == '\0';
                for (j = 0u; j < doc->event_count; ++j) {
                    const isp_eval_trace_event *ev = &doc->events[j];
                    bool kind_ok = (fr->event_kind[0] == '\0') || strcmp(fr->event_kind, ev->kind) == 0;
                    bool time_ok = !fr->event_time_valid || time_close(fr->event_time_ms, ev->time_ms);
                    if (kind_ok) {
                        kind_matched = true;
                    }
                    if (kind_ok && time_ok) {
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    if (!kind_matched) {
                        FAIL_FMT("unknown_event_kind:%s:frame=%lu", fr->event_kind, (unsigned long)i);
                    }
                    FAIL_FMT("event_time_mismatch:frame=%lu", (unsigned long)i);
                }
            }
        }

        for (k = 0u; k < doc->value_count; ++k) {
            if (fr->value_valid[k] && !finite_double(fr->values[k])) {
                FAIL_FMT("non_finite_value:%s:frame=%lu", doc->values[k].name, (unsigned long)i);
            }
        }
    }

#undef REQUIRE_TERMINATED
#undef FAIL_FMT
    return true;
}

/* ------------------------------------------------------------------------- */
/* Reference lookup                                                           */
/* ------------------------------------------------------------------------- */

static int find_hardware_spec_ref(const isp_eval_trace_document *doc)
{
    int by_name = -1;
    int by_kind = -1;
    size_t i;

    for (i = 0u; i < doc->reference_count; ++i) {
        const isp_eval_trace_reference *ref = &doc->references[i];
        if (by_name < 0 && strcmp(ref->name, "hardware_spec") == 0) {
            by_name = (int)i;
        }
        if (by_kind < 0 && strcmp(ref->kind, "hardware_spec") == 0) {
            by_kind = (int)i;
        }
    }
    return by_name >= 0 ? by_name : by_kind;
}

static int spec_capability_flag(const isp_eval_trace_reference *ref)
{
    if (ref == NULL || !ref->has_value || strcmp(ref->unit, RGBIR_UNIT_FLAG) != 0) {
        return -1;
    }
    if (!finite_double(ref->value)) {
        return -1;
    }
    if (ref->value == 0.0) {
        return 0;
    }
    if (ref->value == 1.0) {
        return 1;
    }
    return -2; /* explicit flag unit with non-boolean value */
}

/* ------------------------------------------------------------------------- */
/* Metric extraction                                                          */
/* ------------------------------------------------------------------------- */

static int find_value_column(const isp_eval_trace_document *doc, const char *const *names, size_t name_count)
{
    size_t i;
    size_t n;

    for (n = 0u; n < name_count; ++n) {
        for (i = 0u; i < doc->value_count; ++i) {
            if (strcmp(doc->values[i].name, names[n]) == 0) {
                return (int)i;
            }
        }
    }
    return -1;
}

static const char *const k_cap_names[] = {"ir_capability_flag", "ir_capability", "rgbir_capability_flag",
                                          "rgbir_capability"};
static const char *const k_illum_names[] = {"ir_illumination_readback_flag", "ir_illumination_flag",
                                            "ir_illumination_readback", "ir_illumination"};
static const char *const k_contam_names[] = {"normal_mode_contamination_flag", "normal_mode_contamination",
                                             "ir_contamination_flag", "ir_contamination"};

static bool extract_flag_column(const isp_eval_trace_document *doc, int col, const char *metric_name, double *a_out,
                                double *b_out, char *reason, size_t reason_cap)
{
    bool seen[2] = {false, false};
    double value[2] = {0.0, 0.0};
    size_t i;
    const char *col_name;
    char bad_arm = '\0';

    if (col < 0 || (size_t)col >= doc->value_count) {
        set_text(reason, reason_cap, "missing_value:%s", metric_name);
        return false;
    }
    col_name = doc->values[col].name;
    if (strcmp(doc->values[col].unit, RGBIR_UNIT_FLAG) != 0) {
        set_text(reason, reason_cap, "unit_mismatch:%s:expected=flag:got=%s", col_name, doc->values[col].unit);
        return false;
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *fr = &doc->frames[i];
        int arm;
        double v;

        if (fr->arm != 'A' && fr->arm != 'B') {
            continue;
        }
        if (fr->missing_fields[0] != '\0') {
            continue;
        }
        if (!fr->value_valid[col]) {
            continue;
        }
        arm = (fr->arm == 'A') ? 0 : 1;
        v = fr->values[col];
        if (!finite_double(v)) {
            set_text(reason, reason_cap, "non_finite_value:%s:arm=%c", col_name, fr->arm);
            return false;
        }
        if (v != 0.0 && v != 1.0) {
            set_text(reason, reason_cap, "invalid_flag_value:%s:arm=%c:value=%.6g", col_name, fr->arm, v);
            return false;
        }
        if (seen[arm] && value[arm] != v) {
            set_text(reason, reason_cap, "inconsistent_flag_values:%s:arm=%c", col_name, fr->arm);
            return false;
        }
        if (!seen[arm]) {
            seen[arm] = true;
            value[arm] = v;
        }
    }
    if (!seen[0]) {
        bad_arm = 'A';
    } else if (!seen[1]) {
        bad_arm = 'B';
    }
    if (bad_arm != '\0') {
        bool saw_missing_fields = false;
        for (i = 0u; i < doc->frame_count; ++i) {
            const isp_eval_trace_frame *fr = &doc->frames[i];
            if (fr->arm == bad_arm && fr->missing_fields[0] != '\0') {
                saw_missing_fields = true;
                break;
            }
        }
        if (saw_missing_fields) {
            set_text(reason, reason_cap, "missing_fields:%s:arm=%c", col_name, bad_arm);
        } else {
            set_text(reason, reason_cap, "missing_value:%s:arm=%c", col_name, bad_arm);
        }
        return false;
    }
    *a_out = value[0];
    *b_out = value[1];
    return true;
}

static bool extract_numeric_column(const isp_eval_trace_document *doc, int col, const char *metric_name,
                                   double *a_out, double *b_out, char *reason, size_t reason_cap)
{
    double mean[2] = {0.0, 0.0};
    unsigned long long count[2] = {0ull, 0ull};
    size_t i;
    const char *col_name;
    int arm;

    if (col < 0 || (size_t)col >= doc->value_count) {
        set_text(reason, reason_cap, "missing_value:%s", metric_name);
        return false;
    }
    col_name = doc->values[col].name;
    if (strcmp(doc->values[col].unit, RGBIR_UNIT_FLAG) == 0) {
        return extract_flag_column(doc, col, metric_name, a_out, b_out, reason, reason_cap);
    }
    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *fr = &doc->frames[i];
        double v;

        if (fr->arm != 'A' && fr->arm != 'B') {
            continue;
        }
        if (fr->missing_fields[0] != '\0') {
            continue;
        }
        if (!fr->value_valid[col]) {
            continue;
        }
        arm = (fr->arm == 'A') ? 0 : 1;
        v = fr->values[col];
        if (!finite_double(v)) {
            set_text(reason, reason_cap, "non_finite_value:%s:arm=%c", col_name, fr->arm);
            return false;
        }
        ++count[arm];
        mean[arm] += (v - mean[arm]) / (double)count[arm];
        if (!finite_double(mean[arm])) {
            set_text(reason, reason_cap, "non_finite_aggregate:%s:arm=%c", col_name, fr->arm);
            return false;
        }
    }
    for (arm = 0; arm < 2; ++arm) {
        if (count[arm] == 0ull) {
            bool saw_missing_fields = false;
            char c = (arm == 0) ? 'A' : 'B';
            for (i = 0u; i < doc->frame_count; ++i) {
                if (doc->frames[i].arm == c && doc->frames[i].missing_fields[0] != '\0') {
                    saw_missing_fields = true;
                    break;
                }
            }
            if (saw_missing_fields) {
                set_text(reason, reason_cap, "missing_fields:%s:arm=%c", col_name, c);
            } else {
                set_text(reason, reason_cap, "missing_value:%s:arm=%c", col_name, c);
            }
            return false;
        }
    }
    if (!finite_double(mean[0]) || !finite_double(mean[1]) || !finite_double(mean[1] - mean[0])) {
        set_text(reason, reason_cap, "numeric_range_overflow:%s", col_name);
        return false;
    }
    *a_out = mean[0];
    *b_out = mean[1];
    return true;
}

/* ------------------------------------------------------------------------- */
/* Extra independent measurement classification                               */
/* ------------------------------------------------------------------------- */

static isp_eval_metric_role classify_extra_role(const char *name)
{
    if (contains_ci(name, "contam") || contains_ci(name, "loss") || contains_ci(name, "noise") ||
        contains_ci(name, "artifact") || contains_ci(name, "cost") || contains_ci(name, "degrade") ||
        contains_ci(name, "drop") || contains_ci(name, "penalty")) {
        return ISP_EVAL_METRIC_ROLE_SIDE_EFFECT;
    }
    if (contains_ci(name, "leak") || contains_ci(name, "cast") || contains_ci(name, "chroma") ||
        contains_ci(name, "benefit") || contains_ci(name, "gain") || contains_ci(name, "improv") ||
        starts_ci(name, "ir_") || contains_ci(name, "infrared")) {
        return ISP_EVAL_METRIC_ROLE_TARGET;
    }
    return ISP_EVAL_METRIC_ROLE_SIDE_EFFECT;
}

static isp_eval_metric_direction classify_extra_direction(const char *name, const char *unit)
{
    if (strcmp(unit, RGBIR_UNIT_FLAG) == 0) {
        return ISP_EVAL_DIR_NONE;
    }
    if (contains_ci(name, "error") || contains_ci(name, "leak") || contains_ci(name, "cast") ||
        contains_ci(name, "loss") || contains_ci(name, "noise") || contains_ci(name, "contam") ||
        contains_ci(name, "artifact") || contains_ci(name, "cost") || contains_ci(name, "degrade") ||
        contains_ci(name, "drop")) {
        return ISP_EVAL_DIR_LOWER_IS_BETTER;
    }
    if (contains_ci(name, "snr") || contains_ci(name, "benefit") || contains_ci(name, "gain") ||
        contains_ci(name, "improv") || contains_ci(name, "preserve") || contains_ci(name, "retain")) {
        return ISP_EVAL_DIR_HIGHER_IS_BETTER;
    }
    return ISP_EVAL_DIR_NONE;
}

static double side_effect_threshold(double a, double b)
{
    double scale = abs_double(a);
    double t;

    if (abs_double(b) > scale) {
        scale = abs_double(b);
    }
    t = 0.01 * scale;
    return t > 1.0e-9 ? t : 1.0e-9;
}

/* ------------------------------------------------------------------------- */
/* Hardware evidence evaluation                                               */
/* ------------------------------------------------------------------------- */

static int find_event_index(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool event_arm_compatible(const char *ev_arm, char frame_arm)
{
    if (strcmp(ev_arm, "both") == 0 || strcmp(ev_arm, "none") == 0) {
        return true;
    }
    return ev_arm[0] == frame_arm && ev_arm[1] == '\0';
}

static int frame_aligned_event_index(const isp_eval_trace_document *doc, const isp_eval_trace_frame *fr)
{
    size_t i;

    if (fr->event_id[0] != '\0') {
        int ei = find_event_index(doc, fr->event_id);
        if (ei >= 0) {
            const isp_eval_trace_event *ev = &doc->events[ei];
            if (event_arm_compatible(ev->arm, fr->arm) &&
                within_tolerance(fr->time_ms, ev->time_ms, doc->sync_tolerance_ms)) {
                return ei;
            }
        }
        return -1;
    }
    for (i = 0u; i < doc->event_count; ++i) {
        const isp_eval_trace_event *ev = &doc->events[i];
        if (event_arm_compatible(ev->arm, fr->arm) &&
            within_tolerance(fr->time_ms, ev->time_ms, doc->sync_tolerance_ms)) {
            return (int)i;
        }
    }
    return -1;
}

static void hw_unverified(isp_eval_trace_result *out, const char *fmt, ...)
{
    va_list ap;
    char msg[ISP_EVAL_REASON_MAX];

    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    msg[sizeof(msg) - 1u] = '\0';
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    set_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "%s", msg);
}

static void hw_not_confirmed(isp_eval_trace_result *out, const char *reason)
{
    out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
    set_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "%s", reason);
}

static void hw_contradicted(isp_eval_trace_result *out, const char *reason)
{
    out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
    set_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "%s", reason);
}

static void evaluate_hardware_evidence(const isp_eval_trace_document *doc, isp_eval_trace_result *out,
                                       int ref_idx, int spec_capability, bool cap_valid, double cap_b,
                                       const char *cap_reason, bool illum_valid, double illum_b,
                                       const char *illum_reason, bool contam_valid, const char *contam_reason,
                                       int cap_col, int illum_col, int contam_col)
{
    const isp_eval_trace_reference *ref;
    size_t i;
    size_t count_a = 0u;
    size_t count_b = 0u;
    size_t aligned_b = 0u;
    bool cap_aligned = false;
    bool has_cap_event = false;
    int first_cap_event = -1;
    bool arm_applied_mismatch = false;
    bool arm_eff_yes_rb_no = false;
    bool arm_a_eff_no = false;
    bool arm_b_eff_no = false;
    bool frame_applied_mismatch = false;
    bool frame_eff_yes_rb_no = false;
    bool frame_eff_no = false;
    bool frame_eff_unknown = false;
    bool frame_rb_unknown = false;
    bool frame_rb_no_unknown_eff = false;
    bool arm_a_eff_unknown = false;
    bool arm_a_rb_unknown = false;
    bool arm_b_eff_unknown = false;
    bool arm_b_rb_unknown = false;
    bool arm_a_rb_no_unknown_eff = false;
    bool arm_b_rb_no_unknown_eff = false;

    if (strcmp(doc->provenance, "device_record") != 0) {
        if (strcmp(doc->provenance, "synthetic_selfcheck") == 0) {
            hw_unverified(out, "synthetic_selfcheck_not_hardware_evidence");
        } else {
            hw_unverified(out, "provenance_not_device_record:%s", doc->provenance);
        }
        return;
    }
    if (ref_idx < 0) {
        hw_unverified(out, "missing_reference:hardware_spec");
        return;
    }
    ref = &doc->references[ref_idx];
    if (ref->present != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            hw_unverified(out, "missing_reference:hardware_spec:%s", ref->missing_reason);
        } else {
            hw_unverified(out, "missing_reference:hardware_spec");
        }
        return;
    }
    if (ref->valid != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->missing_reason[0] != '\0') {
            hw_unverified(out, "invalid_reference:hardware_spec:%s", ref->missing_reason);
        } else {
            hw_unverified(out, "invalid_reference:hardware_spec:%s", isp_eval_trace_tri_state_name(ref->valid));
        }
        return;
    }
    if (ref->independent != ISP_EVAL_TRACE_TRI_YES) {
        if (ref->independent == ISP_EVAL_TRACE_TRI_NO) {
            hw_unverified(out, "non_independent_reference:hardware_spec");
        } else {
            hw_unverified(out, "reference_independence_unknown:hardware_spec");
        }
        return;
    }
    if (ref->missing_reason[0] != '\0') {
        hw_unverified(out, "reference_missing_reason:hardware_spec:%s", ref->missing_reason);
        return;
    }
    if (spec_capability == -2) {
        hw_unverified(out, "invalid_reference_value:hardware_spec:flag_not_0_or_1");
        return;
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        if (doc->frames[i].arm == 'A') {
            ++count_a;
        } else if (doc->frames[i].arm == 'B') {
            ++count_b;
        }
    }
    if (count_a == 0u) {
        hw_unverified(out, "missing_arm_frames:A");
        return;
    }
    if (count_b == 0u) {
        hw_unverified(out, "missing_arm_frames:B");
        return;
    }

    for (i = 0u; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].kind, "capability") == 0) {
            has_cap_event = true;
            if (first_cap_event < 0) {
                first_cap_event = (int)i;
            }
        }
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *fr = &doc->frames[i];
        int ei;

        if (fr->arm != 'B') {
            continue;
        }
        ei = frame_aligned_event_index(doc, fr);
        if (ei < 0) {
            continue;
        }
        ++aligned_b;
        if (strcmp(doc->events[ei].kind, "capability") == 0) {
            cap_aligned = true;
        }
        if (strcmp(fr->config_applied, fr->config_readback) != 0) {
            frame_applied_mismatch = true;
        }
        if (fr->effective == ISP_EVAL_TRACE_TRI_YES && fr->readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            frame_eff_yes_rb_no = true;
        }
        if (fr->effective == ISP_EVAL_TRACE_TRI_NO) {
            frame_eff_no = true;
        }
        if (fr->effective == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            frame_eff_unknown = true;
        }
        if (fr->readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN) {
            frame_rb_unknown = true;
        }
        if (fr->effective == ISP_EVAL_TRACE_TRI_UNKNOWN && fr->readback_ok == ISP_EVAL_TRACE_TRI_NO) {
            frame_rb_no_unknown_eff = true;
        }
    }

    if (strcmp(doc->arm_a.config_applied, doc->arm_a.config_readback) != 0 ||
        strcmp(doc->arm_b.config_applied, doc->arm_b.config_readback) != 0) {
        arm_applied_mismatch = true;
    }
    if ((doc->arm_a.effective == ISP_EVAL_TRACE_TRI_YES && doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_NO) ||
        (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_YES && doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_NO)) {
        arm_eff_yes_rb_no = true;
    }
    arm_a_eff_no = (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_NO);
    arm_b_eff_no = (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_NO);
    arm_a_eff_unknown = (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_UNKNOWN);
    arm_a_rb_unknown = (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN);
    arm_b_eff_unknown = (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_UNKNOWN);
    arm_b_rb_unknown = (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_UNKNOWN);
    arm_a_rb_no_unknown_eff = (doc->arm_a.effective == ISP_EVAL_TRACE_TRI_UNKNOWN &&
                               doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_NO);
    arm_b_rb_no_unknown_eff = (doc->arm_b.effective == ISP_EVAL_TRACE_TRI_UNKNOWN &&
                               doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_NO);

    /* Contradictions take precedence over missing / explicit non-execution. */
    if (arm_applied_mismatch) {
        hw_contradicted(out, "contradiction:config_applied_readback_mismatch");
        return;
    }
    if (arm_eff_yes_rb_no) {
        hw_contradicted(out, "contradiction:effective_yes_but_readback_ok_no:arm");
        return;
    }
    if (frame_applied_mismatch) {
        hw_contradicted(out, "contradiction:config_applied_readback_mismatch:frame");
        return;
    }
    if (frame_eff_yes_rb_no) {
        hw_contradicted(out, "contradiction:effective_yes_but_readback_ok_no:frame");
        return;
    }
    if (illum_valid && illum_b == 1.0 && (arm_b_eff_no || frame_eff_no)) {
        hw_contradicted(out, "contradiction:illumination_readback_on_but_config_not_effective");
        return;
    }
    if (cap_valid) {
        if (cap_b == 1.0) {
            if (spec_capability == 0) {
                hw_contradicted(out, "contradiction:hardware_spec_flag_0_vs_ir_capability_flag_1");
                return;
            }
        } else if (cap_b == 0.0) {
            if (spec_capability == 1) {
                hw_contradicted(out, "contradiction:hardware_spec_flag_1_vs_ir_capability_flag_0");
                return;
            }
        }
    }
    if (illum_valid && illum_b == 1.0) {
        if (spec_capability == 0) {
            hw_contradicted(out, "contradiction:hardware_spec_flag_0_vs_ir_illumination_flag_1");
            return;
        }
    }

    /* Explicit "not effective" is reported as NOT_CONFIRMED, never as a pass. */
    if (arm_a_eff_no) {
        hw_not_confirmed(out, "config_not_effective:arm_a");
        return;
    }
    if (arm_b_eff_no) {
        hw_not_confirmed(out, "config_not_effective:arm_b");
        return;
    }
    if (frame_eff_no) {
        hw_not_confirmed(out, "config_not_effective:frame");
        return;
    }

    /* Evidence completeness gates (all missing evidence stays UNVERIFIED). */
    if (!cap_valid) {
        hw_unverified(out, "missing_evidence:%s:%s", RGBIR_METRIC_CAP, cap_reason);
        return;
    }
    if (cap_b == 0.0) {
        hw_unverified(out, "no_ir_capability:ordinary_bayer");
        return;
    }
    if (!illum_valid) {
        hw_unverified(out, "missing_evidence:%s:%s", RGBIR_METRIC_ILLUM, illum_reason);
        return;
    }
    if (illum_b == 0.0) {
        hw_unverified(out, "ir_illumination_not_confirmed:flag=0");
        return;
    }
    if (!contam_valid) {
        hw_unverified(out, "missing_evidence:%s:%s", RGBIR_METRIC_CONTAM, contam_reason);
        return;
    }
    if (!has_cap_event) {
        hw_unverified(out, "missing_capability_log:no_capability_event");
        return;
    }
    if (aligned_b == 0u) {
        hw_unverified(out, "events_not_aligned:no_aligned_b_frame");
        return;
    }
    if (!cap_aligned) {
        hw_unverified(out, "capability_event_not_aligned:%s", doc->events[first_cap_event].id);
        return;
    }

    if (arm_a_eff_unknown) {
        hw_unverified(out, "missing_execution_evidence:arm_a:effective");
        return;
    }
    if (arm_a_rb_unknown) {
        hw_unverified(out, "missing_execution_evidence:arm_a:readback_ok");
        return;
    }
    if (arm_a_rb_no_unknown_eff) {
        hw_unverified(out, "readback_failed:arm_a");
        return;
    }
    if (arm_b_eff_unknown) {
        hw_unverified(out, "missing_execution_evidence:arm_b:effective");
        return;
    }
    if (arm_b_rb_unknown) {
        hw_unverified(out, "missing_execution_evidence:arm_b:readback_ok");
        return;
    }
    if (arm_b_rb_no_unknown_eff) {
        hw_unverified(out, "readback_failed:arm_b");
        return;
    }
    if (frame_eff_unknown) {
        hw_unverified(out, "missing_execution_evidence:frame:effective");
        return;
    }
    if (frame_rb_unknown) {
        hw_unverified(out, "missing_execution_evidence:frame:readback_ok");
        return;
    }
    if (frame_rb_no_unknown_eff) {
        hw_unverified(out, "readback_failed:frame");
        return;
    }
    if (doc->arm_a.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        hw_unverified(out, "readback_failed:arm_a");
        return;
    }
    if (doc->arm_b.readback_ok == ISP_EVAL_TRACE_TRI_NO) {
        hw_unverified(out, "readback_failed:arm_b");
        return;
    }

    for (i = 0u; i < doc->frame_count; ++i) {
        const isp_eval_trace_frame *fr = &doc->frames[i];
        int ei;

        if (fr->arm != 'B') {
            continue;
        }
        ei = frame_aligned_event_index(doc, fr);
        if (ei < 0) {
            continue;
        }
        if (fr->missing_fields[0] != '\0') {
            hw_unverified(out, "frame_missing_fields:%s", fr->missing_fields);
            return;
        }
        if (cap_col < 0 || illum_col < 0 || contam_col < 0 || !fr->value_valid[cap_col] ||
            !fr->value_valid[illum_col] || !fr->value_valid[contam_col]) {
            hw_unverified(out, "frame_missing_structured_value:frame=%lu", (unsigned long)fr->frame_index);
            return;
        }
        if (fr->reference_missing[0] != '\0') {
            hw_unverified(out, "frame_reference_missing:%s", fr->reference_missing);
            return;
        }
        {
            bool all_unknown = fr->reference_present == ISP_EVAL_TRACE_TRI_UNKNOWN &&
                               fr->reference_valid == ISP_EVAL_TRACE_TRI_UNKNOWN &&
                               fr->reference_independent == ISP_EVAL_TRACE_TRI_UNKNOWN;
            if (!all_unknown &&
                (fr->reference_present != ISP_EVAL_TRACE_TRI_YES || fr->reference_valid != ISP_EVAL_TRACE_TRI_YES ||
                 fr->reference_independent != ISP_EVAL_TRACE_TRI_YES)) {
                if (fr->reference_present == ISP_EVAL_TRACE_TRI_NO ||
                    fr->reference_valid == ISP_EVAL_TRACE_TRI_NO ||
                    fr->reference_independent == ISP_EVAL_TRACE_TRI_NO) {
                    hw_unverified(out, "frame_reference_unavailable:frame=%lu", (unsigned long)fr->frame_index);
                } else {
                    hw_unverified(out, "frame_reference_state_unknown:frame=%lu", (unsigned long)fr->frame_index);
                }
                return;
            }
        }
    }

    out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    set_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason),
             "confirmed:device_record:ir_capability:ir_illumination_readback:independent_hardware_spec:"
             "events_aligned");
}

/* ------------------------------------------------------------------------- */
/* Evaluator entry point                                                      */
/* ------------------------------------------------------------------------- */

isp_eval_status isp_eval_trace_eval_rgbir(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err)
{
    const isp_eval_trace_reference *ref = NULL;
    isp_eval_metric_result *cap_metric;
    isp_eval_metric_result *illum_metric;
    isp_eval_metric_result *contam_metric;
    isp_eval_metric_result *extra_metrics[RGBIR_NUM_EXTRA_MAX];
    bool extra_cost[RGBIR_NUM_EXTRA_MAX];
    size_t extra_count = 0u;
    int ref_idx = -1;
    int spec_capability = -1;
    int cap_col = -1;
    int illum_col = -1;
    int contam_col = -1;
    bool fmt_ok;
    bool cap_valid = false;
    bool illum_valid = false;
    bool contam_valid = false;
    double cap_a = 0.0;
    double cap_b = 0.0;
    double illum_a = 0.0;
    double illum_b = 0.0;
    double contam_a = 0.0;
    double contam_b = 0.0;
    char cap_reason[ISP_EVAL_REASON_MAX];
    char illum_reason[ISP_EVAL_REASON_MAX];
    char contam_reason[ISP_EVAL_REASON_MAX];
    char fmt_reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t i;
    bool side_measured = false;
    bool side_cost = false;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, ISP_EVAL_TRACE_MODULE_RGBIR);
    if (document == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }

    cap_metric = isp_eval_trace_result_add_metric(out, RGBIR_METRIC_CAP, "IR capability flag",
                                                  ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_NONE, RGBIR_UNIT_FLAG);
    illum_metric = isp_eval_trace_result_add_metric(out, RGBIR_METRIC_ILLUM, "IR illumination readback flag",
                                                    ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_NONE, RGBIR_UNIT_FLAG);
    contam_metric = isp_eval_trace_result_add_metric(out, RGBIR_METRIC_CONTAM, "Normal-mode contamination flag",
                                                     ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_LOWER_IS_BETTER,
                                                     RGBIR_UNIT_FLAG);
    if (cap_metric == NULL || illum_metric == NULL || contam_metric == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add rgbir metrics");
    }
    cap_reason[0] = '\0';
    illum_reason[0] = '\0';
    contam_reason[0] = '\0';
    fmt_reason[0] = '\0';

    fmt_ok = validate_document_format(document, out);
    if (!fmt_ok) {
        set_text(fmt_reason, sizeof(fmt_reason), "log_format_invalid:%s", out->log_format_reason);
        isp_eval_metric_set_invalid(cap_metric, fmt_reason);
        isp_eval_metric_set_invalid(illum_metric, fmt_reason);
        isp_eval_metric_set_invalid(contam_metric, fmt_reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        set_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "%s", fmt_reason);
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "%s", fmt_reason);
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        set_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s", fmt_reason);
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    set_text(out->log_format_reason, sizeof(out->log_format_reason), "format_ok");

    ref_idx = find_hardware_spec_ref(document);
    if (ref_idx >= 0) {
        ref = &document->references[ref_idx];
        spec_capability = spec_capability_flag(ref);
    }

    cap_col = find_value_column(document, k_cap_names, sizeof(k_cap_names) / sizeof(k_cap_names[0]));
    illum_col = find_value_column(document, k_illum_names, sizeof(k_illum_names) / sizeof(k_illum_names[0]));
    contam_col = find_value_column(document, k_contam_names, sizeof(k_contam_names) / sizeof(k_contam_names[0]));

    if (cap_col >= 0) {
        cap_valid = extract_flag_column(document, cap_col, RGBIR_METRIC_CAP, &cap_a, &cap_b, cap_reason,
                                        sizeof(cap_reason));
    } else {
        set_text(cap_reason, sizeof(cap_reason), "missing_value:%s", RGBIR_METRIC_CAP);
        cap_valid = false;
    }
    if (illum_col >= 0) {
        illum_valid = extract_flag_column(document, illum_col, RGBIR_METRIC_ILLUM, &illum_a, &illum_b, illum_reason,
                                          sizeof(illum_reason));
    } else {
        set_text(illum_reason, sizeof(illum_reason), "missing_value:%s", RGBIR_METRIC_ILLUM);
        illum_valid = false;
    }
    if (contam_col >= 0) {
        contam_valid = extract_flag_column(document, contam_col, RGBIR_METRIC_CONTAM, &contam_a, &contam_b,
                                           contam_reason, sizeof(contam_reason));
    } else {
        set_text(contam_reason, sizeof(contam_reason), "missing_value:%s", RGBIR_METRIC_CONTAM);
        contam_valid = false;
    }

    if (cap_valid) {
        isp_eval_metric_set_valid(cap_metric, cap_a, cap_b);
    } else {
        isp_eval_metric_set_invalid(cap_metric, cap_reason[0] != '\0' ? cap_reason : "missing_value");
    }
    if (illum_valid) {
        isp_eval_metric_set_valid(illum_metric, illum_a, illum_b);
    } else {
        isp_eval_metric_set_invalid(illum_metric, illum_reason[0] != '\0' ? illum_reason : "missing_value");
    }
    if (contam_valid) {
        isp_eval_metric_set_valid(contam_metric, contam_a, contam_b);
    } else {
        isp_eval_metric_set_invalid(contam_metric, contam_reason[0] != '\0' ? contam_reason : "missing_value");
    }

    /* Additional declared observation columns become extra metrics (up to 16). */
    for (i = 0u; i < document->value_count && extra_count < RGBIR_NUM_EXTRA_MAX; ++i) {
        isp_eval_metric_result *m;
        isp_eval_metric_role role;
        isp_eval_metric_direction direction;
        const char *name = document->values[i].name;
        const char *unit = document->values[i].unit;
        double a = 0.0;
        double b = 0.0;
        char reason[ISP_EVAL_REASON_MAX];
        bool ok;

        if ((int)i == cap_col || (int)i == illum_col || (int)i == contam_col) {
            continue;
        }
        if ((size_t)out->metric_count + 1u > RGBIR_MAX_METRICS) {
            break;
        }
        role = classify_extra_role(name);
        direction = classify_extra_direction(name, unit);
        m = isp_eval_trace_result_add_metric(out, name, name, role, direction, unit);
        if (m == NULL) {
            break;
        }
        reason[0] = '\0';
        ok = extract_numeric_column(document, (int)i, name, &a, &b, reason, sizeof(reason));
        extra_metrics[extra_count] = m;
        extra_cost[extra_count] = false;
        if (ok) {
            if (!finite_double(a) || !finite_double(b) || !finite_double(b - a)) {
                isp_eval_metric_set_invalid(m, "numeric_range_overflow");
            } else {
                isp_eval_metric_set_valid(m, a, b);
                if (role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT && direction != ISP_EVAL_DIR_NONE) {
                    double threshold = side_effect_threshold(a, b);
                    double diff = b - a;
                    if ((direction == ISP_EVAL_DIR_LOWER_IS_BETTER && diff > threshold) ||
                        (direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && diff < -threshold)) {
                        extra_cost[extra_count] = true;
                    }
                }
            }
        } else {
            isp_eval_metric_set_invalid(m, reason[0] != '\0' ? reason : "missing_value");
        }
        ++extra_count;
    }

    /* Side-effect status and note: never CLEAN without a measured signal. */
    note[0] = '\0';
    if (contam_valid) {
        side_measured = true;
        if (contam_b == 1.0) {
            side_cost = true;
        }
        append_text(note, sizeof(note), "%s a=%.6g b=%.6g", RGBIR_METRIC_CONTAM, contam_a, contam_b);
    } else {
        append_text(note, sizeof(note), "%s unmeasured (%s)", RGBIR_METRIC_CONTAM,
                    contam_reason[0] != '\0' ? contam_reason : "missing_value");
    }
    for (i = 0u; i < extra_count; ++i) {
        const isp_eval_metric_result *m = extra_metrics[i];
        if (m->role != ISP_EVAL_METRIC_ROLE_SIDE_EFFECT) {
            continue;
        }
        if (!m->valid) {
            append_text(note, sizeof(note), "; %s invalid (%s)", m->id,
                        m->invalid_reason[0] != '\0' ? m->invalid_reason : "invalid");
            continue;
        }
        if (contam_valid) {
            side_measured = true;
            if (extra_cost[i]) {
                side_cost = true;
            }
        }
        append_text(note, sizeof(note), "; %s a=%.6g b=%.6g%s", m->id, m->a_value, m->b_value,
                    extra_cost[i] ? " cost" : " ok");
    }
    if (side_measured) {
        out->side_effect_status = side_cost ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_CLEAN;
        if (side_cost) {
            set_text(out->side_effect_note, sizeof(out->side_effect_note), "side_effect_cost: %s", note);
        } else {
            set_text(out->side_effect_note, sizeof(out->side_effect_note), "side_effect_clean: %s", note);
        }
    } else {
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        set_text(out->side_effect_note, sizeof(out->side_effect_note), "not_measured: %s", note);
    }

    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    set_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "capability_only_unverified");

    evaluate_hardware_evidence(document, out, ref_idx, spec_capability, cap_valid, cap_b, cap_reason, illum_valid,
                                illum_b, illum_reason, contam_valid, contam_reason, cap_col, illum_col, contam_col);

    return ISP_EVAL_OK;
}
