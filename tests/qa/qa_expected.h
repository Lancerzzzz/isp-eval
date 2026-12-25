#ifndef ISP_EVAL_QA_EXPECTED_H
#define ISP_EVAL_QA_EXPECTED_H

#include "isp_eval/isp_eval.h"
#include <stddef.h>

/*
 * Frozen QA expectation table for the 18 W9 synthetic self-check cases.
 *
 * These expectations come from docs/contract.md and docs/synth.md (analytic
 * scenario definitions), NOT from any evaluator output. They are deliberately
 * kept in tests/qa so QA can detect drift in the generator manifests or in
 * module/report/CLI behaviour without relaxing criteria.
 */

typedef enum qa_case_kind {
    QA_KIND_3DNR = 0,
    QA_KIND_HDR,
    QA_KIND_WDR,
    QA_KIND_ALSC,
    QA_KIND_CCM,
    QA_KIND_DEMOSAIC
} qa_case_kind;

typedef enum qa_variant {
    QA_VARIANT_POSITIVE = 0,
    QA_VARIANT_SIDE_EFFECT,
    QA_VARIANT_NOCHANGE,
    QA_VARIANT_UNVERIFIED_NEGATIVE
} qa_variant;

typedef struct qa_ref_expect {
    isp_eval_ref_kind kind;
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
} qa_ref_expect;

typedef struct qa_roi_expect {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    isp_eval_roi_role role;
} qa_roi_expect;

typedef struct qa_case_expect {
    const char *case_id;
    const char *module_token;
    isp_eval_module module;
    qa_case_kind kind;
    qa_variant variant;
    const char *variant_comment;
    const char *expected_verdict;
    const char *expected_verdict_reason;
    isp_eval_side_effect_status expected_side_effect;
    isp_eval_pixel_format format;
    const char *format_token;
    uint32_t width;
    uint32_t height;
    uint32_t source_frames;
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    const qa_ref_expect *refs;
    size_t ref_count;
    const qa_roi_expect *rois;
    size_t roi_count;
} qa_case_expect;

#define QA_CASE_COUNT 19u

const qa_case_expect *qa_cases(size_t *count);
const qa_case_expect *qa_find_case(const char *case_id);
const char *qa_variant_comment(qa_variant variant);
const char *qa_expected_reason_for(const char *verdict, isp_eval_side_effect_status side);
isp_eval_verdict qa_verdict_from_name(const char *name);
/* Exact match unless the expected string contains '*' wildcards. */
int qa_reason_matches(const char *expected, const char *actual);
int qa_validate_expected_table(char *err, size_t err_size);

/* E2E case names: the 18 normal cases plus the negative cases. */
typedef struct qa_e2e_case {
    const char *name;
    const char *base_case_id; /* NULL for synthetic negative cases derived below */
} qa_e2e_case;

const qa_e2e_case *qa_e2e_cases(size_t *count);
const qa_e2e_case *qa_e2e_find(const char *name);
int qa_e2e_is_negative(const char *name);

#endif /* ISP_EVAL_QA_EXPECTED_H */
