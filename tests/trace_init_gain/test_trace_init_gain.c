#include "test_s_harness.h"

static isp_eval_status run_init_gain(const ts_fixture *f, isp_eval_trace_result *out, isp_eval_error *err)
{
    return isp_eval_trace_eval_init_gain(&f->doc, out, err);
}

static void add_init_values(ts_fixture *f, double ready_a, double ready_b, double ver_a, double ver_b,
                            double gain_a, double gain_b, double reset_a, double reset_b)
{
    (void)ts_add_value(f, "init_ready_time_ms", "ms", ready_a, ready_b);
    (void)ts_add_value(f, "version_match_flag", "flag", ver_a, ver_b);
    (void)ts_add_value(f, "gain_index_match_flag", "flag", gain_a, gain_b);
    (void)ts_add_value(f, "unexpected_reset_count", "count", reset_a, reset_b);
}

static void expect_log_invalid(ts_fixture *f, const char *needle)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    size_t i;

    isp_eval_error_clear(&err);
    CHECK(run_init_gain(f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK(ts_reason_has(out.log_format_reason, needle));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(out.metric_count == 4u);
    for (i = 0u; i < out.metric_count; ++i) {
        CHECK(!out.metrics[i].valid);
        CHECK_STR_EQ(out.metrics[i].invalid_reason, "log_format_invalid");
    }
}

static void test_null_and_metric_schema(void)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_init_gain(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_init_gain(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out.module == ISP_EVAL_TRACE_MODULE_INIT_GAIN);
    CHECK(out.metric_count == 4u);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_UNVERIFIED);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    m = ts_metric(&out, "init_ready_time_ms");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "ms") == 0 && !m->valid);
    m = ts_metric(&out, "version_match_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0 && !m->valid);
    m = ts_metric(&out, "gain_index_match_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0 && !m->valid);
    m = ts_metric(&out, "unexpected_reset_count");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "count") == 0 && !m->valid);
}

static void test_positive_device_record(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 250.0, 100.0, 0.0, 1.0, 0.0, 1.0, 2.0, 0.0);
    isp_eval_error_clear(&err);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "not_applicable"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "confirmed"));
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(ts_reason_has(out.side_effect_note, "unexpected_reset_count=0"));
    CHECK(out.metric_count == 4u);
    m = ts_metric(&out, "init_ready_time_ms");
    CHECK(m != NULL && m->valid && m->a_value == 250.0 && m->b_value == 100.0);
    m = ts_metric(&out, "version_match_flag");
    CHECK(m != NULL && m->valid && m->a_value == 0.0 && m->b_value == 1.0);
    m = ts_metric(&out, "gain_index_match_flag");
    CHECK(m != NULL && m->valid && m->a_value == 0.0 && m->b_value == 1.0);
    m = ts_metric(&out, "unexpected_reset_count");
    CHECK(m != NULL && m->valid && m->a_value == 2.0 && m->b_value == 0.0);
}

static void test_init_vs_gain_and_side_effect(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "query");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "gain_index_mismatch"));
    CHECK(ts_metric(&out, "gain_index_match_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "query");
    add_init_values(&f, 200.0, 100.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "version_mismatch"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "settle");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 2.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "unexpected_reset_count"));
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(ts_reason_has(out.side_effect_note, "unexpected_reset_count=2"));
}

static void test_timeout_and_boundaries(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 1000.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_set_value(&f, "init_ready_time_ms", true, 200.0, true, 1000.001);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "init_ready_timeout"));
    CHECK(ts_metric(&out, "init_ready_time_ms")->valid);

    ts_set_value(&f, "init_ready_time_ms", true, 200.0, true, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_set_value(&f, "init_ready_time_ms", true, 200.0, true, -0.001);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(!ts_metric(&out, "init_ready_time_ms")->valid);
    CHECK(ts_reason_has(ts_metric(&out, "init_ready_time_ms")->invalid_reason, "invalid_value_domain"));
}

static void test_readback_applied_effective(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_ok_but_not_effective"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "not_applicable"));
    CHECK(ts_metric(&out, "version_match_flag")->valid);

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_YES;
    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "effective_yes_but_readback_no"));

    /* Per-row refinement of the manifest string is allowed. */
    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_YES;
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "mode=b;extra=1");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_copy(f.doc.arm_b.config_applied, sizeof(f.doc.arm_b.config_applied), "mode=c");
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "mode=c");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_applied_mismatch"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.arm_b.config_requested, sizeof(f.doc.arm_b.config_requested), "mode=x");
    ts_copy(f.frames[1].config_requested, sizeof(f.frames[1].config_requested), "mode=x");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "requested_applied_mismatch"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].config_readback[0] = '\0';
    f.doc.arm_b.config_readback[0] = '\0';
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_execution_evidence"));
}

static void test_synthetic_and_provenance(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "synthetic_selfcheck");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_metric(&out, "init_ready_time_ms")->valid);

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "lab_placeholder");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "non_device_provenance"));
}

static void test_references(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].valid = ISP_EVAL_TRACE_TRI_UNKNOWN;
    ts_copy(f.doc.references[0].missing_reason, sizeof(f.doc.references[0].missing_reason), "no expected-state capture");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_reference:expected_state"));
    CHECK(ts_metric(&out, "init_ready_time_ms")->valid);

    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_YES;
    f.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    ts_copy(f.doc.references[0].missing_reason, sizeof(f.doc.references[0].missing_reason), "checksum mismatch");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "invalid_reference:expected_state"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.references[0].independent = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "non_independent_reference"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.references[0].missing_reason, sizeof(f.doc.references[0].missing_reason), "claimed absent");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "reference_missing_reason"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.references[0].source[0] = '\0';
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_reference_source"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "reference.expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void test_alignment_missing_fields_and_values(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].time_ms = 1100.0;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    f.frames[1].time_ms = 1100.01;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "event_time_not_aligned"));
    CHECK(!ts_metric(&out, "init_ready_time_ms")->valid);
    CHECK(ts_reason_has(ts_metric(&out, "init_ready_time_ms")->invalid_reason, "event_time_not_aligned"));

    f.frames[1].time_ms = 1000.0;
    ts_copy(f.frames[1].missing_fields, sizeof(f.frames[1].missing_fields), "readback_ok");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_fields"));
    CHECK(ts_metric(&out, "version_match_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].reference_present = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "frame_reference_not_present"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    (void)ts_add_value(&f, "init_ready_time_ms", "ms", 200.0, 100.0);
    (void)ts_add_value(&f, "gain_index_match_flag", "flag", 0.0, 1.0);
    (void)ts_add_value(&f, "unexpected_reset_count", "count", 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    m = ts_metric(&out, "version_match_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value_column"));
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_set_value(&f, "version_match_flag", true, 0.0, false, 1.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "version_match_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value:version_match_flag:arm=B"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 2.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "version_match_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.values[0].unit, sizeof(f.doc.values[0].unit), "s");
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "init_ready_time_ms");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "unit_mismatch"));
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    {
        volatile double zero = 0.0;
        add_init_values(&f, zero / zero, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    }
    expect_log_invalid(&f, "nonfinite_observation");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    f.doc.frame_count = 0u;
    CHECK(run_init_gain(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "no_frame_rows"));
    CHECK(!ts_metric(&out, "init_ready_time_ms")->valid);
}

static void test_log_format_errors(void)
{
    ts_fixture f;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.trace_schema = 2u;
    expect_log_invalid(&f, "invalid_trace_schema");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.module = ISP_EVAL_TRACE_MODULE_BYPASS;
    expect_log_invalid(&f, "module_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.time_basis[0] = '\0';
    ts_copy(f.doc.time_basis, sizeof(f.doc.time_basis), "frame_index");
    expect_log_invalid(&f, "invalid_time_basis");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].source, sizeof(f.frames[1].source), "other_source");
    expect_log_invalid(&f, "frame_source_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].time_ms = 900.0;
    expect_log_invalid(&f, "frame_time_not_monotonic");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].time_valid = false;
    expect_log_invalid(&f, "invalid_frame_time");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.frame_count = 3u;
    f.frames[2] = f.frames[0];
    expect_log_invalid(&f, "duplicate_frame");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].event_id, sizeof(f.frames[1].event_id), "unknown");
    expect_log_invalid(&f, "unknown_event_id");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].event_kind, sizeof(f.frames[1].event_kind), "restore");
    expect_log_invalid(&f, "frame_event_kind_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].event_time_ms = 1001.0;
    expect_log_invalid(&f, "frame_event_time_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "mode=other");
    expect_log_invalid(&f, "manifest_frame_conflict");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].effective = (isp_eval_trace_tri_state)9;
    expect_log_invalid(&f, "invalid_frame_tristate");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].missing_reason[0] = '\0';
    expect_log_invalid(&f, "reference_missing_reason_required");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.values[0].name[0] = '\0';
    ts_copy(f.doc.values[0].name, sizeof(f.doc.values[0].name), "time_ms");
    expect_log_invalid(&f, "value_column_conflicts_core");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.values[1].unit[0] = '\0';
    expect_log_invalid(&f, "value_unit_empty");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    f.doc.frame_count = 1u;
    f.doc.frames = NULL;
    expect_log_invalid(&f, "missing_frame_rows");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_INIT_GAIN, "expected_state", "stimulus");
    add_init_values(&f, 200.0, 100.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.event_count = 0u;
    expect_log_invalid(&f, "missing_event");
}

int main(void)
{
    test_null_and_metric_schema();
    test_positive_device_record();
    test_init_vs_gain_and_side_effect();
    test_timeout_and_boundaries();
    test_readback_applied_effective();
    test_synthetic_and_provenance();
    test_references();
    test_alignment_missing_fields_and_values();
    test_log_format_errors();
    ts_finish();
    return g_failures != 0 ? 1 : 0;
}
