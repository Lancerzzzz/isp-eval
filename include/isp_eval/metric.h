#ifndef ISP_EVAL_METRIC_H
#define ISP_EVAL_METRIC_H

#include "isp_eval/error.h"
#include "isp_eval/types.h"

typedef enum isp_eval_metric_role {
    ISP_EVAL_METRIC_ROLE_TARGET = 1,
    ISP_EVAL_METRIC_ROLE_SIDE_EFFECT = 2
} isp_eval_metric_role;

typedef enum isp_eval_metric_direction {
    ISP_EVAL_DIR_HIGHER_IS_BETTER = 1,
    ISP_EVAL_DIR_LOWER_IS_BETTER = 2,
    ISP_EVAL_DIR_NONE = 3 /* informational only */
} isp_eval_metric_direction;

/*
 * One numeric A/B metric. For a valid metric both values are finite and
 * in the stated unit/domain; for an invalid metric invalid_reason is
 * required and the values are not meaningful.
 */
typedef struct isp_eval_metric_result {
    char id[ISP_EVAL_METRIC_ID_MAX];
    char label[ISP_EVAL_LABEL_MAX];
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    char unit[ISP_EVAL_UNIT_MAX];
    bool valid;
    double a_value;
    double b_value;
    char invalid_reason[ISP_EVAL_REASON_MAX];
} isp_eval_metric_result;

typedef enum isp_eval_outcome {
    ISP_EVAL_OUTCOME_INCONCLUSIVE = 0,
    ISP_EVAL_OUTCOME_IMPROVED = 1,
    ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE = 2,
    ISP_EVAL_OUTCOME_WORSE = 3
} isp_eval_outcome;

typedef enum isp_eval_side_effect_status {
    ISP_EVAL_SIDE_EFFECT_UNMEASURED = 0,
    ISP_EVAL_SIDE_EFFECT_CLEAN = 1, /* measured, no obvious cost */
    ISP_EVAL_SIDE_EFFECT_COST = 2   /* measured, obvious cost */
} isp_eval_side_effect_status;

typedef enum isp_eval_verdict {
    ISP_EVAL_VERDICT_UNVERIFIED = 0,
    ISP_EVAL_VERDICT_IMPROVED = 1,
    ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE = 2,
    ISP_EVAL_VERDICT_IMPROVED_WITH_COST = 3,
    ISP_EVAL_VERDICT_WORSE = 4
} isp_eval_verdict;

/*
 * Result of one module evaluation, caller-allocated and filled through the
 * helpers below. The final verdict is derived by
 * isp_eval_module_result_finalize() using the frozen rules in
 * docs/contract.md (in particular: improvement without a measured side
 * effect is UNVERIFIED, never IMPROVED).
 */
typedef struct isp_eval_module_result {
    isp_eval_module module;
    isp_eval_metric_result metrics[ISP_EVAL_MAX_METRICS];
    size_t metric_count;
    isp_eval_outcome target_outcome;
    isp_eval_side_effect_status side_effect_status;
    char side_effect_note[ISP_EVAL_REASON_MAX];
    isp_eval_verdict verdict;
    char verdict_reason[ISP_EVAL_REASON_MAX];
} isp_eval_module_result;

const char *isp_eval_metric_role_name(isp_eval_metric_role role);
const char *isp_eval_direction_name(isp_eval_metric_direction direction);
const char *isp_eval_outcome_name(isp_eval_outcome outcome);
const char *isp_eval_side_effect_name(isp_eval_side_effect_status status);
const char *isp_eval_verdict_name(isp_eval_verdict verdict);

void isp_eval_module_result_init(isp_eval_module_result *result, isp_eval_module module);

/*
 * Append a zeroed metric entry (valid=false). Returns NULL if the result is
 * NULL/full or id/label/unit is NULL/empty.
 */
isp_eval_metric_result *isp_eval_module_result_add_metric(isp_eval_module_result *result, const char *id,
                                                          const char *label, isp_eval_metric_role role,
                                                          isp_eval_metric_direction direction, const char *unit);

void isp_eval_metric_set_valid(isp_eval_metric_result *metric, double a_value, double b_value);
void isp_eval_metric_set_invalid(isp_eval_metric_result *metric, const char *reason);

/* Force UNVERIFIED (e.g. missing reference / A-B mismatch) with reason. */
void isp_eval_module_result_set_unverified(isp_eval_module_result *result, const char *reason);

/* Set the one prominent side-effect check; note is required for CLEAN/COST. */
void isp_eval_module_result_set_side_effect(isp_eval_module_result *result, isp_eval_side_effect_status status,
                                            const char *note);

/*
 * Validate the result and derive verdict + verdict_reason from target
 * outcome, metric validity and side-effect status. Returns ISP_EVAL_OK on
 * success; ISP_EVAL_ERR_INVALID_ARG only for API misuse (e.g. measured
 * side effect without note, invalid metric without reason, non-finite
 * valid value).
 */
isp_eval_status isp_eval_module_result_finalize(isp_eval_module_result *result, isp_eval_error *err);

/* Returns b_value - a_value for a valid metric, otherwise 0.0. */
double isp_eval_metric_delta(const isp_eval_metric_result *metric);

#endif /* ISP_EVAL_METRIC_H */
