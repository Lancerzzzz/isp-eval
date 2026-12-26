#ifndef QA_OPTICS_EXPECTED_H
#define QA_OPTICS_EXPECTED_H

#include "isp_eval/isp_eval.h"

#include <stddef.h>
#include <stdint.h>

typedef struct qa_optics_case_expect {
    const char *module;
    const char *case_id;
    const char *behavior_id; /* improved / side_effect / nochange */
    const char *expected_verdict;
    const char *expected_side_effect;
    const char *expected_verdict_reason;
} qa_optics_case_expect;

typedef struct qa_optics_roi_expect {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    isp_eval_roi_role role;
} qa_optics_roi_expect;

typedef struct qa_optics_metric_expect {
    const char *id;
    const char *role;
    const char *direction;
    const char *unit;
} qa_optics_metric_expect;

typedef enum qa_optics_neg_kind {
    QA_OPTICS_NEG_SWITCH = 0,
    QA_OPTICS_NEG_MISSING_PRIMARY = 1,
    QA_OPTICS_NEG_MISSING_GUARD = 2,
    QA_OPTICS_NEG_MISSING_CORNER_TL = 3,
    QA_OPTICS_NEG_TRUNCATED_MEDIA = 4,
    QA_OPTICS_NEG_MISSING_MEDIA = 5,
    QA_OPTICS_NEG_AB_MISMATCH = 6,
    QA_OPTICS_NEG_COUNT = 7
} qa_optics_neg_kind;

typedef struct qa_optics_neg_expect {
    const char *module;
    qa_optics_neg_kind kind;
    const char *kind_name;
    int expect_exit;
    int require_no_report;
    const char *reason_substring;
    const char *alt_reason_substring; /* optional alternate accepted reason token */
    int require_unmeasured;
    int strict_crops;
    int forbid_crop_errors;
} qa_optics_neg_expect;

const qa_optics_case_expect *qa_optics_cases(size_t *count);
const qa_optics_case_expect *qa_optics_find_case(const char *case_id);
const qa_optics_case_expect *qa_optics_find_case_for_module(const char *module, const char *behavior_id);
size_t qa_optics_module_count(void);
const char *qa_optics_module_name(size_t index);
int qa_optics_module_index(const char *module);
const qa_optics_roi_expect *qa_optics_module_rois(const char *module, size_t *count);
const qa_optics_metric_expect *qa_optics_module_metrics(const char *module, size_t *count);
const qa_optics_neg_expect *qa_optics_negs(const char *module, size_t *count);
int qa_optics_expected_validate(char *err, size_t err_size);

#endif /* QA_OPTICS_EXPECTED_H */
