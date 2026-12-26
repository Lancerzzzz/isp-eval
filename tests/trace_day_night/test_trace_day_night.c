#include "test_s_harness.h"

static isp_eval_status run_day_night(const ts_fixture *f, isp_eval_trace_result *out, isp_eval_error *err)
{
    return isp_eval_trace_eval_day_night(&f->doc, out, err);
}

static void add_day_night_values(ts_fixture *f, double lat_a, double lat_b, double match_a, double match_b,
                                 double chatter_a, double chatter_b)
{
    (void)ts_add_value(f, "day_night_switch_latency_ms", "ms", lat_a, lat_b);
    (void)ts_add_value(f, "day_night_state_match_flag", "flag", match_a, match_b);
    (void)ts_add_value(f, "day_night_chatter_count", "count", chatter_a, chatter_b);
}

static void expect_log_invalid(ts_fixture *f, const char *needle)
{
    isp_eval_trace_result out;
    isp_eval_error err;
    size_t i;

    CHECK(run_day_night(f, &out, &err) == ISP_EVAL_OK);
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
    CHECK(isp_eval_trace_eval_day_night(NULL, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_trace_eval_day_night(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out.module == ISP_EVAL_TRACE_MODULE_DAY_NIGHT);
    CHECK(out.metric_count == 3u);
    m = ts_metric(&out, "day_night_switch_latency_ms");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "ms") == 0);
    m = ts_metric(&out, "day_night_state_match_flag");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_TARGET &&
          m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER && strcmp(m->unit, "flag") == 0);
    m = ts_metric(&out, "day_night_chatter_count");
    CHECK(m != NULL && m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT &&
          m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER && strcmp(m->unit, "count") == 0);
}

static void test_positive_switch_and_chatter(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    m = ts_metric(&out, "day_night_switch_latency_ms");
    CHECK(m != NULL && m->valid && m->a_value == 800.0 && m->b_value == 120.0);
    m = ts_metric(&out, "day_night_state_match_flag");
    CHECK(m != NULL && m->valid && m->a_value == 0.0 && m->b_value == 1.0);

    /* Same state and latency, but repeated back-and-forth chatter is a side-effect cost. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 100.0, 100.0, 1.0, 1.0, 0.0, 3.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(ts_reason_has(out.side_effect_note, "day_night_chatter_count=3"));

    /* Faster target switch with chatter is improved plus an independent side-effect cost. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 300.0, 100.0, 1.0, 1.0, 0.0, 2.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    /* Slower switch in B is worse while execution evidence remains confirmed. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 100.0, 300.0, 1.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    /* Identical A/B state is no significant change. */
    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "stimulus");
    add_day_night_values(&f, 100.0, 100.0, 1.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void test_state_mismatch_and_timeout(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 100.0, 1.0, 0.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
    CHECK(ts_reason_has(out.controlled_ab_reason, "day_night_target_state_lost"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "day_night_state_mismatch"));
    CHECK(ts_metric(&out, "day_night_state_match_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 100.0, 0.0, 0.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "day_night_target_state_not_matched"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONTRADICTED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 1500.0, 1000.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);

    ts_set_value(&f, "day_night_switch_latency_ms", true, 1500.0, true, 1000.001);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "day_night_switch_timeout"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "day_night_switch_timeout"));
    CHECK(ts_metric(&out, "day_night_switch_latency_ms")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 1500.0, 0.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void test_readback_reference_alignment_and_values(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_NOT_CONFIRMED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "readback_ok_but_not_effective"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_metric(&out, "day_night_state_match_flag")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.doc.references[0].present = ISP_EVAL_TRACE_TRI_NO;
    f.doc.references[0].valid = ISP_EVAL_TRACE_TRI_UNKNOWN;
    ts_copy(f.doc.references[0].missing_reason, sizeof(f.doc.references[0].missing_reason), "no scene reference");
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "missing_reference:day_night_scene"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].time_ms = 1101.0;
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "event_time_not_aligned"));
    CHECK(!ts_metric(&out, "day_night_switch_latency_ms")->valid);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_set_value(&f, "day_night_chatter_count", true, 0.0, false, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "day_night_chatter_count");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "missing_value"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(out.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_set_value(&f, "day_night_switch_latency_ms", true, 800.0, true, -5.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    m = ts_metric(&out, "day_night_switch_latency_ms");
    CHECK(m != NULL && !m->valid && ts_reason_has(m->invalid_reason, "invalid_value_domain"));
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].missing_fields, sizeof(f.frames[1].missing_fields), "day_night_state_match_flag");
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "missing_fields"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
}

static void test_synthetic_and_reference_alias(void)
{
    ts_fixture f;
    isp_eval_trace_result out;
    isp_eval_error err;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.provenance, sizeof(f.doc.provenance), "synthetic_selfcheck");
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    f.frames[1].effective = ISP_EVAL_TRACE_TRI_NO;
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.log_format == ISP_EVAL_TRACE_FORMAT_VALID);
    CHECK(out.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(ts_reason_has(out.controlled_ab_reason, "readback_ok_but_not_effective"));
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(ts_reason_has(out.hardware_evidence_reason, "synthetic_selfcheck"));

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "reference.day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    CHECK(run_day_night(&f, &out, &err) == ISP_EVAL_OK);
    CHECK(out.hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED);
}

static void test_log_format_errors(void)
{
    ts_fixture f;

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.doc.frames_csv, sizeof(f.doc.frames_csv), "");
    expect_log_invalid(&f, "missing_metadata:frames_csv");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].time_ms = 900.0;
    expect_log_invalid(&f, "frame_time_not_monotonic");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    ts_copy(f.frames[1].config_applied, sizeof(f.frames[1].config_applied), "mode=other");
    expect_log_invalid(&f, "manifest_frame_conflict");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].effective = (isp_eval_trace_tri_state)9;
    expect_log_invalid(&f, "invalid_frame_tristate");

    ts_fixture_init(&f, ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "day_night_scene", "perturbation");
    add_day_night_values(&f, 800.0, 120.0, 0.0, 1.0, 0.0, 0.0);
    f.frames[1].event_time_ms = 1000.5;
    expect_log_invalid(&f, "frame_event_time_mismatch");
}

int main(void)
{
    test_null_and_schema();
    test_positive_switch_and_chatter();
    test_state_mismatch_and_timeout();
    test_readback_reference_alignment_and_values();
    test_synthetic_and_reference_alias();
    test_log_format_errors();
    ts_finish();
    return g_failures != 0 ? 1 : 0;
}
