/*
 * S04 DUMMY trace evaluator.
 *
 * DUMMY is capability/interface log evidence only. The single diagnostic
 * metric dummy_interface_flag is never a quality score; there is no required
 * reference and no allowed quality-benefit claim. Both controlled A/B and
 * hardware evidence are ALWAYS UNVERIFIED with reason
 * capability_only_unverified, even when the interface flag is observed.
 * Missing interface log rows/values simply leave the metric invalid.
 *
 * See docs/trace_dummy.md for the frozen rules.
 */
#include "trace_s_common.h"

#define TR_MODULE ISP_EVAL_TRACE_MODULE_DUMMY

enum dummy_metric_index {
    M_DUMMY_INTERFACE = 0,
    TR_METRIC_COUNT = 1
};

static const tr_metric_desc k_metrics[TR_METRIC_COUNT] = {
    {"dummy_interface_flag", "DUMMY interface/capability marker (diagnostic only)",
     ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_NONE, "flag", TR_DOM_FLAG},
};

static const char *const k_event_priority[] = {"capability", "query", "stimulus", "settle",
                                               "perturbation", "restore", "reference", NULL};

static void set_reason(char *dst, size_t cap, const char *text)
{
    tr_copy_text(dst, cap, (text != NULL && text[0] != '\0') ? text : "unverified");
}

static void set_capability_outcomes(isp_eval_trace_result *out)
{
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    set_reason(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), "capability_only_unverified");
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    set_reason(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), "capability_only_unverified");
    out->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    set_reason(out->side_effect_note, sizeof(out->side_effect_note),
               "not_applicable:capability_only_no_quality_side_effect");
}

isp_eval_status isp_eval_trace_eval_dummy(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err)
{
    isp_eval_metric_result *slots[TR_METRIC_COUNT];
    tr_metric_obs obs[TR_METRIC_COUNT];
    tr_frame_sel sel;
    int cols[TR_METRIC_COUNT];
    char reason[ISP_EVAL_REASON_MAX];

    if (err != NULL) {
        isp_eval_error_clear(err);
    }
    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_trace_result_init(out, TR_MODULE);
    if (!tr_add_metrics(out, k_metrics, (size_t)TR_METRIC_COUNT, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add dummy metrics");
    }
    if (document == NULL) {
        tr_invalidate_all(slots, (size_t)TR_METRIC_COUNT, "invalid_argument");
        set_reason(out->log_format_reason, sizeof(out->log_format_reason), "invalid_argument");
        set_capability_outcomes(out);
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "document is null");
    }

    if (!tr_log_format_ok(document, TR_MODULE, reason, sizeof(reason))) {
        out->log_format = ISP_EVAL_TRACE_FORMAT_INVALID;
        set_reason(out->log_format_reason, sizeof(out->log_format_reason), reason);
        tr_invalidate_all(slots, (size_t)TR_METRIC_COUNT, "log_format_invalid");
        set_capability_outcomes(out);
        return ISP_EVAL_OK;
    }
    out->log_format = ISP_EVAL_TRACE_FORMAT_VALID;
    set_reason(out->log_format_reason, sizeof(out->log_format_reason), "log_format_valid");

    cols[0] = tr_find_value_col(document, k_metrics[0].id);
    tr_select_frames(document, k_event_priority, cols, k_metrics, (size_t)TR_METRIC_COUNT, &sel);
    tr_extract_metrics(document, &sel, cols, k_metrics, (size_t)TR_METRIC_COUNT, obs);
    tr_apply_metrics(slots, obs, (size_t)TR_METRIC_COUNT);

    /* Capability marker is diagnostic only: never a controlled effect or HW proof. */
    set_capability_outcomes(out);
    return ISP_EVAL_OK;
}
