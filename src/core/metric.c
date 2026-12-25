#include "isp_eval/metric.h"

#include <float.h>
#include <stdio.h>
#include <string.h>

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1] = '\0';
}

static bool value_is_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

const char *isp_eval_metric_role_name(isp_eval_metric_role role)
{
    switch (role) {
    case ISP_EVAL_METRIC_ROLE_TARGET:
        return "target";
    case ISP_EVAL_METRIC_ROLE_SIDE_EFFECT:
        return "side_effect";
    default:
        return "unknown";
    }
}

const char *isp_eval_direction_name(isp_eval_metric_direction direction)
{
    switch (direction) {
    case ISP_EVAL_DIR_HIGHER_IS_BETTER:
        return "higher_is_better";
    case ISP_EVAL_DIR_LOWER_IS_BETTER:
        return "lower_is_better";
    case ISP_EVAL_DIR_NONE:
        return "none";
    default:
        return "unknown";
    }
}

const char *isp_eval_outcome_name(isp_eval_outcome outcome)
{
    switch (outcome) {
    case ISP_EVAL_OUTCOME_INCONCLUSIVE:
        return "inconclusive";
    case ISP_EVAL_OUTCOME_IMPROVED:
        return "improved";
    case ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE:
        return "no_significant_change";
    case ISP_EVAL_OUTCOME_WORSE:
        return "worse";
    default:
        return "unknown";
    }
}

const char *isp_eval_side_effect_name(isp_eval_side_effect_status status)
{
    switch (status) {
    case ISP_EVAL_SIDE_EFFECT_UNMEASURED:
        return "unmeasured";
    case ISP_EVAL_SIDE_EFFECT_CLEAN:
        return "clean";
    case ISP_EVAL_SIDE_EFFECT_COST:
        return "cost";
    default:
        return "unknown";
    }
}

const char *isp_eval_verdict_name(isp_eval_verdict verdict)
{
    switch (verdict) {
    case ISP_EVAL_VERDICT_UNVERIFIED:
        return "unverified";
    case ISP_EVAL_VERDICT_IMPROVED:
        return "improved";
    case ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE:
        return "no_significant_change";
    case ISP_EVAL_VERDICT_IMPROVED_WITH_COST:
        return "improved_with_cost";
    case ISP_EVAL_VERDICT_WORSE:
        return "worse";
    default:
        return "unknown";
    }
}

void isp_eval_module_result_init(isp_eval_module_result *result, isp_eval_module module)
{
    if (result == NULL) {
        return;
    }
    memset(result, 0, sizeof(*result));
    result->module = module;
    result->target_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
    result->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
}

isp_eval_metric_result *isp_eval_module_result_add_metric(isp_eval_module_result *result, const char *id,
                                                          const char *label, isp_eval_metric_role role,
                                                          isp_eval_metric_direction direction, const char *unit)
{
    isp_eval_metric_result *metric;

    if (result == NULL || result->metric_count >= ISP_EVAL_MAX_METRICS) {
        return NULL;
    }
    if (id == NULL || id[0] == '\0' || label == NULL || label[0] == '\0' || unit == NULL || unit[0] == '\0') {
        return NULL;
    }
    if (role != ISP_EVAL_METRIC_ROLE_TARGET && role != ISP_EVAL_METRIC_ROLE_SIDE_EFFECT) {
        return NULL;
    }
    if (direction != ISP_EVAL_DIR_HIGHER_IS_BETTER && direction != ISP_EVAL_DIR_LOWER_IS_BETTER &&
        direction != ISP_EVAL_DIR_NONE) {
        return NULL;
    }
    metric = &result->metrics[result->metric_count];
    memset(metric, 0, sizeof(*metric));
    copy_text(metric->id, sizeof(metric->id), id);
    copy_text(metric->label, sizeof(metric->label), label);
    copy_text(metric->unit, sizeof(metric->unit), unit);
    metric->role = role;
    metric->direction = direction;
    metric->valid = false;
    ++result->metric_count;
    return metric;
}

void isp_eval_metric_set_valid(isp_eval_metric_result *metric, double a_value, double b_value)
{
    if (metric == NULL) {
        return;
    }
    metric->valid = true;
    metric->a_value = a_value;
    metric->b_value = b_value;
    metric->invalid_reason[0] = '\0';
}

void isp_eval_metric_set_invalid(isp_eval_metric_result *metric, const char *reason)
{
    if (metric == NULL) {
        return;
    }
    metric->valid = false;
    metric->a_value = 0.0;
    metric->b_value = 0.0;
    copy_text(metric->invalid_reason, sizeof(metric->invalid_reason), (reason != NULL && reason[0] != '\0') ? reason : "unspecified");
}

void isp_eval_module_result_set_unverified(isp_eval_module_result *result, const char *reason)
{
    if (result == NULL) {
        return;
    }
    result->target_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
    result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
    copy_text(result->verdict_reason, sizeof(result->verdict_reason),
              (reason != NULL && reason[0] != '\0') ? reason : "unverified");
}

void isp_eval_module_result_set_side_effect(isp_eval_module_result *result, isp_eval_side_effect_status status,
                                            const char *note)
{
    if (result == NULL) {
        return;
    }
    if (status != ISP_EVAL_SIDE_EFFECT_UNMEASURED && status != ISP_EVAL_SIDE_EFFECT_CLEAN &&
        status != ISP_EVAL_SIDE_EFFECT_COST) {
        return;
    }
    result->side_effect_status = status;
    copy_text(result->side_effect_note, sizeof(result->side_effect_note), note);
}

isp_eval_status isp_eval_module_result_finalize(isp_eval_module_result *result, isp_eval_error *err)
{
    size_t i;
    bool has_target = false;
    bool target_invalid = false;
    char first_invalid_id[ISP_EVAL_METRIC_ID_MAX];
    char first_invalid_reason[ISP_EVAL_REASON_MAX];
    char preset_reason[ISP_EVAL_REASON_MAX];
    char message[ISP_EVAL_REASON_MAX];

    if (result == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result is null");
    }
    if (result->module == ISP_EVAL_MODULE_UNKNOWN) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result module is unknown");
    }
    if (result->metric_count > ISP_EVAL_MAX_METRICS) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "metric_count exceeds maximum");
    }
    if (result->side_effect_status != ISP_EVAL_SIDE_EFFECT_UNMEASURED &&
        result->side_effect_status != ISP_EVAL_SIDE_EFFECT_CLEAN &&
        result->side_effect_status != ISP_EVAL_SIDE_EFFECT_COST) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "invalid side_effect_status");
    }
    if (result->target_outcome != ISP_EVAL_OUTCOME_INCONCLUSIVE && result->target_outcome != ISP_EVAL_OUTCOME_IMPROVED &&
        result->target_outcome != ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE &&
        result->target_outcome != ISP_EVAL_OUTCOME_WORSE) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "invalid target_outcome");
    }

    first_invalid_id[0] = '\0';
    first_invalid_reason[0] = '\0';
    copy_text(preset_reason, sizeof(preset_reason), result->verdict_reason);

    for (i = 0; i < result->metric_count; ++i) {
        const isp_eval_metric_result *m = &result->metrics[i];
        if (m->id[0] == '\0' || m->label[0] == '\0' || m->unit[0] == '\0') {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "metric id/label/unit must be non-empty");
        }
        if (m->role != ISP_EVAL_METRIC_ROLE_TARGET && m->role != ISP_EVAL_METRIC_ROLE_SIDE_EFFECT) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "invalid metric role");
        }
        if (m->direction != ISP_EVAL_DIR_HIGHER_IS_BETTER && m->direction != ISP_EVAL_DIR_LOWER_IS_BETTER &&
            m->direction != ISP_EVAL_DIR_NONE) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "invalid metric direction");
        }
        if (!m->valid) {
            if (m->invalid_reason[0] == '\0') {
                (void)snprintf(message, sizeof(message), "metric '%s' is invalid without invalid_reason", m->id);
                message[sizeof(message) - 1] = '\0';
                return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, message);
            }
        } else if (!value_is_finite(m->a_value) || !value_is_finite(m->b_value)) {
            (void)snprintf(message, sizeof(message), "metric '%s' has non-finite value", m->id);
            message[sizeof(message) - 1] = '\0';
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, message);
        }
        if (m->role == ISP_EVAL_METRIC_ROLE_TARGET) {
            has_target = true;
            if (!m->valid && !target_invalid) {
                target_invalid = true;
                copy_text(first_invalid_id, sizeof(first_invalid_id), m->id);
                copy_text(first_invalid_reason, sizeof(first_invalid_reason), m->invalid_reason);
            }
        }
    }

    if ((result->side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN ||
         result->side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) &&
        result->side_effect_note[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG,
                                  "side_effect_note is required for a measured side effect");
    }
    if (result->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED && result->side_effect_note[0] == '\0') {
        copy_text(result->side_effect_note, sizeof(result->side_effect_note), "not_measured");
    }

    if (!has_target) {
        result->target_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
        result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason),
                  preset_reason[0] != '\0' ? preset_reason : "no_target_metric");
        return ISP_EVAL_OK;
    }
    if (target_invalid) {
        result->target_outcome = ISP_EVAL_OUTCOME_INCONCLUSIVE;
        result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        if (preset_reason[0] != '\0') {
            copy_text(result->verdict_reason, sizeof(result->verdict_reason), preset_reason);
        } else {
            (void)snprintf(message, sizeof(message), "target_metric_invalid: %s: %s", first_invalid_id,
                           first_invalid_reason);
            message[sizeof(message) - 1] = '\0';
            copy_text(result->verdict_reason, sizeof(result->verdict_reason), message);
        }
        return ISP_EVAL_OK;
    }
    if (result->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE) {
        result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason),
                  preset_reason[0] != '\0' ? preset_reason : "target_outcome_inconclusive");
        return ISP_EVAL_OK;
    }
    if (result->target_outcome == ISP_EVAL_OUTCOME_WORSE) {
        result->verdict = ISP_EVAL_VERDICT_WORSE;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason), "target_outcome_worse");
        return ISP_EVAL_OK;
    }
    if (result->target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE) {
        if (result->side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) {
            result->verdict = ISP_EVAL_VERDICT_WORSE;
            copy_text(result->verdict_reason, sizeof(result->verdict_reason),
                      "side_effect_cost_without_target_improvement");
        } else {
            result->verdict = ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE;
            copy_text(result->verdict_reason, sizeof(result->verdict_reason), "target_no_significant_change");
        }
        return ISP_EVAL_OK;
    }

    /* target_outcome == IMPROVED */
    switch (result->side_effect_status) {
    case ISP_EVAL_SIDE_EFFECT_CLEAN:
        result->verdict = ISP_EVAL_VERDICT_IMPROVED;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason), "target_improved");
        break;
    case ISP_EVAL_SIDE_EFFECT_COST:
        result->verdict = ISP_EVAL_VERDICT_IMPROVED_WITH_COST;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason), "target_improved_with_side_effect_cost");
        break;
    case ISP_EVAL_SIDE_EFFECT_UNMEASURED:
    default:
        result->verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        copy_text(result->verdict_reason, sizeof(result->verdict_reason), "side_effect_not_measured");
        break;
    }
    return ISP_EVAL_OK;
}

double isp_eval_metric_delta(const isp_eval_metric_result *metric)
{
    if (metric == NULL || !metric->valid || !value_is_finite(metric->a_value) || !value_is_finite(metric->b_value)) {
        return 0.0;
    }
    return metric->b_value - metric->a_value;
}
