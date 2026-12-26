/*
 * Deterministic analytic NV12 A/B and target PPM renderers for the v0.4
 * target-referenced synthetic self-check samples.
 *
 * This is NOT an ISP simulation and does not call any evaluator/analyzer to
 * derive truth. Every arm frame and every target reference is generated
 * directly from small analytic integer descriptions, using only the frozen
 * contract NV12 limited BT.709 to RGB conversion for the target PPMs. A/B
 * media and target references are reproducible byte-for-byte on every run.
 *
 * All cases are NV12 limited-range BT.709, 96x64, stride_y = stride_uv = 96
 * (frame size 9216 bytes). Single-frame modules use one frame; adaptive_gamma
 * and temperature_compensation use ten frames (frames 0-1 warmup preamble,
 * scored frames 2-9).
 */

#include "synth_render_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RENDER_Y_BYTES ((size_t)RENDER_W * (size_t)RENDER_H)
#define RENDER_FRAME_BYTES (RENDER_Y_BYTES * 3u / 2u)
#define RENDER_PPM_PIXELS ((size_t)RENDER_W * (size_t)RENDER_H * 3u)

typedef enum target_mode {
    TARGET_MODE_DEFAULT = 0,
    TARGET_MODE_DARK,
    TARGET_MODE_BRIGHT
} target_mode;

/* Shared 12-patch target chart (row-major 4x3) with varied hue/saturation. */
static const int k_chart[12][3] = {
    {101, 116, 181}, {162, 107, 147}, {188, 78, 133}, {152, 107, 118},
    {128, 95, 89},   {146, 119, 95},  {162, 139, 78},  {150, 146, 112},
    {83, 178, 123},  {122, 159, 142}, {118, 164, 170}, {156, 134, 151},
};

/* Neutral gray cells shared by the chart's 4th row and neutral_guard strip. */
static const int k_chart_gray[4][3] = {
    {96, 128, 128}, {120, 128, 128}, {144, 128, 128}, {168, 128, 128},
};

void synth_render_set_error(char *err, size_t err_size, const char *fmt, ...)
{
    if (err != NULL && err_size > 0) {
        va_list args;
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
}

int synth_render_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                           size_t err_size)
{
    size_t base_len;
    const char *sep;
    int written;

    if (cap == 0) {
        synth_render_set_error(err, err_size, "path buffer is empty");
        return -1;
    }
    base_len = strlen(base);
    sep = (base_len > 0 && base[base_len - 1] != '/' && base[base_len - 1] != '\\') ? "/" : "";
    written = snprintf(dst, cap, "%s%s%s", base, sep, rel);
    if (written < 0 || (size_t)written >= cap) {
        synth_render_set_error(err, err_size, "output path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Integer / conversion helpers                                              */
/* ------------------------------------------------------------------------- */

/* Round num/den to nearest integer, ties away from zero, deterministic. */
static int div_round(int num, int den)
{
    if (num >= 0) {
        return (num + den / 2) / den;
    }
    return -((-num + den / 2) / den);
}

static int clamp_y_limited(int v)
{
    if (v < 16) {
        return 16;
    }
    if (v > 235) {
        return 235;
    }
    return v;
}

static int clamp_c_limited(int v)
{
    if (v < 16) {
        return 16;
    }
    if (v > 240) {
        return 240;
    }
    return v;
}

static int clamp_c_int(int v)
{
    if (v < 16) {
        return 16;
    }
    if (v > 240) {
        return 240;
    }
    return v;
}

static int in_rect(uint32_t x, uint32_t y, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (uint8_t)(v + 0.5);
}

/* Same frozen formula as docs/contract.md §1.3 (limited BT.709, nearest UV). */
static void yuv_limited_bt709_to_rgb(int y_code, int u_code, int v_code, uint8_t rgb_out[3])
{
    const double kr = 0.2126;
    const double kb = 0.0722;
    const double kg = 1.0 - kr - kb;
    const double y = ((double)y_code - 16.0) * (255.0 / 219.0);
    const double cb = ((double)u_code - 128.0) * (255.0 / 224.0);
    const double cr = ((double)v_code - 128.0) * (255.0 / 224.0);
    const double r = y + 2.0 * (1.0 - kr) * cr;
    const double b = y + 2.0 * (1.0 - kb) * cb;
    const double g = y - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr;

    rgb_out[0] = clamp_round_u8(r);
    rgb_out[1] = clamp_round_u8(g);
    rgb_out[2] = clamp_round_u8(b);
}

/* ------------------------------------------------------------------------- */
/* Analytic ideal target scenes (shared by reference and positive arm)       */
/* ------------------------------------------------------------------------- */

static void target_pixel(render_case_kind kind, uint32_t x, uint32_t y, target_mode mode, int *yp, int *up,
                         int *vp)
{
    static const int ctg_bars[6] = {72, 92, 112, 132, 152, 176};
    static const int ctg_steps[6] = {32, 64, 96, 128, 160, 208};
    static const int cb_steps[8] = {32, 58, 84, 110, 136, 162, 188, 216};
    static const int gamma_ramp[16] = {24, 83, 105, 121, 134, 146, 156, 166,
                                       175, 183, 191, 198, 205, 212, 218, 224};
    static const int ct_bars[8][3] = {
        {212, 128, 128}, {178, 106, 152}, {160, 150, 104}, {140, 101, 100},
        {122, 154, 156}, {102, 104, 160}, {88, 166, 106},  {36, 128, 128},
    };
    static const int ct_guard[6] = {24, 64, 104, 144, 184, 224};
    static const int adapt_dark[4] = {46, 68, 85, 100};
    static const int adapt_bright[4] = {128, 150, 173, 197};
    static const int temp_primary[4][3] = {
        {72, 128, 128}, {176, 128, 128}, {124, 108, 150}, {112, 148, 108},
    };
    static const int temp_guard[4][3] = {
        {110, 128, 128}, {160, 128, 128}, {148, 114, 146}, {118, 108, 112},
    };

    *up = 128;
    *vp = 128;
    switch (kind) {
    case RENDER_KIND_COLOR_TO_GRAY:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            *yp = ctg_bars[(x - 8u) / 8u];
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            *yp = ctg_steps[(y - 8u) / 8u];
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_HSV:
    case RENDER_KIND_SATURATION:
        if (y < 48u) {
            uint32_t col = x / 24u;
            uint32_t row = y / 12u;
            if (row < 3u) {
                *yp = k_chart[row * 4u + col][0];
                *up = k_chart[row * 4u + col][1];
                *vp = k_chart[row * 4u + col][2];
            } else {
                *yp = k_chart_gray[col][0];
                *up = k_chart_gray[col][1];
                *vp = k_chart_gray[col][2];
            }
        } else {
            uint32_t col = x / 24u;
            *yp = k_chart_gray[col][0];
            *up = k_chart_gray[col][1];
            *vp = k_chart_gray[col][2];
        }
        break;
    case RENDER_KIND_CONTRAST_BRIGHTNESS:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            *yp = cb_steps[(x - 8u) / 6u];
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            uint32_t lx = x - 64u;
            uint32_t ly = y - 8u;
            *yp = (((lx / 4u) + (ly / 4u)) & 1u) ? 156 : 100;
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_GAMMA:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            *yp = gamma_ramp[(x - 8u) / 3u];
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            *yp = 48 + div_round((int)(y - 8u) * 152, 47);
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_COLOR_TRANSFORM:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            uint32_t bar = (x - 8u) / 6u;
            *yp = ct_bars[bar][0];
            *up = ct_bars[bar][1];
            *vp = ct_bars[bar][2];
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            *yp = ct_guard[(y - 8u) / 8u];
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_DEHAZE:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            uint32_t lx = x - 8u;
            uint32_t ly = y - 8u;
            if (ly < 12u) {
                *yp = 204 - 2 * (int)ly;
                *up = 140;
                *vp = 110;
            } else if (ly < 24u) {
                *yp = 152;
                *up = 124;
                *vp = 118;
            } else if (ly < 36u) {
                *yp = 112 + ((((lx / 2u) + (ly / 2u)) & 1u) ? 12 : -12);
                *up = 108;
                *vp = 116;
            } else {
                *yp = 64 + ((((lx / 2u) + (ly / 3u)) & 1u) ? 14 : -14);
                *up = 122;
                *vp = 126;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            uint32_t lx = x - 64u;
            uint32_t ly = y - 8u;
            *yp = ((((lx / 4u) + (ly / 4u)) & 1u) != 0u) ? 152 : 104;
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_ADAPTIVE_GAMMA:
        if (x < 64u) {
            uint32_t band = x / 16u;
            if (mode == TARGET_MODE_DARK) {
                *yp = adapt_dark[band];
            } else if (mode == TARGET_MODE_BRIGHT) {
                *yp = adapt_bright[band];
            } else {
                *yp = 128;
            }
        } else {
            *yp = 128;
        }
        break;
    case RENDER_KIND_TEMPERATURE_COMPENSATION:
        if (x < 64u) {
            uint32_t band = x / 16u;
            *yp = temp_primary[band][0];
            *up = temp_primary[band][1];
            *vp = temp_primary[band][2];
        } else {
            uint32_t band = y / 16u;
            *yp = temp_guard[band][0];
            *up = temp_guard[band][1];
            *vp = temp_guard[band][2];
        }
        break;
    default:
        *yp = 128;
        break;
    }
}

/* Reference color_chart PPM spans the whole 96x64 image as a 4x4 grid;
 * the arm primary ROI uses the same 4x4 patch grid over its 96x48 area. */
static void ref_pixel(render_case_kind kind, uint32_t x, uint32_t y, target_mode mode, int *yp, int *up,
                      int *vp)
{
    if (kind == RENDER_KIND_HSV || kind == RENDER_KIND_SATURATION) {
        uint32_t col = x / 24u;
        uint32_t row = y / 16u;
        if (row < 3u) {
            *yp = k_chart[row * 4u + col][0];
            *up = k_chart[row * 4u + col][1];
            *vp = k_chart[row * 4u + col][2];
        } else {
            *yp = k_chart_gray[col][0];
            *up = k_chart_gray[col][1];
            *vp = k_chart_gray[col][2];
        }
        return;
    }
    target_pixel(kind, x, y, mode, yp, up, vp);
}

/* ------------------------------------------------------------------------- */
/* Arm pixels: A baseline (primary defect, clean guard), positive B (target) */
/* and side-effect B (target primary + visible guard degradation only).      */
/* ------------------------------------------------------------------------- */

static void arm_pixel(render_case_kind kind, render_variant variant, int arm_b, uint32_t frame, uint32_t x,
                      uint32_t y, int *yp, int *up, int *vp)
{
    static const int ctg_bars[6] = {72, 92, 112, 132, 152, 176};
    static const int ctg_bar_u[6] = {104, 102, 156, 108, 152, 150};
    static const int ctg_bar_v[6] = {156, 102, 104, 150, 152, 108};
    static const int ctg_steps[6] = {32, 64, 96, 128, 160, 208};
    static const int gamma_wrong[16] = {24, 25, 26, 30, 35, 42, 51, 61,
                                        74, 89, 106, 125, 146, 170, 196, 224};
    static const int gamma_bands[4] = {60, 104, 148, 192};
    static const int ct_guard[6] = {24, 64, 104, 144, 184, 224};
    static const int adapt_dark_a[4] = {24, 24, 24, 24};
    static const int adapt_bright_a[4] = {83, 108, 138, 173};
    static const int adapt_dark_t[4] = {46, 68, 85, 100};
    static const int adapt_bright_t[4] = {128, 150, 173, 197};

    target_pixel(kind, x, y, TARGET_MODE_DEFAULT, yp, up, vp);

    switch (kind) {
    case RENDER_KIND_COLOR_TO_GRAY:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            uint32_t bar = (x - 8u) / 8u;
            *yp = ctg_bars[bar];
            if (!arm_b) {
                *up = ctg_bar_u[bar];
                *vp = ctg_bar_v[bar];
            } else {
                *up = 128;
                *vp = 128;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            uint32_t step = (y - 8u) / 8u;
            *yp = ctg_steps[step];
            if (arm_b && variant == RENDER_VARIANT_SIDE_EFFECT) {
                *yp = 128 + div_round((ctg_steps[step] - 128) * 70, 100);
                *up = 150;
                *vp = 106;
            } else {
                *up = 128;
                *vp = 128;
            }
        } else {
            *yp = 128;
            *up = 128;
            *vp = 128;
        }
        break;
    case RENDER_KIND_HSV:
    case RENDER_KIND_SATURATION:
        if (!arm_b) {
            if (y < 48u && (*up != 128 || *vp != 128)) {
                int du = *up - 128;
                int dv = *vp - 128;
                if (kind == RENDER_KIND_HSV) {
                    /* 60-degree chroma rotation with 0.75 scale, integer
                     * coefficients (cos60=0.500, sin60=0.866, x0.75). */
                    *up = 128 + div_round(375 * du - 650 * dv, 1000);
                    *vp = 128 + div_round(650 * du + 375 * dv, 1000);
                } else {
                    /* Strong desaturation: chroma scaled to 0.25. */
                    *up = 128 + div_round(du, 4);
                    *vp = 128 + div_round(dv, 4);
                }
                *up = clamp_c_int(*up);
                *vp = clamp_c_int(*vp);
            }
        } else if (variant == RENDER_VARIANT_SIDE_EFFECT && y >= 48u) {
            *up = 150;
            *vp = 106;
        }
        break;
    case RENDER_KIND_CONTRAST_BRIGHTNESS:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            if (!arm_b) {
                *yp = 24 + div_round((*yp - 32) * 55, 100);
                *up = 128;
                *vp = 128;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            if (arm_b && variant == RENDER_VARIANT_SIDE_EFFECT) {
                *yp = 128;
                *up = 150;
                *vp = 106;
            }
        }
        break;
    case RENDER_KIND_GAMMA:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            if (!arm_b) {
                *yp = gamma_wrong[(x - 8u) / 3u];
                *up = 128;
                *vp = 128;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            if (arm_b && variant == RENDER_VARIANT_SIDE_EFFECT) {
                uint32_t ly = y - 8u;
                *yp = gamma_bands[ly / 12u];
                *up = 150;
                *vp = 106;
            }
        }
        break;
    case RENDER_KIND_COLOR_TRANSFORM:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            if (!arm_b) {
                int y_t = *yp;
                int u_t = *up;
                int v_t = *vp;
                *yp = 16 + div_round((y_t - 16) * 80, 100);
                *up = v_t;
                *vp = u_t;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            if (arm_b && variant == RENDER_VARIANT_SIDE_EFFECT) {
                *yp = 128 + div_round((ct_guard[(y - 8u) / 8u] - 128) * 65, 100);
                *up = 150;
                *vp = 106;
            }
        }
        break;
    case RENDER_KIND_DEHAZE:
        if (in_rect(x, y, 8u, 8u, 48u, 48u)) {
            if (!arm_b) {
                int y_t = *yp;
                int u_t = *up;
                int v_t = *vp;
                *yp = (45 * y_t + 55 * 178 + 50) / 100;
                *up = (45 * u_t + 55 * 128 + 50) / 100;
                *vp = (45 * v_t + 55 * 122 + 50) / 100;
            }
        } else if (in_rect(x, y, 64u, 8u, 24u, 48u)) {
            if (arm_b && variant == RENDER_VARIANT_SIDE_EFFECT) {
                uint32_t lx = x - 64u;
                uint32_t ly = y - 8u;
                int base = ((((lx / 4u) + (ly / 4u)) & 1u) != 0u) ? 152 : 104;
                int noise = (int)((lx * 37u + ly * 53u + lx * ly * 7u) % 41u) - 20;
                *yp = 128 + (base - 128) * 2 + noise;
                *up = 140;
                *vp = 120;
            }
        }
        break;
    case RENDER_KIND_ADAPTIVE_GAMMA:
        *up = 128;
        *vp = 128;
        if (x >= 64u) {
            if (variant == RENDER_VARIANT_SIDE_EFFECT && arm_b && frame >= 2u) {
                uint32_t k = frame - 2u;
                *yp = ((k % 2u) == 0u) ? 64 : 192;
            } else {
                *yp = 128;
            }
        } else if (frame < 2u) {
            *yp = 48 + (int)((x * 152u) / 63u);
        } else {
            uint32_t k = frame - 2u;
            int bright = (k >= 4u);
            uint32_t band = x / 16u;
            if (arm_b) {
                *yp = bright ? adapt_bright_t[band] : adapt_dark_t[band];
            } else {
                *yp = bright ? adapt_bright_a[band] : adapt_dark_a[band];
            }
        }
        break;
    case RENDER_KIND_TEMPERATURE_COMPENSATION:
        if (frame < 2u) {
            *yp = 72 + (int)((((x / 8u) + (y / 8u)) & 1u) != 0u ? 48 : 0);
            *up = 128;
            *vp = 128;
            break;
        }
        {
            uint32_t t = frame - 2u;
            if (arm_b) {
                if (variant == RENDER_VARIANT_SIDE_EFFECT && x >= 64u) {
                    *up = clamp_c_int(*up + 4 * (int)t);
                    *vp = clamp_c_int(*vp - 3 * (int)t);
                }
            } else if (x < 64u) {
                *up = clamp_c_int(*up + 3 + 3 * (int)t);
                *vp = clamp_c_int(*vp - (2 + 2 * (int)t));
            }
        }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------------- */
/* Writers                                                                   */
/* ------------------------------------------------------------------------- */

static int write_ppm_reference(const char *path, render_case_kind kind, target_mode mode, char *err,
                               size_t err_size)
{
    uint8_t *pixels = (uint8_t *)malloc(RENDER_PPM_PIXELS);
    FILE *file;
    uint32_t x;
    uint32_t y;
    size_t idx = 0;

    if (pixels == NULL) {
        synth_render_set_error(err, err_size, "out of memory while generating reference PPM");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_render_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
        free(pixels);
        return -1;
    }
    if (fprintf(file, "P6\n%u %u\n255\n", (unsigned)RENDER_W, (unsigned)RENDER_H) < 0) {
        synth_render_set_error(err, err_size, "failed to write PPM header to '%s'", path);
        (void)fclose(file);
        free(pixels);
        return -1;
    }
    for (y = 0; y < RENDER_H; ++y) {
        for (x = 0; x < RENDER_W; ++x) {
            int yv = 128;
            int uv = 128;
            int vv = 128;
            int y_even = 128;
            int u_even = 128;
            int v_even = 128;
            ref_pixel(kind, x, y, mode, &yv, &uv, &vv);
            ref_pixel(kind, x & ~1u, y & ~1u, mode, &y_even, &u_even, &v_even);
            (void)y_even;
            yuv_limited_bt709_to_rgb(yv, u_even, v_even, &pixels[idx]);
            idx += 3u;
        }
    }
    if (fwrite(pixels, 1, RENDER_PPM_PIXELS, file) != RENDER_PPM_PIXELS) {
        synth_render_set_error(err, err_size, "failed to write PPM pixels to '%s'", path);
        (void)fclose(file);
        free(pixels);
        return -1;
    }
    if (fclose(file) != 0) {
        synth_render_set_error(err, err_size, "failed to close '%s' after writing", path);
        free(pixels);
        return -1;
    }
    free(pixels);
    return 0;
}

static uint32_t frames_for_kind(render_case_kind kind)
{
    if (kind == RENDER_KIND_ADAPTIVE_GAMMA || kind == RENDER_KIND_TEMPERATURE_COMPENSATION) {
        return RENDER_TEMPORAL_FRAMES;
    }
    return RENDER_SINGLE_FRAMES;
}

static int write_nv12_arm(const char *path, render_case_kind kind, render_variant variant, int arm_b,
                          uint32_t frames, char *err, size_t err_size)
{
    uint8_t *frame_buf = (uint8_t *)malloc(RENDER_FRAME_BYTES);
    FILE *file;
    uint32_t frame;

    if (frame_buf == NULL) {
        synth_render_set_error(err, err_size, "out of memory while generating NV12 media");
        return -1;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        synth_render_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", path, errno);
        free(frame_buf);
        return -1;
    }
    for (frame = 0; frame < frames; ++frame) {
        uint32_t x;
        uint32_t y;

        for (y = 0; y < RENDER_H; ++y) {
            for (x = 0; x < RENDER_W; ++x) {
                int yv = 16;
                int uv = 128;
                int vv = 128;
                arm_pixel(kind, variant, arm_b, frame, x, y, &yv, &uv, &vv);
                frame_buf[(size_t)y * RENDER_W + x] = (uint8_t)clamp_y_limited(yv);
            }
        }
        for (y = 0; y < RENDER_H / 2u; ++y) {
            for (x = 0; x < RENDER_W / 2u; ++x) {
                int yv = 16;
                int uv = 128;
                int vv = 128;
                size_t uv_offset = RENDER_Y_BYTES + (size_t)y * RENDER_W + (size_t)x * 2u;
                /* Chroma sample (x,y) uses the even luma sample (2x,2y). */
                arm_pixel(kind, variant, arm_b, frame, x * 2u, y * 2u, &yv, &uv, &vv);
                frame_buf[uv_offset] = (uint8_t)clamp_c_limited(uv);
                frame_buf[uv_offset + 1u] = (uint8_t)clamp_c_limited(vv);
            }
        }
        if (fwrite(frame_buf, 1, RENDER_FRAME_BYTES, file) != RENDER_FRAME_BYTES) {
            synth_render_set_error(err, err_size, "failed to write NV12 frame %u to '%s'", (unsigned)frame, path);
            (void)fclose(file);
            free(frame_buf);
            return -1;
        }
    }
    if (fclose(file) != 0) {
        synth_render_set_error(err, err_size, "failed to close '%s' after writing", path);
        free(frame_buf);
        return -1;
    }
    free(frame_buf);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Dispatch                                                                  */
/* ------------------------------------------------------------------------- */

int synth_render_render_media(render_case_kind kind, render_variant variant, const char *case_dir, char *err,
                              size_t err_size)
{
    char off_path[RENDER_PATH_MAX];
    char on_path[RENDER_PATH_MAX];
    char ref_path[RENDER_PATH_MAX];
    uint32_t frames = frames_for_kind(kind);
    int on_arm_b = (variant == RENDER_VARIANT_NOCHANGE) ? 0 : 1;

    switch (kind) {
    case RENDER_KIND_COLOR_TO_GRAY:
    case RENDER_KIND_CONTRAST_BRIGHTNESS:
    case RENDER_KIND_GAMMA:
    case RENDER_KIND_COLOR_TRANSFORM:
    case RENDER_KIND_DEHAZE:
    case RENDER_KIND_TEMPERATURE_COMPENSATION:
        if (synth_render_join_path(ref_path, sizeof(ref_path), case_dir, "media/full_color_ref.ppm", err,
                                   err_size) != 0) {
            return -1;
        }
        if (write_ppm_reference(ref_path, kind, TARGET_MODE_DEFAULT, err, err_size) != 0) {
            return -1;
        }
        break;
    case RENDER_KIND_HSV:
    case RENDER_KIND_SATURATION:
        if (synth_render_join_path(ref_path, sizeof(ref_path), case_dir, "media/color_chart_ref.ppm", err,
                                   err_size) != 0) {
            return -1;
        }
        if (write_ppm_reference(ref_path, kind, TARGET_MODE_DEFAULT, err, err_size) != 0) {
            return -1;
        }
        break;
    case RENDER_KIND_ADAPTIVE_GAMMA:
        if (synth_render_join_path(ref_path, sizeof(ref_path), case_dir, "media/dark_ref.ppm", err, err_size) != 0) {
            return -1;
        }
        if (write_ppm_reference(ref_path, kind, TARGET_MODE_DARK, err, err_size) != 0) {
            return -1;
        }
        if (synth_render_join_path(ref_path, sizeof(ref_path), case_dir, "media/bright_ref.ppm", err, err_size) !=
            0) {
            return -1;
        }
        if (write_ppm_reference(ref_path, kind, TARGET_MODE_BRIGHT, err, err_size) != 0) {
            return -1;
        }
        break;
    default:
        synth_render_set_error(err, err_size, "unknown render case kind %d", (int)kind);
        return -1;
    }

    if (synth_render_join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12", err, err_size) != 0 ||
        synth_render_join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12", err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_arm(off_path, kind, variant, 0, frames, err, err_size) != 0) {
        return -1;
    }
    if (write_nv12_arm(on_path, kind, variant, on_arm_b, frames, err, err_size) != 0) {
        return -1;
    }
    return 0;
}
