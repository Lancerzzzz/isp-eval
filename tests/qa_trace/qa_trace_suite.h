#ifndef QA_TRACE_SUITE_H
#define QA_TRACE_SUITE_H

#include "qa_trace_expected.h"

int qt_run_module_suite(const qt_family_expect *family, const char *cli_exe, const char *synth_exe,
                        const char *work_dir);

#endif /* QA_TRACE_SUITE_H */
