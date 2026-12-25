#include "isp_eval/source.h"

#include <string.h>

isp_eval_status isp_eval_source_get_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                         isp_eval_error *err)
{
    if (source == NULL || out_info == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source or out_info is null");
    }
    if (source->ops == NULL || source->ops->info == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source has no info operation");
    }
    memset(out_info, 0, sizeof(*out_info));
    return source->ops->info(source, out_info, err);
}

isp_eval_status isp_eval_source_reset(isp_eval_source *source, isp_eval_error *err)
{
    if (source == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source is null");
    }
    if (source->ops == NULL || source->ops->reset == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source has no reset operation");
    }
    return source->ops->reset(source, err);
}

isp_eval_status isp_eval_source_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    if (source == NULL || out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source or out_frame is null");
    }
    if (source->ops == NULL || source->ops->next == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source has no next operation");
    }
    memset(out_frame, 0, sizeof(*out_frame));
    return source->ops->next(source, out_frame, err);
}

void isp_eval_source_close(isp_eval_source *source)
{
    if (source == NULL) {
        return;
    }
    if (source->ops != NULL && source->ops->close != NULL) {
        source->ops->close(source);
    }
}
