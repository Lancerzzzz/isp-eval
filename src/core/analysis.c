#include "isp_eval/analysis.h"

#include <stdio.h>

static void write_reason(char *reason, size_t reason_size, const char *text)
{
    if (reason == NULL || reason_size == 0) {
        return;
    }
    if (text == NULL) {
        reason[0] = '\0';
        return;
    }
    (void)snprintf(reason, reason_size, "%s", text);
    reason[reason_size - 1] = '\0';
}

bool isp_eval_ref_available(const isp_eval_eval_input *input, isp_eval_ref_kind kind, char *reason, size_t reason_size)
{
    const isp_eval_ref_spec *ref;
    const char *kind_name;
    char message[ISP_EVAL_REASON_MAX];

    write_reason(reason, reason_size, "");
    if (input == NULL || input->manifest == NULL) {
        write_reason(reason, reason_size, "missing_input");
        return false;
    }
    if ((int)kind < 0 || kind >= ISP_EVAL_REF_KIND_COUNT) {
        write_reason(reason, reason_size, "invalid_reference_kind");
        return false;
    }
    ref = &input->manifest->refs[kind];
    kind_name = isp_eval_ref_kind_name(kind);
    if (!ref->present) {
        (void)snprintf(message, sizeof(message), "missing_reference:%s", kind_name);
        message[sizeof(message) - 1] = '\0';
        write_reason(reason, reason_size, message);
        return false;
    }
    if (!ref->valid) {
        (void)snprintf(message, sizeof(message), "invalid_reference:%s:%s", kind_name,
                       ref->invalid_reason[0] != '\0' ? ref->invalid_reason : "unspecified");
        message[sizeof(message) - 1] = '\0';
        write_reason(reason, reason_size, message);
        return false;
    }
    if (input->refs[kind] == NULL) {
        (void)snprintf(message, sizeof(message), "reference_not_opened:%s", kind_name);
        message[sizeof(message) - 1] = '\0';
        write_reason(reason, reason_size, message);
        return false;
    }
    return true;
}
