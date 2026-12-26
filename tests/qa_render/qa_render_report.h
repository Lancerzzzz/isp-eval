#ifndef QA_RENDER_REPORT_H
#define QA_RENDER_REPORT_H

#include "qa_render_expected.h"
#include "qa_util.h"

#include <stddef.h>

#define QR_SYNTH_DATA_NOTE \
    "synthetic self-check only; does not validate a real ISP or real-device image quality"
#define QR_REAL_DATA_NOTE "real device ISP output comparison"

int qr_run_cli(qa_ctx *ctx, const char *test, const char *cli_exe, const char *manifest_path,
               const char *out_dir);
int qr_verify_standard_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                              const qa_images *a, const qa_images *b, const qr_case_expect *expect,
                              const char *out_dir);
int qr_verify_unverified_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                                const qa_images *a, const qa_images *b, const qr_neg_expect *neg,
                                const char *module_token, const char *out_dir);
int qr_verify_no_report(qa_ctx *ctx, const char *test, const char *out_dir);

#endif /* QA_RENDER_REPORT_H */
