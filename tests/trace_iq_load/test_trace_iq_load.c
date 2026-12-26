#include "test_s_harness.h"

static isp_eval_status run_iq_load(const ts_fixture *f, isp_eval_trace_result *out, isp_eval_error *err)
{
    return isp_eval_trace_eval_iq_load(&f->doc, out, err);
}

static void add_iq_values(ts_fixture *f, double load_a, double load_b, double cal_a, double cal_b,
                          double err_a, double err_b, double art_a, double art_b)
{
    (void)ts_add_value(f, "iq_load_confirm_flag", "flag", load_a, load_b);
    (void)ts_add_value(f, "calibration_match_flag", "flag", cal_a, cal_b);
    (void)ts_add_value(f, "sensitive_target_error", "code8", err_a, err_b);
    (void)ts_add_value(f, "calibration_artifact_count", "count", art_a, art_b);
}

static void expect_log_invalid(ts_fixture *f, const char *needle)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    size_t i;

    CHECK(run_iq_load(f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK(ts_reason_has(out.log_format_reason, needle));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    for (i = 0u; i < out.metric_count; ++i) {
        CHECK(!out.metrics[i].valid);
        CHECK_STR_EQ(out.metrics[i].invalid_reason, "log_format_invalid");
    }
}

static void test_null_and_schema(void)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_iq_load(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_trace_eval_iq_load(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out.module == ISP_EVAL_TRACE_MODULE_IQ_LOAD);
    CHECK(out.metric_count == 4u);
    m = ts_metric(&out, "iq_load_confirm_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0);
    m = ts_metric(&out, "calibration_match_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0);
    m = ts_metric(&out, "sensitive_target_error");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "code8") == 0);
    m = ts_metric(&out, "calibration_artifact_count");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "count") == 0);
}

static void test_positive_and_load_not_quality(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    m = ts_metric(&out, "sensitive_target_error");
    CHECK(m != NULL && m->valid && m->a_value == 30.0 && m->b_value == 8.0);
    m = ts_metric(&out, "iq_load_confirm_flag");
    CHECK(m != NULL && m->valid && m->a_value == 0.0 && m->b_value == 1.0);

    /* Load and checksum confirmation changed, but sensitive-target error did not. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "query");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 20.0, 20.0, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(ts_reason_has(out.controlled_ab_reason, "load_success_is_not_quality_gain"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 10.0, 30.0, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 4.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(ts_reason_has(out.side_effect_note, "calibration_artifact_count=4"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_load_and_calibration_flags(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 0.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "iq_load_not_confirmed"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "iq_load_not_confirmed"));
    CHECK(ts_metric(&out, "iq_load_confirm_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 0.0, 30.0, 8.0, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "calibration_mismatch"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "calibration_mismatch"));
    CHECK(ts_metric(&out, "calibration_match_flag")->valid);
}

static void test_significance_and_boundaries(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 10.0, 9.5, 0.0, 0.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);

    ts_set_value(&f, "sensitive_target_error", true, 10.0, true, 9.51);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    ts_set_value(&f, "sensitive_target_error", true, 10.0, true, 10.5);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);

    ts_set_value(&f, "sensitive_target_error", true, 10.0, true, 10.49);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);

    ts_set_value(&f, "sensitive_target_error", true, 0.0, true, 255.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(ts_metric(&out, "sensitive_target_error")->valid);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);

    ts_set_value(&f, "sensitive_target_error", true, 0.0, true, 255.01);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(!ts_metric(&out, "sensitive_target_error")->valid);
    CHECK(ts_reason_has(ts_metric(&out, "sensitive_target_error")->invalid_reason, "invalid_value_domain"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
}

static void test_event_alignment_readback_and_missing(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.frames[1].time_ms = 1099.5;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    f.frames[1].time_ms = 1101.0;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "event_time_not_aligned"));
    CHECK(!ts_metric(&out, "sensitive_target_error")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_ok_but_not_effective"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_metric(&out, "sensitive_target_error")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_set_value(&f, "sensitive_target_error", true, 30.0, false, 8.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "sensitive_target_error");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.frames[1].missing_fields, sizeof(f.frames[1].missing_fields), "calibration_match_flag");
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "missing_fields"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_fields"));
}

static void test_reference_synthetic_and_domain(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "synthetic_selfcheck");
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "readback_ok_but_not_effective"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "non_independent_reference"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "non_independent_reference"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, -1.0);
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "calibration_artifact_count");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.doc.values[2].unit, sizeof(f.doc.values[2].unit), "code16");
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "sensitive_target_error");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "unit_mismatch"));
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_iq_load(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "effective_yes_but_readback_no"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
}

static void test_log_format_errors(void)
{
    ts_fixture f;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.doc.time_basis, sizeof(f.doc.time_basis), "absolute_ms");
    expect_log_invalid(&f, "invalid_time_basis");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.frames[0].scene, sizeof(f.frames[0].scene), "other_scene");
    expect_log_invalid(&f, "frame_scene_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.frames[1].event_id, sizeof(f.frames[1].event_id), "missing_ev");
    expect_log_invalid(&f, "unknown_event_id");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.doc.frame_count = 1u;
    f.doc.frames = NULL;
    expect_log_invalid(&f, "missing_frame_rows");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    f.doc.values[0].name[0] = '\0';
    ts_copy(f.doc.values[0].name, sizeof(f.doc.values[0].name), "arm");
    expect_log_invalid(&f, "value_column_conflicts_core");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_IQ_LOAD, "calibration_expected", "stimulus");
    add_iq_values(&f, 0.0, 1.0, 0.0, 1.0, 30.0, 8.0, 0.0, 0.0);
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "different");
    expect_log_invalid(&f, "manifest_frame_conflict");
}

int main(void)
{
    test_null_and_schema();
    test_positive_and_load_not_quality();
    test_load_and_calibration_flags();
    test_significance_and_boundaries();
    test_event_alignment_readback_and_missing();
    test_reference_synthetic_and_domain();
    test_log_format_errors();
    ts_finish();
    return g_failures != 0 ? 1 : 0;
}
