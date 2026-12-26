#ifndef QA_DETAIL_EXPECTED_H
#define QA_DETAIL_EXPECTED_H

#include <stddef.h>

/* Frozen v0.2 detail-module behaviors (independent of module analysis code). */
typedef enum qd_behavior {
    QD_BEHAVIOR_IMPROVED = 0,
    QD_BEHAVIOR_NOCHANGE = 1,
    QD_BEHAVIOR_COST = 2,
    QD_BEHAVIOR_COUNT = 3
} qd_behavior;

typedef struct qd_case_expect {
    const char *module;          /* manifest module token */
    qd_behavior behavior;
    const char *behavior_id;     /* stable QA identifier */
    const char *expected_verdict;
    const char *expected_side_effect;
    const char *expected_verdict_reason;
    int expect_target_improved;  /* 1 for improved and improved_with_cost */
} qd_case_expect;

typedef enum qd_neg_kind {
    QD_NEG_SWITCH = 0,
    QD_NEG_MISSING_GUARD = 1,
    QD_NEG_TRUNCATED = 2,
    QD_NEG_AB_MISMATCH = 3,
    QD_NEG_GUARD_OOB = 4,
    QD_NEG_COUNT = 5
} qd_neg_kind;

typedef struct qd_neg_expect {
    qd_neg_kind kind;
    const char *kind_name;
    const char *reason_substring; /* NULL when no report is expected */
    int expect_exit;
    int require_unmeasured;
    int require_no_report;
} qd_neg_expect;

const qd_case_expect *qd_case_expects(size_t *count);
const qd_case_expect *qd_find_case_expect(const char *module, qd_behavior behavior);
const qd_case_expect *qd_find_case_expect_by_module_index(size_t module_index, qd_behavior behavior);
const char *qd_detail_module_name(size_t module_index);
size_t qd_detail_module_count(void);
int qd_module_is_detail(const char *module);
const char *qd_behavior_id(qd_behavior behavior);
const qd_neg_expect *qd_neg_expects(size_t *count);

/* Validates the frozen inventory; returns 0 on success, -1 with err text. */
int qd_expected_table_validate(char *err, size_t err_size);

#endif /* QA_DETAIL_EXPECTED_H */
