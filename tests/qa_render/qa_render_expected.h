#ifndef QA_RENDER_EXPECTED_H
#define QA_RENDER_EXPECTED_H

#include "isp_eval/isp_eval.h"

#include <stddef.h>

#define QR_MODULE_COUNT 9
#define QR_CASE_COUNT 27
#define QR_MAX_MODULE_REFS 2
#define QR_MAX_MODULE_NEGS 16

typedef enum qr_behavior {
    QR_BEHAVIOR_IMPROVED = 0,
    QR_BEHAVIOR_SIDE_EFFECT = 1,
    QR_BEHAVIOR_NOCHANGE = 2
} qr_behavior;

typedef struct qr_module_expect {
    const char *module;
    const char *primary_roi;
    const char *guard_roi;
    isp_eval_ref_kind refs[QR_MAX_MODULE_REFS];
    int ref_count;
    int temporal;        /* 1 for adaptive_gamma / temperature_compensation */
    int color_chart;     /* 1 when target is ref.color_chart with grid */
} qr_module_expect;

typedef struct qr_case_expect {
    const char *module;
    const char *case_id;
    qr_behavior behavior;
    const char *behavior_id;
    const char *expected_verdict;
    const char *expected_side_effect;
    const char *expected_verdict_reason;
} qr_case_expect;

typedef enum qr_neg_action {
    QR_NEG_MISSING_REF = 0,
    QR_NEG_REF_SIZE_MISMATCH = 1,
    QR_NEG_SWITCH_UNCONFIRMED = 2,
    QR_NEG_MISSING_GUARD = 3,
    QR_NEG_WRONG_FRAME = 4,
    QR_NEG_TRUNCATED_MEDIA = 5,
    QR_NEG_TRUNCATED_REF = 6,
    QR_NEG_INVALID_REF = 7,
    QR_NEG_DEGENERATE_REF = 8,
    QR_NEG_REFS_IDENTICAL = 9,
    QR_NEG_REF_EQUALS_INPUT = 10,
    QR_NEG_GRID_DIMENSION_MISMATCH = 11
} qr_neg_action;

typedef struct qr_neg_expect {
    const char *module;
    qr_neg_action action;
    char kind_name[64];
    int ref_index;           /* index into module refs[], or -1 */
    int expected_exit;       /* 0 or 3 */
    int require_no_report;   /* 1 for exit 3 source/IO failures */
    int expect_unverified;   /* 1 for exit 0 negatives */
    int expect_unmeasured;   /* -1 ignore, 1 require side_effect=unmeasured */
    char reason_required[96];
    char reason_any[192];    /* '|' separated alternatives; empty = none */
    int strict_crops;        /* 1 = exact crop bytes for remaining ROIs */
    int allow_crop_error;    /* 1 = crop_error acceptable (wrong frame) */
} qr_neg_expect;

const qr_module_expect *qr_modules(size_t *count);
const qr_module_expect *qr_find_module(const char *module);
const qr_case_expect *qr_cases(size_t *count);
const qr_case_expect *qr_find_case(const char *case_id);
const qr_case_expect *qr_case_for_module_behavior(const char *module, qr_behavior behavior);
const qr_neg_expect *qr_negs_for_module(const char *module, size_t *count);
const char *qr_behavior_name(qr_behavior behavior);
int qr_expected_validate(char *err, size_t err_size);

#endif /* QA_RENDER_EXPECTED_H */
