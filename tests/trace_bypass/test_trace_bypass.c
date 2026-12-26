#include "test_s_harness.h"

static isp_eval_status run_bypass(const ts_fixture *f, isp_eval_trace_result *out, isp_eval_error *err)
{
    return isp_eval_trace_eval_bypass(&f->doc, out, err);
}

static void add_bypass_values(ts_fixture *f, double flag_a, double flag_b, double err_a, double err_b,
                              double lat_a, double lat_b, double art_a, double art_b)
{
    (void)ts_add_value(f, "bypass_readback_confirm_flag", "flag", flag_a, flag_b);
    (void)ts_add_value(f, "restore_error", "code8", err_a, err_b);
    (void)ts_add_value(f, "restore_latency_ms", "ms", lat_a, lat_b);
    (void)ts_add_value(f, "bypass_artifact_count", "count", art_a, art_b);
}

static void expect_log_invalid(ts_fixture *f, const char *needle)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    size_t i;

    CHECK(run_bypass(f, &out, &err) == ISP_EVAL_OK);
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
    CHECK(isp_eval_trace_eval_bypass(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_trace_eval_bypass(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out.module == ISP_EVAL_TRACE_MODULE_BYPASS);
    CHECK(out.metric_count == 4u);
    m = ts_metric(&out, "bypass_readback_confirm_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0);
    m = ts_metric(&out, "restore_error");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "code8") == 0);
    m = ts_metric(&out, "restore_latency_ms");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "ms") == 0);
    m = ts_metric(&out, "bypass_artifact_count");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "count") == 0);
}

static void test_positive_and_bypass_activation_not_gain(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    m = ts_metric(&out, "restore_error");
    CHECK(m != NULL && m->valid && m->a_value == 20.0 && m->b_value == 5.0);
    m = ts_metric(&out, "restore_latency_ms");
    CHECK(m != NULL && m->valid && m->a_value == 500.0 && m->b_value == 100.0);

    /* Bypass confirmation changes from 0 to 1, but restoration fidelity is unchanged. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 10.0, 10.0, 200.0, 200.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(ts_reason_has(out.controlled_ab_reason, "bypass_activation_is_not_quality_gain"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Worse restoration effect does not erase execution evidence. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 10.0, 30.0, 200.0, 500.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Artifact side effect is measured separately from the target outcome. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 3.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(ts_reason_has(out.side_effect_note, "bypass_artifact_count=3"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
}

static void test_event_priority_and_alignment(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "perturbation");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    /* Add an earlier perturbation event; restore event at 2000 is prioritized. */
    ts_copy(f.doc.events[1].id, sizeof(f.doc.events[1].id), "restore_ev");
    ts_copy(f.doc.events[1].kind, sizeof(f.doc.events[1].kind), "restore");
    f.doc.events[1].time_ms = 2000.0;
    f.doc.events[1].time_valid = true;
    ts_copy(f.doc.events[1].arm, sizeof(f.doc.events[1].arm), "both");
    f.doc.event_count = 2u;
    f.frames[0].time_ms = 2000.0;
    f.frames[1].time_ms = 2000.0;
    ts_copy(f.frames[0].event_id, sizeof(f.frames[0].event_id), "restore_ev");
    ts_copy(f.frames[1].event_id, sizeof(f.frames[1].event_id), "restore_ev");
    ts_copy(f.frames[0].event_kind, sizeof(f.frames[0].event_kind), "restore");
    ts_copy(f.frames[1].event_kind, sizeof(f.frames[1].event_kind), "restore");
    f.frames[0].event_time_ms = 2000.0;
    f.frames[1].event_time_ms = 2000.0;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.frames[1].time_ms = 1100.0;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    f.frames[1].time_ms = 1100.5;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "event_time_not_aligned"));
    CHECK(!ts_metric(&out, "restore_error")->valid);
}

static void test_timeout_and_readback_effective(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 1500.0, 1000.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_set_value(&f, "restore_latency_ms", true, 1500.0, true, 1000.001);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "restore_latency_timeout"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "restore_latency_timeout"));
    CHECK(ts_metric(&out, "restore_latency_ms")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_ok_but_not_effective"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "readback_ok_but_not_effective"));
    CHECK(ts_metric(&out, "restore_error")->valid);

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_YES;
    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "effective_yes_but_readback_no"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);

    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_YES;
    ts_copy(f.doc.arm_b.config_applied, sizeof(f.doc.arm_b.config_applied), "mode=other");
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "mode=other");
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_applied_mismatch"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.frames[1].config_readback[0] = '\0';
    f.doc.arm_b.config_readback[0] = '\0';
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_execution_evidence"));
}

static void test_flags_reference_and_side_effect_missing(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 0.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "bypass_readback_not_confirmed"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "bypass_readback_not_confirmed"));
    CHECK(ts_metric(&out, "bypass_readback_confirm_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].valid = ISP_EVAL_TRACE_TRI_UNKNOWN;
    ts_copy(f.doc.references[0].missing_reason, sizeof(f.doc.references[0].missing_reason), "no restore reference");
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "missing_reference:restore_reference"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_reference:restore_reference"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    (void)ts_add_value(&f, "bypass_readback_confirm_flag", "flag", 0.0, 1.0);
    (void)ts_add_value(&f, "restore_error", "code8", 20.0, 5.0);
    (void)ts_add_value(&f, "restore_latency_ms", "ms", 500.0, 100.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "side_effect_not_measured"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    m = ts_metric(&out, "bypass_artifact_count");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value_column"));
}

static void test_synthetic_and_domain(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "synthetic_selfcheck");
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    f.frames[1].readback_ok = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "not_effective"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 2.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "bypass_readback_confirm_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_set_value(&f, "restore_error", true, 20.0, true, 300.0);
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "restore_error");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_copy(f.frames[1].missing_fields, sizeof(f.frames[1].missing_fields), "restore_error");
    CHECK(run_bypass(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "missing_fields"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "missing_fields"));
}

static void test_log_format_errors(void)
{
    ts_fixture f;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.doc.trace_schema = 0u;
    expect_log_invalid(&f, "invalid_trace_schema");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.doc.module = ISP_EVAL_TRACE_MODULE_DAY_NIGHT;
    expect_log_invalid(&f, "module_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_copy(f.doc.device, sizeof(f.doc.device), "other_device");
    f.frames[1].device[0] = '\0';
    ts_copy(f.frames[0].device, sizeof(f.frames[0].device), "unit_device");
    ts_copy(f.doc.device, sizeof(f.doc.device), "unit_device");
    ts_copy(f.frames[1].device, sizeof(f.frames[1].device), "other_device");
    expect_log_invalid(&f, "frame_device_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_copy(f.frames[1].config_requested, sizeof(f.frames[1].config_requested), "mode=x");
    expect_log_invalid(&f, "manifest_frame_conflict");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    ts_copy(f.frames[1].event_kind, sizeof(f.frames[1].event_kind), "settle");
    expect_log_invalid(&f, "frame_event_kind_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.frames[1].reference_independent = (isp_eval_trace_tri_state)7;
    expect_log_invalid(&f, "invalid_frame_tristate");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_YES;
    f.doc.references[0].valid = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].missing_reason[0] = '\0';
    expect_log_invalid(&f, "reference_missing_reason_required");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_BYPASS, "restore_reference", "restore");
    add_bypass_values(&f, 0.0, 1.0, 20.0, 5.0, 500.0, 100.0, 0.0, 0.0);
    f.frames[1].time_valid = false;
    expect_log_invalid(&f, "invalid_frame_time");
}

int main(void)
{
    test_null_and_schema();
    test_positive_and_bypass_activation_not_gain();
    test_event_priority_and_alignment();
    test_timeout_and_readback_effective();
    test_flags_reference_and_side_effect_missing();
    test_synthetic_and_domain();
    test_log_format_errors();
    ts_finish();
    return g_failures != 0 ? 1 : 0;
}
