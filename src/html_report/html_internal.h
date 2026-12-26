#ifndef ISP_EVAL_HTML_REPORT_INTERNAL_H
#define ISP_EVAL_HTML_REPORT_INTERNAL_H

#include <stddef.h>

/* Internal inline CSS chunks used by the single-file HTML presentation layer. */
size_t isp_eval_html_style_part_count(void);
const char *isp_eval_html_style_part(size_t index);

#endif /* ISP_EVAL_HTML_REPORT_INTERNAL_H */
