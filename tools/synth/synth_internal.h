#ifndef ISP_EVAL_SYNTH_INTERNAL_H
#define ISP_EVAL_SYNTH_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#define SYNTH_PATH_MAX 2048
#define SYNTH_ERR_MAX 512

typedef enum synth_case_kind {
    SYNTH_KIND_3DNR = 0,
    SYNTH_KIND_HDR,
    SYNTH_KIND_WDR,
    SYNTH_KIND_ALSC,
    SYNTH_KIND_CCM,
    SYNTH_KIND_DEMOSAIC
} synth_case_kind;

typedef enum synth_variant {
    SYNTH_VARIANT_POSITIVE = 0,
    SYNTH_VARIANT_SIDE_EFFECT,
    SYNTH_VARIANT_NOCHANGE,
    SYNTH_VARIANT_UNVERIFIED_NEGATIVE
} synth_variant;

void synth_set_error(char *err, size_t err_size, const char *fmt, ...);
int synth_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err, size_t err_size);

/*
 * Render all media files for one case into <case_dir>/media/. The media
 * directory must already exist. All output is deterministic (fixed integer
 * patterns, no clocks, no libc rand, no external assets).
 */
int synth_render_media(synth_case_kind kind, synth_variant variant, const char *case_dir, char *err,
                       size_t err_size);

#endif /* ISP_EVAL_SYNTH_INTERNAL_H */
