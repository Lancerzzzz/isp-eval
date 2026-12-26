/*
 * S03 IQ/calibration load trace evaluator.
 *
 * Separates load result (iq_load_confirm_flag), calibration version/checksum
 * match against an independent calibration_expected reference, and the
 * sensitive-target error actually observed. A successful load is never
 * treated as an image-quality gain: controlled A/B can only be improved when
 * the sensitive_target_error decreases versus arm A with side-effect
 * artifacts measured. Hardware evidence requires explicit device_record
 * provenance, event-relative alignment and consistent execution fields.
 *
 * See docs/trace_iq_load.md for the frozen rules and thresholds.
 */
#include "trace_s_common.h"

#define TR_MODULE ISP_EVAL_TRACE_MODULE_IQ_LOAD
#define TR_REF_NAME "calibration_expected"

enum iq_load_metric_index {
    M_LOAD_CONFIRM = 0,
    M_CAL_MATCH = 1,
    M_SENSITIVE_ERROR = 2,
    M_ARTIFACTS = 3,
    TR_METRIC_COUNT = 4
};

static const tr_metric_desc k_metrics[TR_METRIC_COUNT] = {
    {"iq_load_confirm_flag", "IQ/calibration load confirmation", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_HIGHER_IS_BETTER, "flag", TR_DOM_FLAG},
    {"calibration_match_flag", "Calibration version/checksum match", ISP_EVAL_METRIC_ROLE_TARGET,
     ISP_EVAL_DIR_HIGHER_IS_BETTER, "flag", TR_DOM_FLAG},
    {"sensitive_target_error", "Sensitive target error vs independent calibration reference",
     ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_LOWER_IS_BETTER, "code8", TR_DOM_CODE8},
    {"calibration_artifact_count", "Calibration artifact count", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
     ISP_EVAL_DIR_LOWER_IS_BETTER, "count", TR_DOM_COUNT},
};

static const char *const k_event_priority[] = {"stimulus", "settle", "query", "perturbation",
                                               "restore", "capability", "reference", NULL};

static void set_reason(char *dst, size_t cap, const char *text)
{
    tr_copy_text(dst, cap, (text != NULL && text[0] != '\0') ? text : "unverified");
}

isp_eval_status isp_eval_trace_eval_iq_load(const isp_eval_trace_document *document,
                                            isp_eval_trace_result *out, isp_eval_error *err)
{
    isp_eval_metric_result *slots[TR_METRIC_COUNT];
    tr_metric_obs obs[TR_METRIC_COUNT];
    tr_frame_sel sel;
    int cols[TR_METRIC_COUNT];
    size_t m;
    char reason[ISP_EVAL_REASON_MAX];
    char ctl_reason[ISP_EVAL_REASON_MAX];
    char hw_reason[ISP_EVAL_REASON_MAX];
    char exec_reason[ISP_EVAL_REASON_MAX];
    const char *invalid_target;
    const char *invalid_all;
    tr_exec_status exec_status;
    double err_delta;
    bool resolved;

    if (err != NULL) {
        isp_eval_error_clear(err);
    }
    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, TR_MODULE);
    if (!tr_add_metrics(out, k_metrics, (size_t)TR_METRIC_COUNT, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add iq_load metrics");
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
    tr_compute_side_effect(out, &obs[M_ARTIFACTS], k_metrics[M_ARTIFACTS].id);

    invalid_target = tr_first_invalid(obs, (size_t)TR_METRIC_COUNT, M_ARTIFACTS);
    invalid_all = tr_first_invalid(obs, (size_t)TR_METRIC_COUNT, (size_t)TR_METRIC_COUNT);

    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    ctl_reason[0] = '\0';
    exec_reason[0] = '\0';
    resolved = false;
    if (sel.a == NULL || sel.b == NULL) {
        set_reason(ctl_reason, sizeof(ctl_reason), sel.reason[0] != '\0' ? sel.reason : "event_time_not_aligned");
    } else if (!tr_missing_fields_reason(document, false, sel.a, sel.b, ctl_reason, sizeof(ctl_reason))) {
        /* reason filled */
    } else if (invalid_target != NULL) {
        set_reason(ctl_reason, sizeof(ctl_reason), invalid_target);
    } else if (!obs[M_ARTIFACTS].valid) {
        tr_fmt_text(ctl_reason, sizeof(ctl_reason), "side_effect_not_measured:%s",
                    obs[M_ARTIFACTS].reason[0] != '\0' ? obs[M_ARTIFACTS].reason : "missing_value");
    } else if (!tr_selected_frame_refs_ok(sel.a, sel.b, ctl_reason, sizeof(ctl_reason))) {
        /* reason filled */
    } else if (!tr_required_ref_usable(document, TR_REF_NAME, ctl_reason, sizeof(ctl_reason))) {
        /* reason filled */
    } else if ((exec_status = tr_execution_status(document, sel.a, sel.b, exec_reason,
                                                  sizeof(exec_reason))) != TR_EXEC_OK) {
        set_reason(ctl_reason, sizeof(ctl_reason), exec_reason);
    } else if (obs[M_LOAD_CONFIRM].b_value != 1.0) {
        set_reason(ctl_reason, sizeof(ctl_reason), "iq_load_not_confirmed:arm_b");
    } else if (obs[M_CAL_MATCH].b_value != 1.0) {
        set_reason(ctl_reason, sizeof(ctl_reason), "calibration_mismatch:arm_b");
    } else {
        err_delta = obs[M_SENSITIVE_ERROR].b_value - obs[M_SENSITIVE_ERROR].a_value;
        if (err_delta <= -TR_CODE8_SIGNIFICANCE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
            set_reason(ctl_reason, sizeof(ctl_reason), "sensitive_target_error_improved");
        } else if (err_delta >= TR_CODE8_SIGNIFICANCE) {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
            set_reason(ctl_reason, sizeof(ctl_reason), "sensitive_target_error_worse");
        } else {
            out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            set_reason(ctl_reason, sizeof(ctl_reason),
                       "sensitive_target_no_significant_change:load_success_is_not_quality_gain");
        }
        resolved = true;
    }
    if (!resolved) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    }
    set_reason(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), ctl_reason);

    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    hw_reason[0] = '\0';
    exec_reason[0] = '\0';
    if (sel.a == NULL || sel.b == NULL) {
        set_reason(hw_reason, sizeof(hw_reason), sel.reason[0] != '\0' ? sel.reason : "event_time_not_aligned");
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
    } else if (obs[M_LOAD_CONFIRM].b_value != 1.0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        set_reason(hw_reason, sizeof(hw_reason), "iq_load_not_confirmed:arm_b");
    } else if (obs[M_CAL_MATCH].b_value != 1.0) {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        set_reason(hw_reason, sizeof(hw_reason), "calibration_mismatch:arm_b");
    } else {
        out->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
        set_reason(hw_reason, sizeof(hw_reason), "iq_load_execution_confirmed");
    }
    set_reason(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), hw_reason);
    return ISP_EVAL_OK;
}
