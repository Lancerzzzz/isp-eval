#ifndef ISP_EVAL_SYNTH_RENDER_INTERNAL_H
#define ISP_EVAL_SYNTH_RENDER_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#define RENDER_PATH_MAX 2048
#define RENDER_ERR_MAX 512

#define RENDER_W 96u
#define RENDER_H 64u
#define RENDER_CHART_COLS 4u
#define RENDER_CHART_ROWS 4u
#define RENDER_CHART_INSET 3u

#define RENDER_SINGLE_FRAMES 1u
#define RENDER_TEMPORAL_FRAMES 10u
#define RENDER_TEMPORAL_START 2u
#define RENDER_TEMPORAL_SCORED 8u
#define RENDER_TEMPORAL_WARMUP 2u

typedef enum render_case_kind {
    RENDER_KIND_COLOR_TO_GRAY = 0,
    RENDER_KIND_HSV,
    RENDER_KIND_SATURATION,
    RENDER_KIND_CONTRAST_BRIGHTNESS,
    RENDER_KIND_GAMMA,
    RENDER_KIND_ADAPTIVE_GAMMA,
    RENDER_KIND_COLOR_TRANSFORM,
    RENDER_KIND_DEHAZE,
    RENDER_KIND_TEMPERATURE_COMPENSATION
} render_case_kind;

typedef enum render_variant {
    RENDER_VARIANT_POSITIVE = 0,
    RENDER_VARIANT_SIDE_EFFECT,
    RENDER_VARIANT_NOCHANGE
} render_variant;

void synth_render_set_error(char *err, size_t err_size, const char *fmt, ...);
int synth_render_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size);

/*
 * Render all media files for one case into <case_dir>/media/:
 * media/off.nv12, media/on.nv12 and the required target reference PPM(s).
 * The media directory must already exist. Output is fully deterministic:
 * integer analytic formulas only, no clocks, no libc rand(), no libm, no
 * external assets and no evaluator/analyzer calls.
 */
int synth_render_render_media(render_case_kind kind, render_variant variant, const char *case_dir, char *err,
                              size_t err_size);

#endif /* ISP_EVAL_SYNTH_RENDER_INTERNAL_H */
