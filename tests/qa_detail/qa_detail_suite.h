#ifndef QA_DETAIL_SUITE_H
#define QA_DETAIL_SUITE_H

/* Runs the independent v0.2 CLI acceptance suite for one detail module. */
int qd_run_module_suite(const char *module, const char *cli_exe, const char *synth_detail_exe,
                        const char *work_dir);

#endif /* QA_DETAIL_SUITE_H */
