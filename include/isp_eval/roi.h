#ifndef ISP_EVAL_ROI_H
#define ISP_EVAL_ROI_H

#include "isp_eval/error.h"
#include "isp_eval/types.h"

/*
 * Validate one ROI against frame dimensions: non-empty name, valid role,
 * width/height >= 1, and x+width <= frame_width, y+height <= frame_height.
 */
isp_eval_status isp_eval_roi_validate(const isp_eval_roi *roi, uint32_t frame_width, uint32_t frame_height,
                                      isp_eval_error *err);

/* Case-sensitive lookup by ROI name; returns NULL if absent or args invalid. */
const isp_eval_roi *isp_eval_manifest_find_roi(const isp_eval_manifest *manifest, const char *name);

/* Number of manifest ROIs with the given role (0 for invalid args). */
size_t isp_eval_manifest_count_rois(const isp_eval_manifest *manifest, isp_eval_roi_role role);

#endif /* ISP_EVAL_ROI_H */
