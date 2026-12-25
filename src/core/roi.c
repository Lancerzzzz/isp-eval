#include "isp_eval/roi.h"

#include <stdio.h>
#include <string.h>

isp_eval_status isp_eval_roi_validate(const isp_eval_roi *roi, uint32_t frame_width, uint32_t frame_height,
                                      isp_eval_error *err)
{
    char message[ISP_EVAL_REASON_MAX];

    if (roi == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "roi is null");
    }
    if (memchr(roi->name, '\0', sizeof(roi->name)) == NULL || roi->name[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "roi name is empty or not terminated");
    }
    if (roi->role != ISP_EVAL_ROI_PRIMARY && roi->role != ISP_EVAL_ROI_GUARD) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "roi role must be primary or guard");
    }
    if (roi->width == 0 || roi->height == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "roi width and height must be >= 1");
    }
    if (frame_width == 0 || frame_height == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "frame dimensions must be >= 1");
    }
    if ((uint64_t)roi->x + (uint64_t)roi->width > (uint64_t)frame_width ||
        (uint64_t)roi->y + (uint64_t)roi->height > (uint64_t)frame_height) {
        (void)snprintf(message, sizeof(message), "roi '%s' out of bounds (%ux%u frame)", roi->name, frame_width,
                       frame_height);
        message[sizeof(message) - 1] = '\0';
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, message);
    }
    return ISP_EVAL_OK;
}

const isp_eval_roi *isp_eval_manifest_find_roi(const isp_eval_manifest *manifest, const char *name)
{
    size_t i;

    if (manifest == NULL || name == NULL || name[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        if (strcmp(manifest->rois[i].name, name) == 0) {
            return &manifest->rois[i];
        }
    }
    return NULL;
}

size_t isp_eval_manifest_count_rois(const isp_eval_manifest *manifest, isp_eval_roi_role role)
{
    size_t i;
    size_t count = 0;

    if (manifest == NULL || (role != ISP_EVAL_ROI_PRIMARY && role != ISP_EVAL_ROI_GUARD)) {
        return 0;
    }
    for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
        if (manifest->rois[i].role == role) {
            ++count;
        }
    }
    return count;
}
