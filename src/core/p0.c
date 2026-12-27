#include "isp_eval/p0.h"

#include <stdio.h>
#include <string.h>

typedef struct roi_family {
    isp_eval_module module;
    const char *name;
    isp_eval_p0_roi_kind kind;
    isp_eval_roi_role role;
    bool required;
} roi_family;

static const roi_family families[] = {
    {ISP_EVAL_MODULE_FALSE_COLOR_CHART, "neutral_fine", ISP_EVAL_P0_ROI_NEUTRAL_FINE, ISP_EVAL_ROI_PRIMARY, true},
    {ISP_EVAL_MODULE_FALSE_COLOR_CHART, "color_fine", ISP_EVAL_P0_ROI_COLOR_FINE, ISP_EVAL_ROI_GUARD, true},
    {ISP_EVAL_MODULE_FALSE_COLOR_CHART, "color_wide", ISP_EVAL_P0_ROI_COLOR_WIDE, ISP_EVAL_ROI_GUARD, true},
    {ISP_EVAL_MODULE_FALSE_COLOR_CHART, "neutral_flat", ISP_EVAL_P0_ROI_NEUTRAL_FLAT, ISP_EVAL_ROI_GUARD, false},
    {ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, "y_flat", ISP_EVAL_P0_ROI_Y_FLAT, ISP_EVAL_ROI_PRIMARY, true},
    {ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, "y_weak_texture", ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE, ISP_EVAL_ROI_GUARD, true},
    {ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, "y_strong_texture", ISP_EVAL_P0_ROI_Y_STRONG_TEXTURE, ISP_EVAL_ROI_GUARD, false},
    {ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME, "uv_flat", ISP_EVAL_P0_ROI_UV_FLAT, ISP_EVAL_ROI_PRIMARY, true},
    {ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME, "uv_stable_color", ISP_EVAL_P0_ROI_UV_STABLE_COLOR, ISP_EVAL_ROI_GUARD, true},
    {ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME, "uv_color_detail", ISP_EVAL_P0_ROI_UV_COLOR_DETAIL, ISP_EVAL_ROI_GUARD, true},
};

bool isp_eval_p0_is_temporal(isp_eval_module module)
{
    return module == ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME || module == ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME;
}

bool isp_eval_p0_is_module(isp_eval_module module)
{
    return module == ISP_EVAL_MODULE_FALSE_COLOR_CHART || isp_eval_p0_is_temporal(module);
}

static isp_eval_status reason(isp_eval_error *err, isp_eval_status status, const char *what, const char *detail)
{
    char text[ISP_EVAL_REASON_MAX];

    (void)snprintf(text, sizeof(text), "%s:%s", what, detail);
    return isp_eval_error_set(err, status, text);
}

static isp_eval_status check_budget(const isp_eval_manifest *manifest, isp_eval_error *err)
{
    uint64_t pixels = 0;
    size_t i;

    if (manifest->warmup_frames > ISP_EVAL_P0_MAX_WARMUP_FRAMES) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:warmup_frames");
    }
    if ((uint64_t)manifest->start_frame + manifest->frame_count > ISP_EVAL_P0_MAX_SCANNED_FRAMES) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:scanned_frames");
    }
    if (manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:roi_count");
    }
    for (i = 0; i < manifest->roi_count; ++i) {
        uint64_t area = (uint64_t)manifest->rois[i].width * manifest->rois[i].height;

        if (area > ISP_EVAL_P0_MAX_ROI_PIXELS - pixels) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:roi_pixels");
        }
        pixels += area;
    }
    return ISP_EVAL_OK;
}

static bool within_dimensions(uint32_t width, uint32_t height)
{
    return width <= ISP_EVAL_P0_MAX_FRAME_DIMENSION && height <= ISP_EVAL_P0_MAX_FRAME_DIMENSION;
}

/* Caller has already bounded height, so neither product nor their sum can wrap. */
static uint64_t frame_bytes(uint32_t height, uint32_t stride_y, uint32_t stride_uv)
{
    return (uint64_t)height * stride_y + (uint64_t)(height / 2u) * stride_uv;
}

static isp_eval_status check_file_spec(const isp_eval_source_spec *spec, const char *name, isp_eval_error *err)
{
    uint64_t bytes;

    if (!within_dimensions(spec->width, spec->height)) {
        return reason(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:frame_dimensions", name);
    }
    if (spec->format == ISP_EVAL_PIX_RGB24) {
        bytes = (uint64_t)spec->width * 3u * spec->height;
    } else {
        bytes = frame_bytes(spec->height, spec->stride_y, spec->stride_uv);
    }
    if (bytes > ISP_EVAL_P0_MAX_FRAME_BYTES) {
        return reason(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:frame_bytes", name);
    }
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_p0_check_file_budget(const isp_eval_manifest *manifest, isp_eval_error *err)
{
    isp_eval_status status;
    size_t i;

    if (manifest == NULL || !isp_eval_p0_is_module(manifest->module)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "p0_budget:expected_enhanced_manifest");
    }
    status = check_budget(manifest, err);
    if (status == ISP_EVAL_OK) {
        status = check_file_spec(&manifest->arm_a, "arm_a", err);
    }
    if (status == ISP_EVAL_OK) {
        status = check_file_spec(&manifest->arm_b, "arm_b", err);
    }
    for (i = 0; status == ISP_EVAL_OK && i < ISP_EVAL_REF_KIND_COUNT; ++i) {
        if (manifest->refs[i].present && manifest->refs[i].valid) {
            status = check_file_spec(&manifest->refs[i].source, isp_eval_ref_kind_name((isp_eval_ref_kind)i), err);
        }
    }
    return status;
}

static bool family_group(const char *name, const char *base, unsigned *group)
{
    size_t len = strlen(base);
    const char *suffix;

    if (strncmp(name, base, len) != 0) {
        return false;
    }
    if (name[len] == '\0') {
        *group = 0;
        return true;
    }
    if (name[len] != '_') {
        return false;
    }
    suffix = name + len + 1;
    if (suffix[0] < '1' || suffix[0] > '9') {
        return false;
    }
    *group = (unsigned)(suffix[0] - '0');
    if (suffix[1] == '\0') {
        return true;
    }
    if (suffix[1] >= '0' && suffix[1] <= '9' && suffix[2] == '\0') {
        *group = *group * 10u + (unsigned)(suffix[1] - '0');
        return true;
    }
    return false;
}

static bool overlapping(const isp_eval_roi *a, const isp_eval_roi *b)
{
    /* The pair reader has verified all edges are within the frame. */
    return a->x < b->x + b->width && b->x < a->x + a->width &&
           a->y < b->y + b->height && b->y < a->y + a->height;
}

static isp_eval_status build_layout(const isp_eval_manifest *manifest, isp_eval_p0_layout *layout,
                                   isp_eval_error *err)
{
    unsigned seen = 0;
    size_t i;
    size_t j;

    for (i = 0; i < manifest->roi_count; ++i) {
        const isp_eval_roi *roi = &manifest->rois[i];
        isp_eval_p0_region *region = &layout->regions[i];
        unsigned group = 0;

        for (j = 0; j < sizeof(families) / sizeof(families[0]); ++j) {
            if (families[j].module == manifest->module && family_group(roi->name, families[j].name, &group)) {
                break;
            }
        }
        if (j == sizeof(families) / sizeof(families[0])) {
            return reason(err, ISP_EVAL_ERR_MISMATCH, "unexpected_named_roi", roi->name);
        }
        if (roi->role != families[j].role) {
            return reason(err, ISP_EVAL_ERR_MISMATCH, "named_roi_wrong_role", roi->name);
        }
        if (roi->width < 4u || roi->height < 4u || ((roi->x | roi->y | roi->width | roi->height) & 1u) != 0u) {
            return reason(err, ISP_EVAL_ERR_MISMATCH, "named_roi_requires_even_4x4_or_larger", roi->name);
        }
        region->roi = roi;
        region->kind = families[j].kind;
        region->group = group;
        seen |= 1u << j;
        for (j = 0; j < i; ++j) {
            const isp_eval_p0_region *previous = &layout->regions[j];

            if (previous->kind == region->kind && previous->group == region->group) {
                return reason(err, ISP_EVAL_ERR_MISMATCH, "duplicate_named_roi", roi->name);
            }
            if (overlapping(roi, previous->roi)) {
                char names[2u * ISP_EVAL_NAME_MAX];

                (void)snprintf(names, sizeof(names), "%s:%s", previous->roi->name, roi->name);
                return reason(err, ISP_EVAL_ERR_MISMATCH, "overlapping_named_rois", names);
            }
        }
    }
    for (j = 0; j < sizeof(families) / sizeof(families[0]); ++j) {
        if (families[j].module == manifest->module && families[j].required && (seen & (1u << j)) == 0u) {
            return reason(err, ISP_EVAL_ERR_MISSING_INPUT, "missing_named_roi", families[j].name);
        }
    }
    if (manifest->module == ISP_EVAL_MODULE_FALSE_COLOR_CHART) {
        for (i = 0; i < manifest->roi_count; ++i) {
            const isp_eval_p0_region *region = &layout->regions[i];
            isp_eval_p0_roi_kind counterpart;

            if (region->kind == ISP_EVAL_P0_ROI_COLOR_FINE) {
                counterpart = ISP_EVAL_P0_ROI_COLOR_WIDE;
            } else if (region->kind == ISP_EVAL_P0_ROI_COLOR_WIDE) {
                counterpart = ISP_EVAL_P0_ROI_COLOR_FINE;
            } else {
                continue;
            }
            for (j = 0; j < manifest->roi_count; ++j) {
                if (layout->regions[j].kind == counterpart && layout->regions[j].group == region->group) {
                    break;
                }
            }
            if (j == manifest->roi_count) {
                return reason(err, ISP_EVAL_ERR_MISSING_INPUT, "unmatched_chart_color_group", region->roi->name);
            }
        }
    }
    layout->count = manifest->roi_count;
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_p0_open(const isp_eval_eval_input *input, isp_eval_module expected_module,
                                isp_eval_p0_layout *layout, isp_eval_p0_reader *reader, isp_eval_error *err)
{
    const isp_eval_manifest *manifest;
    isp_eval_p0_layout parsed = {0};
    isp_eval_p0_reader opened = {0};
    isp_eval_status status;

    if (layout != NULL) {
        memset(layout, 0, sizeof(*layout));
    }
    if (reader != NULL) {
        memset(reader, 0, sizeof(*reader));
    }
    if (input == NULL || layout == NULL || reader == NULL || !isp_eval_p0_is_module(expected_module)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "p0_open:invalid_arguments");
    }
    manifest = input->manifest;
    if (manifest == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISSING_INPUT, "missing_manifest");
    }
    if (manifest->module != expected_module) {
        return reason(err, ISP_EVAL_ERR_MISMATCH, "wrong_evaluator_module", isp_eval_module_name(manifest->module));
    }
    if (input->arm_a == NULL || input->arm_b == NULL) {
        return reason(err, ISP_EVAL_ERR_MISSING_INPUT, "missing_source", input->arm_a == NULL ? "arm_a" : "arm_b");
    }
    if (input->arm_a == input->arm_b) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "aliased_source_handles");
    }
    status = check_budget(manifest, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    if (isp_eval_p0_is_temporal(expected_module)) {
        if (!manifest->static_scene_confirmed) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_MISSING_INPUT, "static_scene_not_confirmed");
        }
        if (manifest->frame_count < ISP_EVAL_P0_MIN_NR_FRAMES || manifest->frame_count > ISP_EVAL_P0_MAX_NR_FRAMES) {
            char message[ISP_EVAL_REASON_MAX];

            (void)snprintf(message, sizeof(message), "unsupported_frame_count:expected_%u_to_%u:got=%lu",
                           ISP_EVAL_P0_MIN_NR_FRAMES, ISP_EVAL_P0_MAX_NR_FRAMES,
                           (unsigned long)manifest->frame_count);
            return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
        }
    } else if (manifest->frame_count != 1) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "unsupported_frame_count:expected_1");
    }
    status = isp_eval_source_get_info(input->arm_a, &opened.info, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    if (opened.info.format != ISP_EVAL_PIX_NV12) {
        return reason(err, ISP_EVAL_ERR_MISMATCH, "unsupported_format:expected_nv12",
                      isp_eval_pixel_format_name(opened.info.format));
    }
    if (!within_dimensions(opened.info.width, opened.info.height)) {
        return reason(err, ISP_EVAL_ERR_MISMATCH, "p0_budget:frame_dimensions", "arm_a");
    }
    status = isp_eval_pair_reader_open(input, &opened.pair, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    status = build_layout(manifest, &parsed, err);
    if (status == ISP_EVAL_OK) {
        *layout = parsed;
        *reader = opened;
    }
    return status;
}

static isp_eval_status check_view(const isp_eval_source_info *info, const isp_eval_frame_view *view,
                                  const char *arm, uint32_t index, isp_eval_error *err)
{
    const char *fault;
    char detail[48];

    if (view->format != info->format || view->width != info->width || view->height != info->height ||
        view->range != info->range || view->matrix != info->matrix) {
        fault = "frame_metadata_mismatch";
    } else if (frame_bytes(view->height, view->stride[0], view->stride[1]) > ISP_EVAL_P0_MAX_FRAME_BYTES) {
        fault = "p0_budget:frame_bytes";
    } else {
        return ISP_EVAL_OK;
    }
    (void)snprintf(detail, sizeof(detail), "%s:frame=%lu", arm, (unsigned long)index);
    return reason(err, ISP_EVAL_ERR_MISMATCH, fault, detail);
}

isp_eval_status isp_eval_p0_next(isp_eval_p0_reader *reader, isp_eval_pair_frame *frame, isp_eval_error *err)
{
    isp_eval_status status;

    if (frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "p0_next:frame_is_null");
    }
    memset(frame, 0, sizeof(*frame));
    if (reader == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "p0_next:reader_is_null");
    }
    status = isp_eval_pair_reader_next(&reader->pair, frame, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    status = check_view(&reader->info, &frame->a, "arm_a", frame->frame_index, err);
    if (status == ISP_EVAL_OK) {
        status = check_view(&reader->info, &frame->b, "arm_b", frame->frame_index, err);
    }
    if (status != ISP_EVAL_OK) {
        memset(frame, 0, sizeof(*frame));
        reader->pair.opened = false;
    }
    return status;
}
