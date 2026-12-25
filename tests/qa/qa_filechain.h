#ifndef ISP_EVAL_QA_FILECHAIN_H
#define ISP_EVAL_QA_FILECHAIN_H

#include "isp_eval/isp_eval.h"
#include <stddef.h>

/*
 * Generate all 18 synthetic cases into <samples_dir> using the built
 * isp_eval_synth executable. Returns 0 on success.
 */
int qa_generate_samples(const char *synth_exe, const char *samples_dir, char *err, size_t err_size);

/*
 * Full W10 file-interface acceptance:
 *  - runs isp_eval_synth into <work_dir>/synth_out
 *  - verifies 18 case dirs / 60 files / byte budget against W9 docs
 *  - loads every manifest from 4 different working directories
 *  - opens A/B media and valid references through W2 file sources
 *  - checks ROI tables, frame counts, source metadata, content and reset/EOF
 *  - checks pair_reader warmup flags and absolute frame indices
 *  - independently verifies the analytic scenario (positive/counterexample)
 *  - checks synthetic_selfcheck markers and expected_verdict comments
 */
int qa_run_file_interface(const char *synth_exe, const char *work_dir);

#endif /* ISP_EVAL_QA_FILECHAIN_H */
