#ifndef ISP_EVAL_MANIFEST_H
#define ISP_EVAL_MANIFEST_H

#include "isp_eval/error.h"
#include "isp_eval/types.h"

/*
 * Parse and validate a schema-1 manifest file (see docs/contract.md).
 * Implemented by W2 in src/io.
 *
 * On success returns ISP_EVAL_OK and fills *out (plain caller-owned struct,
 * no heap allocation, nothing to free). On failure returns
 * ISP_EVAL_ERR_MANIFEST (or IO/NO_MEMORY) with a line-numbered message and
 * leaves *out zeroed.
 */
isp_eval_status isp_eval_manifest_load_file(const char *path, isp_eval_manifest *out, isp_eval_error *err);

#endif /* ISP_EVAL_MANIFEST_H */
