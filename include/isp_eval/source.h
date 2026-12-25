#ifndef ISP_EVAL_SOURCE_H
#define ISP_EVAL_SOURCE_H

#include "isp_eval/error.h"
#include "isp_eval/types.h"

typedef struct isp_eval_source isp_eval_source;

/*
 * Frame source vtable. A source streams frames one at a time: the view
 * returned by next() points into source-owned memory that stays valid only
 * until the next next(), reset() or close() call on the same source.
 * Consumers must not free or modify the pixel memory and must copy anything
 * they need to keep beyond that point. Implementations must not require the
 * whole sequence to be resident in memory.
 *
 * next() returns ISP_EVAL_OK with a frame, ISP_EVAL_EOF when exhausted, or
 * an error status (IO/FORMAT/...).
 */
typedef struct isp_eval_source_ops {
    isp_eval_status (*info)(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err);
    isp_eval_status (*reset)(isp_eval_source *source, isp_eval_error *err);
    isp_eval_status (*next)(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err);
    void (*close)(isp_eval_source *source);
} isp_eval_source_ops;

struct isp_eval_source {
    const isp_eval_source_ops *ops;
    void *impl;
};

isp_eval_status isp_eval_source_get_info(const isp_eval_source *source, isp_eval_source_info *out_info,
                                         isp_eval_error *err);
isp_eval_status isp_eval_source_reset(isp_eval_source *source, isp_eval_error *err);
isp_eval_status isp_eval_source_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err);
void isp_eval_source_close(isp_eval_source *source);

/*
 * Open one manifest source spec (NV12 or PPM) as a streaming file source.
 * Implemented by W2 in src/io.
 * On success *out_source is heap-allocated; release with isp_eval_source_close().
 * The implementation validates file existence, exact file size, PPM header
 * (P6, maxval 255, dimensions matching spec) and NV12 stride/dimension rules.
 * On failure *out_source is NULL and an error status is returned.
 */
isp_eval_status isp_eval_file_source_open(const isp_eval_source_spec *spec, isp_eval_source **out_source,
                                          isp_eval_error *err);

#endif /* ISP_EVAL_SOURCE_H */
