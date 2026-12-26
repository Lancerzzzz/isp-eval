#ifndef QA_HTML_CHECK_H
#define QA_HTML_CHECK_H

#include "qa_html_expected.h"
#include "qa_html_report.h"
#include "qa_html_util.h"

/*
 * Verify the document shell, offline/security invariants, inline CSS media
 * queries and every embedded data:image URI. forbidden_paths must not appear
 * anywhere in the HTML. Returns 0 if invoked successfully (check counts are
 * recorded in ctx); the caller inspects qa_ctx_finish().
 */
int qa_html_check_document(qa_ctx *ctx, const char *html, size_t len, const char *const *forbidden_paths,
                           size_t forbidden_count);

/*
 * Full report-semantic verification: frozen expectations (when non-NULL),
 * header/first-screen explanation, result cards, benefit/cost cards, complete
 * metrics table (units/directions/values/invalid state), crops/images (ROI
 * count, dimensions, placeholders, crop_error), missing evidence, trace
 * references/hardware-unverified markers and raw fields table.
 */
int qa_html_check_report(qa_ctx *ctx, const char *html, size_t len, const qa_report *report,
                         const qa_html_case_expect *frozen, const char *const *forbidden_paths,
                         size_t forbidden_count);

/* Chinese display labels matching the frozen presentation contract. */
const char *qa_zh_verdict(const char *value);
const char *qa_zh_log_format(const char *value);
const char *qa_zh_controlled(const char *value);
const char *qa_zh_hardware(const char *value);
const char *qa_zh_side_effect(const char *value);
const char *qa_zh_role(const char *value);
const char *qa_zh_direction(const char *value);

#endif /* QA_HTML_CHECK_H */
