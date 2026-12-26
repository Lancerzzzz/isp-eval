#include "test_s_harness.h"

static isp_eval_status run_dummy(const ts_fixture *f, isp_eval_trace_result *out, isp_eval_error *err)
{
    return isp_eval_trace_eval_dummy(&f->doc, out, err);
}

static void expect_capability_only(const isp_eval_trace_result *out)
{
    CHECK(out->controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK_STR_EQ(out->controlled_ab_reason, "capability_only_unverified");
    CHECK(out->hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK_STR_EQ(out->hardware_evidence_reason, "capability_only_unverified");
    CHECK(out->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(ts_reason_has(out->side_effect_note, "capability_only_no_quality_side_effect"));
}

static void expect_log_invalid(ts_fixture *f, const char *needle)
{
    isp_eval_trace_result out;
    isp_eval_error err;

    CHECK(run_dummy(f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_INVALID);
    CHECK(ts_reason_has(out.log_format_reason, needle));
    CHECK(out.metric_count == 1u);
    CHECK(!out.metrics[0].valid);
    CHECK_STR_EQ(out.metrics[0].invalid_reason, "log_format_invalid");
    expect_capability_only(&out);
}

static void test_null_and_schema(void)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    isp_eval_error_clear(&err);
    CHECK(isp_eval_trace_eval_dummy(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_trace_eval_dummy(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out.module == ISP_EVAL_TRACE_MODULE_DUMMY);
    CHECK(out.metric_count == 1u);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET && m->direction == ISP_EVAL_DIR_NONE &&
          strcmp(m->unit, "flag") == 0 && !m->valid);
    expect_capability_only(&out);
}

static void test_flag_observed_never_improved(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.metric_count == 1u);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && m->valid && m->a_value == 0.0 && m->b_value == 1.0);
    expect_capability_only(&out);

    /* A and B both reporting the same capability flag is still capability-only. */
    ts_set_value(&f, "dummy_interface_flag", true, 1.0, true, 1.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(ts_metric(&out, "dummy_interface_flag")->valid);
    expect_capability_only(&out);

    ts_set_value(&f, "dummy_interface_flag", true, 0.0, true, 0.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(ts_metric(&out, "dummy_interface_flag")->valid);
    expect_capability_only(&out);

    /* Synthetic or device provenance makes no difference: never hardware evidence. */
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "device_record");
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    expect_capability_only(&out);
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "synthetic_selfcheck");
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    expect_capability_only(&out);
}

static void test_missing_interface_log_and_domain(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value_column"));
    expect_capability_only(&out);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    ts_set_value(&f, "dummy_interface_flag", true, 0.0, false, 1.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value"));
    expect_capability_only(&out);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 2.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));
    expect_capability_only(&out);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "boolean", 0.0, 1.0);
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "dummy_interface_flag");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "unit_mismatch"));
    expect_capability_only(&out);
}

static void test_alignment_and_missing_fields(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    f.frames[1].time_ms = 1100.0;
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(ts_metric(&out, "dummy_interface_flag")->valid);
    expect_capability_only(&out);

    f.frames[1].time_ms = 1100.01;
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(!ts_metric(&out, "dummy_interface_flag")->valid);
    CHECK(ts_reason_has(ts_metric(&out, "dummy_interface_flag")->invalid_reason, "event_time_not_aligned"));
    expect_capability_only(&out);

    f.frames[1].time_ms = 1000.0;
    ts_copy(f.frames[1].missing_fields, sizeof(f.frames[1].missing_fields), "dummy_interface_flag");
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    expect_capability_only(&out);

    f.doc.frame_count = 0u;
    CHECK(run_dummy(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(!ts_metric(&out, "dummy_interface_flag")->valid);
    expect_capability_only(&out);
}

static void test_log_format_errors(void)
{
    ts_fixture f;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    f.doc.trace_schema = 2u;
    expect_log_invalid(&f, "invalid_trace_schema");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    f.doc.module = ISP_EVAL_TRACE_MODULE_BYPASS;
    expect_log_invalid(&f, "module_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    ts_copy(f.frames[1].source, sizeof(f.frames[1].source), "other_source");
    expect_log_invalid(&f, "frame_source_mismatch");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    f.frames[1].time_ms = 900.0;
    expect_log_invalid(&f, "frame_time_not_monotonic");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    ts_copy(f.frames[1].event_id, sizeof(f.frames[1].event_id), "unknown_event");
    expect_log_invalid(&f, "unknown_event_id");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DUMMY, NULL, "capability");
    (void)ts_add_value(&f, "dummy_interface_flag", "flag", 0.0, 1.0);
    ts_copy(f.doc.references[0].name, sizeof(f.doc.references[0].name), "optional_ref");
    ts_copy(f.doc.references[0].kind, sizeof(f.doc.references[0].kind), "optional_ref");
    ts_copy(f.doc.references[0].source, sizeof(f.doc.references[0].source), "independent/reference");
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].missing_reason[0] = '\0';
    f.doc.reference_count = 1u;
    expect_log_invalid(&f, "reference_missing_reason_required");
}

int main(void)
{
    test_null_and_schema();
    test_flag_observed_never_improved();
    test_missing_interface_log_and_domain();
    test_alignment_and_missing_fields();
    test_log_format_errors();
    ts_finish();
    return g_failures != 0 ? 1 : 0;
}
