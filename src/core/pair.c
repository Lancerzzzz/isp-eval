#include "isp_eval/analysis.h"

#include "isp_eval/frame.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void format_message(char *buffer, size_t capacity, const char *format, ...)
{
    va_list args;

    if (buffer == NULL || capacity == 0) {
        return;
    }
    va_start(args, format);
    (void)vsnprintf(buffer, capacity, format, args);
    va_end(args);
    buffer[capacity - 1] = '\0';
}

static bool source_info_valid(const isp_eval_source_info *info)
{
    if (info->format != ISP_EVAL_PIX_NV12 && info->format != ISP_EVAL_PIX_RGB24) {
        return false;
    }
    if (info->width == 0 || info->height == 0 || info->frame_count == 0) {
        return false;
    }
    if (info->format == ISP_EVAL_PIX_NV12) {
        return (info->width % 2u) == 0 && (info->height % 2u) == 0 &&
               (info->range == ISP_EVAL_RANGE_LIMITED || info->range == ISP_EVAL_RANGE_FULL) &&
               (info->matrix == ISP_EVAL_MATRIX_BT601 || info->matrix == ISP_EVAL_MATRIX_BT709);
    }
    return info->range == ISP_EVAL_RANGE_FULL && info->matrix == ISP_EVAL_MATRIX_RGB;
}

static isp_eval_status read_next_pair(isp_eval_pair_reader *reader, uint32_t frame_index, isp_eval_frame_view *out_a,
                                      isp_eval_frame_view *out_b, isp_eval_error *err)
{
    isp_eval_frame_view a;
    isp_eval_frame_view b;
    isp_eval_error local_err;
    isp_eval_status status_a;
    isp_eval_status status_b;
    char message[ISP_EVAL_REASON_MAX];

    isp_eval_error_clear(&local_err);
    status_a = isp_eval_source_next(reader->arm_a, &a, &local_err);
    if (status_a == ISP_EVAL_EOF) {
        reader->opened = false;
        format_message(message, sizeof(message), "source_eof_before_expected_frame: arm_a frame %lu",
                       (unsigned long)frame_index);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (status_a != ISP_EVAL_OK) {
        reader->opened = false;
        return isp_eval_error_set(err, status_a, local_err.message);
    }

    isp_eval_error_clear(&local_err);
    status_b = isp_eval_source_next(reader->arm_b, &b, &local_err);
    if (status_b == ISP_EVAL_EOF) {
        reader->opened = false;
        format_message(message, sizeof(message), "source_eof_before_expected_frame: arm_b frame %lu",
                       (unsigned long)frame_index);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (status_b != ISP_EVAL_OK) {
        reader->opened = false;
        return isp_eval_error_set(err, status_b, local_err.message);
    }

    isp_eval_error_clear(&local_err);
    if (isp_eval_frame_validate(&a, &local_err) != ISP_EVAL_OK) {
        reader->opened = false;
        format_message(message, sizeof(message), "invalid_frame_view: arm_a frame %lu: %s",
                       (unsigned long)frame_index, local_err.message);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    isp_eval_error_clear(&local_err);
    if (isp_eval_frame_validate(&b, &local_err) != ISP_EVAL_OK) {
        reader->opened = false;
        format_message(message, sizeof(message), "invalid_frame_view: arm_b frame %lu: %s",
                       (unsigned long)frame_index, local_err.message);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }

    *out_a = a;
    *out_b = b;
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_pair_reader_open(const isp_eval_eval_input *input, isp_eval_pair_reader *reader,
                                          isp_eval_error *err)
{
    const isp_eval_manifest *manifest;
    isp_eval_source_info info_a;
    isp_eval_source_info info_b;
    isp_eval_error local_err;
    isp_eval_status status;
    char message[ISP_EVAL_REASON_MAX];
    size_t i;
    size_t primary_count = 0;

    if (input == NULL || reader == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input or reader is null");
    }
    if (input->manifest == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISSING_INPUT, "missing_manifest");
    }
    if (input->arm_a == NULL || input->arm_b == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISSING_INPUT,
                                  input->arm_a == NULL ? "missing_source:arm_a" : "missing_source:arm_b");
    }
    memset(reader, 0, sizeof(*reader));
    manifest = input->manifest;

    if (!manifest->switch_confirmed) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISSING_INPUT, "switch_not_confirmed");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        return isp_eval_error_set(err, status, local_err.message);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        return isp_eval_error_set(err, status, local_err.message);
    }
    if (!source_info_valid(&info_a)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "source_info_invalid: arm_a");
    }
    if (!source_info_valid(&info_b)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "source_info_invalid: arm_b");
    }

    if (info_a.format != info_b.format) {
        format_message(message, sizeof(message), "ab_mismatch: format %s != %s",
                       isp_eval_pixel_format_name(info_a.format), isp_eval_pixel_format_name(info_b.format));
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (info_a.width != info_b.width || info_a.height != info_b.height) {
        format_message(message, sizeof(message), "ab_mismatch: dimensions a=%ux%u b=%ux%u", info_a.width,
                       info_a.height, info_b.width, info_b.height);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (info_a.frame_count != info_b.frame_count) {
        format_message(message, sizeof(message), "ab_mismatch: frame_count a=%lu b=%lu",
                       (unsigned long)info_a.frame_count, (unsigned long)info_b.frame_count);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (info_a.range != info_b.range) {
        format_message(message, sizeof(message), "ab_mismatch: range %s != %s", isp_eval_range_name(info_a.range),
                       isp_eval_range_name(info_b.range));
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }
    if (info_a.matrix != info_b.matrix) {
        format_message(message, sizeof(message), "ab_mismatch: matrix %s != %s",
                       isp_eval_matrix_name(info_a.matrix), isp_eval_matrix_name(info_b.matrix));
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }

    if (manifest->frame_count == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "sequence_invalid: frame_count is 0");
    }
    if (manifest->warmup_frames > manifest->start_frame) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH,
                                  "sequence_invalid: warmup_frames exceeds start_frame");
    }
    if ((uint64_t)manifest->start_frame + (uint64_t)manifest->frame_count > (uint64_t)info_a.frame_count) {
        format_message(message, sizeof(message),
                       "sequence_out_of_range: start_frame=%lu frame_count=%lu source_frames=%lu",
                       (unsigned long)manifest->start_frame, (unsigned long)manifest->frame_count,
                       (unsigned long)info_a.frame_count);
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
    }

    if (manifest->roi_count == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "missing_roi");
    }
    if (manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "invalid_roi_count");
    }
    for (i = 0; i < manifest->roi_count; ++i) {
        isp_eval_error_clear(&local_err);
        if (isp_eval_roi_validate(&manifest->rois[i], info_a.width, info_a.height, &local_err) != ISP_EVAL_OK) {
            format_message(message, sizeof(message), "invalid_roi: %s", local_err.message);
            return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, message);
        }
        if (manifest->rois[i].role == ISP_EVAL_ROI_PRIMARY) {
            ++primary_count;
        }
    }
    if (primary_count == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_MISMATCH, "missing_primary_roi");
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->arm_a, &local_err);
    if (status != ISP_EVAL_OK) {
        return isp_eval_error_set(err, status, local_err.message);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(input->arm_b, &local_err);
    if (status != ISP_EVAL_OK) {
        return isp_eval_error_set(err, status, local_err.message);
    }

    reader->arm_a = input->arm_a;
    reader->arm_b = input->arm_b;
    reader->start_frame = manifest->start_frame;
    reader->frame_count = manifest->frame_count;
    reader->warmup_frames = manifest->warmup_frames;
    reader->first_frame = manifest->start_frame - manifest->warmup_frames;
    reader->next_frame = 0;
    reader->end_frame = manifest->start_frame + manifest->frame_count;
    reader->opened = true;
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_pair_reader_next(isp_eval_pair_reader *reader, isp_eval_pair_frame *out_frame,
                                          isp_eval_error *err)
{
    isp_eval_frame_view a;
    isp_eval_frame_view b;
    isp_eval_status status;

    if (reader == NULL || out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "reader or out_frame is null");
    }
    memset(out_frame, 0, sizeof(*out_frame));
    if (!reader->opened) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "pair reader is not open");
    }
    if (reader->next_frame >= reader->end_frame) {
        return ISP_EVAL_EOF;
    }

    while (reader->next_frame < reader->first_frame) {
        status = read_next_pair(reader, reader->next_frame, &a, &b, err);
        if (status != ISP_EVAL_OK) {
            return status;
        }
        ++reader->next_frame;
    }

    status = read_next_pair(reader, reader->next_frame, &a, &b, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    out_frame->a = a;
    out_frame->b = b;
    out_frame->frame_index = reader->next_frame;
    out_frame->is_warmup = reader->next_frame < reader->start_frame;
    ++reader->next_frame;
    return ISP_EVAL_OK;
}
