#ifndef ISP_EVAL_ANALYSIS_H
#define ISP_EVAL_ANALYSIS_H

#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

/*
 * Inputs for one module evaluation. The CLI (W1) opens arm_a, arm_b and
 * every present+valid reference source from the manifest; missing/invalid
 * references stay NULL. Sources are owned by the caller, not by evaluators.
 */
typedef struct isp_eval_eval_input {
    const isp_eval_manifest *manifest;
    isp_eval_source *arm_a;
    isp_eval_source *arm_b;
    isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT];
} isp_eval_eval_input;

/* One synchronized A/B frame pair, views valid until next pair_next(). */
typedef struct isp_eval_pair_frame {
    isp_eval_frame_view a;
    isp_eval_frame_view b;
    uint32_t frame_index; /* absolute 0-based source frame index */
    bool is_warmup;       /* true for the warmup frames before start_frame */
} isp_eval_pair_frame;

/*
 * Streaming paired reader (offset/fields are private to core). Iterates
 * frames [start_frame - warmup_frames, start_frame + frame_count):
 * warmup_frames pairs flagged is_warmup=true, then frame_count pairs
 * flagged is_warmup=false. Never holds more than one A and one B frame.
 */
typedef struct isp_eval_pair_reader {
    isp_eval_source *arm_a;
    isp_eval_source *arm_b;
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    uint32_t first_frame;
    uint32_t next_frame;
    uint32_t end_frame;
    bool opened;
} isp_eval_pair_reader;

/*
 * Validate case comparability and prepare the paired reader:
 *  - manifest, arm_a, arm_b, switch_confirmed present/true
 *  - A and B have identical format, width, height, frame_count, range, matrix
 *  - warmup_frames <= start_frame and start_frame + frame_count <= frame_count
 *  - at least one primary ROI and every ROI valid inside the frame
 *  - resets both sources
 * Returns ISP_EVAL_OK or error (MISSING_INPUT/MISMATCH/IO/...); callers
 * (evaluators) turn a failure into an UNVERIFIED result carrying message.
 */
isp_eval_status isp_eval_pair_reader_open(const isp_eval_eval_input *input, isp_eval_pair_reader *reader,
                                          isp_eval_error *err);

/*
 * Fetch the next pair. Returns ISP_EVAL_OK with out_frame filled,
 * ISP_EVAL_EOF after the last compared frame, or MISMATCH/IO on failure.
 */
isp_eval_status isp_eval_pair_reader_next(isp_eval_pair_reader *reader, isp_eval_pair_frame *out_frame,
                                          isp_eval_error *err);

/*
 * Check whether reference kind is declared present+valid and opened.
 * On false, writes "missing_reference:<kind>", "invalid_reference:<kind>:
 * <reason>" or "reference_not_opened:<kind>" into reason.
 */
bool isp_eval_ref_available(const isp_eval_eval_input *input, isp_eval_ref_kind kind, char *reason, size_t reason_size);

/*
 * Shared v0.4 target-reference identity check (public core helper used by
 * direct analyzer tests and the real CLI/CLI-launched evaluators).
 *
 * A target reference for a v0.4 target-referenced module must be independent
 * of arm_a scoring-frame input pixels. This helper compares frames already
 * read by the caller; it never reads/resets sources itself, never consumes
 * warmup/scoring stream entries, and never affects read-failure injection.
 * The comparison is purely content-based, never based on sample names, paths
 * or global statistical means:
 *  - full-frame target references (ref.full_color / ref.dark / ref.bright):
 *    an exact pixel-for-pixel full-frame match between the PPM RGB8 target and
 *    the arm_a frame decoded with its declared range/matrix and stride is
 *    self-referential. A reference differing in even one pixel (highly
 *    similar but distinct) or matching only a local region is not rejected.
 *  - color_chart target references (ref.color_chart for hsv/saturation):
 *    when PPM dimensions equal the arm frame dimensions, an exact full-image
 *    match is self-referential; independently of dimensions, if every
 *    contract grid cell (chart_cols/rows/inset, ref full image and arm_a
 *    primary ROI sampled independently) has the same mean RGB, the target is
 *    self-referential at the chart-grid level. Legal independent reference
 *    dimensions and local cell equality are not rejected.
 *  - Only arm_a frames are compared; B hitting the target is never rejected.
 *  - Only v0.4 target-referenced modules are covered; old modules return
 *    ISP_EVAL_TARGET_REF_NOT_APPLICABLE and are unaffected.
 *  - Callers invoke this only after their existing format/dimension/grid and
 *    target-degeneracy/read-error validation so those established reasons keep
 *    priority. Invalid/incompatible frame views return
 *    ISP_EVAL_TARGET_REF_NOT_APPLICABLE.
 *  - A detected self-referential reference returns
 *    ISP_EVAL_TARGET_REF_SELF_REFERENTIAL and writes a reason containing
 *    "reference_equals_input:<kind>" (plus scope/frame detail).
 *
 * Note: this is a deliberately conservative exclusion of a target reference
 * that is completely pixel-identical to an arm_a scoring input; it does not
 * and cannot infer the provenance or intent of a reference from pixels alone.
 */
typedef enum isp_eval_target_ref_check_result {
    ISP_EVAL_TARGET_REF_INDEPENDENT = 0,
    ISP_EVAL_TARGET_REF_SELF_REFERENTIAL = 1,
    ISP_EVAL_TARGET_REF_NOT_APPLICABLE = 2
} isp_eval_target_ref_check_result;

isp_eval_target_ref_check_result isp_eval_target_ref_check_frames(
    isp_eval_module module, isp_eval_ref_kind kind, const isp_eval_frame_view *target_ref,
    const isp_eval_frame_view *arm_frame, const isp_eval_roi *chart_primary_roi,
    const isp_eval_ref_spec *chart_refspec, uint32_t scoring_frame_index, char *reason, size_t reason_size);

/*
 * Module evaluators, implemented by W3-W7 in their own directories.
 *
 * Rules for every evaluator:
 *  - always initialise out via isp_eval_module_result_init(out, <module>)
 *  - stream frames through isp_eval_pair_reader; never retain frame views
 *  - do not modify manifest, input or sources; close nothing
 *  - add >=1 valid metric and assess target_outcome + side-effect status,
 *    then call isp_eval_module_result_finalize()
 *  - if required information is missing (ROI, reference, format, switch or
 *    A/B alignment), return ISP_EVAL_OK with an UNVERIFIED result explaining
 *    why (via set_unverified or an invalid target metric), not a pass
 *  - return an error status only for hard errors (API misuse, allocation,
 *    unexpected internal failure); leave an UNVERIFIED result in *out when
 *    possible
 */
isp_eval_status isp_eval_eval_3dnr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                   isp_eval_error *err);
isp_eval_status isp_eval_eval_hdr(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err);
isp_eval_status isp_eval_eval_wdr(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err);
isp_eval_status isp_eval_eval_alsc(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err);
isp_eval_status isp_eval_eval_ccm(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err);
isp_eval_status isp_eval_eval_demosaic(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                       isp_eval_error *err);
/*
 * Next-batch frozen evaluator entry points (same signature as the existing
 * evaluators; each module owns src/<id>, tests/<id>, docs/<id>.md and CMake
 * target isp_eval_<id>). Missing optional module libraries do not affect
 * other modules; CLI reports them as unavailable instead of faking success.
 */
isp_eval_status isp_eval_eval_luma_nr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                      isp_eval_error *err);
isp_eval_status isp_eval_eval_chroma_nr(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err);
isp_eval_status isp_eval_eval_sharpness(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err);
isp_eval_status isp_eval_eval_dpc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err);
isp_eval_status isp_eval_eval_despike(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                      isp_eval_error *err);
/*
 * v0.3 frozen evaluator entry points (same signature as existing evaluators;
 * each module owns src/<id>, tests/<id>, docs/<id>.md and CMake target
 * isp_eval_<id>). First scope is output-domain single-frame NV12 with
 * primary+guard ROIs; these evaluators cannot certify RAW-internal behavior.
 * Unavailable optional libraries stay absent and CLI reports them as
 * unavailable instead of treating them as success.
 */
isp_eval_status isp_eval_eval_obc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err);
isp_eval_status isp_eval_eval_lsc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err);
isp_eval_status isp_eval_eval_crosstalk(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                        isp_eval_error *err);
isp_eval_status isp_eval_eval_false_color(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                          isp_eval_error *err);
isp_eval_status isp_eval_eval_pfc(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err);
/*
 * v0.4 frozen evaluator entry points for target-referenced offline modules
 * (same signature as existing evaluators; each module owns src/<id>,
 * tests/<id>, docs/<id>.md and CMake target isp_eval_<id>).
 * Schema 1 is unchanged and no new manifest fields/reference kinds are added:
 * required target references reuse ref.full_color / ref.color_chart /
 * ref.dark / ref.bright. Missing/invalid reference, missing ROI, unsupported
 * input or missing target evidence must yield UNVERIFIED with a reason, never
 * a pass. These modules are output-domain only: they cannot certify RAW
 * internals, blind saturation/brightness increases, or device closed-loop
 * behavior; unavailable optional libraries must remain honestly unavailable.
 */
isp_eval_status isp_eval_eval_color_to_gray(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                            isp_eval_error *err);
isp_eval_status isp_eval_eval_hsv(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                  isp_eval_error *err);
isp_eval_status isp_eval_eval_saturation(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                         isp_eval_error *err);
isp_eval_status isp_eval_eval_contrast_brightness(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                                  isp_eval_error *err);
isp_eval_status isp_eval_eval_gamma(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                    isp_eval_error *err);
isp_eval_status isp_eval_eval_adaptive_gamma(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                             isp_eval_error *err);
isp_eval_status isp_eval_eval_color_transform(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                              isp_eval_error *err);
isp_eval_status isp_eval_eval_dehaze(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                     isp_eval_error *err);
isp_eval_status isp_eval_eval_temperature_compensation(const isp_eval_eval_input *input,
                                                       isp_eval_module_result *out, isp_eval_error *err);

#endif /* ISP_EVAL_ANALYSIS_H */
