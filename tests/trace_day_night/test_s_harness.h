#ifndef TEST_S_HARNESS_H
#define TEST_S_HARNESS_H

/*
 * Pure in-memory fixture helpers for S01-S05 trace module tests.
 * No files, no parser, no hardware, no SDK, no network.
 */
#include "isp_eval/trace.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        const char *a_ = (actual);                                                                   \
        const char *e_ = (expected);                                                                 \
        ++g_checks;                                                                                  \
        if (a_ == NULL || e_ == NULL || strcmp(a_, e_) != 0) {                                       \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: got '%s' expected '%s'\n", __FILE__, __LINE__,         \
                          a_ != NULL ? a_ : "(null)", e_ != NULL ? e_ : "(null)");                   \
        }                                                                                            \
    } while (0)

static inline bool ts_reason_has(const char *reason, const char *needle)
{
    return reason != NULL && needle != NULL && strstr(reason, needle) != NULL;
}

static inline void ts_copy(char *dst, size_t cap, const char *src)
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

typedef struct ts_fixture {
    isp_eval_trace_document doc;
    isp_eval_trace_frame frames[4];
} ts_fixture;

static inline void ts_frame_default(ts_fixture *f, isp_eval_trace_frame *frame, char arm, uint64_t index,
                                    double time, const char *event_id, const char *event_kind, double event_time)
{
    const char *cfg = arm == 'A' ? "mode=a" : "mode=b";

    memset(frame, 0, sizeof(*frame));
    frame->frame_index = index;
    frame->time_ms = time;
    frame->time_valid = true;
    frame->arm = arm;
    ts_copy(frame->source, sizeof(frame->source), f->doc.source);
    ts_copy(frame->device, sizeof(frame->device), f->doc.device);
    ts_copy(frame->scene, sizeof(frame->scene), f->doc.scene);
    ts_copy(frame->config_requested, sizeof(frame->config_requested), cfg);
    ts_copy(frame->config_readback, sizeof(frame->config_readback), cfg);
    ts_copy(frame->config_applied, sizeof(frame->config_applied), cfg);
    frame->effective = ISP_EVAL_TRACE_TRI_YES;
    frame->readback_ok = ISP_EVAL_TRACE_TRI_YES;
    frame->stable = ISP_EVAL_TRACE_TRI_YES;
    if (event_id != NULL) {
        ts_copy(frame->event_id, sizeof(frame->event_id), event_id);
    }
    if (event_kind != NULL) {
        ts_copy(frame->event_kind, sizeof(frame->event_kind), event_kind);
    }
    frame->event_time_valid = event_time > 0.0;
    frame->event_time_ms = event_time;
    frame->perturbation = ISP_EVAL_TRACE_TRI_YES;
    frame->reference_present = ISP_EVAL_TRACE_TRI_YES;
    frame->reference_valid = ISP_EVAL_TRACE_TRI_YES;
    frame->reference_independent = ISP_EVAL_TRACE_TRI_YES;
}

static inline void ts_fixture_init(ts_fixture *f, isp_eval_trace_module module, const char *ref_name,
                                   const char *event_kind)
{
    const char *kind = event_kind != NULL ? event_kind : "perturbation";

    memset(f, 0, sizeof(*f));
    f->doc.trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
    f->doc.module = module;
    ts_copy(f->doc.trace_id, sizeof(f->doc.trace_id), "case_s");
    ts_copy(f->doc.source, sizeof(f->doc.source), "unit_source");
    ts_copy(f->doc.device, sizeof(f->doc.device), "unit_device");
    ts_copy(f->doc.scene, sizeof(f->doc.scene), "unit_scene");
    ts_copy(f->doc.provenance, sizeof(f->doc.provenance), "device_record");
    ts_copy(f->doc.time_basis, sizeof(f->doc.time_basis), ISP_EVAL_TRACE_TIME_BASIS);
    f->doc.sync_tolerance_ms = 100u;
    ts_copy(f->doc.frames_csv, sizeof(f->doc.frames_csv), "frames.csv");
    ts_copy(f->doc.description, sizeof(f->doc.description), "in-memory unit test fixture");

    ts_copy(f->doc.arm_a.config_requested, sizeof(f->doc.arm_a.config_requested), "mode=a");
    ts_copy(f->doc.arm_a.config_readback, sizeof(f->doc.arm_a.config_readback), "mode=a");
    ts_copy(f->doc.arm_a.config_applied, sizeof(f->doc.arm_a.config_applied), "mode=a");
    f->doc.arm_a.effective = ISP_EVAL_TRACE_TRI_YES;
    f->doc.arm_a.readback_ok = ISP_EVAL_TRACE_TRI_YES;
    ts_copy(f->doc.arm_b.config_requested, sizeof(f->doc.arm_b.config_requested), "mode=b");
    ts_copy(f->doc.arm_b.config_readback, sizeof(f->doc.arm_b.config_readback), "mode=b");
    ts_copy(f->doc.arm_b.config_applied, sizeof(f->doc.arm_b.config_applied), "mode=b");
    f->doc.arm_b.effective = ISP_EVAL_TRACE_TRI_YES;
    f->doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_YES;

    f->doc.event_count = 1u;
    ts_copy(f->doc.events[0].id, sizeof(f->doc.events[0].id), "ev");
    ts_copy(f->doc.events[0].kind, sizeof(f->doc.events[0].kind), kind);
    f->doc.events[0].time_ms = 1000.0;
    f->doc.events[0].time_valid = true;
    ts_copy(f->doc.events[0].arm, sizeof(f->doc.events[0].arm), "both");
    ts_copy(f->doc.events[0].description, sizeof(f->doc.events[0].description), "scenario event");

    if (ref_name != NULL) {
        f->doc.reference_count = 1u;
        ts_copy(f->doc.references[0].name, sizeof(f->doc.references[0].name), ref_name);
        ts_copy(f->doc.references[0].kind, sizeof(f->doc.references[0].kind), ref_name);
        ts_copy(f->doc.references[0].source, sizeof(f->doc.references[0].source), "independent/reference");
        ts_copy(f->doc.references[0].expected, sizeof(f->doc.references[0].expected), "expected-state");
        f->doc.references[0].present = ISP_EVAL_TRACE_TRI_YES;
        f->doc.references[0].valid = ISP_EVAL_TRACE_TRI_YES;
        f->doc.references[0].independent = ISP_EVAL_TRACE_TRI_YES;
        f->doc.references[0].missing_reason[0] = '\0';
    } else {
        f->doc.reference_count = 0u;
    }

    f->doc.frames = f->frames;
    f->doc.frame_count = 2u;
    ts_frame_default(f, &f->frames[0], 'A', 0u, 1000.0, "ev", kind, 1000.0);
    ts_frame_default(f, &f->frames[1], 'B', 0u, 1000.0, "ev", kind, 1000.0);
}

static inline int ts_find_value(const ts_fixture *f, const char *name)
{
    size_t i;

    for (i = 0u; i < f->doc.value_count && i < (size_t)ISP_EVAL_TRACE_MAX_VALUES; ++i) {
        if (strcmp(f->doc.values[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static inline int ts_add_value(ts_fixture *f, const char *name, const char *unit, double a_value, double b_value)
{
    size_t idx = f->doc.value_count;
    size_t i;

    if (idx >= (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        return -1;
    }
    ts_copy(f->doc.values[idx].name, sizeof(f->doc.values[idx].name), name);
    ts_copy(f->doc.values[idx].unit, sizeof(f->doc.values[idx].unit), unit);
    f->doc.value_count = idx + 1u;
    for (i = 0u; i < f->doc.frame_count && i < 4u; ++i) {
        f->frames[i].value_valid[idx] = true;
        f->frames[i].values[idx] = f->frames[i].arm == 'A' ? a_value : b_value;
    }
    return (int)idx;
}

static inline void ts_set_value(ts_fixture *f, const char *name, bool a_valid, double a_value, bool b_valid,
                                double b_value)
{
    int idx = ts_find_value(f, name);
    size_t i;

    if (idx < 0) {
        return;
    }
    for (i = 0u; i < f->doc.frame_count && i < 4u; ++i) {
        if (f->frames[i].arm == 'A') {
            f->frames[i].value_valid[idx] = a_valid;
            f->frames[i].values[idx] = a_value;
        } else if (f->frames[i].arm == 'B') {
            f->frames[i].value_valid[idx] = b_valid;
            f->frames[i].values[idx] = b_value;
        }
    }
}

static inline const isp_eval_metric_result *ts_metric(const isp_eval_trace_result *result, const char *id)
{
    size_t i;

    for (i = 0u; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static inline void ts_finish(void)
{
    if (g_failures != 0) {
        (void)fprintf(stderr, "S trace test: %d/%d checks failed\n", g_failures, g_checks);
    } else {
        (void)printf("S trace test: %d checks passed\n", g_checks);
    }
}

#endif /* TEST_S_HARNESS_H */
