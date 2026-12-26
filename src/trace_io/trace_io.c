/*
 * Public trace runner entry point (src/trace_io, target isp_eval_trace_io).
 *
 * Order of operations:
 *   1. arguments -> parse trace manifest (structure/type errors: no report);
 *   2. dispatch availability check (missing library: no report, exit 3);
 *   3. parse/validate per-frame CSV (structure/type errors: no report);
 *   4. runner-side log_format/alignment/reference/evidence checks;
 *   5. call optional family evaluator only when log_format is valid;
 *   6. gate conclusions (fail-safe red lines) and write summary.txt/metrics.csv.
 */
#include "trace_io_internal.h"

#include <string.h>

isp_eval_status isp_eval_trace_run_file(const char *manifest_path, const char *out_dir, isp_eval_error *err)
{
    trace_io_owned owned;
    isp_eval_trace_result result;
    trace_io_checks checks;
    const isp_eval_trace_module_info *info;
    const char *target_name = NULL;
    isp_eval_trace_eval_fn evaluator;
    isp_eval_status status;

    memset(&owned, 0, sizeof(owned));
    memset(&checks, 0, sizeof(checks));
    isp_eval_error_clear(err);
    if (manifest_path == NULL || manifest_path[0] == '\0') {
        return trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG, "trace manifest path is required");
    }
    if (out_dir == NULL || out_dir[0] == '\0') {
        return trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG, "trace output directory is required");
    }

    status = trace_io_load_manifest(manifest_path, &owned, err);
    if (status != ISP_EVAL_OK) {
        trace_io_owned_free(&owned);
        return status;
    }

    info = isp_eval_trace_module_find(owned.document.module);
    evaluator = trace_io_find_evaluator(owned.document.module, &target_name);
    if (info == NULL || evaluator == NULL) {
        status = trace_io_fail(err, ISP_EVAL_ERR_UNSUPPORTED,
                               "trace module '%s' is not available in this build (missing %s library); no report "
                               "was written",
                               isp_eval_trace_module_name(owned.document.module), target_name);
        trace_io_owned_free(&owned);
        return status;
    }

    status = trace_io_load_csv(&owned, err);
    if (status != ISP_EVAL_OK) {
        trace_io_owned_free(&owned);
        return status;
    }

    isp_eval_trace_result_init(&result, owned.document.module);
    trace_io_compute_checks(&owned, &checks);

    if (checks.log_format == ISP_EVAL_TRACE_FORMAT_VALID) {
        isp_eval_error eval_err;
        isp_eval_error_clear(&eval_err);
        status = evaluator(&owned.document, &result, &eval_err);
        if (status != ISP_EVAL_OK) {
            isp_eval_status out_status = (status == ISP_EVAL_ERR_NO_MEMORY) ? ISP_EVAL_ERR_NO_MEMORY
                                                                            : ISP_EVAL_ERR_INTERNAL;
            status = trace_io_fail(err, out_status, "trace evaluator '%s' failed: %s",
                                   isp_eval_trace_module_name(owned.document.module),
                                   eval_err.message[0] != '\0' ? eval_err.message : isp_eval_status_name(status));
            trace_io_owned_free(&owned);
            return status;
        }
    }

    trace_io_finalize_result(&owned, info, &checks, &result);
    status = trace_io_write_report(&owned, &result, out_dir, err);
    trace_io_owned_free(&owned);
    return status;
}
