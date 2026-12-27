#include "isp_eval/types.h"

#include <string.h>

typedef struct module_name_entry {
    isp_eval_module module;
    const char *name;
} module_name_entry;

/* Single token table for manifest parsing and report naming. */
static const module_name_entry module_name_table[] = {
    {ISP_EVAL_MODULE_3DNR, "3dnr"},
    {ISP_EVAL_MODULE_HDR, "hdr"},
    {ISP_EVAL_MODULE_WDR, "wdr"},
    {ISP_EVAL_MODULE_ALSC, "alsc"},
    {ISP_EVAL_MODULE_CCM, "ccm"},
    {ISP_EVAL_MODULE_DEMOSAIC, "demosaic"},
    {ISP_EVAL_MODULE_LUMA_NR, "luma_nr"},
    {ISP_EVAL_MODULE_CHROMA_NR, "chroma_nr"},
    {ISP_EVAL_MODULE_SHARPNESS, "sharpness"},
    {ISP_EVAL_MODULE_DPC, "dpc"},
    {ISP_EVAL_MODULE_DESPIKE, "despike"},
    {ISP_EVAL_MODULE_OBC, "obc"},
    {ISP_EVAL_MODULE_LSC, "lsc"},
    {ISP_EVAL_MODULE_CROSSTALK, "crosstalk"},
    {ISP_EVAL_MODULE_FALSE_COLOR, "false_color"},
    {ISP_EVAL_MODULE_PFC, "pfc"},
    {ISP_EVAL_MODULE_COLOR_TO_GRAY, "color_to_gray"},
    {ISP_EVAL_MODULE_HSV, "hsv"},
    {ISP_EVAL_MODULE_SATURATION, "saturation"},
    {ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS, "contrast_brightness"},
    {ISP_EVAL_MODULE_GAMMA, "gamma"},
    {ISP_EVAL_MODULE_ADAPTIVE_GAMMA, "adaptive_gamma"},
    {ISP_EVAL_MODULE_COLOR_TRANSFORM, "color_transform"},
    {ISP_EVAL_MODULE_DEHAZE, "dehaze"},
    {ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION, "temperature_compensation"},
    {ISP_EVAL_MODULE_FALSE_COLOR_CHART, "false_color_chart"},
    {ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, "luma_nr_multiframe"},
    {ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME, "chroma_nr_multiframe"},
};

const char *isp_eval_module_name(isp_eval_module module)
{
    size_t i;

    for (i = 0; i < sizeof(module_name_table) / sizeof(module_name_table[0]); ++i) {
        if (module_name_table[i].module == module) {
            return module_name_table[i].name;
        }
    }
    return "unknown";
}

bool isp_eval_module_from_name(const char *name, isp_eval_module *out)
{
    size_t i;

    if (name == NULL || out == NULL) {
        return false;
    }
    for (i = 0; i < sizeof(module_name_table) / sizeof(module_name_table[0]); ++i) {
        if (strcmp(name, module_name_table[i].name) == 0) {
            *out = module_name_table[i].module;
            return true;
        }
    }
    return false;
}

const char *isp_eval_provenance_name(isp_eval_provenance provenance)
{
    switch (provenance) {
    case ISP_EVAL_PROVENANCE_REAL_DEVICE:
        return "real_device";
    case ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK:
        return "synthetic_selfcheck";
    case ISP_EVAL_PROVENANCE_UNKNOWN:
    default:
        return "unknown";
    }
}

bool isp_eval_provenance_from_name(const char *name, isp_eval_provenance *out)
{
    static const isp_eval_provenance values[] = {ISP_EVAL_PROVENANCE_REAL_DEVICE,
                                                 ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK};
    size_t i;

    if (name == NULL || out == NULL) {
        return false;
    }
    for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        if (strcmp(name, isp_eval_provenance_name(values[i])) == 0) {
            *out = values[i];
            return true;
        }
    }
    return false;
}

const char *isp_eval_pixel_format_name(isp_eval_pixel_format format)
{
    switch (format) {
    case ISP_EVAL_PIX_NV12:
        return "nv12";
    case ISP_EVAL_PIX_RGB24:
        return "ppm";
    case ISP_EVAL_PIX_UNKNOWN:
    default:
        return "unknown";
    }
}

bool isp_eval_pixel_format_from_name(const char *name, isp_eval_pixel_format *out)
{
    if (name == NULL || out == NULL) {
        return false;
    }
    if (strcmp(name, "nv12") == 0) {
        *out = ISP_EVAL_PIX_NV12;
        return true;
    }
    if (strcmp(name, "ppm") == 0) {
        *out = ISP_EVAL_PIX_RGB24;
        return true;
    }
    return false;
}

const char *isp_eval_range_name(isp_eval_yuv_range range)
{
    switch (range) {
    case ISP_EVAL_RANGE_LIMITED:
        return "limited";
    case ISP_EVAL_RANGE_FULL:
        return "full";
    case ISP_EVAL_RANGE_UNKNOWN:
    default:
        return "unknown";
    }
}

bool isp_eval_range_from_name(const char *name, isp_eval_yuv_range *out)
{
    if (name == NULL || out == NULL) {
        return false;
    }
    if (strcmp(name, "limited") == 0) {
        *out = ISP_EVAL_RANGE_LIMITED;
        return true;
    }
    if (strcmp(name, "full") == 0) {
        *out = ISP_EVAL_RANGE_FULL;
        return true;
    }
    return false;
}

const char *isp_eval_matrix_name(isp_eval_yuv_matrix matrix)
{
    switch (matrix) {
    case ISP_EVAL_MATRIX_BT601:
        return "bt601";
    case ISP_EVAL_MATRIX_BT709:
        return "bt709";
    case ISP_EVAL_MATRIX_RGB:
        return "rgb";
    case ISP_EVAL_MATRIX_UNKNOWN:
    default:
        return "unknown";
    }
}

bool isp_eval_matrix_from_name(const char *name, isp_eval_yuv_matrix *out)
{
    if (name == NULL || out == NULL) {
        return false;
    }
    if (strcmp(name, "bt601") == 0) {
        *out = ISP_EVAL_MATRIX_BT601;
        return true;
    }
    if (strcmp(name, "bt709") == 0) {
        *out = ISP_EVAL_MATRIX_BT709;
        return true;
    }
    if (strcmp(name, "rgb") == 0) {
        *out = ISP_EVAL_MATRIX_RGB;
        return true;
    }
    return false;
}

const char *isp_eval_roi_role_name(isp_eval_roi_role role)
{
    switch (role) {
    case ISP_EVAL_ROI_PRIMARY:
        return "primary";
    case ISP_EVAL_ROI_GUARD:
        return "guard";
    case ISP_EVAL_ROI_ROLE_UNKNOWN:
    default:
        return "unknown";
    }
}

bool isp_eval_roi_role_from_name(const char *name, isp_eval_roi_role *out)
{
    if (name == NULL || out == NULL) {
        return false;
    }
    if (strcmp(name, "primary") == 0) {
        *out = ISP_EVAL_ROI_PRIMARY;
        return true;
    }
    if (strcmp(name, "guard") == 0) {
        *out = ISP_EVAL_ROI_GUARD;
        return true;
    }
    return false;
}

const char *isp_eval_ref_kind_name(isp_eval_ref_kind kind)
{
    switch (kind) {
    case ISP_EVAL_REF_COLOR_CHART:
        return "color_chart";
    case ISP_EVAL_REF_FULL_COLOR:
        return "full_color";
    case ISP_EVAL_REF_DARK:
        return "dark";
    case ISP_EVAL_REF_BRIGHT:
        return "bright";
    case ISP_EVAL_REF_MOTION:
        return "motion";
    case ISP_EVAL_REF_TEXTURE:
        return "texture";
    case ISP_EVAL_REF_KIND_COUNT:
    default:
        return "unknown";
    }
}

bool isp_eval_ref_kind_from_name(const char *name, isp_eval_ref_kind *out)
{
    int i;

    if (name == NULL || out == NULL) {
        return false;
    }
    for (i = 0; i < (int)ISP_EVAL_REF_KIND_COUNT; ++i) {
        if (strcmp(name, isp_eval_ref_kind_name((isp_eval_ref_kind)i)) == 0) {
            *out = (isp_eval_ref_kind)i;
            return true;
        }
    }
    return false;
}
