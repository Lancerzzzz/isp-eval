#ifndef QA_HTML_EXPECTED_H
#define QA_HTML_EXPECTED_H

#include <stddef.h>

/*
 * Frozen v0.6 offline HTML report QA expectations.
 *
 * Cover all 77 synthetic image cases and 45 synthetic trace cases.  The
 * expected outcome/unit/direction/value fields are derived from the frozen
 * v0.5 baseline report contract and the generator design matrices, never
 * from the HTML presentation layer under test.
 */

#define QA_HTML_IMAGE_CASE_COUNT 77u
#define QA_HTML_TRACE_CASE_COUNT 45u
#define QA_HTML_CASE_COUNT 122u

typedef enum qa_html_kind {
    QA_HTML_KIND_IMAGE = 1,
    QA_HTML_KIND_TRACE = 2
} qa_html_kind;

typedef struct qa_html_case_expect {
    const char *fixture_set; /* legacy19 | detail15 | optics16 | render27 | trace45 */
    qa_html_kind kind;
    const char *case_id;
    const char *module;
    const char *outcome;     /* image verdict or trace controlled_ab */
    const char *side_effect; /* clean | cost | unmeasured */
    const char *log_format;  /* trace: valid; image: "" */
    const char *hardware_evidence; /* trace: unverified; image: "" */

    /* First role=target metric (report order), frozen for key-field checks. */
    const char *first_target_id;
    const char *first_target_unit;
    const char *first_target_direction; /* lower_is_better | higher_is_better | none */
    const char *first_target_a;         /* "" when first_target_valid == 0 */
    const char *first_target_b;
    const char *first_target_delta;
    int first_target_valid;

    unsigned int metric_count;
    unsigned int invalid_metric_count;
    unsigned int target_metric_count;
    unsigned int side_metric_count;
    unsigned int shown_side_cards; /* invalid or non-zero side_effect delta */
    unsigned int roi_count;        /* image crop lines; 0 for trace */
    unsigned int reference_count;  /* trace reference lines; 0 for image */
} qa_html_case_expect;

const qa_html_case_expect *qa_html_cases(size_t *count);
const qa_html_case_expect *qa_html_find_case(const char *case_id);
const char *qa_html_fixture_set_dir(const char *fixture_set);

/*
 * Validate internal consistency of the frozen table (counts, unique IDs,
 * 25 image modules and 15 trace modules coverage, trace synthetic hardware
 * unverified, DUMMY unverified/unmeasured, frozen metric/ROI/reference
 * totals). Returns 0 on success, -1 with a reason in err otherwise.
 */
int qa_html_expected_validate(char *err, size_t err_cap);

#endif /* QA_HTML_EXPECTED_H */
