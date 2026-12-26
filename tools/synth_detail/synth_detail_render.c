/*
 * Deterministic analytic NV12 A/B renderers for the v0.2 detail-module
 * synthetic self-check samples.
 *
 * This is NOT an ISP simulation and does not call any evaluator/analyzer to
 * derive truth. Every A/B image is produced directly from a small analytic
 * description (integer patterns and fixed hash noise) so that A/B files are
 * byte-for-byte reproducible on every run.
 *
 * All cases are single-frame NV12 limited-range BT.709, 96x64,
 * stride_y = stride_uv = 96 (frame size 9216 bytes). Each case has one
 * primary ROI (target improvement) and one guard ROI (side-effect/protection)
 * with even boundaries.
 */

#include "synth_detail_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DETAIL_W 96u
#define DETAIL_H 64u
#define DETAIL_FRAME_BYTES ((size_t)DETAIL_W * (size_t)DETAIL_H * 3u / 2u)

/* Shared ROI coordinates (all even boundaries, 96x64 frame). */
#define FLAT_X 8u
#define FLAT_Y 8u
#define FLAT_W 40u
#define FLAT_H 48u
#define GUARD_X 56u
#define GUARD_Y 8u
#define GUARD_W 32u
#define GUARD_H 48u

#define CHROMA_FLAT_X 8u
#define CHROMA_FLAT_Y 8u
#define CHROMA_FLAT_W 40u
#define CHROMA_FLAT_H 48u
#define COLOR_EDGES_X 56u
#define COLOR_EDGES_Y 8u
#define COLOR_EDGES_W 32u
#define COLOR_EDGES_H 48u

#define EDGE_X 40u
#define EDGE_Y 8u
#define EDGE_W 16u
#define EDGE_H 48u
#define SHARP_FLAT_X 56u
#define SHARP_FLAT_Y 8u
#define SHARP_FLAT_W 32u
#define SHARP_FLAT_H 48u

#define DEFECTS_X 8u
#define DEFECTS_Y 8u
#define DEFECTS_W 48u
#define DEFECTS_H 48u
#define DETAIL_GUARD_X 64u
#define DETAIL_GUARD_Y 8u
#define DETAIL_GUARD_W 24u
#define DETAIL_GUARD_H 48u

#define SPIKES_X 8u
#define SPIKES_Y 8u
#define SPIKES_W 48u
#define SPIKES_H 48u
#define HIGHLIGHTS_X 64u
#define HIGHLIGHTS_Y 8u
#define HIGHLIGHTS_W 24u
#define HIGHLIGHTS_H 48u

void synth_detail_set_error(char *err, size_t err_size, const char *fmt, ...)
{
    if (err != NULL && err_size > 0) {
        va_list args;
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
}

int synth_detail_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size)
{
    size_t base_len;
    const char *sep;
    int written;

    if (cap == 0) {
        synth_detail_set_error(err, err_size, "path buffer is empty");
        return -1;
    }
    base_len = strlen(base);
    sep = (base_len > 0 && base[base_len - 1] != '/' && base[base_len - 1] != '\\') ? "/" : "";
    written = snprintf(dst, cap, "%s%s%s", base, sep, rel);
    if (written < 0 || (size_t)written >= cap) {
        synth_detail_set_error(err, err_size, "output path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small deterministic numeric helpers                                       */
/* ------------------------------------------------------------------------- */

static uint32_t mix32(uint32_t h)
{
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

static uint32_t hash4(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t h = 0x9e3779b9u;
    h = mix32(h ^ a);
    h = mix32(h ^ b);
    h = mix32(h ^ c);
    h = mix32(h ^ d);
    return h;
}

/* Deterministic signed integer noise in [-amp, +amp]. */
static int noise_signed(uint32_t seed, uint32_t x, uint32_t y, uint32_t frame, int amp)
{
    uint32_t span = (uint32_t)(2 * amp + 1);
    uint32_t r = hash4(seed, x, y, frame) % span;
    return (int)r - amp;
}

static uint8_t clamp_y_limited(int v)
{
    if (v < 16) {
        return 16;
    }
    if (v > 235) {
        return 235;
    }
    return (uint8_t)v;
}

static uint8_t clamp_c_limited(int v)
{
    if (v < 16) {
        return 16;
    }
    if (v > 240) {
        return 240;
    }
    return (uint8_t)v;
}

static int in_rect(uint32_t x, uint32_t y, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* ------------------------------------------------------------------------- */
/* NV12 writer                                                               */
/* ------------------------------------------------------------------------- */

typedef void (*detail_pixel_fn)(void *ctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv);

static int write_nv12_limited(const char *path, detail_pixel_fn fn, void *ctx, char *err, size_t err_size)
{
    const uint32_t width = DETAIL_W;
    const uint32_t height = DETAIL_H;
    const size_t y_bytes = (size_t)width * (size_t)height;
    uint8_t *frame_buf = (uint8_t *)malloc(DETAIL_FRAME_BYTES);
    FILE *file;
    uint32_t y;
    uint32_t x;

    if (frame_buf == NULL) {
        synth_detail_set_error(err, err_size, "out of memory while generating NV12 media");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_detail_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
        free(frame_buf);
        return -1;
    }

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            int yv = 0;
            int uv = 128;
            int vv = 128;
            fn(ctx, x, y, &yv, &uv, &vv);
            frame_buf[(size_t)y * width + x] = clamp_y_limited(yv);
        }
    }
    for (y = 0; y < height / 2u; ++y) {
        for (x = 0; x < width / 2u; ++x) {
            int yv = 0;
            int uv = 128;
            int vv = 128;
            size_t uv_offset = y_bytes + (size_t)y * width + (size_t)x * 2u;
            /* Chroma sample (x,y) comes from luma sample (2x,2y). */
            fn(ctx, x * 2u, y * 2u, &yv, &uv, &vv);
            frame_buf[uv_offset] = clamp_c_limited(uv);
            frame_buf[uv_offset + 1u] = clamp_c_limited(vv);
        }
    }
    if (fwrite(frame_buf, 1, DETAIL_FRAME_BYTES, file) != DETAIL_FRAME_BYTES) {
        synth_detail_set_error(err, err_size, "failed to write NV12 data to '%s'", path);
        (void)fclose(file);
        free(frame_buf);
        return -1;
    }
    if (fclose(file) != 0) {
        synth_detail_set_error(err, err_size, "failed to close '%s' after writing", path);
        free(frame_buf);
        return -1;
    }
    free(frame_buf);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Common per-case arm context                                               */
/* ------------------------------------------------------------------------- */

typedef struct detail_ctx {
    detail_variant variant;
    int arm_b;
} detail_ctx;

static int target_improved(int arm_b, detail_variant variant)
{
    return arm_b && variant != DETAIL_VARIANT_NOCHANGE;
}

/* ------------------------------------------------------------------------- */
/* luma_nr: gray flat luma noise primary + fine vertical gray lines guard    */
/* ------------------------------------------------------------------------- */

static void luma_nr_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const detail_ctx *ctx = (const detail_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, FLAT_X, FLAT_Y, FLAT_W, FLAT_H)) {
        if (target_improved(ctx->arm_b, ctx->variant)) {
            /* Residual low-amplitude spatial noise (amp 2). */
            *yv = 128 + noise_signed(0x5102u, x, y, 0u, 2);
        } else {
            /* Strong independent gray-plane luma noise (amp 16). */
            *yv = 128 + noise_signed(0x5101u, x, y, 0u, 16);
        }
    } else if (in_rect(x, y, GUARD_X, GUARD_Y, GUARD_W, GUARD_H)) {
        if (ctx->arm_b && ctx->variant == DETAIL_VARIANT_SIDE_EFFECT) {
            /* Over-smoothing side effect: fine gray lines are erased. */
            *yv = 128;
        } else {
            uint32_t local = x - GUARD_X;
            if (local % 4u == 0u) {
                *yv = 60;
            } else if (local % 4u == 2u) {
                *yv = 196;
            } else {
                *yv = 128;
            }
        }
    } else {
        *yv = 128;
    }
}

/* ------------------------------------------------------------------------- */
/* chroma_nr: gray-plane native UV chroma noise + saturated color edges      */
/* ------------------------------------------------------------------------- */

static void chroma_bar(uint32_t x, int *yv, int *uv, int *vv)
{
    uint32_t local = x - COLOR_EDGES_X;

    if (local < 8u) {
        /* Saturated warm/red bar. */
        *yv = 104;
        *uv = 88;
        *vv = 204;
    } else if (local < 12u) {
        *yv = 128;
        *uv = 128;
        *vv = 128;
    } else if (local < 20u) {
        /* Saturated blue bar. */
        *yv = 96;
        *uv = 204;
        *vv = 84;
    } else if (local < 24u) {
        *yv = 128;
        *uv = 128;
        *vv = 128;
    } else if (local < 32u) {
        /* Saturated green/cyan bar. */
        *yv = 170;
        *uv = 72;
        *vv = 78;
    } else {
        *yv = 128;
        *uv = 128;
        *vv = 128;
    }
}

static void chroma_nr_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const detail_ctx *ctx = (const detail_ctx *)vctx;

    *yv = 128;
    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, CHROMA_FLAT_X, CHROMA_FLAT_Y, CHROMA_FLAT_W, CHROMA_FLAT_H)) {
        uint32_t cx = x / 2u;
        uint32_t cy = y / 2u;
        if (target_improved(ctx->arm_b, ctx->variant)) {
            /* Residual low-amplitude chroma noise (amp 1). */
            *uv = 128 + noise_signed(0x6201u, cx, cy, 0u, 1);
            *vv = 128 + noise_signed(0x6202u, cx, cy, 0u, 1);
        } else {
            /* Strong independent U/V chroma noise (amp 18 each). */
            *uv = 128 + noise_signed(0x6203u, cx, cy, 0u, 18);
            *vv = 128 + noise_signed(0x6204u, cx, cy, 0u, 18);
        }
    } else if (in_rect(x, y, COLOR_EDGES_X, COLOR_EDGES_Y, COLOR_EDGES_W, COLOR_EDGES_H)) {
        int bar_y = 128;
        int bar_u = 128;
        int bar_v = 128;
        chroma_bar(x, &bar_y, &bar_u, &bar_v);
        *yv = bar_y;
        if (ctx->arm_b && ctx->variant == DETAIL_VARIANT_SIDE_EFFECT) {
            /* Side effect: color bars keep luma but lose all chroma (edges erased). */
            *uv = 128;
            *vv = 128;
        } else {
            *uv = bar_u;
            *vv = bar_v;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* sharpness: single vertical non-clipped gray transition + flat guard       */
/* ------------------------------------------------------------------------- */

#define SHARP_LOW 72
#define SHARP_HIGH 184

static void sharpness_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const detail_ctx *ctx = (const detail_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (!target_improved(ctx->arm_b, ctx->variant)) {
        /* A (off/base) and nochange B: wide 8-pixel linear vertical ramp.
         * Ramp pixels x=44..51: 79,93,...,177; plateau low x<=43, high x>=52.
         * Midpoint of the ramp lies on the vertical boundary x=47/48. */
        if (x <= 43u) {
            *yv = SHARP_LOW;
        } else if (x >= 52u) {
            *yv = SHARP_HIGH;
        } else {
            *yv = 79 + (int)(x - 44u) * 14;
        }
    } else if (ctx->variant == DETAIL_VARIANT_POSITIVE) {
        /* Positive: narrow 1-pixel transition at the same boundary, no overshoot. */
        *yv = (x < 48u) ? SHARP_LOW : SHARP_HIGH;
    } else {
        /* Side effect: narrow 1-pixel overshoot right at the edge, then the
         * steady high plateau inside primary; guard is the real flat plateau
         * with amplified flat noise (no wide halo tail / discontinuity). */
        if (x < 48u) {
            *yv = SHARP_LOW;
        } else if (x == 48u) {
            /* Narrow bright overshoot (+36 over plateau) at the edge. */
            *yv = 220;
        } else if (x <= 55u) {
            /* Steady high plateau preserved inside primary (x=49..55). */
            *yv = SHARP_HIGH;
        } else if (x <= 87u) {
            /* Actual flat guard plateau with amplified noise (+/-7 around 184). */
            *yv = SHARP_HIGH + noise_signed(0x7401u, x, y, 0u, 7);
        } else {
            *yv = SHARP_HIGH;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* dpc: gray-plane bright/dark dots + small clusters; real lines/spot guard  */
/* ------------------------------------------------------------------------- */

/* Returns defect Y value at (x,y), or -1 when the pixel is normal background. */
static int dpc_defect_value(uint32_t x, uint32_t y)
{
    /* Isolated bright dots (4). */
    if (x == 14u && y == 14u) {
        return 232;
    }
    if (x == 26u && y == 12u) {
        return 228;
    }
    if (x == 44u && y == 16u) {
        return 232;
    }
    if (x == 50u && y == 34u) {
        return 226;
    }
    /* Isolated dark dots (4). */
    if (x == 18u && y == 26u) {
        return 24;
    }
    if (x == 34u && y == 18u) {
        return 30;
    }
    if (x == 48u && y == 46u) {
        return 24;
    }
    if (x == 12u && y == 40u) {
        return 28;
    }
    /* Bright 2x2 cluster. */
    if (in_rect(x, y, 22u, 38u, 2u, 2u)) {
        return 224;
    }
    /* Dark 2x2 cluster. */
    if (in_rect(x, y, 38u, 28u, 2u, 2u)) {
        return 32;
    }
    /* Bright 3-pixel L cluster. */
    if ((x == 30u && (y == 46u || y == 47u)) || (x == 31u && y == 46u)) {
        return 222;
    }
    /* Dark 2-pixel vertical pair. */
    if (x == 14u && (y == 50u || y == 51u)) {
        return 30;
    }
    return -1;
}

/* Guard real detail: vertical 1px lines plus real small 2x2 bright spots. */
static int dpc_guard_value(uint32_t x, uint32_t y)
{
    if (x == 68u && y >= 12u && y <= 51u) {
        return 204; /* real 1px bright vertical line */
    }
    if (x == 72u && y >= 12u && y <= 51u) {
        return 52; /* real 1px dark vertical line */
    }
    if (in_rect(x, y, 78u, 16u, 2u, 2u)) {
        return 212; /* real small 2x2 bright spot */
    }
    if (in_rect(x, y, 80u, 40u, 2u, 2u)) {
        return 218; /* real small 2x2 bright spot */
    }
    return 128;
}

static void dpc_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const detail_ctx *ctx = (const detail_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, DEFECTS_X, DEFECTS_Y, DEFECTS_W, DEFECTS_H)) {
        if (target_improved(ctx->arm_b, ctx->variant)) {
            /* Defective pixels (dots and small clusters) corrected to local gray. */
            *yv = 128;
        } else {
            int v = dpc_defect_value(x, y);
            *yv = (v >= 0) ? v : 128;
        }
    } else if (in_rect(x, y, DETAIL_GUARD_X, DETAIL_GUARD_Y, DETAIL_GUARD_W, DETAIL_GUARD_H)) {
        if (ctx->arm_b && ctx->variant == DETAIL_VARIANT_SIDE_EFFECT) {
            /* Side effect: over-aggressive DPC erases real thin lines and small spots. */
            *yv = 128;
        } else {
            *yv = dpc_guard_value(x, y);
        }
    } else {
        *yv = 128;
    }
}

/* ------------------------------------------------------------------------- */
/* despike: isolated 1px abnormal impulses + real 4x4 small bright spots     */
/* ------------------------------------------------------------------------- */

/* Returns impulse Y value at (x,y), or -1 for background. Impulses lie on a
 * 6x4 grid (x=12+8*c, y=12+10*r), so every impulse is isolated by >=8 px. */
static int despike_impulse_value(uint32_t x, uint32_t y)
{
    if (x >= 12u && x <= 52u && y >= 12u && y <= 42u) {
        uint32_t dx = x - 12u;
        uint32_t dy = y - 12u;
        if ((dx % 8u) == 0u && (dy % 10u) == 0u) {
            uint32_t c = dx / 8u;
            uint32_t r = dy / 10u;
            return (((r + c) & 1u) == 0u) ? 232 : 24;
        }
    }
    return -1;
}

/* Guard real detail: six real 4x4 small bright spots on a 2x3 grid. */
static int despike_highlight_value(uint32_t x, uint32_t y)
{
    int left_col = (x >= 68u && x <= 71u);
    int right_col = (x >= 79u && x <= 82u);
    if (!left_col && !right_col) {
        return 128;
    }
    if (y >= 12u && y <= 15u) {
        return left_col ? 200 : 210;
    }
    if (y >= 28u && y <= 31u) {
        return left_col ? 220 : 206;
    }
    if (y >= 44u && y <= 47u) {
        return left_col ? 216 : 226;
    }
    return 128;
}

static void despike_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const detail_ctx *ctx = (const detail_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, SPIKES_X, SPIKES_Y, SPIKES_W, SPIKES_H)) {
        if (target_improved(ctx->arm_b, ctx->variant)) {
            /* Isolated abnormal impulses removed to local gray. */
            *yv = 128;
        } else {
            int v = despike_impulse_value(x, y);
            *yv = (v >= 0) ? v : 128;
        }
    } else if (in_rect(x, y, HIGHLIGHTS_X, HIGHLIGHTS_Y, HIGHLIGHTS_W, HIGHLIGHTS_H)) {
        if (ctx->arm_b && ctx->variant == DETAIL_VARIANT_SIDE_EFFECT) {
            /* Side effect: real small bright spots erased together with impulses. */
            *yv = 128;
        } else {
            *yv = despike_highlight_value(x, y);
        }
    } else {
        *yv = 128;
    }
}

/* ------------------------------------------------------------------------- */
/* Dispatcher                                                                */
/* ------------------------------------------------------------------------- */

static int render_one(detail_pixel_fn fn, detail_variant variant, const char *case_dir, char *err,
                      size_t err_size)
{
    char off_path[DETAIL_PATH_MAX];
    char on_path[DETAIL_PATH_MAX];
    detail_ctx off_ctx;
    detail_ctx on_ctx;

    if (synth_detail_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_detail_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    off_ctx.variant = variant;
    off_ctx.arm_b = 0;
    on_ctx.variant = variant;
    on_ctx.arm_b = 1;
    if (write_nv12_limited(off_path, fn, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_limited(on_path, fn, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

int synth_detail_render_media(detail_case_kind kind, detail_variant variant, const char *case_dir, char *err,
                              size_t err_size)
{
    switch (kind) {
    case DETAIL_KIND_LUMA_NR:
        return render_one(luma_nr_pixel, variant, case_dir, err, err_size);
    case DETAIL_KIND_CHROMA_NR:
        return render_one(chroma_nr_pixel, variant, case_dir, err, err_size);
    case DETAIL_KIND_SHARPNESS:
        return render_one(sharpness_pixel, variant, case_dir, err, err_size);
    case DETAIL_KIND_DPC:
        return render_one(dpc_pixel, variant, case_dir, err, err_size);
    case DETAIL_KIND_DESPIKE:
        return render_one(despike_pixel, variant, case_dir, err, err_size);
    default:
        break;
    }
    synth_detail_set_error(err, err_size, "internal error: unknown detail case kind");
    return -1;
}
