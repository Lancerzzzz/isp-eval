/*
 * Deterministic analytic media renderers for the synthetic self-check cases.
 *
 * This is NOT an ISP simulation and does not call any evaluator/analyzer to
 * derive truth. Every A/B image is produced directly from a small analytic
 * description (integer patterns and fixed hash noise) so that A/B/ref files
 * are byte-for-byte reproducible on every run.
 */

#include "synth_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void synth_set_error(char *err, size_t err_size, const char *fmt, ...)
{
    if (err != NULL && err_size > 0) {
        va_list args;
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
}

int synth_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err, size_t err_size)
{
    size_t base_len;
    const char *sep;
    int written;

    if (cap == 0) {
        synth_set_error(err, err_size, "path buffer is empty");
        return -1;
    }
    base_len = strlen(base);
    sep = (base_len > 0 && base[base_len - 1] != '/' && base[base_len - 1] != '\\') ? "/" : "";
    written = snprintf(dst, cap, "%s%s%s", base, sep, rel);
    if (written < 0 || (size_t)written >= cap) {
        synth_set_error(err, err_size, "output path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Small deterministic numeric helpers                                       */
/* ------------------------------------------------------------------------- */

static int round_div64(int64_t num, int64_t den)
{
    if (num >= 0) {
        return (int)((num + den / 2) / den);
    }
    return -(int)((-num + den / 2) / den);
}

static uint8_t clamp_u8(int v)
{
    if (v < 0) {
        return 0;
    }
    if (v > 255) {
        return 255;
    }
    return (uint8_t)v;
}

/* NV12 limited-range nominal windows: Y 16..235, C 16..240. */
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

/* Smooth triangle wave with period `period` (even), range [-amp, +amp]. */
static int tri_wave(int t, int period, int amp)
{
    int half = period / 2;
    int m = t % period;
    int raw;

    if (m < 0) {
        m += period;
    }
    raw = (m < half) ? (-half + 2 * m) : (3 * half - 2 * m);
    return round_div64((int64_t)raw * amp, half);
}

/* ------------------------------------------------------------------------- */
/* Generic file writers                                                      */
/* ------------------------------------------------------------------------- */

typedef void (*yuv_pixel_fn)(void *ctx, uint32_t frame, uint32_t x, uint32_t y, int *yv, int *uv, int *vv);
typedef void (*rgb_pixel_fn)(void *ctx, uint32_t x, uint32_t y, int rgb[3]);

static int write_nv12_limited(const char *path, uint32_t width, uint32_t height, uint32_t frames,
                              yuv_pixel_fn fn, void *ctx, char *err, size_t err_size)
{
    size_t frame_bytes;
    size_t y_bytes;
    uint8_t *frame_buf;
    FILE *file;
    uint32_t frame;
    int failed = 0;

    if (width < 2 || height < 2 || (width % 2u) != 0 || (height % 2u) != 0 || frames < 1) {
        synth_set_error(err, err_size, "internal error: invalid NV12 geometry");
        return -1;
    }
    y_bytes = (size_t)width * (size_t)height;
    frame_bytes = y_bytes + (size_t)width * (size_t)(height / 2u);
    frame_buf = (uint8_t *)malloc(frame_bytes);
    if (frame_buf == NULL) {
        synth_set_error(err, err_size, "out of memory while generating NV12 media");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
        free(frame_buf);
        return -1;
    }

    for (frame = 0; frame < frames && !failed; ++frame) {
        uint32_t y;
        uint32_t x;

        for (y = 0; y < height; ++y) {
            for (x = 0; x < width; ++x) {
                int yv = 0;
                int uv = 128;
                int vv = 128;
                fn(ctx, frame, x, y, &yv, &uv, &vv);
                frame_buf[(size_t)y * width + x] = clamp_y_limited(yv);
            }
        }
        for (y = 0; y < height / 2u; ++y) {
            for (x = 0; x < width / 2u; ++x) {
                int yv = 0;
                int uv = 128;
                int vv = 128;
                size_t uv_offset = y_bytes + (size_t)y * width + (size_t)x * 2u;
                /* Chroma sample (x,y) comes from luma sample (2x, 2y). */
                fn(ctx, frame, x * 2u, y * 2u, &yv, &uv, &vv);
                frame_buf[uv_offset] = clamp_c_limited(uv);
                frame_buf[uv_offset + 1u] = clamp_c_limited(vv);
            }
        }
        if (fwrite(frame_buf, 1, frame_bytes, file) != frame_bytes) {
            synth_set_error(err, err_size, "failed to write NV12 data to '%s'", path);
            failed = 1;
        }
    }
    if (fclose(file) != 0 && !failed) {
        synth_set_error(err, err_size, "failed to close '%s' after writing", path);
        failed = 1;
    }
    free(frame_buf);
    return failed ? -1 : 0;
}

static int write_ppm(const char *path, uint32_t width, uint32_t height, rgb_pixel_fn fn, void *ctx, char *err,
                     size_t err_size)
{
    char header[64];
    int header_len;
    uint8_t *row_buf;
    FILE *file;
    uint32_t y;
    int failed = 0;

    if (width < 1 || height < 1) {
        synth_set_error(err, err_size, "internal error: invalid PPM geometry");
        return -1;
    }
    header_len = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    if (header_len <= 0 || (size_t)header_len >= sizeof(header)) {
        synth_set_error(err, err_size, "internal error: PPM header overflow");
        return -1;
    }
    row_buf = (uint8_t *)malloc((size_t)width * 3u);
    if (row_buf == NULL) {
        synth_set_error(err, err_size, "out of memory while generating PPM media");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
        free(row_buf);
        return -1;
    }
    if (fwrite(header, 1, (size_t)header_len, file) != (size_t)header_len) {
        synth_set_error(err, err_size, "failed to write PPM header to '%s'", path);
        failed = 1;
    }
    for (y = 0; y < height && !failed; ++y) {
        uint32_t x;
        for (x = 0; x < width; ++x) {
            int rgb[3] = {0, 0, 0};
            fn(ctx, x, y, rgb);
            row_buf[(size_t)x * 3u + 0u] = clamp_u8(rgb[0]);
            row_buf[(size_t)x * 3u + 1u] = clamp_u8(rgb[1]);
            row_buf[(size_t)x * 3u + 2u] = clamp_u8(rgb[2]);
        }
        if (fwrite(row_buf, 1, (size_t)width * 3u, file) != (size_t)width * 3u) {
            synth_set_error(err, err_size, "failed to write PPM raster to '%s'", path);
            failed = 1;
        }
    }
    if (fclose(file) != 0 && !failed) {
        synth_set_error(err, err_size, "failed to close '%s' after writing", path);
        failed = 1;
    }
    free(row_buf);
    return failed ? -1 : 0;
}

/* ------------------------------------------------------------------------- */
/* 3DNR: continuous dark-wall frames + moving bright edge                    */
/* ------------------------------------------------------------------------- */

#define DNR_W 64u
#define DNR_H 48u
#define DNR_FRAMES 6u
#define DNR_WALL_W 40u
#define DNR_GUARD_X 40u
#define DNR_BAR_W 6
#define DNR_BAR_Y0 6
#define DNR_BAR_Y1 42
#define DNR_BACKGROUND_Y 58
#define DNR_BAR_Y 200

typedef struct dnr_ctx {
    synth_variant variant;
    int arm_b;
} dnr_ctx;

static int dnr_bar_pos(uint32_t frame)
{
    static const int positions[6] = {0, 6, 12, 18, 12, 6};
    return positions[frame % 6u];
}

static int dnr_in_bar(int local_x, int y, int pos)
{
    return local_x >= pos && local_x < pos + DNR_BAR_W && y >= DNR_BAR_Y0 && y < DNR_BAR_Y1;
}

static void dnr_pixel(void *vctx, uint32_t frame, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const dnr_ctx *ctx = (const dnr_ctx *)vctx;
    int denoised_b = (ctx->variant != SYNTH_VARIANT_NOCHANGE) && ctx->arm_b;
    int luma;

    *uv = 128;
    *vv = 128;
    if (x < DNR_WALL_W) {
        if (denoised_b) {
            luma = 55 + noise_signed(0x1001u, x, y, 0u, 1);
        } else {
            luma = 55 + noise_signed(0x2001u, x, y, frame, 13);
        }
    } else {
        int local_x = (int)x - (int)DNR_GUARD_X;
        int pos = dnr_bar_pos(frame);
        if (dnr_in_bar(local_x, (int)y, pos)) {
            luma = DNR_BAR_Y;
        } else if (denoised_b) {
            luma = DNR_BACKGROUND_Y + noise_signed(0x1002u, x, y, 0u, 1);
            if (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
                int p1 = (frame >= 1u) ? dnr_bar_pos(frame - 1u) : -1;
                int p2 = (frame >= 2u) ? dnr_bar_pos(frame - 2u) : -1;
                if (p1 >= 0 && dnr_in_bar(local_x, (int)y, p1)) {
                    luma = 129 + noise_signed(0x1003u, x, y, 0u, 1);
                } else if (p2 >= 0 && dnr_in_bar(local_x, (int)y, p2)) {
                    luma = 89 + noise_signed(0x1003u, x, y, 0u, 1);
                }
            }
        } else {
            luma = DNR_BACKGROUND_Y + noise_signed(0x2002u, x, y, frame, 9);
        }
    }
    *yv = luma;
}

static int render_3dnr(const char *case_dir, synth_variant variant, char *err, size_t err_size)
{
    char off_path[SYNTH_PATH_MAX];
    char on_path[SYNTH_PATH_MAX];
    dnr_ctx off_ctx;
    dnr_ctx on_ctx;

    if (synth_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    off_ctx.variant = variant;
    off_ctx.arm_b = 0;
    on_ctx.variant = variant;
    on_ctx.arm_b = 1;
    if (write_nv12_limited(off_path, DNR_W, DNR_H, DNR_FRAMES, dnr_pixel, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_limited(on_path, DNR_W, DNR_H, DNR_FRAMES, dnr_pixel, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* HDR / WDR: single NV12 frame with bright and dark textured regions        */
/* ------------------------------------------------------------------------- */

#define TONE_W 96u
#define TONE_H 64u

typedef struct tone_ctx {
    int is_wdr;
    synth_variant variant;
    int arm_b;
} tone_ctx;

/* HDR local geometry. */
static int hdr_in_bright(int x, int y)
{
    return x >= 8 && x < 56 && y >= 8 && y < 32;
}
static int hdr_in_dark(int x, int y)
{
    return x >= 8 && x < 88 && y >= 36 && y < 58;
}
static int hdr_in_halo(int x, int y)
{
    return x >= 56 && x < 80 && y >= 8 && y < 32;
}

/* WDR local geometry: backlit window + shadow foreground + halo guard. */
static int wdr_in_bright(int x, int y)
{
    return x >= 8 && x < 64 && y >= 6 && y < 30;
}
static int wdr_in_dark(int x, int y)
{
    return x >= 8 && x < 88 && y >= 38 && y < 58;
}
static int wdr_in_halo(int x, int y)
{
    return x >= 64 && x < 88 && y >= 6 && y < 30;
}

static int scene_bg_y(int x, int y)
{
    return 112 + (x * 28) / 95 + (y * 10) / 63;
}

static int hdr_bright_texture_y(int x, int y)
{
    int phase = (((x - 8) / 4) + ((y - 8) / 4)) & 1;
    int grad = ((y - 8) * 12) / 23 - 6;
    return 186 + (phase ? -24 : 24) + grad;
}

static int hdr_dark_texture_y(int x, int y)
{
    int grad = ((y - 36) * 6) / 21 - 3;
    return 64 + tri_wave(x - 8, 24, 14) + grad;
}

static int hdr_halo_base_y(int x)
{
    return 92 + ((x - 56) * 6) / 23;
}

static int hdr_halo_ring_y(int x)
{
    int t = x - 56;
    if (t < 8) {
        return 235;
    }
    return 235 - round_div64((int64_t)(t - 8) * 140, 15);
}

static int wdr_bright_texture_y(int x, int y)
{
    int phase = (((x - 8) / 4) + ((y - 6) / 4)) & 1;
    int grad = ((x - 8) * 10) / 55 - 5;
    return 184 + (phase ? -24 : 24) + grad;
}

static int wdr_dark_texture_y(int x, int y)
{
    int grad = ((y - 38) * 6) / 19 - 3;
    return 64 + tri_wave(x - 8, 24, 14) + grad;
}

static int wdr_halo_base_y(int x)
{
    return 90 + ((x - 64) * 8) / 23;
}

static int wdr_halo_ring_y(int x)
{
    int t = x - 64;
    if (t < 8) {
        return 235;
    }
    return 235 - round_div64((int64_t)(t - 8) * 140, 15);
}

static void tone_pixel(void *vctx, uint32_t frame, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const tone_ctx *ctx = (const tone_ctx *)vctx;
    int xi = (int)x;
    int yi = (int)y;
    int effective_b = ctx->arm_b && ctx->variant != SYNTH_VARIANT_NOCHANGE;
    int luma;

    (void)frame;
    *uv = 128;
    *vv = 128;

    if (ctx->is_wdr) {
        if (wdr_in_bright(xi, yi)) {
            luma = effective_b ? wdr_bright_texture_y(xi, yi) : 235;
        } else if (wdr_in_dark(xi, yi)) {
            if (!effective_b) {
                luma = 20;
            } else if (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
                luma = wdr_dark_texture_y(xi, yi) + noise_signed(0x4004u, x, y, 0u, 14);
            } else {
                luma = wdr_dark_texture_y(xi, yi);
            }
        } else if (wdr_in_halo(xi, yi)) {
            if (effective_b && ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
                luma = wdr_halo_ring_y(xi);
            } else {
                luma = wdr_halo_base_y(xi);
            }
        } else {
            luma = 105 + (xi * 30) / 95 + (yi * 10) / 63;
        }
    } else {
        if (hdr_in_bright(xi, yi)) {
            luma = effective_b ? hdr_bright_texture_y(xi, yi) : 235;
        } else if (hdr_in_dark(xi, yi)) {
            if (!effective_b) {
                luma = 20;
            } else if (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
                luma = hdr_dark_texture_y(xi, yi) + noise_signed(0x3004u, x, y, 0u, 22);
            } else {
                luma = hdr_dark_texture_y(xi, yi);
            }
        } else if (hdr_in_halo(xi, yi)) {
            if (effective_b && ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
                luma = hdr_halo_ring_y(xi);
            } else {
                luma = hdr_halo_base_y(xi);
            }
        } else {
            luma = scene_bg_y(xi, yi);
        }
    }
    *yv = luma;
}

static int render_tone(int is_wdr, const char *case_dir, synth_variant variant, char *err, size_t err_size)
{
    char off_path[SYNTH_PATH_MAX];
    char on_path[SYNTH_PATH_MAX];
    tone_ctx off_ctx;
    tone_ctx on_ctx;

    if (synth_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    off_ctx.is_wdr = is_wdr;
    off_ctx.variant = variant;
    off_ctx.arm_b = 0;
    on_ctx.is_wdr = is_wdr;
    on_ctx.variant = variant;
    on_ctx.arm_b = 1;
    if (write_nv12_limited(off_path, TONE_W, TONE_H, 1u, tone_pixel, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_limited(on_path, TONE_W, TONE_H, 1u, tone_pixel, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* ALSC: flat field with radial luma falloff and corner colour shading       */
/* ------------------------------------------------------------------------- */

#define ALSC_W 96u
#define ALSC_H 64u

typedef struct alsc_ctx {
    synth_variant variant;
    int arm_b;
} alsc_ctx;

static void alsc_pixel(void *vctx, uint32_t frame, uint32_t x, uint32_t y, int *yv, int *uv, int *vv)
{
    const alsc_ctx *ctx = (const alsc_ctx *)vctx;
    int effective_b = ctx->arm_b && ctx->variant != SYNTH_VARIANT_NOCHANGE;
    int dx = 2 * (int)x - 95; /* -95..95 */
    int dy = 2 * (int)y - 63; /* -63..63 */
    int64_t s_num = (int64_t)dx * dx + (int64_t)dy * dy;
    const int64_t s_den = 95 * 95 + 63 * 63; /* 12994 */
    int64_t weight = s_den + 3 * s_num;      /* 4 * (0.25 + 0.75*s) * s_den */

    (void)frame;
    if (!effective_b) {
        int drop = round_div64(100 * s_num, s_den);
        int u_shift = round_div64((int64_t)20 * dx * weight, 4 * s_den * 95);
        int v_shift = round_div64((int64_t)18 * dy * weight, 4 * s_den * 63);
        *yv = 150 - drop;
        *uv = 128 + u_shift;
        *vv = 128 + v_shift;
    } else if (ctx->variant == SYNTH_VARIANT_UNVERIFIED_NEGATIVE) {
        /*
         * Saturated overcorrection retained as a negative guard self-check:
         * this is the original overcompensation shape whose corners hit the
         * limited-range ceiling and must be rejected by evaluators, never
         * reported as an improvement.
         */
        int boost = round_div64(140 * s_num, s_den);
        int u_shift = round_div64((int64_t)-28 * dx * weight, 4 * s_den * 95);
        int v_shift = round_div64((int64_t)-24 * dy * weight, 4 * s_den * 63);
        *yv = 150 + boost;
        *uv = 128 + u_shift;
        *vv = 128 + v_shift;
    } else if (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) {
        /*
         * Measurable, unsaturated reverse luminance deviation: corners are
         * brighter than the center (opposite of arm_a's dark corners), with
         * the radial boost capped at +72 limited-range luma codes so every
         * corner pixel stays below saturation (max RGB 240 < 250, mean luma
         * ~230 < 245) and chroma stays neutral.
         */
        int boost = round_div64(120 * s_num, s_den);
        if (boost > 72) {
            boost = 72;
        }
        *yv = 150 + boost;
        *uv = 128;
        *vv = 128;
    } else {
        *yv = 150;
        *uv = 128;
        *vv = 128;
    }
}

static int render_alsc(const char *case_dir, synth_variant variant, char *err, size_t err_size)
{
    char off_path[SYNTH_PATH_MAX];
    char on_path[SYNTH_PATH_MAX];
    alsc_ctx off_ctx;
    alsc_ctx on_ctx;

    if (synth_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    off_ctx.variant = variant;
    off_ctx.arm_b = 0;
    on_ctx.variant = variant;
    on_ctx.arm_b = 1;
    if (write_nv12_limited(off_path, ALSC_W, ALSC_H, 1u, alsc_pixel, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_limited(on_path, ALSC_W, ALSC_H, 1u, alsc_pixel, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* CCM: 6x4 colour chart with known sRGB reference values                    */
/* ------------------------------------------------------------------------- */

#define CHART_W 96u
#define CHART_H 64u
#define CHART_COLS 6u
#define CHART_ROWS 4u
#define CHART_INSET 2u
#define CHART_CELL 16u

/* 24 known reference patches, row-major 6 columns x 4 rows (sRGB 0..255). */
static const uint8_t ccm_palette[24][3] = {
    {115, 82, 68},   {194, 150, 130}, {98, 122, 157}, {87, 108, 67},  {133, 128, 177}, {103, 189, 170},
    {214, 126, 44},  {80, 91, 166},   {193, 90, 99},  {94, 60, 108},  {157, 188, 64},  {224, 163, 46},
    {56, 61, 150},   {70, 148, 73},   {175, 54, 60},  {231, 199, 31}, {187, 86, 149},  {8, 133, 161},
    {242, 242, 242}, {200, 200, 200}, {160, 160, 160}, {122, 122, 122}, {85, 85, 85},    {42, 42, 42},
};

typedef struct ccm_ctx {
    int mode; /* 0: ref, 1: arm A (off), 2: arm B (on) */
    synth_variant variant;
} ccm_ctx;

static void ccm_ref_pixel(void *vctx, uint32_t x, uint32_t y, int rgb[3])
{
    const ccm_ctx *ctx = (const ccm_ctx *)vctx;
    uint32_t col = x / CHART_CELL;
    uint32_t row = y / CHART_CELL;
    const uint8_t *p = ccm_palette[row * CHART_COLS + col];

    (void)ctx;
    rgb[0] = p[0];
    rgb[1] = p[1];
    rgb[2] = p[2];
}

static void ccm_arm_pixel(void *vctx, uint32_t x, uint32_t y, int rgb[3])
{
    const ccm_ctx *ctx = (const ccm_ctx *)vctx;
    uint32_t col = x / CHART_CELL;
    uint32_t row = y / CHART_CELL;
    const uint8_t *p = ccm_palette[row * CHART_COLS + col];
    int r = p[0];
    int g = p[1];
    int b = p[2];
    int grey = (299 * r + 587 * g + 114 * b + 500) / 1000;

    if (ctx->variant == SYNTH_VARIANT_NOCHANGE || ctx->mode == 1) {
        /* Off/baseline: 28% desaturation plus green/magenta cast. */
        rgb[0] = (72 * r + 28 * grey + 50) / 100 - 6;
        rgb[1] = (72 * g + 28 * grey + 50) / 100 + 10;
        rgb[2] = (72 * b + 28 * grey + 50) / 100 - 2;
    } else if (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT && row == CHART_ROWS - 1u) {
        /* Colour patches corrected, but neutral row keeps a strong cast
         * and the white patch clips green at 255. */
        rgb[0] = r - 8;
        rgb[1] = g + 16;
        rgb[2] = b - 8;
    } else {
        /* On/candidate: small residual 4% desaturation, neutrals exact. */
        rgb[0] = (96 * r + 4 * grey + 50) / 100;
        rgb[1] = (96 * g + 4 * grey + 50) / 100;
        rgb[2] = (96 * b + 4 * grey + 50) / 100;
    }
}

static int render_ccm(const char *case_dir, synth_variant variant, char *err, size_t err_size)
{
    char ref_path[SYNTH_PATH_MAX];
    char off_path[SYNTH_PATH_MAX];
    char on_path[SYNTH_PATH_MAX];
    ccm_ctx ref_ctx;
    ccm_ctx off_ctx;
    ccm_ctx on_ctx;

    if (synth_join_path(ref_path, sizeof(ref_path), case_dir, "media/chart_ref.ppm", err, err_size) != 0 ||
        synth_join_path(off_path, sizeof(off_path), case_dir, "media/off.ppm", err, err_size) != 0 ||
        synth_join_path(on_path, sizeof(on_path), case_dir, "media/on.ppm", err, err_size) != 0) {
        return -1;
    }
    ref_ctx.mode = 0;
    ref_ctx.variant = variant;
    off_ctx.mode = 1;
    off_ctx.variant = variant;
    on_ctx.mode = 2;
    on_ctx.variant = variant;
    if (write_ppm(ref_path, CHART_W, CHART_H, ccm_ref_pixel, &ref_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_ppm(off_path, CHART_W, CHART_H, ccm_arm_pixel, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_ppm(on_path, CHART_W, CHART_H, ccm_arm_pixel, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Demosaic: ideal full-colour reference + neutral slanted edge + fine lines */
/* ------------------------------------------------------------------------- */

#define DEMO_W 96u
#define DEMO_H 64u

static int demo_in_edges(int x, int y)
{
    return x >= 8 && x < 56 && y >= 8 && y < 48;
}

static int demo_in_lines(int x, int y)
{
    return x >= 60 && x < 88 && y >= 8 && y < 48;
}

static int demo_fine_line_value(int x)
{
    /* 2-pixel bars: bright at x=60,61; dark at x=62,63; ... */
    return (((x / 2) & 1) != 0) ? 45 : 225;
}

static void demo_ideal_rgb(int x, int y, int rgb[3])
{
    if (demo_in_edges(x, y)) {
        int v = (x * 39 < 20 * 39 + (y - 8) * 22) ? 200 : 56;
        rgb[0] = v;
        rgb[1] = v;
        rgb[2] = v;
        return;
    }
    if (demo_in_lines(x, y)) {
        int v = demo_fine_line_value(x);
        rgb[0] = v;
        rgb[1] = v;
        rgb[2] = v;
        return;
    }
    if (y >= 56) {
        static const int strip[6][3] = {{200, 120, 90}, {70, 110, 180}, {80, 160, 90},
                                        {200, 70, 70},   {220, 200, 60}, {235, 235, 235}};
        int seg = x / 16;
        if (seg > 5) {
            seg = 5;
        }
        rgb[0] = strip[seg][0];
        rgb[1] = strip[seg][1];
        rgb[2] = strip[seg][2];
        return;
    }
    if (y < 8) {
        int v = 100 + (x * 40) / 95;
        rgb[0] = v;
        rgb[1] = v;
        rgb[2] = v;
        return;
    }
    rgb[0] = 128;
    rgb[1] = 128;
    rgb[2] = 128;
}

typedef struct demo_ctx {
    int mode; /* 0: ideal ref, 1: arm A (off), 2: arm B (on) */
    synth_variant variant;
} demo_ctx;

static void demo_ref_pixel(void *vctx, uint32_t x, uint32_t y, int rgb[3])
{
    (void)vctx;
    demo_ideal_rgb((int)x, (int)y, rgb);
}

static void demo_arm_pixel(void *vctx, uint32_t x, uint32_t y, int rgb[3])
{
    const demo_ctx *ctx = (const demo_ctx *)vctx;
    int xi = (int)x;
    int yi = (int)y;
    int false_color_arm = (ctx->variant == SYNTH_VARIANT_NOCHANGE) || (ctx->mode == 1);
    int blur_arm = (ctx->variant == SYNTH_VARIANT_SIDE_EFFECT) && (ctx->mode == 2);

    if (false_color_arm) {
        demo_ideal_rgb(xi, yi, rgb);
        if (demo_in_edges(xi, yi)) {
            int diff = xi * 39 - (20 * 39 + (yi - 8) * 22);
            int abs_diff = diff < 0 ? -diff : diff;
            if (abs_diff <= 117) {
                int amp = (42 * (118 - abs_diff)) / 118;
                int sign = ((xi + yi) & 1) ? 1 : -1;
                rgb[0] += sign * amp;
                rgb[2] -= sign * amp;
            }
        }
        return;
    }

    if (blur_arm && demo_in_lines(xi, yi)) {
        static const int weights[5] = {1, 2, 3, 2, 1};
        int sum = 0;
        int dx;
        int v;
        for (dx = -2; dx <= 2; ++dx) {
            sum += weights[dx + 2] * demo_fine_line_value(xi + dx);
        }
        v = (sum + 4) / 9;
        rgb[0] = v;
        rgb[1] = v;
        rgb[2] = v;
        return;
    }

    /*
     * Positive candidate and blurred side-effect candidate are based on the
     * same ideal full-color reference with no extra noise: the positive arm
     * only removes false color in the primary edge ROI, so the guard
     * fine_lines are bit-identical to the reference.
     */
    demo_ideal_rgb(xi, yi, rgb);
}

static int render_demosaic(const char *case_dir, synth_variant variant, char *err, size_t err_size)
{
    char ref_path[SYNTH_PATH_MAX];
    char off_path[SYNTH_PATH_MAX];
    char on_path[SYNTH_PATH_MAX];
    demo_ctx ref_ctx;
    demo_ctx off_ctx;
    demo_ctx on_ctx;

    if (synth_join_path(ref_path, sizeof(ref_path), case_dir, "media/full_color.ppm", err, err_size) != 0 ||
        synth_join_path(off_path, sizeof(off_path), case_dir, "media/off.ppm", err, err_size) != 0 ||
        synth_join_path(on_path, sizeof(on_path), case_dir, "media/on.ppm", err, err_size) != 0) {
        return -1;
    }
    ref_ctx.mode = 0;
    ref_ctx.variant = variant;
    off_ctx.mode = 1;
    off_ctx.variant = variant;
    on_ctx.mode = 2;
    on_ctx.variant = variant;
    if (write_ppm(ref_path, DEMO_W, DEMO_H, demo_ref_pixel, &ref_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_ppm(off_path, DEMO_W, DEMO_H, demo_arm_pixel, &off_ctx, err, err_size) != 0) {
        return -1;
    }
    if (write_ppm(on_path, DEMO_W, DEMO_H, demo_arm_pixel, &on_ctx, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Dispatcher                                                                */
/* ------------------------------------------------------------------------- */

int synth_render_media(synth_case_kind kind, synth_variant variant, const char *case_dir, char *err, size_t err_size)
{
    switch (kind) {
    case SYNTH_KIND_3DNR:
        return render_3dnr(case_dir, variant, err, err_size);
    case SYNTH_KIND_HDR:
        return render_tone(0, case_dir, variant, err, err_size);
    case SYNTH_KIND_WDR:
        return render_tone(1, case_dir, variant, err, err_size);
    case SYNTH_KIND_ALSC:
        return render_alsc(case_dir, variant, err, err_size);
    case SYNTH_KIND_CCM:
        return render_ccm(case_dir, variant, err, err_size);
    case SYNTH_KIND_DEMOSAIC:
        return render_demosaic(case_dir, variant, err, err_size);
    default:
        break;
    }
    synth_set_error(err, err_size, "internal error: unknown case kind");
    return -1;
}
