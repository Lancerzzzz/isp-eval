#ifndef ISP_EVAL_REPORT_H
#define ISP_EVAL_REPORT_H

#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/types.h"

#define ISP_EVAL_REPORT_SUMMARY_FILE "summary.txt"
#define ISP_EVAL_REPORT_METRICS_FILE "metrics.csv"
#define ISP_EVAL_REPORT_CROPS_DIR "crops"

typedef struct isp_eval_report_options {
    const char *output_dir;   /* required; created by the writer if missing */
    uint32_t crop_frame_offset; /* 0-based offset within compared frames */
} isp_eval_report_options;

/*
 * Write the lightweight comparison report (implemented by W8 in
 * src/report; links isp_eval_core + isp_eval_io):
 *   <output_dir>/summary.txt  UTF-8 readable summary
 *   <output_dir>/metrics.csv  UTF-8 metrics table
 *   <output_dir>/crops/<roi>_off.ppm, _on.ppm, _ab.ppm, _diff.ppm
 * Writes summary.txt and metrics.csv even when crops are unavailable (crop
 * reason recorded in summary); returns an error only on invalid arguments
 * or when summary/metrics cannot be written.
 *
 * evaluator_version must be a non-empty string (e.g. "isp-eval 0.4.0+git.<sha>").
 * Exact formats and required summary keys are frozen in docs/contract.md.
 */
isp_eval_status isp_eval_report_write(const isp_eval_manifest *manifest, const isp_eval_module_result *result,
                                      const isp_eval_report_options *options, const char *evaluator_version,
                                      isp_eval_error *err);

#endif /* ISP_EVAL_REPORT_H */
