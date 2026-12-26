#ifndef ISP_EVAL_SYNTH_OPTICS_INTERNAL_H
#define ISP_EVAL_SYNTH_OPTICS_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#define OPTICS_PATH_MAX 2048
#define OPTICS_ERR_MAX 512

typedef enum optics_case_kind {
    OPTICS_KIND_OBC = 0,
    OPTICS_KIND_LSC,
    OPTICS_KIND_CROSSTALK,
    OPTICS_KIND_FALSE_COLOR,
    OPTICS_KIND_PFC
} optics_case_kind;

typedef enum optics_variant {
    OPTICS_VARIANT_POSITIVE = 0,
    OPTICS_VARIANT_SIDE_EFFECT,
    OPTICS_VARIANT_CRUSHED,
    OPTICS_VARIANT_NOCHANGE
} optics_variant;

void synth_optics_set_error(char *err, size_t err_size, const char *fmt, ...);
int synth_optics_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size);

/*
 * Render the two single-frame NV12 files (off/on) for one case into
 * <case_dir>/media/. The media directory must already exist. Output is fully
 * deterministic: integer formulas only, no clocks, no libc rand(), no external
 * assets, no analyzer/evaluator calls.
 */
int synth_optics_render_media(optics_case_kind kind, optics_variant variant, const char *case_dir, char *err,
                              size_t err_size);

#endif /* ISP_EVAL_SYNTH_OPTICS_INTERNAL_H */
