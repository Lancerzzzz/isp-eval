#include "isp_eval/frame.h"

#include <string.h>

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (uint8_t)(v + 0.5);
}

static void nv12_pixel_to_rgb8(uint8_t y_code, uint8_t u_code, uint8_t v_code, isp_eval_yuv_range range,
                               isp_eval_yuv_matrix matrix, uint8_t rgb_out[3])
{
    double y = (double)y_code;
    double cb = (double)u_code - 128.0;
    double cr = (double)v_code - 128.0;
    double kr;
    double kb;
    double kg;
    double r;
    double g;
    double b;

    if (range == ISP_EVAL_RANGE_LIMITED) {
        y = (y - 16.0) * (255.0 / 219.0);
        cb = cb * (255.0 / 224.0);
        cr = cr * (255.0 / 224.0);
    }
    if (matrix == ISP_EVAL_MATRIX_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    kg = 1.0 - kr - kb;

    r = y + 2.0 * (1.0 - kr) * cr;
    b = y + 2.0 * (1.0 - kb) * cb;
    g = y - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr;

    rgb_out[0] = clamp_round_u8(r);
    rgb_out[1] = clamp_round_u8(g);
    rgb_out[2] = clamp_round_u8(b);
}

static void sample_pixel_rgb8(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint8_t rgb_out[3])
{
    if (frame->format == ISP_EVAL_PIX_RGB24) {
        const uint8_t *p = frame->data[0] + (size_t)y * (size_t)frame->stride[0] + (size_t)x * 3u;
        rgb_out[0] = p[0];
        rgb_out[1] = p[1];
        rgb_out[2] = p[2];
        return;
    }

    {
        const uint8_t *yrow = frame->data[0] + (size_t)y * (size_t)frame->stride[0];
        const uint8_t *uvrow = frame->data[1] + (size_t)(y / 2u) * (size_t)frame->stride[1];
        const uint8_t *uv = uvrow + (size_t)(x / 2u) * 2u;
        nv12_pixel_to_rgb8(yrow[x], uv[0], uv[1], frame->range, frame->matrix, rgb_out);
    }
}

isp_eval_status isp_eval_frame_validate(const isp_eval_frame_view *frame, isp_eval_error *err)
{
    if (frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "frame is null");
    }
    if (frame->width == 0 || frame->height == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "frame width and height must be >= 1");
    }
    if (frame->format == ISP_EVAL_PIX_NV12) {
        if ((frame->width % 2u) != 0 || (frame->height % 2u) != 0) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 width and height must be even");
        }
        if (frame->data[0] == NULL || frame->data[1] == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 requires Y and UV plane pointers");
        }
        if (frame->stride[0] < frame->width) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 stride_y must be >= width");
        }
        if (frame->stride[1] < frame->width || (frame->stride[1] % 2u) != 0) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT,
                                      "nv12 stride_uv must be >= width and even");
        }
        if (frame->range != ISP_EVAL_RANGE_LIMITED && frame->range != ISP_EVAL_RANGE_FULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 range must be limited or full");
        }
        if (frame->matrix != ISP_EVAL_MATRIX_BT601 && frame->matrix != ISP_EVAL_MATRIX_BT709) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 matrix must be bt601 or bt709");
        }
        return ISP_EVAL_OK;
    }
    if (frame->format == ISP_EVAL_PIX_RGB24) {
        if (frame->data[0] == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 requires data[0]");
        }
        if (frame->data[1] != NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 must have data[1] == NULL");
        }
        if (frame->width > (uint32_t)(0xFFFFFFFFu / 3u)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 width overflow");
        }
        if (frame->stride[0] < frame->width * 3u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 stride must be >= width*3");
        }
        if (frame->range != ISP_EVAL_RANGE_FULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 range must be full");
        }
        if (frame->matrix != ISP_EVAL_MATRIX_RGB) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "rgb24 matrix must be rgb");
        }
        return ISP_EVAL_OK;
    }
    return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "unsupported pixel format");
}

isp_eval_status isp_eval_frame_get_rgb8(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint8_t rgb_out[3],
                                        isp_eval_error *err)
{
    isp_eval_status status;

    if (rgb_out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "rgb_out is null");
    }
    status = isp_eval_frame_validate(frame, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    if (x >= frame->width || y >= frame->height) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "pixel coordinates out of bounds");
    }
    sample_pixel_rgb8(frame, x, y, rgb_out);
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_frame_to_rgb8(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t width,
                                       uint32_t height, uint8_t *rgb_out, uint32_t rgb_stride, isp_eval_error *err)
{
    isp_eval_status status;
    uint32_t row;
    uint64_t required_bytes;

    if (rgb_out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "rgb_out is null");
    }
    status = isp_eval_frame_validate(frame, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    if (width == 0 || height == 0) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "crop width and height must be >= 1");
    }
    if ((uint64_t)x + (uint64_t)width > (uint64_t)frame->width ||
        (uint64_t)y + (uint64_t)height > (uint64_t)frame->height) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "crop region out of frame bounds");
    }
    required_bytes = (uint64_t)width * 3u;
    if ((uint64_t)rgb_stride < required_bytes) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "rgb_stride must be >= width*3");
    }

    if (frame->format == ISP_EVAL_PIX_RGB24) {
        for (row = 0; row < height; ++row) {
            const uint8_t *src = frame->data[0] + (size_t)(y + row) * (size_t)frame->stride[0] + (size_t)x * 3u;
            uint8_t *dst = rgb_out + (size_t)row * (size_t)rgb_stride;
            memcpy(dst, src, (size_t)required_bytes);
        }
    } else {
        for (row = 0; row < height; ++row) {
            uint32_t col;
            for (col = 0; col < width; ++col) {
                uint8_t *dst = rgb_out + (size_t)row * (size_t)rgb_stride + (size_t)col * 3u;
                sample_pixel_rgb8(frame, x + col, y + row, dst);
            }
        }
    }
    return ISP_EVAL_OK;
}
