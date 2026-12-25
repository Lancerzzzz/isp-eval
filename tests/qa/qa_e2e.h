#ifndef ISP_EVAL_QA_E2E_H
#define ISP_EVAL_QA_E2E_H

/*
 * Table-driven end-to-end CLI acceptance driver.
 *
 * Modes:
 *  - qa_run_e2e_generate: generate the 18 synthetic cases for the E2E fixture
 *  - qa_run_e2e_case: run and verify one named E2E test (18 normal cases +
 *    13 negative cases). Returns 0 pass, 1 failure, 77 if no CLI is available.
 */
int qa_run_e2e_generate(const char *synth_exe, const char *work_dir);
int qa_run_e2e_case(const char *name, const char *cli_exe, const char *samples_dir, const char *work_dir);

#endif /* ISP_EVAL_QA_E2E_H */
