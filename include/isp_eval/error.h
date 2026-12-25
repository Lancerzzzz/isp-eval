#ifndef ISP_EVAL_ERROR_H
#define ISP_EVAL_ERROR_H

#include "isp_eval/types.h"

typedef enum isp_eval_status {
    ISP_EVAL_OK = 0,
    ISP_EVAL_ERR_INVALID_ARG = 1,
    ISP_EVAL_ERR_IO = 2,
    ISP_EVAL_ERR_FORMAT = 3,
    ISP_EVAL_ERR_MANIFEST = 4,
    ISP_EVAL_ERR_UNSUPPORTED = 5,
    ISP_EVAL_ERR_MISSING_INPUT = 6,
    ISP_EVAL_ERR_MISMATCH = 7,
    ISP_EVAL_ERR_NO_MEMORY = 8,
    ISP_EVAL_ERR_NOT_FOUND = 9,
    ISP_EVAL_ERR_INTERNAL = 10,
    /* Not an error: sequential source / pair reader has no more frames. */
    ISP_EVAL_EOF = 100
} isp_eval_status;

typedef struct isp_eval_error {
    isp_eval_status status;
    char message[ISP_EVAL_REASON_MAX];
} isp_eval_error;

const char *isp_eval_status_name(isp_eval_status status);

void isp_eval_error_clear(isp_eval_error *err);

/*
 * Store status and message in *err (if err != NULL) and return status so
 * callers can write "return isp_eval_error_set(err, ...);". Message is
 * truncated to fit; a NULL/empty message stores the status name.
 */
isp_eval_status isp_eval_error_set(isp_eval_error *err, isp_eval_status status, const char *message);

#endif /* ISP_EVAL_ERROR_H */
