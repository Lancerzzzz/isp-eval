#ifndef ISP_EVAL_FRAME_H
#define ISP_EVAL_FRAME_H

#include "isp_eval/error.h"
#include "isp_eval/types.h"

/*
 * Validate a borrowed frame view (format, dimensions, plane pointers,
 * strides, colour metadata). Does not read pixel memory.
 */
isp_eval_status isp_eval_frame_validate(const isp_eval_frame_view *frame, isp_eval_error *err);

/*
 * Convert one pixel / a rectangular region to packed RGB8 (R,G,B bytes).
 *
 * Numeric domain and conversion (frozen contract):
 *  - RGB24 is copied unchanged (8-bit sRGB-coded, full range).
 *  - NV12 uses 8-bit code values with the frame's range and matrix:
 *      limited: Y' = (Y-16)*255/219, Cb/Cr = (C-128)*255/224
 *      full:    Y' = Y,             Cb/Cr = C-128
 *      R' = Y' + 2*(1-Kr)*Cr
 *      B' = Y' + 2*(1-Kb)*Cb
 *      G' = Y' - 2*Kb*(1-Kb)/Kg*Cb - 2*Kr*(1-Kr)/Kg*Cr
 *      BT.601: Kr=0.299,  Kb=0.114
 *      BT.709: Kr=0.2126, Kb=0.0722
 *    Results are clamped to [0,255] and rounded to nearest (+0.5, truncate).
 *  - Chroma sampling: nearest neighbour, chroma sample (px/2, py/2), i.e.
 *    U=uv[(py/2)*stride_uv + (px/2)*2], V=the next byte.
 *  - rgb_out is caller-owned packed RGB24; rgb_stride >= width*3 bytes.
 */
isp_eval_status isp_eval_frame_to_rgb8(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint32_t width,
                                       uint32_t height, uint8_t *rgb_out, uint32_t rgb_stride, isp_eval_error *err);

/* Convert a single pixel (x < width, y < height) into rgb_out[0..2]. */
isp_eval_status isp_eval_frame_get_rgb8(const isp_eval_frame_view *frame, uint32_t x, uint32_t y, uint8_t rgb_out[3],
                                        isp_eval_error *err);

#endif /* ISP_EVAL_FRAME_H */
