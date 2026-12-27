#include "scenes.h"

static const p0_roi chart_rois[] = {
    {"neutral_fine", 4, 4, 40, 26, true},
    {"color_fine_1", 50, 4, 42, 26, false},
    {"color_wide_1", 50, 36, 42, 24, false},
    {"neutral_flat", 4, 36, 40, 24, false},
};

static const p0_roi luma_rois[] = {
    {"y_flat", 4, 4, 40, 24, true},
    {"y_weak_texture", 50, 4, 42, 24, false},
    {"y_strong_texture", 4, 36, 88, 24, false},
};

static const p0_roi chroma_rois[] = {
    {"uv_flat", 4, 4, 40, 24, true},
    {"uv_stable_color", 50, 4, 42, 24, false},
    {"uv_color_detail", 4, 36, 88, 24, false},
};

const char *const p0_variant_names[P0_VARIANT_COUNT] = {"benefit", "cost", "identity"};

const p0_scene p0_scenes[P0_SCENE_COUNT] = {
    {"false_color_chart", "neutral comb and burnt-orange inlay", "synthetic neutral-line UV fringe",
     {"attenuated injected fringe, preserves true-color inlay",
      "attenuated injected fringe, also desaturates true-color inlay", "exact A copy, no change"},
     1, chart_rois, sizeof(chart_rois) / sizeof(chart_rois[0])},
    {"luma_nr_multiframe", "stationary embossed paper", "synthetic Y noise on locked scene",
     {"lower-amplitude Y noise, same underlying texture",
      "lower-amplitude Y noise, also flattens weak embossing", "exact A sequence copy, no change"},
     P0_SEQUENCE_FRAMES, luma_rois, sizeof(luma_rois) / sizeof(luma_rois[0])},
    {"chroma_nr_multiframe", "stationary dyed enamel mosaic", "synthetic UV noise on locked scene",
     {"lower-amplitude UV noise, same underlying colors",
      "lower-amplitude UV noise, also shifts hue and reduces chroma on stable enamel",
      "exact A sequence copy, no change"},
     P0_SEQUENCE_FRAMES, chroma_rois, sizeof(chroma_rois) / sizeof(chroma_rois[0])},
};

typedef struct {
    int y[4];
    int u, v;
} nv12_cell;

void p0_noise_reset(p0_noise *noise, p0_scene_id scene, bool arm_b)
{
    /* Nonzero, separate reproducible streams for each arm and component. */
    uint32_t lane = (uint32_t)scene * 2u + (arm_b ? 1u : 0u);
    noise->y = UINT32_C(0x7bf53961) ^ (UINT32_C(0x451c5835) * lane);
    noise->u = UINT32_C(0x8bce426d) ^ (UINT32_C(0x39992431) * lane);
    noise->v = UINT32_C(0x3e2a1da7) ^ (UINT32_C(0x6321a83d) * lane);
}

static int jitter(uint32_t *state, int amplitude)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return (int)((x >> 8) % (uint32_t)(2 * amplitude + 1)) - amplitude;
}

static nv12_cell solid(int y, int u, int v)
{
    return (nv12_cell){{y, y, y, y}, u, v};
}

static nv12_cell canvas(unsigned cx, unsigned cy)
{
    /* Off-ROI asymmetric stationary landmarks shared in Y and UV by every arm. */
    if ((cx == 0u && cy > 2u && cy < 15u) || (cy == 30u && cx > 29u && cx < 45u)) {
        return solid(159, 143, 104);
    }
    if ((cx > 19u && cx < 23u && cy == 16u) || (cx == 22u && cy > 12u && cy < 16u)) {
        return solid(60, 114, 152);
    }
    return solid(86, 128, 128);
}

static bool neutral_ink(int x, int y)
{
    return x >= 0 && x < 20 && y >= 0 && y < 13 &&
           (((x == 2 || x == 6 || x == 11 || x == 16) && y > (x % 3) && y < 12) ||
            (y == 8 && x >= 8 && x < 15));
}

static bool warm_ink(int x, int y)
{
    return ((x == 2 || x == 7 || x == 8 || x == 13 || x == 17) && y >= x % 4 && y < 11) ||
           (y == 9 && x >= 12 && x <= 17);
}

static nv12_cell chart(int region, int x, int y, bool arm_b, p0_variant variant)
{
    if (region == 0) {
        bool ink = neutral_ink(x, y);
        bool fringe = ink != neutral_ink(x - 1, y) || ink != neutral_ink(x + 1, y) ||
                      ink != neutral_ink(x, y - 1) || ink != neutral_ink(x, y + 1);
        int sign = ((x + y) % 2 == 0) ? 1 : -1;
        int dy = ink ? 167 : 75;
        int du = fringe ? (arm_b ? 3 : 31) : 0;
        int dv = fringe ? (arm_b ? 2 : 23) : 0;

        return solid(dy, 128 + sign * du, 128 - sign * dv);
    }
    if (region == 1 || region == 2) {
        bool ink = region == 1 ? warm_ink(x, y) : x >= 4 && x < 17;
        int scale = arm_b && variant == P0_COST ? 5 : 1;

        /* Exactly the same true color on the fine lines and the wide band. */
        return ink ? solid(150, 128 - 40 / scale, 128 + 47 / scale) : solid(88, 128, 128);
    }
    return solid(118, 128, 128);
}

static int paper_texture(int x, int y, bool fine)
{
    if (fine) {
        /* Low-contrast, phase-staggered embossing plus a shallow asymmetric fold. */
        int rib = (x + y / 7) % 8;
        return (rib < 3 ? -7 : rib < 6 ? 5 : 2) + (y > 7 && x < 21 ? -4 : 1);
    }
    return ((x + (y > 9 ? 5 : 0)) / 7 % 2 == 0 ? -30 : 29) +
           ((y > 10 && y < 18 && x > 34) ? 14 : 0);
}

static nv12_cell luma(int region, int x, int y, bool arm_b, p0_variant variant, p0_noise *noise)
{
    nv12_cell out = solid(108, 128, 128);
    int amp = region == 0 ? (arm_b ? 3 : 12) : (arm_b ? 2 : 4);
    int i;

    for (i = 0; i < 4; ++i) {
        int texture = region == 0 ? 0 : paper_texture(2 * x + i % 2, 2 * y + i / 2, region == 1);

        if (region == 1 && arm_b && variant == P0_COST) {
            texture /= 5;
        }
        out.y[i] += texture + jitter(&noise->y, amp);
    }
    return out;
}

static nv12_cell chroma(int region, int x, int y, bool arm_b, p0_variant variant, p0_noise *noise)
{
    int amp = region == 0 ? (arm_b ? 3 : 13) : 2;
    nv12_cell out;

    if (region == 0) {
        out = solid(110, 140, 118);
    } else if (region == 1) {
        /* Stable true turquoise; the cost case moves it toward a weak green. */
        out = arm_b && variant == P0_COST ? solid(138, 129, 106) : solid(138, 164, 92);
    } else {
        /* Interlocking colored enamel slats, with aligned Y/UV transitions. */
        int slat = (x + y / 4) % 11;

        if (x < 11 && y >= 7) {
            out = solid(166, 109, 158);
        } else if (slat < 3 || (y == 2 && slat < 7)) {
            out = solid(153, 92, 173);
        } else if (slat < 7) {
            out = solid(102, 169, 122);
        } else {
            out = solid(121, 132, 96);
        }
    }
    out.u += jitter(&noise->u, amp);
    out.v += jitter(&noise->v, amp);
    return out;
}

void p0_render(uint8_t frame[P0_FRAME_BYTES], p0_scene_id scene, p0_variant variant, bool arm_b, p0_noise *noise)
{
    const p0_scene *spec = &p0_scenes[scene];
    unsigned cy;
    unsigned cx;

    for (cy = 0; cy < P0_HEIGHT / 2u; ++cy) {
        for (cx = 0; cx < P0_WIDTH / 2u; ++cx) {
            unsigned x = 2u * cx;
            unsigned y = 2u * cy;
            size_t yoff = (size_t)y * P0_WIDTH + x;
            size_t uvoff = P0_WIDTH * P0_HEIGHT + (size_t)cy * P0_WIDTH + x;
            nv12_cell cell = canvas(cx, cy);
            size_t i;

            for (i = 0; i < spec->roi_count; ++i) {
                const p0_roi *r = &spec->rois[i];
                if (x >= r->x && x < r->x + r->width && y >= r->y && y < r->y + r->height) {
                    int rx = (int)((x - r->x) / 2u);
                    int ry = (int)((y - r->y) / 2u);

                    if (scene == P0_CHART) {
                        cell = chart((int)i, rx, ry, arm_b, variant);
                    } else if (scene == P0_LUMA) {
                        cell = luma((int)i, rx, ry, arm_b, variant, noise);
                    } else {
                        cell = chroma((int)i, rx, ry, arm_b, variant, noise);
                    }
                    break;
                }
            }

            frame[yoff] = (uint8_t)cell.y[0];
            frame[yoff + 1u] = (uint8_t)cell.y[1];
            frame[yoff + P0_WIDTH] = (uint8_t)cell.y[2];
            frame[yoff + P0_WIDTH + 1u] = (uint8_t)cell.y[3];
            frame[uvoff] = (uint8_t)cell.u;
            frame[uvoff + 1u] = (uint8_t)cell.v;
        }
    }
}
