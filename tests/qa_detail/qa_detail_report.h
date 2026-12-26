#ifndef QA_DETAIL_REPORT_H
#define QA_DETAIL_REPORT_H

#include "isp_eval/isp_eval.h"
#include "qa_detail_expected.h"
#include "qa_detail_features.h"
#include "qa_util.h"

#include <stddef.h>

#define QD_SYNTH_DATA_NOTE "synthetic self-check only; does not validate a real ISP or real-device image quality"

int qd_verify_standard_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                              const qa_images *a, const qa_images *b, const char *out_dir,
                              const qd_case_expect *expect);

int qd_verify_unverified_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                                const qa_images *a, const qa_images *b, const char *out_dir,
                                const char *reason_a, const char *reason_b, int require_unmeasured,
                                int strict_crops, int forbid_crop_errors);

int qd_verify_no_report(qa_ctx *ctx, const char *test, const char *out_dir);

#endif /* QA_DETAIL_REPORT_H */
