#ifndef ISP_EVAL_P0_H
#define ISP_EVAL_P0_H

#include "isp_eval/analysis.h"

/* Opt-in output-domain evaluators; see docs/p0-evaluators.md. */
#define ISP_EVAL_P0_MIN_NR_FRAMES 4u
#define ISP_EVAL_P0_MAX_NR_FRAMES 64u
#define ISP_EVAL_P0_MAX_WARMUP_FRAMES 16u
#define ISP_EVAL_P0_MAX_SCANNED_FRAMES 128u
#define ISP_EVAL_P0_MAX_FRAME_DIMENSION 4096u
#define ISP_EVAL_P0_MAX_FRAME_BYTES (32u * 1024u * 1024u)
#define ISP_EVAL_P0_MAX_ROI_PIXELS 262144u
#define ISP_EVAL_P0_MAX_SCRATCH_BYTES (32u * 1024u * 1024u)

typedef enum isp_eval_p0_roi_kind {
    ISP_EVAL_P0_ROI_NEUTRAL_FINE = 1,
    ISP_EVAL_P0_ROI_COLOR_FINE,
    ISP_EVAL_P0_ROI_COLOR_WIDE,
    ISP_EVAL_P0_ROI_NEUTRAL_FLAT,
    ISP_EVAL_P0_ROI_Y_FLAT,
    ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE,
    ISP_EVAL_P0_ROI_Y_STRONG_TEXTURE,
    ISP_EVAL_P0_ROI_UV_FLAT,
    ISP_EVAL_P0_ROI_UV_STABLE_COLOR,
    ISP_EVAL_P0_ROI_UV_COLOR_DETAIL
} isp_eval_p0_roi_kind;

typedef struct isp_eval_p0_region {
    const isp_eval_roi *roi; /* borrowed from input->manifest */
    isp_eval_p0_roi_kind kind;
    unsigned group; /* bare name = 0, numeric suffix = 1..99 */
} isp_eval_p0_region;

typedef struct isp_eval_p0_layout {
    isp_eval_p0_region regions[ISP_EVAL_MAX_ROIS]; /* manifest order */
    size_t count;
} isp_eval_p0_layout;

typedef struct isp_eval_p0_reader {
    /* Private to core: no allocation and no close operation. */
    isp_eval_pair_reader pair;
    isp_eval_source_info info;
} isp_eval_p0_reader;

bool isp_eval_p0_is_module(isp_eval_module module);
bool isp_eval_p0_is_temporal(isp_eval_module module);

/*
 * Bounds file-source allocation, sequential scan and crop area from the
 * manifest specs, without I/O. CLI uses this before opening any files;
 * report generation also checks before reopening them. This is a budget
 * check, not source validity, scene evidence, or evaluator availability.
 */
isp_eval_status isp_eval_p0_check_file_budget(const isp_eval_manifest *manifest, isp_eval_error *err);

/*
 * Validate the requested enhanced module and its declarations/ROI layout;
 * open/reset the borrowed, distinct NV12 arms via the existing pair reader.
 * Uses source info rather than requiring populated file specs for direct API
 * users. No reference is consumed. On failure outputs are zeroed.
 */
isp_eval_status isp_eval_p0_open(const isp_eval_eval_input *input, isp_eval_module expected_module,
                                isp_eval_p0_layout *layout, isp_eval_p0_reader *reader, isp_eval_error *err);

/*
 * Iterate paired borrowed views, including flagged warmups. In addition to
 * the pair reader checks, validate that returned views match source metadata
 * and fit the per-frame byte cap. No view survives the next read/reset.
 */
isp_eval_status isp_eval_p0_next(isp_eval_p0_reader *reader, isp_eval_pair_frame *frame, isp_eval_error *err);

/*
 * Optional target entry points. Evaluator initializes/finalizes the caller's
 * result using its own module id, never closes streams, and frees only its
 * own scratch. Data/evidence faults => OK + UNVERIFIED with a reason; API,
 * allocation or internal faults => non-OK. There are no stubs when absent.
 */
isp_eval_status isp_eval_eval_false_color_chart(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                isp_eval_error *err);
isp_eval_status isp_eval_eval_luma_nr_multiframe(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                 isp_eval_error *err);
isp_eval_status isp_eval_eval_chroma_nr_multiframe(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                   isp_eval_error *err);

#endif /* ISP_EVAL_P0_H */
