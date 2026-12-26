#ifndef ISP_EVAL_SYNTH_DETAIL_INTERNAL_H
#define ISP_EVAL_SYNTH_DETAIL_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#define DETAIL_PATH_MAX 2048
#define DETAIL_ERR_MAX 512

typedef enum detail_case_kind {
    DETAIL_KIND_LUMA_NR = 0,
    DETAIL_KIND_CHROMA_NR,
    DETAIL_KIND_SHARPNESS,
    DETAIL_KIND_DPC,
    DETAIL_KIND_DESPIKE
} detail_case_kind;

typedef enum detail_variant {
    DETAIL_VARIANT_POSITIVE = 0,
    DETAIL_VARIANT_SIDE_EFFECT,
    DETAIL_VARIANT_NOCHANGE
} detail_variant;

void synth_detail_set_error(char *err, size_t err_size, const char *fmt, ...);
int synth_detail_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size);

/*
 * Render the two single-frame NV12 files (off/on) for one case into
 * <case_dir>/media/. The media directory must already exist. Output is fully
 * deterministic: integer formulas and fixed hash noise only, no clocks, no
 * libc rand(), no external assets, no analyzer/evaluator calls.
 */
int synth_detail_render_media(detail_case_kind kind, detail_variant variant, const char *case_dir, char *err,
                              size_t err_size);

#endif /* ISP_EVAL_SYNTH_DETAIL_INTERNAL_H */
