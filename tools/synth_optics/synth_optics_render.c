/*
 * Deterministic analytic NV12 A/B renderers for the v0.3 optics-module
 * synthetic self-check samples.
 *
 * This is NOT an ISP simulation and does not call any evaluator/analyzer to
 * derive truth. Every A/B image is produced directly from a small analytic
 * description (integer patterns only) so that A/B files are byte-for-byte
 * reproducible on every run.
 *
 * All cases are single-frame NV12 limited-range BT.709, 96x64,
 * stride_y = stride_uv = 96 (frame size 9216 bytes). LSC uses the ALSC
 * five-primary ROI layout (center + four corners); the other four modules
 * use one primary target ROI and one guard side-effect ROI, all with even
 * boundaries and ample sampling area.
 */

#include "synth_optics_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OPTICS_W 96u
#define OPTICS_H 64u
#define OPTICS_FRAME_BYTES ((size_t)OPTICS_W * (size_t)OPTICS_H * 3u / 2u)

/* Shared ROI geometry (all even boundaries inside the 96x64 frame). */
#define OBC_BLACK_X 8u
#define OBC_BLACK_Y 8u
#define OBC_BLACK_W 40u
#define OBC_BLACK_H 48u
#define OBC_SHADOWS_X 56u
#define OBC_SHADOWS_Y 8u
#define OBC_SHADOWS_W 32u
#define OBC_SHADOWS_H 48u

#define LSC_CENTER_X 40u
#define LSC_CENTER_Y 26u
#define LSC_CENTER_W 16u
#define LSC_CENTER_H 12u
#define LSC_TL_X 4u
#define LSC_TL_Y 4u
#define LSC_TR_X 76u
#define LSC_TR_Y 4u
#define LSC_BL_X 4u
#define LSC_BL_Y 48u
#define LSC_BR_X 76u
#define LSC_BR_Y 48u
#define LSC_CORNER_W 16u
#define LSC_CORNER_H 12u

#define CROSSTALK_MAZE_X 8u
#define CROSSTALK_MAZE_Y 8u
#define CROSSTALK_MAZE_W 48u
#define CROSSTALK_MAZE_H 48u
#define CROSSTALK_TEXTURE_X 64u
#define CROSSTALK_TEXTURE_Y 8u
#define CROSSTALK_TEXTURE_W 24u
#define CROSSTALK_TEXTURE_H 48u

#define FALSE_COLOR_EDGES_X 8u
#define FALSE_COLOR_EDGES_Y 8u
#define FALSE_COLOR_EDGES_W 48u
#define FALSE_COLOR_EDGES_H 48u
#define FALSE_COLOR_DETAIL_X 64u
#define FALSE_COLOR_DETAIL_Y 8u
#define FALSE_COLOR_DETAIL_W 24u
#define FALSE_COLOR_DETAIL_H 48u

#define PFC_FRINGE_X 8u
#define PFC_FRINGE_Y 8u
#define PFC_FRINGE_W 48u
#define PFC_FRINGE_H 48u
#define PFC_PURPLE_X 64u
#define PFC_PURPLE_Y 8u
#define PFC_PURPLE_W 24u
#define PFC_PURPLE_H 48u

void synth_optics_set_error(char *err, size_t err_size, const char *fmt, ...)
{
    if (err != NULL && err_size > 0) {
        va_list args;
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
}

int synth_optics_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size)
{
    size_t base_len;
    const char *sep;
    int written;

    if (cap == 0) {
        synth_optics_set_error(err, err_size, "path buffer is empty");
        return -1;
    }
    base_len = strlen(base);
    sep = (base_len > 0 && base[base_len - 1] != '/' && base[base_len - 1] != '\\') ? "/" : "";
    written = snprintf(dst, cap, "%s%s%s", base, sep, rel);
    if (written < 0 || (size_t)written >= cap) {
        synth_optics_set_error(err, err_size, "output path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small helpers and NV12 writer                                             */
/* ------------------------------------------------------------------------- */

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

typedef void (*optics_pixel_fn)(void *ctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv);

static int write_nv12_limited(const char *path, optics_pixel_fn fn, void *ctx, char *err, size_t err_size)
{
    const uint32_t width = OPTICS_W;
    const uint32_t height = OPTICS_H;
    const size_t y_bytes = (size_t)width * (size_t)height;
    uint8_t *frame_buf = (uint8_t *)malloc(OPTICS_FRAME_BYTES);
    FILE *file;
    uint32_t y;
    uint32_t x;

    if (frame_buf == NULL) {
        synth_optics_set_error(err, err_size, "out of memory while generating NV12 media");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_optics_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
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
    if (fwrite(frame_buf, 1, OPTICS_FRAME_BYTES, file) != OPTICS_FRAME_BYTES) {
        synth_optics_set_error(err, err_size, "failed to write NV12 data to '%s'", path);
        (void)fclose(file);
        free(frame_buf);
        return -1;
    }
    if (fclose(file) != 0) {
        synth_optics_set_error(err, err_size, "failed to close '%s' after writing", path);
        free(frame_buf);
        return -1;
    }
    free(frame_buf);
    return 0;
}

typedef struct optics_ctx {
    optics_variant variant;
    int arm_b;
} optics_ctx;

/* ------------------------------------------------------------------------- */
/* OBC: lifted dark-field black level + near-black shadow steps              */
/* ------------------------------------------------------------------------- */

#define OBC_OFF_BLACK_Y 40
#define OBC_ON_BLACK_Y 18
#define OBC_BLACK_CLIP_Y 16

static void obc_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const optics_ctx *ctx = (const optics_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, OBC_BLACK_X, OBC_BLACK_Y, OBC_BLACK_W, OBC_BLACK_H)) {
        /* Dark-field black level: A lifted to 40; B restored near nominal 16. */
        *yv = ctx->arm_b ? OBC_ON_BLACK_Y : OBC_OFF_BLACK_Y;
    } else if (in_rect(x, y, OBC_SHADOWS_X, OBC_SHADOWS_Y, OBC_SHADOWS_W, OBC_SHADOWS_H)) {
        if (ctx->arm_b && ctx->variant == OPTICS_VARIANT_CRUSHED) {
            /* Original severe side-effect data: black clipping crushes all
             * near-black steps to flat black 16. */
            *yv = OBC_BLACK_CLIP_Y;
        } else {
            uint32_t local = x - OBC_SHADOWS_X;
            if (ctx->arm_b && ctx->variant == OPTICS_VARIANT_SIDE_EFFECT && local < 8u) {
                /* Local dark-step loss: only the darkest 8px step is compressed
                 * from 20 to 22, halving its local contrast while keeping all
                 * four steps and the black-level correction. */
                *yv = 22;
            } else if (local < 8u) {
                *yv = 20;
            } else if (local < 16u) {
                *yv = 24;
            } else if (local < 24u) {
                *yv = 28;
            } else {
                *yv = 32;
            }
        }
    } else {
        /* Steady nominal-black background reference across the whole frame. */
        *yv = OBC_BLACK_CLIP_Y;
    }
}

/* ------------------------------------------------------------------------- */
/* LSC: corner luma falloff flattened; side-effect corner chroma cast        */
/* ------------------------------------------------------------------------- */

static int lsc_in_corner(uint32_t x, uint32_t y)
{
    return in_rect(x, y, LSC_TL_X, LSC_TL_Y, LSC_CORNER_W, LSC_CORNER_H) ||
           in_rect(x, y, LSC_TR_X, LSC_TR_Y, LSC_CORNER_W, LSC_CORNER_H) ||
           in_rect(x, y, LSC_BL_X, LSC_BL_Y, LSC_CORNER_W, LSC_CORNER_H) ||
           in_rect(x, y, LSC_BR_X, LSC_BR_Y, LSC_CORNER_W, LSC_CORNER_H);
}

static void lsc_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const optics_ctx *ctx = (const optics_ctx *)vctx;

    if (lsc_in_corner(x, y)) {
        if (!ctx->arm_b) {
            /* Dark corners relative to the center anchor. */
            *yv = 110;
            *uv = 128;
            *vv = 128;
        } else {
            /* Luma falloff removed in B; side effect adds unsaturated cast. */
            *yv = 150;
            if (ctx->variant == OPTICS_VARIANT_SIDE_EFFECT) {
                *uv = 140;
                *vv = 140;
            } else {
                *uv = 128;
                *vv = 128;
            }
        }
    } else {
        /* Center anchor and outside-ROI flat field stay steady at 150 neutral. */
        *yv = 150;
        *uv = 128;
        *vv = 128;
    }
}

/* ------------------------------------------------------------------------- */
/* Crosstalk: alternating-luma maze artifact on flat field + texture guard   */
/* ------------------------------------------------------------------------- */

static int crosstalk_maze_wall(uint32_t lx, uint32_t ly)
{
    if (lx == 0u || lx == CROSSTALK_MAZE_W - 1u || ly == 0u || ly == CROSSTALK_MAZE_H - 1u) {
        return 1;
    }
    if ((ly % 8u) == 0u) {
        uint32_t r = ly / 8u;
        uint32_t k = (r * 5u) % 6u;
        if (lx >= 8u * k + 2u && lx <= 8u * k + 4u) {
            return 0;
        }
        return 1;
    }
    if ((lx % 8u) == 0u) {
        uint32_t c = lx / 8u;
        uint32_t k = (c * 2u + 1u) % 6u;
        if (ly >= 8u * k + 2u && ly <= 8u * k + 4u) {
            return 0;
        }
        return 1;
    }
    return 0;
}

/* Real two-dimensional texture: 2px vertical bars (+/-36) crossed with 3px
 * horizontal bars (+/-20), giving four deterministic luma levels. */
static int crosstalk_texture_val(uint32_t gx, uint32_t gy)
{
    int v = 128;
    v += ((gx / 2u) & 1u) != 0u ? 36 : -36;
    v += ((gy / 3u) & 1u) != 0u ? 20 : -20;
    return v;
}

/* Side-effect blur: deterministic 3x3 clamped box average of the texture. */
static int crosstalk_texture_blur(uint32_t gx, uint32_t gy)
{
    int sum = 0;
    int dx;
    int dy;

    for (dy = -1; dy <= 1; ++dy) {
        for (dx = -1; dx <= 1; ++dx) {
            int nx = (int)gx + dx;
            int ny = (int)gy + dy;
            if (nx < 0) {
                nx = 0;
            } else if (nx >= (int)CROSSTALK_TEXTURE_W) {
                nx = (int)CROSSTALK_TEXTURE_W - 1;
            }
            if (ny < 0) {
                ny = 0;
            } else if (ny >= (int)CROSSTALK_TEXTURE_H) {
                ny = (int)CROSSTALK_TEXTURE_H - 1;
            }
            sum += crosstalk_texture_val((uint32_t)nx, (uint32_t)ny);
        }
    }
    return (sum + 4) / 9;
}

static void crosstalk_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const optics_ctx *ctx = (const optics_ctx *)vctx;

    *yv = 128;
    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, CROSSTALK_MAZE_X, CROSSTALK_MAZE_Y, CROSSTALK_MAZE_W, CROSSTALK_MAZE_H)) {
        if (!ctx->arm_b) {
            uint32_t lx = x - CROSSTALK_MAZE_X;
            uint32_t ly = y - CROSSTALK_MAZE_Y;
            if (crosstalk_maze_wall(lx, ly)) {
                uint32_t parity = ((lx / 8u) + (ly / 8u)) & 1u;
                *yv = parity ? 168 : 88;
            }
        }
    } else if (in_rect(x, y, CROSSTALK_TEXTURE_X, CROSSTALK_TEXTURE_Y, CROSSTALK_TEXTURE_W,
                       CROSSTALK_TEXTURE_H)) {
        uint32_t gx = x - CROSSTALK_TEXTURE_X;
        uint32_t gy = y - CROSSTALK_TEXTURE_Y;
        if (ctx->arm_b && ctx->variant == OPTICS_VARIANT_SIDE_EFFECT) {
            *yv = crosstalk_texture_blur(gx, gy);
        } else {
            *yv = crosstalk_texture_val(gx, gy);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* False color: magenta/green tint on neutral black-white mesh + color bars  */
/* ------------------------------------------------------------------------- */

#define FALSE_COLOR_DARK_Y 40
#define FALSE_COLOR_LIGHT_Y 192

static const int k_fc_bar_y[4] = {104, 150, 100, 180};
static const int k_fc_bar_u[4] = {96, 92, 188, 84};
static const int k_fc_bar_v[4] = {196, 92, 104, 152};

static void false_color_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const optics_ctx *ctx = (const optics_ctx *)vctx;

    *yv = 128;
    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, FALSE_COLOR_EDGES_X, FALSE_COLOR_EDGES_Y, FALSE_COLOR_EDGES_W, FALSE_COLOR_EDGES_H)) {
        uint32_t lx = x - FALSE_COLOR_EDGES_X;
        uint32_t ly = y - FALSE_COLOR_EDGES_Y;
        /* Neutral 2x2 black/white mesh: luma is identical in A and B. */
        *yv = (((lx / 2u) + (ly / 2u)) & 1u) != 0u ? FALSE_COLOR_LIGHT_Y : FALSE_COLOR_DARK_Y;
        if (!ctx->arm_b) {
            uint32_t cx = lx / 2u;
            uint32_t cy = ly / 2u;
            /* False magenta/green chroma on neutral mesh blocks. */
            if (((cx + cy) & 1u) != 0u) {
                *uv = 144;
                *vv = 144;
            } else {
                *uv = 112;
                *vv = 112;
            }
        }
    } else if (in_rect(x, y, FALSE_COLOR_DETAIL_X, FALSE_COLOR_DETAIL_Y, FALSE_COLOR_DETAIL_W,
                       FALSE_COLOR_DETAIL_H)) {
        uint32_t bar = (x - FALSE_COLOR_DETAIL_X) / 6u;
        if (bar > 3u) {
            bar = 3u;
        }
        *yv = k_fc_bar_y[bar];
        if (ctx->arm_b && ctx->variant == OPTICS_VARIANT_SIDE_EFFECT) {
            /* Side effect: true color detail desaturated while luma is kept. */
            *uv = 128;
            *vv = 128;
        } else {
            *uv = k_fc_bar_u[bar];
            *vv = k_fc_bar_v[bar];
        }
    }
}

/* ------------------------------------------------------------------------- */
/* PFC: narrow purple fringe at high-contrast edge + real purple object      */
/* ------------------------------------------------------------------------- */

#define PFC_LOW_Y 32
#define PFC_HIGH_Y 224
#define PFC_BOUNDARY_X 32u
#define PFC_FRINGE_START_X 28u
#define PFC_FRINGE_END_X 32u
#define PFC_FRINGE_U 150
#define PFC_FRINGE_V 164
#define PFC_PURPLE_U 164
#define PFC_PURPLE_V 184

static void pfc_pixel(void *vctx, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const optics_ctx *ctx = (const optics_ctx *)vctx;

    *uv = 128;
    *vv = 128;
    if (in_rect(x, y, PFC_FRINGE_X, PFC_FRINGE_Y, PFC_FRINGE_W, PFC_FRINGE_H)) {
        *yv = (x < PFC_BOUNDARY_X) ? PFC_LOW_Y : PFC_HIGH_Y;
        if (!ctx->arm_b && x >= PFC_FRINGE_START_X && x < PFC_FRINGE_END_X) {
            /* Narrow purple fringe on the dark side next to the edge. */
            *uv = PFC_FRINGE_U;
            *vv = PFC_FRINGE_V;
        }
    } else if (in_rect(x, y, PFC_PURPLE_X, PFC_PURPLE_Y, PFC_PURPLE_W, PFC_PURPLE_H)) {
        uint32_t gx = x - PFC_PURPLE_X;
        uint32_t gy = y - PFC_PURPLE_Y;
        *yv = 96 + ((((gx / 4u) + (gy / 4u)) & 1u) != 0u ? 24 : 0);
        if (ctx->arm_b && ctx->variant == OPTICS_VARIANT_SIDE_EFFECT) {
            /* Side effect: true purple object faded to neutral, luma kept. */
            *uv = 128;
            *vv = 128;
        } else {
            *uv = PFC_PURPLE_U;
            *vv = PFC_PURPLE_V;
        }
    } else {
        *yv = (x < PFC_BOUNDARY_X) ? PFC_LOW_Y : PFC_HIGH_Y;
    }
}

/* ------------------------------------------------------------------------- */
/* Dispatch                                                                  */
/* ------------------------------------------------------------------------- */

int synth_optics_render_media(optics_case_kind kind, optics_variant variant, const char *case_dir, char *err,
                              size_t err_size)
{
    char off_path[OPTICS_PATH_MAX];
    char on_path[OPTICS_PATH_MAX];
    optics_pixel_fn fn;
    optics_ctx off_ctx;
    optics_ctx on_ctx;

    switch (kind) {
    case OPTICS_KIND_OBC:
        fn = obc_pixel;
        break;
    case OPTICS_KIND_LSC:
        fn = lsc_pixel;
        break;
    case OPTICS_KIND_CROSSTALK:
        fn = crosstalk_pixel;
        break;
    case OPTICS_KIND_FALSE_COLOR:
        fn = false_color_pixel;
        break;
    case OPTICS_KIND_PFC:
        fn = pfc_pixel;
        break;
    default:
        synth_optics_set_error(err, err_size, "unknown optics case kind %d", (int)kind);
        return -1;
    }

    if (synth_optics_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_optics_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    off_ctx.variant = variant;
    off_ctx.arm_b = 0;
    on_ctx.variant = variant;
    /* Nochange requires arm_b to be byte-identical to arm_a. */
    on_ctx.arm_b = (variant == OPTICS_VARIANT_NOCHANGE) ? 0 : 1;

    if (write_nv12_limited(off_path, fn, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_limited(on_path, fn, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}
