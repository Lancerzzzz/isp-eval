#ifndef QA_HTML_SUITE_H
#define QA_HTML_SUITE_H

#include "qa_html_util.h"

typedef struct qa_paths {
    char work[QA_HTML_PATH_MAX];
    char source_root[QA_HTML_PATH_MAX];
    char cli[QA_HTML_PATH_MAX];
    char gen_legacy[QA_HTML_PATH_MAX];
    char gen_detail[QA_HTML_PATH_MAX];
    char gen_optics[QA_HTML_PATH_MAX];
    char gen_render[QA_HTML_PATH_MAX];
    char gen_trace[QA_HTML_PATH_MAX];
    int cli_present;
    int runtime_present;
    int parser_present;
    int image_present;
    int report_present;
} qa_paths;

int qa_run_mode(const char *mode, const qa_paths *paths);

#endif /* QA_HTML_SUITE_H */
