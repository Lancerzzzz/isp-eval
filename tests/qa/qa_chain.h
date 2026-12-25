#ifndef ISP_EVAL_QA_CHAIN_H
#define ISP_EVAL_QA_CHAIN_H

/*
 * Real file-chain QA for available module evaluators:
 *  - generates all 18 synthetic cases with isp_eval_synth
 *  - loads manifests with W2, opens A/B/refs with W2 file sources
 *  - calls the module evaluator for each case of the selected group
 *  - checks expected verdict/reason/side-effect from the frozen QA table
 *  - checks negative cases (switch unconfirmed, missing frame range,
 *    missing primary/guard ROI, missing/invalid reference)
 *
 * module_group: "3dnr", "hdrwdr", "alsc", "ccm", "demosaic".
 * Returns 0 pass, 1 failure, 77 if the target evaluator is not built.
 */
int qa_run_chain(const char *module_group, const char *synth_exe, const char *work_dir);

#endif /* ISP_EVAL_QA_CHAIN_H */
