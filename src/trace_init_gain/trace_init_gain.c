/*
 * S01 init/version/gain-index trace evaluator.
 *
 * Evaluates only parseable in-memory device state/execution logs:
 * initialization readiness time, independent expected-state version and gain
 * index match flags, and unexpected reset count. Controlled A/B image-effect
 * comparison is not applicable (always UNVERIFIED): control/state setup is
 * never an image-quality improvement. Hardware execution evidence is only
 * considered for explicit device_record provenance with an independently
 * supplied expected_state reference, event-relative time alignment, required
 * observation values, and consistent request/readback/applied/effective rows.
 * Synthetic logs remain local self-check data and never prove hardware
 * execution.
 *
 * See docs/trace_init_gain.md for the frozen rules and thresholds.
 */
#include "trace_s_common.h"

#define TR_MODULE ISP_EVAL_TRACE_MODULE_INIT_GAIN
#define TR_REF_NAME "expected_state"

enum init_gain_metric_index {
    M_INIT_READY_MS = 0,
    M_VERSION_MATCH = 1,
    M_GAIN_INDEX_MATCH = 2,
    M_UNEXPECTED_RESET = 3,
    TR_METRIC_COUNT = 4
};

static const tr_metric_desc k_metrics[TR_METRIC_COUNT] = {
    {"init_ready_time_ms", "Initialization ready time", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER,
     "ms", TR_DOM_MS},
    {"version_match_flag", "Version matches independent expected state", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_HIGHER_IS_BETTER, "flag", TR_DOM_FLAG},
    {"gain_index_match_flag", "Gain index matches independent expected state", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_HIGHER_IS_BETTER, "flag", TR_DOM_FLAG},
    {"unexpected_reset_count", "Unexpected reset count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "count", TR_DOM_COUNT},
};

static const char *const k_event_priority[] = {"stimulus", "settle", "query", "capability",
                                               "perturbation", "restore", "reference", NULL};

static void set_reason(char *dst, size_t cap, const char *text)
{
    tr_copy_text(dst, cap, (text != NULL && text[0] != '\0') ? text : "unverified");
}

isp_eval_status isp_eval_trace_eval_init_gain(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    isp_eval_metric_result *slots[TR_METRIC_COUNT];
    tr_metric_obs obs[TR_METRIC_COUNT];
    tr_frame_sel sel;
    int cols[TR_METRIC_COUNT];
    size_t m;
    char reason[ISP_EVAL_REASON_MAX];
    char hw_reason[ISP_EVAL_REASON_MAX];
    char exec_reason[ISP_EVAL_REASON_MAX];
    const char *invalid_all;
    tr_exec_status exec_status;

    if (err != NULL) {
        isp_eval_error_clear(err);
    }
    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, TR_MODULE);
    if (!tr_add_metrics(out, k_metrics, (size_t)TR_METRIC_COUNT, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add init_gain metrics");
    }
    if (document == NULL) {
        tr_invalidate_all(slots, (size_t)TR_METRIC_COUNT, "invalid_argument");
        set_reason(out->log_format_reason, sizeof(out->log_format_reason), "invalid_argument");
        set_reason(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "invalid_argument");
        set_reason(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "invalid_argument");
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        set_reason(out->side_effect_note, sizeof(out->side_effect_note), "not_measured:invalid_argument");
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }

    if (!tr_log_format_ok(document, TR_MODULE, reason, sizeof(reason))) {
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        set_reason(out->log_format_reason, sizeof(out->log_format_reason), reason);
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        set_reason(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "log_format_invalid");
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        set_reason(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "log_format_invalid");
        out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        set_reason(out->side_effect_note, sizeof(out->side_effect_note), "not_measured:log_format_invalid");
        tr_invalidate_all(slots, (size_t)TR_METRIC_COUNT, "log_format_invalid");
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    set_reason(out->log_format_reason, sizeof(out->log_format_reason), "log_format_valid");

    for (m = 0u; m < (size_t)TR_METRIC_COUNT; ++m) {
        cols[m] = tr_find_value_col(document, k_metrics[m].id);
    }
    tr_select_frames(document, k_event_priority, cols, k_metrics, (size_t)TR_METRIC_COUNT, &sel);
    tr_extract_metrics(document, &sel, cols, k_metrics, (size_t)TR_METRIC_COUNT, obs);
    tr_apply_metrics(slots, obs, (size_t)TR_METRIC_COUNT);
    tr_compute_side_effect(out, &obs[M_UNEXPECTED_RESET], k_metrics[M_UNEXPECTED_RESET].id);

    /* Control/state initialization is not an image-quality A/B benefit. */
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    set_reason(out->controlled_ab_reason, sizeof(out->controlled_ab_reason),
               "controlled_ab_not_applicable:init_gain_state_only");

    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    hw_reason[0] = '\0';
    exec_reason[0] = '\0';
    invalid_all = tr_first_invalid(obs, (size_t)TR_METRIC_COUNT, (size_t)TR_METRIC_COUNT);

    if (sel.a == NULL || sel.b == NULL) {
        set_reason(hw_reason, sizeof(hw_reason),
                   sel.reason[0] != '\0' ? sel.reason : "event_time_not_aligned");
    } else if (!tr_missing_fields_reason(document, true, sel.a, sel.b, hw_reason, sizeof(hw_reason))) {
        /* reason filled */
    } else if (invalid_all != NULL) {
        set_reason(hw_reason, sizeof(hw_reason), invalid_all);
    } else if (!tr_selected_frame_refs_ok(sel.a, sel.b, hw_reason, sizeof(hw_reason))) {
        /* reason filled */
    } else if (!tr_required_ref_usable(document, TR_REF_NAME, hw_reason, sizeof(hw_reason))) {
        /* reason filled */
    } else if (!tr_device_provenance_ok(document, hw_reason, sizeof(hw_reason))) {
        /* reason filled */
    } else if ((exec_status = tr_execution_status(document, sel.a, sel.b, exec_reason,
                                                  sizeof(exec_reason))) != TR_EXEC_OK) {
        if (exec_status == TR_EXEC_CONTRADICTED) {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        } else if (exec_status == TR_EXEC_NOT_CONFIRMED) {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        }
        set_reason(hw_reason, sizeof(hw_reason), exec_reason);
    } else if (obs[M_VERSION_MATCH].b_value != 1.0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        set_reason(hw_reason, sizeof(hw_reason), "version_mismatch:arm_b");
    } else if (obs[M_GAIN_INDEX_MATCH].b_value != 1.0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        set_reason(hw_reason, sizeof(hw_reason), "gain_index_mismatch:arm_b");
    } else if (obs[M_UNEXPECTED_RESET].b_value > 0.0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        tr_fmt_text(hw_reason, sizeof(hw_reason), "unexpected_reset_count:%.6g", obs[M_UNEXPECTED_RESET].b_value);
    } else if (obs[M_INIT_READY_MS].b_value > TR_TIMEOUT_MS) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        tr_fmt_text(hw_reason, sizeof(hw_reason), "init_ready_timeout:%.6gms>1000ms", obs[M_INIT_READY_MS].b_value);
    } else {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
        set_reason(hw_reason, sizeof(hw_reason), "init_gain_execution_confirmed");
    }
    if (out->hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED && hw_reason[0] == '\0') {
        set_reason(hw_reason, sizeof(hw_reason), "init_gain_execution_confirmed");
    }
    set_reason(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), hw_reason);
    return ISP_EVAL_OK;
}
