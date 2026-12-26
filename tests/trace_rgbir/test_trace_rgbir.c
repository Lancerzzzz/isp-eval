/*
 * Pure in-memory tests for the I07 RGBIR trace evaluator.
 *
 * These tests construct isp_eval_trace_document values directly (no files, no
 * parser, no hardware, no SDK). They cover positive real-device-record
 * evidence, ordinary-Bayer separation, synthetic records, missing/invalid
 * references, event-relative-time alignment, config-not-effective and
 * contradictory evidence, no-change, side-effect cost, quantified independent
 * observations, missing/no-comparable evidence, log-format failures and numeric
 * boundaries. Synthetic fixtures only exercise this evaluator; they are never
 * real hardware evidence.
 */
#include "isp_eval/trace.h"

#include <float.h>
#include <stdbool.h>
#include <stdint.h>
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

typedef struct test_fixture {
    isp_eval_trace_document doc;
    isp_eval_trace_frame frames[6];
} test_fixture;

static void copy_text(char *dst, size_t cap, const char *src)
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

static void set_arm_config(isp_eval_trace_arm_config *arm, const char *requested, const char *readback,
                           const char *applied)
{
    copy_text(arm->config_requested, sizeof(arm->config_requested), requested);
    copy_text(arm->config_readback, sizeof(arm->config_readback), readback);
    copy_text(arm->config_applied, sizeof(arm->config_applied), applied);
    arm->effective = ISP_EVAL_TRACE_TRI_YES;
    arm->readback_ok = ISP_EVAL_TRACE_TRI_YES;
}

static void set_frame_common(test_fixture *fx, size_t idx, char arm, uint64_t frame_index, double time_ms)
{
    isp_eval_trace_frame *fr = &fx->frames[idx];
    const isp_eval_trace_arm_config *cfg = (arm == 'A') ? &fx->doc.arm_a : &fx->doc.arm_b;

    memset(fr, 0, sizeof(*fr));
    fr->frame_index = frame_index;
    fr->time_ms = time_ms;
    fr->time_valid = true;
    fr->arm = arm;
    copy_text(fr->source, sizeof(fr->source), fx->doc.source);
    copy_text(fr->device, sizeof(fr->device), fx->doc.device);
    copy_text(fr->scene, sizeof(fr->scene), fx->doc.scene);
    copy_text(fr->config_requested, sizeof(fr->config_requested), cfg->config_requested);
    copy_text(fr->config_readback, sizeof(fr->config_readback), cfg->config_readback);
    copy_text(fr->config_applied, sizeof(fr->config_applied), cfg->config_applied);
    fr->effective = ISP_EVAL_TRACE_TRI_YES;
    fr->readback_ok = ISP_EVAL_TRACE_TRI_YES;
    fr->stable = ISP_EVAL_TRACE_TRI_YES;
    fr->perturbation = ISP_EVAL_TRACE_TRI_NO;
    copy_text(fr->event_id, sizeof(fr->event_id), "cap_ir");
    copy_text(fr->event_kind, sizeof(fr->event_kind), "capability");
    fr->event_time_valid = true;
    fr->event_time_ms = 1000.0;
    fr->reference_present = ISP_EVAL_TRACE_TRI_YES;
    fr->reference_valid = ISP_EVAL_TRACE_TRI_YES;
    fr->reference_independent = ISP_EVAL_TRACE_TRI_YES;
    copy_text(fr->reference_missing, sizeof(fr->reference_missing), "");
    copy_text(fr->missing_fields, sizeof(fr->missing_fields), "");
}

static void set_frame_value(test_fixture *fx, size_t frame_index, int col, double value)
{
    fx->frames[frame_index].values[col] = value;
    fx->frames[frame_index].value_valid[col] = true;
}

static void init_valid_fixture(test_fixture *fx)
{
    isp_eval_trace_document *doc = &fx->doc;
    size_t i;

    memset(fx, 0, sizeof(*fx));
    doc->trace_schema = 1u;
    doc->module = ISP_EVAL_TRACE_MODULE_RGBIR;
    copy_text(doc->trace_id, sizeof(doc->trace_id), "trace_rgbir_device_01");
    copy_text(doc->source, sizeof(doc->source), "devlog/rgbir/run01");
    copy_text(doc->device, sizeof(doc->device), "board-a-fw1.0");
    copy_text(doc->scene, sizeof(doc->scene), "ir_illuminated_scene");
    copy_text(doc->provenance, sizeof(doc->provenance), "device_record");
    copy_text(doc->time_basis, sizeof(doc->time_basis), "relative_ms");
    doc->sync_tolerance_ms = 100u;
    copy_text(doc->frames_csv, sizeof(doc->frames_csv), "frames.csv");
    copy_text(doc->description, sizeof(doc->description), "in-memory rgbir test record");

    set_arm_config(&doc->arm_a, "sensor=bayer;ir=off", "sensor=bayer;ir=off", "sensor=bayer;ir=off");
    set_arm_config(&doc->arm_b, "sensor=rgbir;ir_illumination=on", "sensor=rgbir;ir_illumination=on",
                   "sensor=rgbir;ir_illumination=on");

    doc->event_count = 1u;
    copy_text(doc->events[0].id, sizeof(doc->events[0].id), "cap_ir");
    copy_text(doc->events[0].kind, sizeof(doc->events[0].kind), "capability");
    doc->events[0].time_ms = 1000.0;
    doc->events[0].time_valid = true;
    copy_text(doc->events[0].arm, sizeof(doc->events[0].arm), "both");
    copy_text(doc->events[0].description, sizeof(doc->events[0].description), "rgbir capability and ir illumination");

    doc->reference_count = 1u;
    copy_text(doc->references[0].name, sizeof(doc->references[0].name), "hardware_spec");
    copy_text(doc->references[0].kind, sizeof(doc->references[0].kind), "hardware_spec");
    copy_text(doc->references[0].source, sizeof(doc->references[0].source), "lab/rgbir_hw_spec_v1");
    doc->references[0].present = ISP_EVAL_TRACE_TRI_YES;
    doc->references[0].valid = ISP_EVAL_TRACE_TRI_YES;
    doc->references[0].independent = ISP_EVAL_TRACE_TRI_YES;
    copy_text(doc->references[0].expected, sizeof(doc->references[0].expected), "rgbir_hw_spec_v1");
    copy_text(doc->references[0].missing_reason, sizeof(doc->references[0].missing_reason), "");

    doc->value_count = 3u;
    copy_text(doc->values[0].name, sizeof(doc->values[0].name), "ir_capability_flag");
    copy_text(doc->values[0].unit, sizeof(doc->values[0].unit), "flag");
    copy_text(doc->values[1].name, sizeof(doc->values[1].name), "ir_illumination_readback_flag");
    copy_text(doc->values[1].unit, sizeof(doc->values[1].unit), "flag");
    copy_text(doc->values[2].name, sizeof(doc->values[2].name), "normal_mode_contamination_flag");
    copy_text(doc->values[2].unit, sizeof(doc->values[2].unit), "flag");

    doc->frame_count = 2u;
    doc->frames = fx->frames;
    set_frame_common(fx, 0u, 'A', 0u, 1000.0);
    set_frame_common(fx, 1u, 'B', 0u, 1000.0);
    for (i = 0u; i < 3u; ++i) {
        set_frame_value(fx, 0u, (int)i, 0.0);
    }
    set_frame_value(fx, 1u, 0, 1.0);
    set_frame_value(fx, 1u, 1, 1.0);
    set_frame_value(fx, 1u, 2, 0.0);
}

static int add_value_column(test_fixture *fx, const char *name, const char *unit)
{
    int idx = (int)fx->doc.value_count;
    size_t i;

    if ((size_t)idx >= (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
        return -1;
    }
    copy_text(fx->doc.values[idx].name, sizeof(fx->doc.values[idx].name), name);
    copy_text(fx->doc.values[idx].unit, sizeof(fx->doc.values[idx].unit), unit);
    fx->doc.value_count = (size_t)idx + 1u;
    for (i = 0u; i < fx->doc.frame_count; ++i) {
        fx->frames[i].values[idx] = 0.0;
        fx->frames[i].value_valid[idx] = false;
    }
    return idx;
}

static isp_eval_status run_eval(const isp_eval_trace_document *doc, isp_eval_trace_result *result,
                                isp_eval_error *err)
{
    memset(result, 0, sizeof(*result));
    isp_eval_error_clear(err);
    return isp_eval_trace_eval_rgbir(doc, result, err);
}

static const isp_eval_metric_result *find_metric(const isp_eval_trace_result *result, const char *id)
{
    size_t i;

    for (i = 0u; i < result->metric_count; ++i) {
        if (strcmp(result->metrics[i].id, id) == 0) {
            return &result->metrics[i];
        }
    }
    return NULL;
}

static size_t count_role(const isp_eval_trace_result *result, isp_eval_metric_role role)
{
    size_t i;
    size_t n = 0u;

    for (i = 0u; i < result->metric_count; ++i) {
        if (result->metrics[i].role == role) {
            ++n;
        }
    }
    return n;
}

static void check_required_metric_shape(const isp_eval_trace_result *result)
{
    const isp_eval_metric_result *cap = find_metric(result, "ir_capability_flag");
    const isp_eval_metric_result *illum = find_metric(result, "ir_illumination_readback_flag");
    const isp_eval_metric_result *contam = find_metric(result, "normal_mode_contamination_flag");

    CHECK(cap != NULL);
    CHECK(illum != NULL);
    CHECK(contam != NULL);
    if (cap != NULL) {
        CHECK(cap->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK_STR_EQ(cap->unit, "flag");
        CHECK(cap->label[0] != '\0');
    }
    if (illum != NULL) {
        CHECK(illum->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK_STR_EQ(illum->unit, "flag");
        CHECK(illum->label[0] != '\0');
    }
    if (contam != NULL) {
        CHECK(contam->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(contam->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK_STR_EQ(contam->unit, "flag");
        CHECK(contam->label[0] != '\0');
    }
}

static void check_never_improved(const isp_eval_trace_result *result)
{
    CHECK(result->controlled_ab != ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(result->controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
}

static void check_format_invalid(const test_fixture *fx, const char *reason_needle)
{
    isp_eval_trace_result result;
    isp_eval_error err;
    isp_eval_status status = run_eval(&fx->doc, &result, &err);
    size_t i;

    CHECK(status == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK(strstr(result.log_format_reason, reason_needle) != NULL);
    check_required_metric_shape(&result);
    CHECK(result.metric_count == 3u);
    for (i = 0u; i < result.metric_count; ++i) {
        CHECK(!result.metrics[i].valid);
        CHECK(strstr(result.metrics[i].invalid_reason, "log_format_invalid") != NULL);
    }
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(strstr(result.controlled_ab_reason, "log_format_invalid") != NULL);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "log_format_invalid") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result.side_effect_note[0] != '\0');
    check_never_improved(&result);
}

static void test_valid_device_record_confirmed(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    init_valid_fixture(&fx);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.module == ISP_EVAL_TRACE_MODULE_RGBIR);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK_STR_EQ(result.log_format_reason, "format_ok");
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(strstr(result.hardware_evidence_reason, "confirmed") != NULL);
    check_never_improved(&result);
    check_required_metric_shape(&result);
    CHECK(count_role(&result, ISP_EVAL_METRIC_ROLE_TARGET) == 2u);
    CHECK(count_role(&result, ISP_EVAL_METRIC_ROLE_SIDE_EFFECT) == 1u);
    CHECK(result.metric_count == 3u);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && cap->valid && cap->a_value == 0.0 && cap->b_value == 1.0);
    CHECK(illum != NULL && illum->valid && illum->a_value == 0.0 && illum->b_value == 1.0);
    CHECK(contam != NULL && contam->valid && contam->a_value == 0.0 && contam->b_value == 0.0);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(result.side_effect_note[0] != '\0');
    CHECK(strstr(result.side_effect_note, "normal_mode_contamination_flag") != NULL);

    /* Frame reference tri-state all unknown inherits the valid manifest declaration. */
    fx.frames[1].reference_present = ISP_EVAL_TRACE_TRI_UNKNOWN;
    fx.frames[1].reference_valid = ISP_EVAL_TRACE_TRI_UNKNOWN;
    fx.frames[1].reference_independent = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* trace_io stores reference.name with the "reference." prefix; kind matching still works. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.references[0].name, sizeof(fx.doc.references[0].name), "reference.hardware_spec");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void test_synthetic_never_hardware_validation(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    init_valid_fixture(&fx);
    copy_text(fx.doc.provenance, sizeof(fx.doc.provenance), "synthetic_selfcheck");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "synthetic") != NULL);
    CHECK(result.hardware_evidence != ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    check_required_metric_shape(&result);
    check_never_improved(&result);
    /* Valid synthetic observations stay valid/evaluated while hardware stays unverified. */
    CHECK(find_metric(&result, "ir_capability_flag") != NULL &&
          find_metric(&result, "ir_capability_flag")->valid);
    CHECK(find_metric(&result, "ir_illumination_readback_flag") != NULL &&
          find_metric(&result, "ir_illumination_readback_flag")->valid);
    CHECK(find_metric(&result, "normal_mode_contamination_flag") != NULL &&
          find_metric(&result, "normal_mode_contamination_flag")->valid);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    set_frame_value(&fx, 1u, 2, 1.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(find_metric(&result, "normal_mode_contamination_flag") != NULL &&
          find_metric(&result, "normal_mode_contamination_flag")->valid);
    check_never_improved(&result);

    copy_text(fx.doc.provenance, sizeof(fx.doc.provenance), "lab_notes_only");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "provenance_not_device_record") != NULL);
}

static void test_ordinary_bayer_distinguished(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    init_valid_fixture(&fx);
    /* Structured capability flag 0 means ordinary Bayer even when names/text claim RGBIR/IR. */
    copy_text(fx.doc.trace_id, sizeof(fx.doc.trace_id), "rgbir_fake_trace");
    copy_text(fx.doc.source, sizeof(fx.doc.source), "rgbir_fake/logs");
    copy_text(fx.doc.device, sizeof(fx.doc.device), "rgbir-fake-board");
    copy_text(fx.doc.scene, sizeof(fx.doc.scene), "rgbir_ir_scene");
    copy_text(fx.frames[0].source, sizeof(fx.frames[0].source), "rgbir_fake/logs");
    copy_text(fx.frames[0].device, sizeof(fx.frames[0].device), "rgbir-fake-board");
    copy_text(fx.frames[0].scene, sizeof(fx.frames[0].scene), "rgbir_ir_scene");
    copy_text(fx.frames[1].source, sizeof(fx.frames[1].source), "rgbir_fake/logs");
    copy_text(fx.frames[1].device, sizeof(fx.frames[1].device), "rgbir-fake-board");
    copy_text(fx.frames[1].scene, sizeof(fx.frames[1].scene), "rgbir_ir_scene");
    copy_text(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected),
              "rgbir_sensor_ir_capability_850nm_spec");
    set_frame_value(&fx, 1u, 0, 0.0);
    set_frame_value(&fx, 1u, 1, 0.0);
    set_frame_value(&fx, 1u, 2, 0.0);

    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "no_ir_capability") != NULL);
    CHECK(strstr(result.hardware_evidence_reason, "bayer") != NULL);
    CHECK(result.hardware_evidence != ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && cap->valid && cap->a_value == 0.0 && cap->b_value == 0.0);
    CHECK(illum != NULL && illum->valid && illum->a_value == 0.0 && illum->b_value == 0.0);
    CHECK(contam != NULL && contam->valid && contam->a_value == 0.0 && contam->b_value == 0.0);
    check_never_improved(&result);
}

static void test_reference_gating(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    init_valid_fixture(&fx);
    fx.doc.reference_count = 0u;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_reference:hardware_spec") != NULL);

    init_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    copy_text(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "no hardware sheet");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_reference:hardware_spec") != NULL);

    init_valid_fixture(&fx);
    fx.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_text(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "stale revision");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "invalid_reference:hardware_spec") != NULL);

    init_valid_fixture(&fx);
    fx.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "non_independent_reference:hardware_spec") != NULL);

    init_valid_fixture(&fx);
    fx.doc.references[0].independent = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "reference_independence_unknown") != NULL);

    init_valid_fixture(&fx);
    copy_text(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "unused note");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "reference_missing_reason") != NULL);

    /* Format-level reference declaration violations. */
    init_valid_fixture(&fx);
    fx.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    copy_text(fx.doc.references[0].missing_reason, sizeof(fx.doc.references[0].missing_reason), "");
    check_format_invalid(&fx, "reference_missing_reason_required");

    init_valid_fixture(&fx);
    copy_text(fx.doc.references[0].source, sizeof(fx.doc.references[0].source), "");
    check_format_invalid(&fx, "missing_reference_source");

    init_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 1.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "");
    check_format_invalid(&fx, "reference_unit_missing");

    init_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 0.0 / 0.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "flag");
    check_format_invalid(&fx, "reference_value_invalid");
}

static void test_events_and_alignment(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    /* No capability event: capability log is missing even if flags are present. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.events[0].kind, sizeof(fx.doc.events[0].kind), "perturbation");
    copy_text(fx.frames[0].event_kind, sizeof(fx.frames[0].event_kind), "perturbation");
    copy_text(fx.frames[1].event_kind, sizeof(fx.frames[1].event_kind), "perturbation");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_capability_log") != NULL);
    check_never_improved(&result);

    /* Event-relative-time misalignment: same frame_index is NOT synchronization. */
    init_valid_fixture(&fx);
    fx.frames[1].time_ms = 1200.0;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "events_not_aligned") != NULL);
    check_never_improved(&result);

    /* Exact tolerance boundary is aligned; just outside is not. */
    init_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 100u;
    fx.frames[1].time_ms = 1100.0;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    fx.frames[1].time_ms = 1100.001;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "events_not_aligned") != NULL);

    /* Zero tolerance requires exact relative-time match. */
    init_valid_fixture(&fx);
    fx.doc.sync_tolerance_ms = 0u;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    fx.frames[1].time_ms = 1000.001;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Capability event that applies only to arm A cannot confirm arm B. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.events[0].arm, sizeof(fx.doc.events[0].arm), "A");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "not_aligned") != NULL);

    /* A finite negative relative time aligned to the event is still valid. */
    init_valid_fixture(&fx);
    fx.doc.events[0].time_ms = -50.0;
    fx.frames[0].time_ms = -50.0;
    fx.frames[1].time_ms = -50.0;
    fx.frames[0].event_time_ms = -50.0;
    fx.frames[1].event_time_ms = -50.0;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Frame metadata/event reference format errors. */
    init_valid_fixture(&fx);
    copy_text(fx.frames[1].event_id, sizeof(fx.frames[1].event_id), "missing_evt");
    check_format_invalid(&fx, "unknown_event_id");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].event_kind, sizeof(fx.frames[1].event_kind), "stimulus");
    check_format_invalid(&fx, "event_kind_mismatch");

    init_valid_fixture(&fx);
    fx.frames[1].event_time_ms = 1001.0;
    check_format_invalid(&fx, "event_time_mismatch");
}

static void test_config_not_effective_and_contradictions(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;

    /* Explicitly not effective with no illumination readback -> not_confirmed. */
    init_valid_fixture(&fx);
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_NO;
    fx.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    set_frame_value(&fx, 1u, 1, 0.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(strstr(result.hardware_evidence_reason, "config_not_effective") != NULL);
    check_never_improved(&result);

    init_valid_fixture(&fx);
    fx.doc.arm_a.effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(strstr(result.hardware_evidence_reason, "config_not_effective:arm_a") != NULL);

    /* Illumination readback claims on while config is not effective -> contradiction. */
    init_valid_fixture(&fx);
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_NO;
    fx.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "contradiction") != NULL);

    /* effective=yes with readback_ok=no is contradictory, never confirmed. */
    init_valid_fixture(&fx);
    fx.doc.arm_b.readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "effective_yes_but_readback_ok_no") != NULL);

    init_valid_fixture(&fx);
    fx.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "effective_yes_but_readback_ok_no") != NULL);

    /* applied != readback is conflicting execution evidence. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.arm_b.config_applied, sizeof(fx.doc.arm_b.config_applied), "sensor=rgbir;ir_illumination=off");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "config_applied_readback_mismatch") != NULL);

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].config_applied, sizeof(fx.frames[1].config_applied), "sensor=bayer;ir=off");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "config_applied_readback_mismatch") != NULL);

    /* Structured hardware_spec flag value conflicts with structured RGBIR flags. */
    init_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 0.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "flag");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "hardware_spec_flag_0_vs_ir_capability_flag_1") != NULL);

    init_valid_fixture(&fx);
    set_frame_value(&fx, 1u, 0, 0.0);
    set_frame_value(&fx, 1u, 1, 1.0);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 0.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "flag");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "hardware_spec_flag_0_vs_ir_illumination_flag_1") != NULL);

    init_valid_fixture(&fx);
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 1.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "flag");
    set_frame_value(&fx, 1u, 0, 0.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(strstr(result.hardware_evidence_reason, "hardware_spec_flag_1_vs_ir_capability_flag_0") != NULL);
}

static void test_no_change_and_side_effect_cost(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    /* A equals B: no delta, no improvement, measured clean side effect. */
    init_valid_fixture(&fx);
    set_arm_config(&fx.doc.arm_a, "sensor=rgbir;ir_illumination=on", "sensor=rgbir;ir_illumination=on",
                   "sensor=rgbir;ir_illumination=on");
    copy_text(fx.frames[0].config_requested, sizeof(fx.frames[0].config_requested), "sensor=rgbir;ir_illumination=on");
    copy_text(fx.frames[0].config_readback, sizeof(fx.frames[0].config_readback), "sensor=rgbir;ir_illumination=on");
    copy_text(fx.frames[0].config_applied, sizeof(fx.frames[0].config_applied), "sensor=rgbir;ir_illumination=on");
    set_frame_value(&fx, 0u, 0, 1.0);
    set_frame_value(&fx, 0u, 1, 1.0);
    set_frame_value(&fx, 0u, 2, 0.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && cap->valid && cap->a_value == cap->b_value);
    CHECK(illum != NULL && illum->valid && illum->a_value == illum->b_value);
    CHECK(contam != NULL && contam->valid && contam->a_value == contam->b_value);
    check_never_improved(&result);

    /* Normal-mode contamination flag 1 in B: measured cost, still no improvement claim. */
    init_valid_fixture(&fx);
    set_frame_value(&fx, 1u, 2, 1.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(result.side_effect_note, "side_effect_cost") != NULL);
    CHECK(strstr(result.side_effect_note, "normal_mode_contamination_flag") != NULL);
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(contam != NULL && contam->valid && contam->a_value == 0.0 && contam->b_value == 1.0);
    check_never_improved(&result);

    /* Independent visible-loss/noise measurements expose side-effect cost too. */
    init_valid_fixture(&fx);
    {
        int loss_col = add_value_column(&fx, "visible_loss", "code8");
        int noise_col = add_value_column(&fx, "noise", "code8");
        const isp_eval_metric_result *loss;
        const isp_eval_metric_result *noise;
        CHECK(loss_col == 3);
        CHECK(noise_col == 4);
        set_frame_value(&fx, 0u, loss_col, 1.0);
        set_frame_value(&fx, 1u, loss_col, 2.0);
        set_frame_value(&fx, 0u, noise_col, 1.5);
        set_frame_value(&fx, 1u, noise_col, 1.5);
        CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
        CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
        CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
        CHECK(strstr(result.side_effect_note, "visible_loss") != NULL);
        CHECK(strstr(result.side_effect_note, "cost") != NULL);
        loss = find_metric(&result, "visible_loss");
        noise = find_metric(&result, "noise");
        CHECK(loss != NULL && loss->valid && loss->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(loss != NULL && loss->a_value == 1.0 && loss->b_value == 2.0);
        CHECK(noise != NULL && noise->valid && noise->a_value == 1.5 && noise->b_value == 1.5);
        check_never_improved(&result);
    }
}

static void test_quantified_independent_measurements(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    int leak_col;
    int cast_col;
    int loss_col;
    int noise_col;
    const isp_eval_metric_result *leak;
    const isp_eval_metric_result *cast;
    const isp_eval_metric_result *loss;
    const isp_eval_metric_result *noise;

    init_valid_fixture(&fx);
    leak_col = add_value_column(&fx, "ir_leakage", "%");
    cast_col = add_value_column(&fx, "color_cast", "code8");
    loss_col = add_value_column(&fx, "visible_loss", "code8");
    noise_col = add_value_column(&fx, "noise", "code8");
    CHECK(leak_col == 3 && cast_col == 4 && loss_col == 5 && noise_col == 6);

    set_frame_value(&fx, 0u, leak_col, 2.0);
    set_frame_value(&fx, 1u, leak_col, 0.5);
    set_frame_value(&fx, 0u, cast_col, 6.0);
    set_frame_value(&fx, 1u, cast_col, 2.0);
    set_frame_value(&fx, 0u, loss_col, 1.0);
    set_frame_value(&fx, 1u, loss_col, 1.0);
    set_frame_value(&fx, 0u, noise_col, 1.0);
    set_frame_value(&fx, 1u, noise_col, 1.0);

    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.metric_count == 7u);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_never_improved(&result);

    leak = find_metric(&result, "ir_leakage");
    cast = find_metric(&result, "color_cast");
    loss = find_metric(&result, "visible_loss");
    noise = find_metric(&result, "noise");
    CHECK(leak != NULL && leak->valid && leak->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(leak != NULL && leak->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK_STR_EQ(leak != NULL ? leak->unit : NULL, "%");
    CHECK(leak != NULL && leak->a_value == 2.0 && leak->b_value == 0.5);
    CHECK(cast != NULL && cast->valid && cast->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(cast != NULL && cast->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK_STR_EQ(cast != NULL ? cast->unit : NULL, "code8");
    CHECK(cast != NULL && cast->a_value == 6.0 && cast->b_value == 2.0);
    CHECK(loss != NULL && loss->valid && loss->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(loss != NULL && loss->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(loss != NULL && loss->a_value == 1.0 && loss->b_value == 1.0);
    CHECK(noise != NULL && noise->valid && noise->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
    CHECK(noise != NULL && noise->a_value == 1.0 && noise->b_value == 1.0);

    /* Same improved leakage/cast but visible light loss and noise increase -> cost. */
    set_frame_value(&fx, 0u, loss_col, 1.0);
    set_frame_value(&fx, 1u, loss_col, 2.5);
    set_frame_value(&fx, 0u, noise_col, 1.0);
    set_frame_value(&fx, 1u, noise_col, 2.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(strstr(result.side_effect_note, "visible_loss") != NULL);
    CHECK(strstr(result.side_effect_note, "noise") != NULL);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    check_never_improved(&result);
    CHECK(strcmp(result.controlled_ab_reason, "capability_only_unverified") == 0);

    /* Multiple frames per arm are averaged for numeric observations. */
    init_valid_fixture(&fx);
    leak_col = add_value_column(&fx, "ir_leakage", "%");
    fx.doc.frame_count = 4u;
    set_frame_common(&fx, 2u, 'A', 1u, 1010.0);
    set_frame_common(&fx, 3u, 'B', 1u, 1010.0);
    set_frame_value(&fx, 0u, leak_col, 2.0);
    set_frame_value(&fx, 1u, leak_col, 0.5);
    set_frame_value(&fx, 2u, leak_col, 3.0);
    set_frame_value(&fx, 3u, leak_col, 1.5);
    set_frame_value(&fx, 2u, 0, 0.0);
    set_frame_value(&fx, 2u, 1, 0.0);
    set_frame_value(&fx, 2u, 2, 0.0);
    set_frame_value(&fx, 3u, 0, 1.0);
    set_frame_value(&fx, 3u, 1, 1.0);
    set_frame_value(&fx, 3u, 2, 0.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    leak = find_metric(&result, "ir_leakage");
    CHECK(leak != NULL && leak->valid);
    CHECK(leak != NULL && leak->a_value == 2.5 && leak->b_value == 1.0);
}

static void test_no_comparable_evidence(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    /* No frame rows at all. */
    init_valid_fixture(&fx);
    fx.doc.frame_count = 0u;
    fx.doc.frames = NULL;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "missing_value") != NULL);
    CHECK(illum != NULL && !illum->valid && strstr(illum->invalid_reason, "missing_value") != NULL);
    CHECK(contam != NULL && !contam->valid && strstr(contam->invalid_reason, "missing_value") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(result.side_effect_note, "not_measured") != NULL);
    check_never_improved(&result);

    /* Missing A arm frames -> unverified; metric A side cannot be fabricated. */
    init_valid_fixture(&fx);
    fx.frames[0] = fx.frames[1];
    fx.frames[0].arm = 'B';
    fx.doc.frame_count = 1u;
    /* Only the B row remains; arm A has no row. */
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_arm_frames") != NULL);

    /* B capability/illumination values missing -> invalid metrics, unverified. */
    init_valid_fixture(&fx);
    fx.frames[1].value_valid[0] = false;
    fx.frames[1].value_valid[1] = false;
    fx.frames[1].value_valid[2] = false;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence") != NULL);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "missing_value") != NULL);
    CHECK(illum != NULL && !illum->valid && strstr(illum->invalid_reason, "missing_value") != NULL);
    CHECK(contam != NULL && !contam->valid && strstr(contam->invalid_reason, "missing_value") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_never_improved(&result);

    /* Declared missing_fields on the aligned evidence frame blocks confirmation. */
    init_valid_fixture(&fx);
    copy_text(fx.frames[1].missing_fields, sizeof(fx.frames[1].missing_fields),
              "ir_capability_flag;ir_illumination_readback_flag");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_fields") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_never_improved(&result);

    /* Explicit per-frame reference unavailability blocks confirmation. */
    init_valid_fixture(&fx);
    fx.frames[1].reference_present = ISP_EVAL_TRACE_TRI_NO;
    copy_text(fx.frames[1].reference_missing, sizeof(fx.frames[1].reference_missing), "reference invalid on B");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "frame_reference_missing") != NULL);

    /* Missing contamination column but a measured side-effect observation still quantifies cost. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.values[2].name, sizeof(fx.doc.values[2].name), "ir_leakage");
    copy_text(fx.doc.values[2].unit, sizeof(fx.doc.values[2].unit), "%");
    {
        int loss_col = add_value_column(&fx, "visible_loss", "code8");
        set_frame_value(&fx, 0u, 2, 2.0);
        set_frame_value(&fx, 1u, 2, 0.5);
        set_frame_value(&fx, 0u, loss_col, 1.0);
        set_frame_value(&fx, 1u, loss_col, 2.0);
        CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
        contam = find_metric(&result, "normal_mode_contamination_flag");
        CHECK(contam != NULL && !contam->valid &&
              strstr(contam->invalid_reason, "missing_value") != NULL);
        /* Missing structured contamination field blocks hardware confirmation. */
        CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
        CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:normal_mode_contamination_flag") != NULL);
        CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
        CHECK(strstr(result.side_effect_note, "unmeasured") != NULL);
        CHECK(strstr(result.side_effect_note, "visible_loss") != NULL);
        check_never_improved(&result);
    }
}

static void test_log_format_invalid_cases(void)
{
    test_fixture fx;

    init_valid_fixture(&fx);
    fx.doc.trace_schema = 2u;
    check_format_invalid(&fx, "unsupported_trace_schema");

    init_valid_fixture(&fx);
    fx.doc.module = ISP_EVAL_TRACE_MODULE_AE_CONTROL;
    check_format_invalid(&fx, "module_mismatch");

    init_valid_fixture(&fx);
    copy_text(fx.doc.source, sizeof(fx.doc.source), "");
    check_format_invalid(&fx, "missing_metadata:source");

    init_valid_fixture(&fx);
    copy_text(fx.doc.time_basis, sizeof(fx.doc.time_basis), "frame_index");
    check_format_invalid(&fx, "unsupported_time_basis");

    init_valid_fixture(&fx);
    copy_text(fx.doc.device, sizeof(fx.doc.device), "bad\ndevice");
    check_format_invalid(&fx, "control_character_in_metadata");

    init_valid_fixture(&fx);
    fx.doc.event_count = 0u;
    check_format_invalid(&fx, "missing_events");

    init_valid_fixture(&fx);
    fx.doc.event_count = 2u;
    fx.doc.events[1] = fx.doc.events[0];
    check_format_invalid(&fx, "duplicate_event_id");

    init_valid_fixture(&fx);
    copy_text(fx.doc.events[0].kind, sizeof(fx.doc.events[0].kind), "bogus_kind");
    check_format_invalid(&fx, "invalid_event_kind");

    init_valid_fixture(&fx);
    fx.doc.events[0].time_valid = false;
    check_format_invalid(&fx, "event_time_missing");

    init_valid_fixture(&fx);
    fx.doc.events[0].time_ms = 0.0 / 0.0;
    check_format_invalid(&fx, "event_time_invalid");

    init_valid_fixture(&fx);
    copy_text(fx.doc.events[0].arm, sizeof(fx.doc.events[0].arm), "C");
    check_format_invalid(&fx, "invalid_event_arm");

    init_valid_fixture(&fx);
    fx.doc.reference_count = 2u;
    fx.doc.references[1] = fx.doc.references[0];
    check_format_invalid(&fx, "duplicate_reference_name");

    init_valid_fixture(&fx);
    fx.doc.references[0].present = ISP_EVAL_TRACE_TRI_UNKNOWN;
    check_format_invalid(&fx, "invalid_reference_present");

    init_valid_fixture(&fx);
    copy_text(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), "ir_capability_flag");
    check_format_invalid(&fx, "duplicate_value_column");

    init_valid_fixture(&fx);
    copy_text(fx.doc.values[0].name, sizeof(fx.doc.values[0].name), "time_ms");
    check_format_invalid(&fx, "value_column_overrides_core");

    init_valid_fixture(&fx);
    fx.doc.value_count = 2u;
    copy_text(fx.doc.values[1].unit, sizeof(fx.doc.values[1].unit), "");
    check_format_invalid(&fx, "missing_value_unit");

    init_valid_fixture(&fx);
    fx.doc.event_count = (size_t)ISP_EVAL_TRACE_MAX_EVENTS + 1u;
    check_format_invalid(&fx, "too_many_events");

    init_valid_fixture(&fx);
    fx.doc.reference_count = (size_t)ISP_EVAL_TRACE_MAX_REFERENCES + 1u;
    check_format_invalid(&fx, "too_many_references");

    init_valid_fixture(&fx);
    fx.doc.value_count = (size_t)ISP_EVAL_TRACE_MAX_VALUES + 1u;
    check_format_invalid(&fx, "too_many_value_columns");

    init_valid_fixture(&fx);
    fx.frames[1].arm = '?';
    check_format_invalid(&fx, "invalid_frame_arm");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].source, sizeof(fx.frames[1].source), "other/source");
    check_format_invalid(&fx, "frame_metadata_mismatch");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].device, sizeof(fx.frames[1].device), "");
    check_format_invalid(&fx, "frame_metadata_mismatch");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].scene, sizeof(fx.frames[1].scene), "other_scene");
    check_format_invalid(&fx, "frame_metadata_mismatch");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].config_applied, sizeof(fx.frames[1].config_applied), "");
    check_format_invalid(&fx, "empty_frame_config");

    init_valid_fixture(&fx);
    fx.frames[1].effective = (isp_eval_trace_tri_state)9;
    check_format_invalid(&fx, "invalid_frame_tri_state");

    init_valid_fixture(&fx);
    fx.frames[1].time_valid = false;
    check_format_invalid(&fx, "frame_time_missing");

    init_valid_fixture(&fx);
    fx.frames[1].time_ms = 0.0 / 0.0;
    check_format_invalid(&fx, "frame_time_invalid");

    init_valid_fixture(&fx);
    fx.doc.frame_count = 3u;
    set_frame_common(&fx, 2u, 'B', 1u, 999.0);
    check_format_invalid(&fx, "frame_time_regression");

    init_valid_fixture(&fx);
    fx.doc.frame_count = 3u;
    set_frame_common(&fx, 2u, 'B', 0u, 1010.0);
    check_format_invalid(&fx, "duplicate_frame_key");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].event_id, sizeof(fx.frames[1].event_id), "unknown_evt");
    check_format_invalid(&fx, "unknown_event_id");

    init_valid_fixture(&fx);
    copy_text(fx.frames[1].event_kind, sizeof(fx.frames[1].event_kind), "stimulus");
    check_format_invalid(&fx, "event_kind_mismatch");

    init_valid_fixture(&fx);
    fx.frames[1].event_time_ms = 1001.0;
    check_format_invalid(&fx, "event_time_mismatch");

    init_valid_fixture(&fx);
    fx.frames[1].values[0] = 0.0 / 0.0;
    check_format_invalid(&fx, "non_finite_value");

    init_valid_fixture(&fx);
    fx.doc.frames = NULL;
    check_format_invalid(&fx, "missing_frame_rows");

    init_valid_fixture(&fx);
    memset(fx.doc.trace_id, 'x', sizeof(fx.doc.trace_id));
    check_format_invalid(&fx, "unterminated_string:trace_id");
}

static void test_numeric_boundaries_and_api_errors(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *contam;

    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_rgbir(NULL, &result, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');

    init_valid_fixture(&fx);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_rgbir(&fx.doc, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');

    /* Flag values outside 0..1 are rejected as invalid metrics, never defaulted. */
    init_valid_fixture(&fx);
    set_frame_value(&fx, 1u, 0, 2.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    cap = find_metric(&result, "ir_capability_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "invalid_flag_value") != NULL);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    check_never_improved(&result);

    init_valid_fixture(&fx);
    set_frame_value(&fx, 1u, 1, -1.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(find_metric(&result, "ir_illumination_readback_flag") != NULL &&
          !find_metric(&result, "ir_illumination_readback_flag")->valid);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Conflicting flag values across frames on one arm are inconsistent. */
    init_valid_fixture(&fx);
    fx.doc.frame_count = 3u;
    set_frame_common(&fx, 2u, 'B', 1u, 1010.0);
    set_frame_value(&fx, 2u, 0, 0.0);
    set_frame_value(&fx, 2u, 1, 1.0);
    set_frame_value(&fx, 2u, 2, 0.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    cap = find_metric(&result, "ir_capability_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "inconsistent_flag_values") != NULL);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    /* Infinite observation value is a log format failure. */
    init_valid_fixture(&fx);
    fx.frames[1].values[2] = 1.0 / 0.0;
    check_format_invalid(&fx, "non_finite_value");

    /* Extremely large finite observations that overflow delta are invalid, no crash. */
    init_valid_fixture(&fx);
    {
        int col = add_value_column(&fx, "ir_leakage", "%");
        set_frame_value(&fx, 0u, col, DBL_MAX);
        set_frame_value(&fx, 1u, col, -DBL_MAX);
        CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
        CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
        CHECK(find_metric(&result, "ir_leakage") != NULL);
        CHECK(find_metric(&result, "ir_leakage") != NULL && !find_metric(&result, "ir_leakage")->valid);
        CHECK(strstr(find_metric(&result, "ir_leakage")->invalid_reason, "overflow") != NULL);
        CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    }

    /* UINT64_MAX frame_index is a valid key and must not overflow formatting. */
    init_valid_fixture(&fx);
    fx.frames[1].frame_index = UINT64_MAX;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Frame-level execution metadata unknown blocks confirmation. */
    init_valid_fixture(&fx);
    fx.frames[1].effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_execution_evidence") != NULL);

    init_valid_fixture(&fx);
    fx.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_execution_evidence") != NULL);

    /* Arm metadata unknown blocks confirmation as UNVERIFIED, not confirmed. */
    init_valid_fixture(&fx);
    fx.doc.arm_b.effective = ISP_EVAL_TRACE_TRI_UNKNOWN;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_execution_evidence:arm_b") != NULL);

    /* Stable=yes alone is not evidence: remove capability log and alignment proof. */
    init_valid_fixture(&fx);
    fx.frames[0].stable = ISP_EVAL_TRACE_TRI_YES;
    fx.frames[1].stable = ISP_EVAL_TRACE_TRI_YES;
    fx.frames[1].time_ms = 5000.0;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "events_not_aligned") != NULL);

    /* Extra side-effect column with missing A value stays invalid/unmeasured. */
    init_valid_fixture(&fx);
    {
        int col = add_value_column(&fx, "noise", "code8");
        set_frame_value(&fx, 1u, col, 2.0);
        CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
        CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
        CHECK(find_metric(&result, "noise") != NULL && !find_metric(&result, "noise")->valid);
        CHECK(strstr(find_metric(&result, "noise")->invalid_reason, "missing_value") != NULL);
        contam = find_metric(&result, "normal_mode_contamination_flag");
        CHECK(contam != NULL && contam->valid && contam->a_value == 0.0 && contam->b_value == 0.0);
        CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        CHECK(strstr(result.side_effect_note, "noise invalid") != NULL);
    }

    /* Inconsistent contamination flag invalidates side effect and blocks confirmation. */
    init_valid_fixture(&fx);
    fx.doc.frame_count = 3u;
    set_frame_common(&fx, 2u, 'B', 1u, 1010.0);
    set_frame_value(&fx, 2u, 0, 1.0);
    set_frame_value(&fx, 2u, 1, 1.0);
    set_frame_value(&fx, 2u, 2, 1.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(contam != NULL && !contam->valid &&
          strstr(contam->invalid_reason, "inconsistent_flag_values") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:normal_mode_contamination_flag") != NULL);

    /* Aligned B frame missing a structured value cannot borrow an unaligned frame's value. */
    init_valid_fixture(&fx);
    fx.doc.frame_count = 3u;
    set_frame_common(&fx, 2u, 'B', 1u, 5000.0);
    set_frame_value(&fx, 2u, 0, 1.0);
    set_frame_value(&fx, 2u, 1, 1.0);
    set_frame_value(&fx, 2u, 2, 0.0);
    fx.frames[1].value_valid[0] = false;
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    cap = find_metric(&result, "ir_capability_flag");
    CHECK(cap != NULL && cap->valid && cap->a_value == 0.0 && cap->b_value == 1.0);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "frame_missing_structured_value") != NULL);
}

static void test_fake_names_and_text_never_confirm(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    /* Fake rgbir/IR names and text + valid execution/reference, but no structured columns. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.trace_id, sizeof(fx.doc.trace_id), "rgbir_fake_trace");
    copy_text(fx.doc.source, sizeof(fx.doc.source), "rgbir_fake/logs");
    copy_text(fx.doc.device, sizeof(fx.doc.device), "rgbir-fake-board-fw");
    copy_text(fx.doc.scene, sizeof(fx.doc.scene), "rgbir_ir_scene");
    copy_text(fx.doc.references[0].expected, sizeof(fx.doc.references[0].expected),
              "rgbir_sensor_ir_capability_850nm_spec");
    fx.doc.references[0].has_value = true;
    fx.doc.references[0].value = 1.0;
    copy_text(fx.doc.references[0].unit, sizeof(fx.doc.references[0].unit), "flag");
    copy_text(fx.frames[0].source, sizeof(fx.frames[0].source), "rgbir_fake/logs");
    copy_text(fx.frames[0].device, sizeof(fx.frames[0].device), "rgbir-fake-board-fw");
    copy_text(fx.frames[0].scene, sizeof(fx.frames[0].scene), "rgbir_ir_scene");
    copy_text(fx.frames[1].source, sizeof(fx.frames[1].source), "rgbir_fake/logs");
    copy_text(fx.frames[1].device, sizeof(fx.frames[1].device), "rgbir-fake-board-fw");
    copy_text(fx.frames[1].scene, sizeof(fx.frames[1].scene), "rgbir_ir_scene");

    /* With real structured observations, confirmation is driven by them. */
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    check_required_metric_shape(&result);
    check_never_improved(&result);

    /* Remove all structured columns: names/text/spec/event/execution must not confirm. */
    fx.doc.value_count = 0u;
    memset(fx.frames, 0, sizeof(fx.frames));
    set_frame_common(&fx, 0u, 'A', 0u, 1000.0);
    set_frame_common(&fx, 1u, 'B', 0u, 1000.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:ir_capability_flag") != NULL);
    CHECK(result.hardware_evidence != ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(result.controlled_ab_reason, "capability_only_unverified");
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "missing_value") != NULL);
    CHECK(illum != NULL && !illum->valid && strstr(illum->invalid_reason, "missing_value") != NULL);
    CHECK(contam != NULL && !contam->valid && strstr(contam->invalid_reason, "missing_value") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    check_never_improved(&result);
}

static void test_missing_structured_columns_never_confirm(void)
{
    test_fixture fx;
    isp_eval_trace_result result;
    isp_eval_error err;
    const isp_eval_metric_result *cap;
    const isp_eval_metric_result *illum;
    const isp_eval_metric_result *contam;

    /* Missing capability observation column: no text/event/spec fallback. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.values[0].name, sizeof(fx.doc.values[0].name), "vendor_capability_flag");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:ir_capability_flag") != NULL);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    CHECK(cap != NULL && !cap->valid && strstr(cap->invalid_reason, "missing_value") != NULL);
    CHECK(illum != NULL && illum->valid && illum->a_value == 0.0 && illum->b_value == 1.0);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    check_never_improved(&result);

    /* Missing illumination readback column: config text/readback cannot substitute it. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.values[1].name, sizeof(fx.doc.values[1].name), "ir_lamp_state");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:ir_illumination_readback_flag") != NULL);
    illum = find_metric(&result, "ir_illumination_readback_flag");
    CHECK(illum != NULL && !illum->valid && strstr(illum->invalid_reason, "missing_value") != NULL);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);

    /* Missing contamination column: side effect unmeasured and hardware not confirmed. */
    init_valid_fixture(&fx);
    copy_text(fx.doc.values[2].name, sizeof(fx.doc.values[2].name), "vendor_metric");
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:normal_mode_contamination_flag") != NULL);
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(contam != NULL && !contam->valid && strstr(contam->invalid_reason, "missing_value") != NULL);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(strstr(result.side_effect_note, "unmeasured") != NULL);
    check_never_improved(&result);

    /* No observation columns at all (normal names/text) stays unverified. */
    init_valid_fixture(&fx);
    fx.doc.value_count = 0u;
    memset(fx.frames, 0, sizeof(fx.frames));
    set_frame_common(&fx, 0u, 'A', 0u, 1000.0);
    set_frame_common(&fx, 1u, 'B', 0u, 1000.0);
    CHECK(run_eval(&fx.doc, &result, &err) == ISP_EVAL_OK);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(strstr(result.hardware_evidence_reason, "missing_evidence:ir_capability_flag") != NULL);
    cap = find_metric(&result, "ir_capability_flag");
    illum = find_metric(&result, "ir_illumination_readback_flag");
    contam = find_metric(&result, "normal_mode_contamination_flag");
    CHECK(cap != NULL && !cap->valid);
    CHECK(illum != NULL && !illum->valid);
    CHECK(contam != NULL && !contam->valid);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    check_never_improved(&result);
}

int main(void)
{
    test_valid_device_record_confirmed();
    test_synthetic_never_hardware_validation();
    test_ordinary_bayer_distinguished();
    test_reference_gating();
    test_events_and_alignment();
    test_config_not_effective_and_contradictions();
    test_no_change_and_side_effect_cost();
    test_quantified_independent_measurements();
    test_no_comparable_evidence();
    test_log_format_invalid_cases();
    test_numeric_boundaries_and_api_errors();
    test_fake_names_and_text_never_confirm();
    test_missing_structured_columns_never_confirm();

    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_rgbir tests: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_rgbir tests: %d checks passed\n", g_checks);
    return 0;
}
