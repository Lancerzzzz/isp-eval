#include "isp_eval/error.h"

#include <stdio.h>
#include <string.h>

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1] = '\0';
}

const char *isp_eval_status_name(isp_eval_status status)
{
    switch (status) {
    case ISP_EVAL_OK:
        return "ok";
    case ISP_EVAL_ERR_INVALID_ARG:
        return "invalid_argument";
    case ISP_EVAL_ERR_IO:
        return "io_error";
    case ISP_EVAL_ERR_FORMAT:
        return "format_error";
    case ISP_EVAL_ERR_MANIFEST:
        return "manifest_error";
    case ISP_EVAL_ERR_UNSUPPORTED:
        return "unsupported";
    case ISP_EVAL_ERR_MISSING_INPUT:
        return "missing_input";
    case ISP_EVAL_ERR_MISMATCH:
        return "mismatch";
    case ISP_EVAL_ERR_NO_MEMORY:
        return "no_memory";
    case ISP_EVAL_ERR_NOT_FOUND:
        return "not_found";
    case ISP_EVAL_ERR_INTERNAL:
        return "internal_error";
    case ISP_EVAL_EOF:
        return "end_of_sequence";
    default:
        return "unknown_status";
    }
}

void isp_eval_error_clear(isp_eval_error *err)
{
    if (err == NULL) {
        return;
    }
    err->status = ISP_EVAL_OK;
    err->message[0] = '\0';
}

isp_eval_status isp_eval_error_set(isp_eval_error *err, isp_eval_status status, const char *message)
{
    if (err != NULL) {
        err->status = status;
        if (message != NULL && message[0] != '\0') {
            copy_text(err->message, sizeof(err->message), message);
        } else {
            copy_text(err->message, sizeof(err->message), isp_eval_status_name(status));
        }
    }
    return status;
}
