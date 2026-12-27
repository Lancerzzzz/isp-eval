#include "isp_eval/p0.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 160, H = 96, A_PAD = 4, B_PAD = 10, STRIDE = W + B_PAD };
typedef enum kind {
    KEEP, MIXED_LOSS, LOSS_NO_GAIN, WORSE, SAME, DRIFT, CONTRAST, SHIFT, WOBBLE, UV_SHIFT, AR,
    FROZEN, QUANTIZED, REPLAY, OUTSIDE_EDIT_REPLAY, ORDER, FIXED_FLAT, FIXED_ALIAS,
    LOCAL_REPLAY, SOFT_EDGE, NO_ANCHOR, CLIP, SMALL, NO_WEAK, EXTREME, GUARD_AR, QUANTIZED_NEAR, LOCAL_NOISE,
    RIB_KEEP, RIB_LOSS, RIB_LOCAL, RIB_TINY, RIB_FALSE_FLAT, ANTI_LAG, ADJACENT_MIX, RANDOM_MEAN, SHIFTED_NOISE,
    BAND_KEEP, BAND_ERASE, BAND_TRANSIENT, BAND_EDGE_SHIFT, BAND_POINT,
    SHORT_GAIN, SHORT_REVERSE, SHORT_SAME, SHORT_NULL, SHORT_WEAK_EFFECT, SHORT_COST, SHORT_SMALL_COST,
    SHORT_ROW, SHORT_BLOCK, SHORT_PHASE, SHORT_MIX, SHORT_DRIFT, SHORT_ENVELOPE, SHORT_FLOOR,
    SHORT_FEW_ACTIVE, SHORT_REPLAY_ADV, SHORT_OFFSET, SHORT_SHIFT, SHORT_ANTI,
    SHORT_EIGHT_BLOCKS, SHORT_SIX_BLOCKS, SHORT_DELAYED_MIX,
    LOCAL_TIME_PAIR, LOCAL_TIME_HISTORY, LOCAL_TIME_CONTROL, LOCAL_TIME_WEAK, LOCAL_TIME_SPLIT, LOCAL_TIME_REVERSE,
    SPATIAL_SCOPE
} kind;
typedef enum spatial_case {
    SP_FLAT_HIGH, SP_RAMP_X, SP_RAMP_Y, SP_PERIOD, SP_STEP, SP_PATCH, SP_SINGLE,
    SP_B_ONLY, SP_EXPOSURE, SP_OTHER_SHIFT_KEEP, SP_OTHER_SHIFT_LOSS, SP_OTHER_SHIFT_PATCH, SP_OTHER_SHIFT_ERASE,
    SP_WEAK_SHIFT, SP_WEAK_SHIFT_TWO, SP_BOTH_SHIFT, SP_ERASE, SP_N
} spatial_case;
static const char *const spatial_names[] = {
    "flat_high", "ramp_x", "ramp_y", "period", "step", "patch", "single", "b_only", "exposure",
    "other_shift_keep", "other_shift_loss", "other_shift_patch", "other_shift_erase", "weak_shift", "weak_shift_two",
    "both_shift", "erase"
};
typedef enum uv_case {
    UV_NONE, UV_NOISE, UV_PULSE, UV_PULSE_LOSS, UV_REF, UV_COMMON_MOVE, UV_B_MOVE, UV_A_PULSE,
    UV_COMMON_PULSE, UV_COMMON_Y, TONE_GEOM, TONE_GEOM_LOSS, TONE_GEOM_TONE,
    TONE_TRUE, TONE_RAMP, UV_UNKNOWN, UV_EDGE, UV_EDGE_Y_LOSS, UV_EDGE_CAST, UV_CAST, UV_CAST_DRIFT, UV_COUNT
} uv_case;
typedef enum local_geo_case {
    LG_NONE, LG_SHIFT, LG_LOSS, LG_SHIFT_LOSS, LG_SHIFT_OTHER, LG_SLOPE, LG_WHOLE,
    LG_SLIVER, LG_SLIVER_LOSS, LG_DOT, LG_DOT_LOSS, LG_DOT_MIX, LG_DOT_REVERSE, LG_NOTCH,
    LG_CROP, LG_CROP_ERASE, LG_RAMP, LG_N
} local_geo_case;
static const char *const local_geo_names[] = {
    "none", "local_geo_shift", "local_geo_loss", "local_geo_shift_loss", "local_geo_shift_other",
    "local_geo_slope", "local_geo_whole", "local_sliver", "local_sliver_loss", "local_dot", "local_dot_loss",
    "local_dot_mix", "local_dot_reverse", "local_notch", "local_crop", "local_crop_erase", "local_flat_ramp"
};
static const char *const uv_names[] = {
    "none", "uv_noise", "uv_pulse", "uv_pulse_loss", "uv_reference", "uv_common_move", "uv_b_move",
    "uv_a_pulse", "uv_common_pulse", "uv_common_y", "tone_geom", "tone_geom_loss", "tone_geom_tone",
    "tone_true", "tone_ramp", "uv_unknown", "uv_edge", "uv_edge_y_loss", "uv_edge_cast", "uv_cast", "uv_cast_drift"
};
typedef struct fake {
    unsigned n, i, arm, pad, seed, period, fail_at, bad_view;
    kind type;
    uint8_t buffer[STRIDE * H * 3 / 2];
    bool bad_warmup;
    bool local_loss;
    unsigned uv_scope;
    uv_case uv_case_id;
    local_geo_case local_geo;
    spatial_case spatial;
    unsigned pitch, direction, contrast, noise_scale;
    unsigned band_x, band_y, band_w, band_h;
    int temporal_offset, level;
    int history[W * H];
} fake;

static unsigned fails;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++fails; } } while (0)

static unsigned code(int x) { return x < 0 ? 0u : (x > 255 ? 255u : (unsigned)x); }
static uint32_t mix(uint32_t x)
{
    x ^= x >> 16; x *= UINT32_C(0x7feb352d);
    x ^= x >> 15; x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}

static int jitter(size_t pixel, unsigned phase, unsigned key, unsigned amplitude)
{
    return (int)(mix((uint32_t)pixel + phase * 611953u + key * 2137u) %
                 (2u * amplitude + 1u)) - (int)amplitude;
}

static int uv_pattern(unsigned x, unsigned y, unsigned seed)
{
    return 53 + (int)(mix(x / 4u + 109u * (y / 3u) + seed * 177u) % 148u);
}

static int uv_control(const fake *f, unsigned x, unsigned y, unsigned t)
{
    uv_case k = f->uv_case_id;
    if (k >= UV_EDGE) {
        bool moved = k <= UV_EDGE_CAST, vertical = (f->seed & 1u) != 0;
        unsigned s = vertical ? y : x, cross = vertical ? x : y;
        unsigned lower = vertical ? 25u : 26u, upper = vertical ? 44u : 58u;
        bool reverse = (f->seed & 2u) != 0;
        int z = 100;
        if (moved && x >= 24 && x < 60 && y >= 23 && y < 46) {
            int phase = (int)s + (f->arm ? (reverse ? -1 : 1) : 0);
            bool near = reverse ? phase < (int)lower + 1 : phase >= (int)upper - 1;
            z = near ? 237 : 21 + (int)(mix((unsigned)phase / 3u + cross / 3u * 213u + f->seed) % 90u);
        }
        if (f->arm && x >= 2 && x < 23 && y >= 2 && y < 22) {
            if (k == UV_CAST || k == UV_EDGE_CAST) z += 7;
            if (k == UV_CAST_DRIFT) z += (int)t;
        }
        return z + jitter((size_t)y * W + x, t, f->seed + f->arm, 1);
    }
    bool early = t == 2, pulse = t == 3;
    bool strong = (k == UV_COMMON_MOVE && t >= 4) || (k == UV_B_MOVE && f->arm) ||
        (k == UV_UNKNOWN && f->arm && x >= 26 && x < 58 && y >= 25 && y < 44) ||
        (k == UV_A_PULSE && !f->arm && pulse) || ((k == UV_COMMON_PULSE || k == UV_COMMON_Y) && pulse);
    unsigned sx = x, sy = y;
    int step = f->seed & 2u ? 1 : -1, base = uv_pattern(x, y, f->seed);
    if (x == 0 || y == 0 || x + 1 == W / 2 || y + 1 == H / 2) return base;
    if (f->seed & 1u) sx = (unsigned)((int)x + step);
    else sy = (unsigned)((int)y + step);
    if (strong) return uv_pattern(sx, sy, f->seed);
    if (((k == UV_PULSE || k == UV_PULSE_LOSS) && pulse) || (k == UV_REF && early)) {
        /* Shared innovation in one chroma strip, not translation of both
         * independent spatial halves. Unchanged support remains in place. */
        if (x < 50 && x >= 26 && y >= 25 && y < 44) {
            int other = uv_pattern(sx, sy, f->seed);
            return (base + 3 * other) / 4 + jitter(y * W + x, t, f->seed, 5);
        }
    }
    return k == UV_NOISE ? base + jitter(y * W + x, t, f->seed, 12) : base;
}

static int spatial_y(const fake *f, unsigned x, unsigned y, unsigned t, unsigned key)
{
    spatial_case k = f->spatial;
    uv_case uk = f->uv_case_id;
    size_t i = y * W + x;
    int z = 128;
    if (x < 48) {
        z = y < 48 ? 100 : 148;
        if (y < 48) {
            unsigned u = (x + 3u * y + f->seed % 9u) % 18u;
            if (k == SP_RAMP_X) z += (int)(x / 4) - 6;
            if (k == SP_RAMP_Y) z += (int)(y / 3) - 8;
            if (k == SP_PERIOD) z += (int)(u < 9 ? u : 18u - u) - 4;
            if (k == SP_STEP || (k == SP_B_ONLY && f->arm)) z += x < 25 ? -3 : 3;
            if (k == SP_PATCH && x >= 30 && x < 40 && y >= 11 && y < 22) z += 10;
            if (k == SP_SINGLE && x == 31 && y == 13) z += 6;
            if (f->local_geo == LG_RAMP) z += (int)((x + y) / 6u);
        }
        if (f->arm && y < 48 && (uk == TONE_TRUE || uk == TONE_GEOM_TONE)) z += 6;
        if (f->arm && uk == TONE_RAMP) z += (int)t / 2;
        z += jitter(i, t, key, f->arm ? (f->local_geo == LG_DOT_REVERSE ? 18u : 5u) : 13u);
    } else if (y < 45) {
        static const int pattern[] = {-10, -5, 7, 10, 6, -1, -7, -8, 8};
        unsigned axis = f->seed & 1u ? x : y;
        unsigned across = f->seed & 1u ? y : x;
        if (f->local_geo) {
            unsigned left = f->seed & 4u ? 70u : 60u;
            unsigned top = f->seed & 8u ? 11u : 9u;
            unsigned width = f->seed & 2u ? 20u : 24u, height = f->seed & 2u ? 18u : 23u;
            bool local = x >= left && x < left + width && y >= top && y < top + height;
            bool right = x >= 96 && x < 116 && y >= 12 && y < 34;
            local_geo_case lg = f->local_geo;
            if (lg >= LG_SLIVER && lg <= LG_NOTCH) {
                unsigned ox = f->seed & 4u ? 73u : 68u, oy = f->seed & 2u ? 14u : 19u;
                int dx = f->seed & 1u ? 1 : 0, dy = 1 - dx;
                unsigned sx = x + (unsigned)dx, sy = y + (unsigned)dy;
                bool moving = f->arm && lg != LG_SLIVER_LOSS && lg != LG_DOT_LOSS;
                unsigned px = moving ? sx : x, py = moving ? sy : y;
                int extra = 0;
                if (lg == LG_NOTCH) {
                    if (px >= ox + 8u && px < ox + 11u && py >= 9u && py < 30u)
                        extra = pattern[(py + px * 3u) % 9u] * 2;
                } else if (lg <= LG_SLIVER_LOSS) {
                    if (px >= ox && px < ox + (f->seed & 2u ? 8u : 6u) && py >= oy && py < oy + 16u)
                        extra = pattern[(px * 2u + py * 3u) % 9u];
                } else if (px >= ox && px < ox + 4u && py >= oy && py < oy + 4u) {
                    extra = 13 + (int)((px - ox) * 3u + (py - oy) * 2u);
                }
                if (f->arm && (lg == LG_SLIVER_LOSS || lg == LG_DOT_LOSS)) extra /= 4;
                z = x < 94 ? 106 : 157;
                z += x >= 94 && x < 114 ? pattern[(x + 2u * y) % 9u] :
                    pattern[(x + 2u * y) % 9u] / 4;
                if (f->arm && lg == LG_DOT_MIX && x >= 96 && x < 116 && y < 35)
                    z = 157 + (z - 157) / 4;
                return z + extra + jitter(i, t, key, f->seed & 4u ? 2u : 1u);
            }
            if (lg == LG_CROP || lg == LG_CROP_ERASE) {
                /* The cropped move and physical erasure are deliberately
                 * identical over all measured ROI pixels. */
                bool feature = x >= 72 && x < 88 &&
                    ((!f->arm && y == 8) || (f->arm && lg == LG_CROP && y == 7));
                z = 120 + pattern[(x + 2u * y) % 9u] / 4;
                return z + (feature ? 29 : 0) + jitter(i, t, key, 1);
            }
            if (f->arm && ((local && (lg == LG_SHIFT || lg == LG_SHIFT_LOSS || lg == LG_SHIFT_OTHER)) ||
                lg == LG_WHOLE)) axis += f->seed & 2u ? 8u : 1u;
            z = pattern[(axis + (across / 7u) * 2u + f->seed) % 9u];
            if (f->arm && ((right && lg == LG_SHIFT_LOSS) ||
                           (local && lg == LG_LOSS) || (x >= 128 && lg == LG_SHIFT_OTHER))) z /= 4;
            if (lg == LG_SLOPE) z += (int)(x / 10);
            return z + 125 + jitter(i, t, key, 1);
        }
        if (f->arm && (k == SP_WEAK_SHIFT || k == SP_WEAK_SHIFT_TWO || k == SP_BOTH_SHIFT)) {
            unsigned step = k == SP_WEAK_SHIFT_TWO ? 2u : 1u;
            axis += f->seed & 2u ? 9u - step : step;
        }
        z = pattern[(axis + (across / 7u) * 2u + f->seed) % 9u];
        if (f->arm && (k == SP_RAMP_X || k == SP_RAMP_Y || k == SP_PERIOD || k == SP_STEP ||
                       k == SP_PATCH || k == SP_OTHER_SHIFT_LOSS || uk == UV_PULSE_LOSS ||
                       uk == TONE_GEOM_LOSS || uk == UV_EDGE_Y_LOSS)) z /= 2;
        if (f->arm && k == SP_OTHER_SHIFT_PATCH && x >= 76 && x < 100 && y >= 10 && y < 34) z /= 3;
        if (f->arm && (k == SP_OTHER_SHIFT_ERASE || k == SP_ERASE || uk == UV_UNKNOWN)) z = 0;
        z += 125 + jitter(i, t, key, 1);
    } else {
        unsigned sx = x, sy = y;
        if (f->arm && ((k >= SP_OTHER_SHIFT_KEEP && k <= SP_OTHER_SHIFT_ERASE) || k == SP_BOTH_SHIFT)) {
            if (f->seed & 1u) sx = x + (f->seed & 2u ? 1 : -1);
            else sy = y + (f->seed & 2u ? 1 : -1);
        }
        if (uk == UV_COMMON_Y && t == 3 && x + 1 < W) sx = x + 1;
        if (uk >= TONE_GEOM && uk <= TONE_GEOM_TONE) {
            sx = x + (f->arm && x + 1 < W ? 1 : 0);
            return (sx < 54 ? 233 : 30 + (int)(mix(sx / 4u + sy / 6u * 273u + f->seed) % 76u)) +
                jitter(i, t, key, 1);
        }
        z = 60 + (int)(mix(sx / 5u + sy / 7u * 273u + f->seed % 5u * 253u) % 115u) +
            jitter(i, t, key, 1);
    }
    return z + (k == SP_EXPOSURE && f->arm ? 7 : 0);
}

static int short_noise(const fake *f, size_t i, unsigned x, unsigned y, unsigned t, unsigned key)
{
    unsigned amp = 6;
    if (f->type == SHORT_NULL || f->type == SHORT_SAME) amp = 2;
    if (f->type == SHORT_WEAK_EFFECT) amp = 3;
    if (f->arm && (f->type == SHORT_GAIN || f->type == SHORT_COST || f->type == SHORT_SMALL_COST ||
                   f->type == SHORT_DRIFT || f->type == SHORT_REPLAY_ADV || f->type == SHORT_SHIFT ||
                   f->type == SHORT_FEW_ACTIVE || f->type == SHORT_EIGHT_BLOCKS ||
                   f->type == SHORT_SIX_BLOCKS)) amp = 2;
    if (f->arm && f->type == SHORT_REVERSE) amp = 11;
    if (f->arm && f->type == SHORT_WEAK_EFFECT) amp = 3;
    if (f->arm && f->type == SHORT_ENVELOPE) amp = t < f->n / 2u ? 2u : 5u;
    if (f->type == SHORT_BLOCK) return jitter((x / 8u) + 29u * (y / 8u), t, key, f->arm ? 2u : 7u);
    if (f->type == SHORT_ROW) return jitter(y, t, key, f->arm ? 2u : 7u) + jitter(i,t,key,1);
    if (f->type == SHORT_PHASE)
        return jitter(0, t, key, f->arm ? 2u : 7u) * ((x + y) % 2 ? -1 : 1) + jitter(i,t,key,1);
    if ((f->type == SHORT_MIX || f->type == SHORT_ANTI) && f->arm)
        return (jitter(i, t+1, key, 5) + (f->type == SHORT_MIX ? 1 : -1) * jitter(i,t,key,5)) / 2;
    if (f->type == SHORT_DELAYED_MIX && f->arm)
        return (jitter(i, t + 3, key, 5) + jitter(i, t, key, 5)) / 2;
    if (f->type == SHORT_FLOOR && f->arm)
        return mix((uint32_t)i + t * 611953u + key) % 701u == 0 ? 1 : 0;
    if (f->type == SHORT_WEAK_EFFECT && f->arm) {
        unsigned q = mix((uint32_t)i + 6641u * t + 8167u * key) % 8u;
        return jitter(i, t, key, amp) + (q == 0 ? -2 : (q == 1 ? 2 : 0));
    }
    if (f->type == SHORT_FEW_ACTIVE && x > 23) return jitter(i, t, key, 1) == 1 ? 1 : 0;
    if (f->type == SHORT_REPLAY_ADV && f->arm) t %= 3u;
    if (f->type == SHORT_OFFSET) {
        unsigned index = (unsigned)((int)t + 8 + (f->arm ? f->temporal_offset : 0));
        int shared = jitter(i, index, f->seed, 6);
        return f->arm ? shared / 2 + jitter(i, t + 59u, key, 1) : shared;
    }
    if (f->type >= LOCAL_TIME_PAIR) {
        bool local = x >= f->band_x && x - f->band_x < f->band_w &&
                     y >= f->band_y && y - f->band_y < f->band_h;
        if (!f->arm) return jitter(i, t + 12u, f->seed, 6);
        if (f->type == LOCAL_TIME_REVERSE) return jitter(i, t, key, 10);
        if (local && (f->type == LOCAL_TIME_PAIR || (f->type == LOCAL_TIME_SPLIT && t < f->n / 2u))) {
            unsigned index = (unsigned)((int)t + 12 + f->temporal_offset);
            return jitter(i, index, f->seed, 6) / 2 + jitter(i, t + 71u, key, 1);
        }
        if (local && f->type == LOCAL_TIME_HISTORY) {
            int sum = 0;
            for (unsigned k = 0; k < 10u; ++k) sum += jitter(i, t + k, key, 13);
            return sum / 9;
        }
        if (local && f->type == LOCAL_TIME_WEAK)
            return (3 * jitter(i, t + 1, key, 3) + jitter(i, t, key, 3)) / 4;
        return jitter(i, t, key, 2);
    }
    return jitter(i, t, key, amp);
}

static void render(fake *f, unsigned t)
{
    unsigned y, x, s = W + f->pad;
    unsigned phase = t, key = f->seed, noise_a = (f->seed & 1u) ? 4 : 5;
    unsigned noise_b = f->type == WORSE ? 7 : (f->type == LOSS_NO_GAIN ? noise_a : 2);
    if (f->type == SAME || f->type == ORDER) noise_b = noise_a;
    if (f->arm && f->type == FROZEN) phase = 0;
    if (f->arm && (f->type == REPLAY || f->type == OUTSIDE_EDIT_REPLAY)) phase %= f->period;
    if (f->arm && f->type == ORDER) phase = (t + 1) % f->n;
    if (f->arm && f->type != SAME && f->type != ORDER && f->type != SHORT_SAME) key += 110723;
    memset(f->buffer, f->arm ? 0xc1 : 0x25, sizeof f->buffer);
    for (y = 0; y < H; ++y) for (x = 0; x < W; ++x) {
        size_t i = y * W + x;
        unsigned sx = x - ((f->type == SHIFT || f->type == SHORT_SHIFT) && f->arm && x != 0 ? 1u : 0u);
        unsigned sy = y - (f->type == WOBBLE && y != 0 ? (t & 1u) : 0u);
        int z = sx < 90 ? 86 : 190, v;
        const int weak[] = {4, -1, -3, 1, -4, 2, 3};
        unsigned amplitude = f->arm ? noise_b : noise_a;
        if (f->arm && f->type == LOCAL_NOISE && sx < 48 && sy >= 48) amplitude = 6;
        if (sx < 48) z = sy < 48 ? 100 : 148;
        if (sx >= 50 && sx < 120 && sy >= 48 && sy < 94 && f->type != NO_ANCHOR)
            z = 65 + (int)(mix(sx / 5 + sy / 7 * 273u + (f->seed % 5) * 253u) % 121u);
        if (sx >= 64 && sx < 90 && sy >= 8 && sy < 30 && f->type != NO_WEAK) {
            int d = weak[(sx + 2 * sy + f->seed % 7) % 7];
            if (f->arm && (f->type == MIXED_LOSS || f->type == LOSS_NO_GAIN || f->type == SOFT_EDGE))
                d /= 4;
            if (f->arm && f->type == FIXED_ALIAS) {
                int attenuated = d / 4;
                int locked_pattern = d - attenuated;
                d = attenuated + locked_pattern;
            }
            z += d;
        }
        if (sx >= 98 && sx < 124 && sy >= 8 && sy < 40 && f->type != NO_WEAK)
            z += weak[(2 * sx + sy + 3) % 7];
        if (f->type == FIXED_FLAT && sx >= 2 && sx < 44 && sy < 40) z += sx & 1u ? 3 : -3;
        if (f->arm && f->type == DRIFT) z += (int)(t / 3u);
        if (f->arm && f->type == CONTRAST) z = 128 + (z - 128) * 4 / 5;
        if (f->arm && f->type == SOFT_EDGE && sy < 40 && sx >= 88 && sx < 92)
            z = 110 + (int)(sx - 88) * 18;
        if (f->type >= RIB_KEEP && f->type <= RIB_FALSE_FLAT && sx >= 60 && sx < 128 && sy >= 8 && sy < 38) {
            unsigned phase_x = f->direction == 0 ? sx : (f->direction == 1 ? sy : sx + sy);
            int rib = (phase_x + f->seed % f->pitch) % f->pitch < f->pitch / 2 ? -(int)f->contrast :
                                                                                   (int)f->contrast;
            z = sx < 94 ? 86 : 190;
            if (f->arm && (f->type == RIB_LOSS || f->type == RIB_FALSE_FLAT ||
                (f->type == RIB_LOCAL && sx >= 68 && sx < 84 && sy >= 14 && sy < 30))) rib /= 5;
            z += rib;
        }
        if (f->type == RIB_FALSE_FLAT && sx < 44 && sy < 38) z += sx % 3 == 0 ? -9 : 7;
        if (f->type >= BAND_KEEP && f->type <= BAND_POINT && sx >= 60 && sx < 128 && sy >= 8 && sy < 38) {
            unsigned u = f->direction == 0 ? sx : (f->direction == 1 ? sy : sx + sy);
            unsigned v0 = f->direction == 1 ? sx : sy;
            bool band = sx >= f->band_x && sx - f->band_x < f->band_w &&
                        sy >= f->band_y && sy - f->band_y < f->band_h;
            int rib = (u + (f->seed % 7)) % f->pitch < f->pitch / 2 ?
                -(int)f->contrast : (int)f->contrast;
            unsigned scoring = f->n - 2u, select = scoring / 4u;
            unsigned gap = select < 8u ? select : 8u;
            unsigned first = (scoring - select - gap) / 2u;
            z = sx < 90 ? 85 : 179;
            if (!band) rib = (u + v0 / 3 + f->seed) % 6u < 3u ? -15 : 15;
            if (band && f->arm && (f->type == BAND_ERASE ||
                (f->type == BAND_TRANSIENT && t >= 2u + select && t < 2u + select + first))) rib = 0;
            if (f->arm && f->type == BAND_EDGE_SHIFT && sx == 90) z -= 23;
            if (!f->arm && f->type == BAND_POINT && sx == f->band_x + f->band_w / 2 &&
                sy == f->band_y + f->band_h / 2) z += 16;
            z += rib;
        }
        {
            unsigned design_phase = f->arm && f->type == LOCAL_REPLAY && sx < 45 && sy < 40 ?
                t % f->period : phase;
            v = jitter(i, design_phase, key, amplitude);
        }
        if (f->type == ANTI_LAG || f->type == ADJACENT_MIX) {
            int cur = jitter(i, t + 1, key, 7), before = jitter(i, t, key, 7);
            v = f->arm ? (cur + (f->type == ANTI_LAG ? -before : before)) / 2 : cur;
        }
        if (f->type == RANDOM_MEAN) v = jitter(i, t, key, f->arm ? 6 : 18);
        if (f->type == SHIFTED_NOISE) {
            unsigned t0 = (unsigned)((int)t + 12 + (f->arm ? f->temporal_offset : 0));
            int shared = jitter(i, t0, f->seed, f->noise_scale);
            v = f->arm ? shared / 2 + jitter(i, t + 52, key, 1) : shared;
            z += f->arm ? f->level : 0;
        }
        if (f->arm && (f->type == AR || (f->type == GUARD_AR && sx >= 60 && sy >= 8 && sy < 38))) {
            int *h = &f->history[i];
            *h = phase == 0 ? v * 16 : (15 * *h) / 16 + v * 5;
            v = *h / 16;
        }
        if (f->type == QUANTIZED) v = 0;
        if (f->arm && f->type == QUANTIZED_NEAR && sx < 48) {
            unsigned p = (23 * t + f->seed) % 1140;
            v = ((sx == 4 + p % 38 && sy == 6 + p / 38) ||
                 (sx == 2 + t % 34 && sy == 52 + t / 34)) ? 1 : 0;
        }
        if (f->type >= SHORT_GAIN) {
            if (sx < 48) {
                v = short_noise(f, i, sx, sy, t, key);
                if (f->arm && f->type == SHORT_DRIFT) z += (int)t;
            } else {
                v = (f->type == SHORT_REPLAY_ADV || f->type == SHORT_OFFSET) ?
                    short_noise(f, i, sx, sy, t, key) : jitter(i, t, key, 1);
                if (sx >= 60 && sx < 128 && sy >= 8 && sy < 38) {
                    int texture = (sx + 2u * sy + f->seed) % 7u < 3u ? -9 : 7;
                    if (f->arm && (f->type == SHORT_COST || f->type == SHORT_SMALL_COST || f->local_loss))
                        texture /= 6;
                    z = (sx < 90 ? 86 : 190) + texture;
                }
            }
        }
        if (f->arm && f->type == OUTSIDE_EDIT_REPLAY && x == 0 && y == 0) z = (int)t + 80;
        if (f->arm && f->type == CLIP && sx < 44 && sy < 40) z = -10;
        if (f->arm && f->type == EXTREME && sx < 44 && sy < 40) z = (t & 1u) ? -10 : 270;
        if (f->bad_warmup && t == 1) z = -10;
        f->buffer[y * s + x] = (uint8_t)code(f->type == SPATIAL_SCOPE ? spatial_y(f, x, y, t, key) : z + v);
    }
    for (y = 0; y < H / 2; ++y) for (x = 0; x < W / 2; ++x) {
        unsigned sx = x - (f->arm && f->type == UV_SHIFT && x > 0 ? 1u : 0u);
        unsigned u = 128;
        unsigned chroma_v = 128;
        if (f->type == UV_SHIFT && sx >= 23 && sx < 61 && y > 22)
            u = 73 + mix(sx / 3u + y / 4u * 149) % 110u;
        if ((f->uv_case_id != UV_NONE && f->uv_case_id < TONE_GEOM) || f->uv_case_id >= UV_UNKNOWN)
            u = code(uv_control(f, x, y, t));
        if (f->uv_scope != 0) {
            /* The SPATIAL_SCOPE manifest's four native UV rectangles. */
            bool covered = (x >= 2 && x < 23 && ((y >= 2 && y < 22) || (y >= 25 && y < 45))) ||
                           (x >= 30 && x < 58 && y >= 4 && y < 19) ||
                           (x >= 26 && x < 58 && y >= 25 && y < 44);
            u = 60 + mix(x / 3u + y / 4u * 137) % 115u;
            chroma_v = 60 + mix(x / 4u + y / 2u * 911) % 115u;
            if (!covered && f->uv_scope == 2) {
                u = (x + y + t + f->arm) % 2 ? 21u : 231u;
                chroma_v = (x + t + f->arm) % 2 ? 37u : 212u;
            }
        }
        f->buffer[s * H + y * s + 2 * x] = (uint8_t)u;
        f->buffer[s * H + y * s + 2 * x + 1] = (uint8_t)chroma_v;
    }
}

static isp_eval_status info(const isp_eval_source *s, isp_eval_source_info *o, isp_eval_error *e)
{
    const fake *f = s->impl;
    (void)e;
    *o = (isp_eval_source_info){ISP_EVAL_PIX_NV12, W, H, f->n, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709};
    return ISP_EVAL_OK;
}
static isp_eval_status reset(isp_eval_source *s, isp_eval_error *e)
{
    fake *f = s->impl;
    (void)e;
    f->i = 0;
    return ISP_EVAL_OK;
}
static isp_eval_status next(isp_eval_source *s, isp_eval_frame_view *v, isp_eval_error *e)
{
    fake *f = s->impl;
    unsigned stride = W + f->pad;
    if (f->i == f->fail_at) return isp_eval_error_set(e, ISP_EVAL_ERR_IO, "mock_read_failure");
    if (f->i == f->n) return ISP_EVAL_EOF;
    render(f, f->i);
    *v = (isp_eval_frame_view){ISP_EVAL_PIX_NV12, W, H, {f->buffer, f->buffer + stride * H}, {stride, stride},
        f->i == f->bad_view ? ISP_EVAL_RANGE_LIMITED : ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT709};
    ++f->i;
    return ISP_EVAL_OK;
}

static const isp_eval_source_ops ops = {info, reset, next, NULL};
static fake a, b;

static void roi(isp_eval_roi *r, const char *name, unsigned x, unsigned y, unsigned w, unsigned h,
                isp_eval_roi_role role)
{
    (void)snprintf(r->name, sizeof(r->name), "%s", name);
    r->x = x; r->y = y; r->width = w; r->height = h; r->role = role;
}

static isp_eval_manifest fixture(kind k, unsigned n, unsigned seed, unsigned period, bool mixed)
{
    isp_eval_manifest m = {0};
    unsigned total = n + 2;
    memset(&a, 0, sizeof(a)); memset(&b, 0, sizeof(b));
    a.n = b.n = total; b.arm = 1; a.pad = A_PAD; b.pad = B_PAD;
    a.seed = b.seed = seed; a.period = b.period = period; a.type = b.type = k;
    a.fail_at = b.fail_at = a.bad_view = b.bad_view = total + 1;
    m.module = ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME;
    m.static_scene_confirmed = m.switch_confirmed = true;
    m.start_frame = 2; m.warmup_frames = 1; m.frame_count = n;
    m.roi_count = 4;
    roi(&m.rois[0], "y_flat", 4, 6, k == SMALL ? 4u : 38u, k == SMALL ? 4u : 30u, ISP_EVAL_ROI_PRIMARY);
    roi(&m.rois[1], "y_flat_7", 2, 52, 34, 22, ISP_EVAL_ROI_PRIMARY);
    roi(&m.rois[2], "y_weak_texture", mixed ? 60u : 64u, 8, mixed ? 68u : 26u, 30, ISP_EVAL_ROI_GUARD);
    roi(&m.rois[3], "y_strong_texture", 52, 50, 64, 38, ISP_EVAL_ROI_GUARD);
    if (k == RIB_TINY) {
        m.rois[2].width = 4; m.rois[2].height = 4;
    }
    if (k == RANDOM_MEAN) {
        m.rois[0].width = 8; m.rois[0].height = 8;
        m.rois[1].width = 10; m.rois[1].height = 10;
    }
    if (k >= SHORT_GAIN) {
        roi(&m.rois[0], "y_flat", 4, 4, 42, 40, ISP_EVAL_ROI_PRIMARY);
        roi(&m.rois[1], "y_flat_7", 4, 50, 42, 40, ISP_EVAL_ROI_PRIMARY);
        if (k == SHORT_SMALL_COST) {
            m.rois[1].width = 18;
            m.rois[1].height = 20;
        }
        if (k == SHORT_EIGHT_BLOCKS || k == SHORT_SIX_BLOCKS) {
            m.rois[1].width = k == SHORT_EIGHT_BLOCKS ? 40u : 30u;
            m.rois[1].height = 20;
        }
    }
    return m;
}

static void set_spatial(spatial_case k, isp_eval_manifest *m)
{
    a.spatial = b.spatial = k;
    roi(&m->rois[2], "y_weak_texture", 60, 8, 56, 30, ISP_EVAL_ROI_GUARD);
}

static isp_eval_module_result evaluate(isp_eval_manifest *m)
{
    isp_eval_source sa = {&ops, &a}, sb = {&ops, &b};
    isp_eval_eval_input in = {m, &sa, &sb, {0}};
    isp_eval_module_result r;
    isp_eval_error e;
    isp_eval_status status = isp_eval_eval_luma_nr_multiframe(&in, &r, &e);
    CHECK(status == ISP_EVAL_OK);
    if (status != ISP_EVAL_OK) fprintf(stderr, "%s\n", e.message);
    for (size_t i = 0; i < r.metric_count; ++i) {
        const isp_eval_metric_result *x = &r.metrics[i];
        CHECK(x->valid ? (isfinite(x->a_value) && isfinite(x->b_value) && isfinite(x->b_value - x->a_value)) :
              x->invalid_reason[0] != '\0');
    }
    return r;
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *r, const char *id)
{
    for (size_t i = 0; i < r->metric_count; ++i)
        if (!strcmp(r->metrics[i].id, id)) return &r->metrics[i];
    return NULL;
}

static const isp_eval_metric_result *get(const isp_eval_module_result *r, const char *id)
{
    const isp_eval_metric_result *m = find_metric(r, id);
    if (m) return m;
    CHECK(false);
    return &r->metrics[0];
}

static isp_eval_module_result expect(kind k, unsigned n, unsigned seed, unsigned period, bool mixed,
                                    isp_eval_verdict want, const char *reason)
{
    isp_eval_manifest m = fixture(k, n, seed, period, mixed);
    isp_eval_module_result r = evaluate(&m);
    if (r.verdict != want || (reason && !strstr(r.verdict_reason, reason))) {
        fprintf(stderr, "case %d n=%u seed=%u period=%u got %s (%s) [%s], want %s (%s)\n",
                (int)k, n, seed, period, isp_eval_verdict_name(r.verdict), r.verdict_reason, r.side_effect_note,
                isp_eval_verdict_name(want), reason ? reason : "-");
        ++fails;
    }
    return r;
}

static int dump(const char *tag)
{
    spatial_case sk = SP_N;
    uv_case uk = UV_NONE;
    local_geo_case lg = LG_NONE;
    for (unsigned i = 1; i < UV_COUNT; ++i)
        if (!strcmp(tag, uv_names[i])) uk = (uv_case)i;
    for (unsigned i = 1; i < LG_N; ++i)
        if (!strcmp(tag, local_geo_names[i])) lg = (local_geo_case)i;
    for (unsigned i = 0; i < SP_N; ++i)
        if (!strcmp(tag, spatial_names[i])) sk = (spatial_case)i;
    kind k = !strcmp(tag, "cost") ? MIXED_LOSS : !strcmp(tag, "worse") ? WORSE :
        !strcmp(tag, "refuse") ? REPLAY : !strcmp(tag, "refuse_cost") ? CONTRAST :
        !strcmp(tag, "wrong_frame") ? SHIFTED_NOISE : !strcmp(tag, "weak_cost_bad_flat") ? RIB_FALSE_FLAT :
        !strcmp(tag, "identity") ? SAME : !strcmp(tag, "narrow_cost") ? BAND_ERASE :
        !strcmp(tag, "local_offset_cost") ? LOCAL_TIME_PAIR : !strcmp(tag, "local_history") ? LOCAL_TIME_HISTORY :
        (!strcmp(tag, "short_gain") || !strcmp(tag, "guide8")) ? SHORT_GAIN :
        !strcmp(tag, "guide8_weak") ? SHORT_SIX_BLOCKS :
        !strcmp(tag, "short_reverse") ? SHORT_REVERSE :
        !strcmp(tag, "short_null") ? SHORT_NULL : !strcmp(tag, "short_cost") ? SHORT_COST :
        !strcmp(tag, "short_small_cost") ? SHORT_SMALL_COST : !strcmp(tag, "short_offset") ? SHORT_OFFSET :
        sk != SP_N || uk != UV_NONE || lg != LG_NONE ? SPATIAL_SCOPE : KEEP;
    unsigned scoring = !strncmp(tag, "guide8", 6) ? 8u : k >= SHORT_GAIN && lg == LG_NONE ? 10u : 32u;
    const char *statement = !strcmp(tag, "missing_static") ? "" :
        !strcmp(tag, "no_static") ? "static_scene_confirmed=no\n" : "static_scene_confirmed=yes\n";
    isp_eval_manifest m = fixture(k, scoring, k >= SHORT_GAIN ? 173u : 317u, 11, true);
    if (sk != SP_N) set_spatial(sk, &m);
    if (uk != UV_NONE) {
        set_spatial(SP_FLAT_HIGH, &m);
        a.uv_case_id = b.uv_case_id = uk;
    }
    if (lg != LG_NONE) {
        set_spatial(SP_FLAT_HIGH, &m);
        a.seed = b.seed = 3257;
        a.local_geo = b.local_geo = lg;
        if (lg == LG_SHIFT_OTHER)
            roi(&m.rois[m.roi_count++], "y_weak_texture_9", 128, 8, 28, 28, ISP_EVAL_ROI_GUARD);
    }
    FILE *out[2] = {fopen("off.nv12", "wb"), fopen("on.nv12", "wb")};
    fake *f[2] = {&a, &b};
    FILE *ini = fopen("case.ini", "w");
    bool ok = out[0] && out[1] && ini;
    a.pitch = b.pitch = 6;
    a.direction = b.direction = 2;
    a.contrast = b.contrast = 13;
    a.noise_scale = b.noise_scale = 7;
    b.temporal_offset = -5;
    b.level = 1;
    if (k == LOCAL_TIME_PAIR || k == LOCAL_TIME_HISTORY) {
        bool loss = k == LOCAL_TIME_PAIR;
        a.band_x = b.band_x = 12;
        a.band_y = b.band_y = loss ? 65u : 10u;
        a.band_w = b.band_w = 24; a.band_h = b.band_h = 25;
        b.temporal_offset = -1;
        b.local_loss = loss;
    }
    if (k == BAND_ERASE) {
        a.pitch = b.pitch = 2;
        a.direction = b.direction = 0;
        a.contrast = b.contrast = 4;
        a.band_x = b.band_x = 82; a.band_y = b.band_y = 8;
        a.band_w = b.band_w = 8; a.band_h = b.band_h = 30;
    }
    for (unsigned arm = 0; arm < 2 && ok; ++arm) {
        size_t bytes = (W + f[arm]->pad) * H * 3u / 2u;
        for (unsigned i = 0; i < f[arm]->n; ++i) {
            render(f[arm], i);
            if (fwrite(f[arm]->buffer, 1, bytes, out[arm]) != bytes) { ok = false; break; }
        }
    }
    if (ok) {
        fprintf(ini, "[manifest]\nschema=1\nprovenance=synthetic_selfcheck\ncase_id=luma_y\n"
            "[case]\nmodule=luma_nr_multiframe\n%sscene=synthetic\n"
            "source_id=synthetic\nsource_frames=matched\nexposure_group=fixed\n"
            "arm_a_config=off\narm_b_config=on\nswitch_confirmed=yes\nstart_frame=2\nframe_count=%u\n"
            "warmup_frames=1\n", statement, scoring);
        for (unsigned arm = 0; arm < 2; ++arm)
            fprintf(ini, "[arm_%c]\npath=%s.nv12\nformat=nv12\nwidth=%u\nheight=%u\nframes=%u\n"
                    "stride_y=%u\nstride_uv=%u\nrange=full\nmatrix=bt709\n", arm ? 'b' : 'a', arm ? "on" : "off",
                    (unsigned)W, (unsigned)H, f[arm]->n, W + f[arm]->pad, W + f[arm]->pad);
        for (size_t j = 0; j < m.roi_count; ++j) {
            const isp_eval_roi *q = &m.rois[j];
            fprintf(ini, "[roi.%s]\nx=%lu\ny=%lu\nwidth=%lu\nheight=%lu\nrole=%s\n", q->name,
                    (unsigned long)q->x, (unsigned long)q->y, (unsigned long)q->width, (unsigned long)q->height,
                    q->role == ISP_EVAL_ROI_PRIMARY ? "primary" : "guard");
        }
    }
    for (unsigned arm = 0; arm < 2; ++arm) if (out[arm] && fclose(out[arm])) ok = false;
    if (ini && fclose(ini)) ok = false;
    return ok ? 0 : 1;
}

typedef struct revision_case {
    const char *label;
    kind type;
    unsigned pitch, axis, amplitude, seed;
    int offset, level;
} revision_case;

static const revision_case revision_cases[] = {
    {"rib_keep_short", RIB_KEEP, 2, 0, 8, 671, 0, 0},
    {"rib_keep_oblique", RIB_KEEP, 6, 2, 13, 913, 0, 0},
    {"rib_keep_coarse", RIB_KEEP, 16, 1, 18, 1127, 0, 0},
    {"rib_loss_short", RIB_LOSS, 2, 0, 8, 671, 0, 0},
    {"rib_loss_oblique", RIB_LOSS, 6, 2, 13, 913, 0, 0},
    {"rib_loss_coarse", RIB_LOSS, 16, 1, 18, 1127, 0, 0},
    {"rib_loss_low", RIB_LOSS, 10, 2, 4, 2717, 0, 0},
    {"rib_loss_local", RIB_LOCAL, 6, 2, 13, 1811, 0, 0},
    {"rib_tiny", RIB_TINY, 6, 0, 8, 911, 0, 0},
    {"rib_loss_not_flat", RIB_FALSE_FLAT, 6, 2, 13, 691, 0, 0},
    {"negative_lag1", ANTI_LAG, 6, 2, 8, 2777, 0, 0},
    {"adjacent_mix", ADJACENT_MIX, 6, 2, 8, 2777, 0, 0},
    {"random_means", RANDOM_MEAN, 6, 2, 8, 1297, 0, 0},
    {"exposure_ramp", DRIFT, 6, 2, 8, 1297, 0, 0},
    {"shift_m1", SHIFTED_NOISE, 6, 2, 4, 2297, -1, 1},
    {"shift_p1", SHIFTED_NOISE, 6, 2, 7, 1597, 1, -1},
    {"shift_m2", SHIFTED_NOISE, 6, 2, 7, 4021, -2, 0},
    {"shift_p2", SHIFTED_NOISE, 6, 2, 16, 3733, 2, -1},
    {"shift_m5", SHIFTED_NOISE, 6, 2, 16, 2371, -5, 0},
    {"shift_p5", SHIFTED_NOISE, 6, 2, 4, 4217, 5, 1},
    {"shift_m9", SHIFTED_NOISE, 6, 2, 7, 6983, -9, -1},
    {"shift_p9", SHIFTED_NOISE, 6, 2, 16, 7349, 9, 0},
    {"shared_aligned", SHIFTED_NOISE, 6, 2, 7, 3151, 0, 0},
    {"independent_aligned", KEEP, 6, 2, 8, 3083, 0, 0},
    {"identity", SAME, 6, 2, 8, 3083, 0, 0},
    {"reverse", WORSE, 6, 2, 8, 3083, 0, 0},
    {"frozen", FROZEN, 6, 2, 8, 1871, 0, 0},
    {"cycle", REPLAY, 6, 2, 8, 1871, 0, 0},
};

static isp_eval_module_result revision_eval(const revision_case *c, unsigned n)
{
    isp_eval_manifest m = fixture(c->type, n, c->seed, 5, true);
    a.pitch = b.pitch = c->pitch;
    a.direction = b.direction = c->axis;
    a.contrast = b.contrast = c->amplitude;
    a.noise_scale = b.noise_scale = c->amplitude;
    b.temporal_offset = c->offset; b.level = c->level;
    return evaluate(&m);
}

static int revision_matrix(void)
{
    static const unsigned frames[] = {8,16,24,32,64};
    puts("case,n,seed,verdict,side,reason,weak_valid,weak_a,weak_b,target_valid,target_a,target_b,note");
    for (size_t i = 0; i < sizeof revision_cases / sizeof revision_cases[0]; ++i)
        for (size_t j = 0; j < sizeof frames / sizeof frames[0]; ++j) {
            const revision_case *c = &revision_cases[i];
            isp_eval_module_result r = revision_eval(c, frames[j]);
            const isp_eval_metric_result *w = get(&r, "weak_y_detail"), *t = get(&r, "luma_temporal_noise");
            printf("%s,%u,%u,%s,%s,%s,%d,%.8g,%.8g,%d,%.8g,%.8g,\"%s\"\n", c->label, frames[j], c->seed,
                   isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status), r.verdict_reason,
                   (int)w->valid,w->a_value,w->b_value,(int)t->valid,t->a_value,t->b_value,r.side_effect_note);
        }
    return fails ? 1 : 0;
}

typedef struct band_case {
    unsigned width, height, x, y, pitch, axis, amplitude, seed;
} band_case;

static const band_case bands[] = {
    {8, 30, 82,  8, 2, 0, 4, 1823}, {8, 30, 90,  8, 6, 1, 5, 7177},
    {8, 24, 80, 12, 6, 2, 5, 8111}, {6, 30, 84,  8, 2, 1, 5, 2239},
    {10,30, 90,  8, 8, 2, 6, 4081}, {14,14, 66, 22, 6, 0, 6, 6037},
    {30, 8, 64, 18, 2, 0, 5, 1021}, {30, 6, 96, 22, 6, 1, 6, 8819},
    {4, 26, 84, 10, 2, 2, 5, 5227}, {8,  8, 80, 12, 2, 2, 4, 5229},
};

static isp_eval_module_result band_eval(const band_case *c, kind k, unsigned n)
{
    isp_eval_manifest m = fixture(k, n, c->seed, 0, true);
    a.pitch = b.pitch = c->pitch;
    a.direction = b.direction = c->axis;
    a.contrast = b.contrast = c->amplitude;
    a.band_x = b.band_x = c->x; a.band_y = b.band_y = c->y;
    a.band_w = b.band_w = c->width; a.band_h = b.band_h = c->height;
    return evaluate(&m);
}

static int band_matrix(void)
{
    static const unsigned frames[] = {16, 24, 32, 64};
    const char *const names[] = {"keep", "erase", "one_group", "edge_shift"};
    puts("case,n,w,h,x,y,pitch,axis,amplitude,mode,verdict,side,weak_ok,weak_a,weak_b,support,note");
    for (size_t i = 0; i < sizeof bands / sizeof bands[0]; ++i)
        for (size_t j = 0; j < sizeof frames / sizeof frames[0]; ++j)
            for (unsigned k = 0; k < 4; ++k) {
                const band_case *c = &bands[i];
                isp_eval_module_result r = band_eval(c, (kind)(BAND_KEEP + k), frames[j]);
                const isp_eval_metric_result *w = get(&r, "weak_y_detail"), *s = get(&r, "y_weak_coefficients");
                printf("%u,%u,%u,%u,%u,%u,%u,%u,%u,%s,%s,%s,%d,%.8g,%.8g,%.0f,\"%s\"\n",
                       (unsigned)i, frames[j], c->width,c->height,c->x,c->y,c->pitch,c->axis,c->amplitude,names[k],
                       isp_eval_verdict_name(r.verdict),isp_eval_side_effect_name(r.side_effect_status),(int)w->valid,
                       w->a_value,w->b_value,s->a_value,r.side_effect_note);
            }
    return fails ? 1 : 0;
}

static void band_regression(void)
{
    isp_eval_module_result point = band_eval(&bands[0], BAND_POINT, 64);
    if (point.verdict != ISP_EVAL_VERDICT_IMPROVED)
        fprintf(stderr, "point control: %s / %s\n", point.verdict_reason, point.side_effect_note);
    CHECK(point.verdict == ISP_EVAL_VERDICT_IMPROVED && point.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    for (size_t i = 0; i < sizeof bands / sizeof bands[0]; ++i) {
        const band_case *c = &bands[i];
        for (unsigned mode = BAND_KEEP; mode <= BAND_EDGE_SHIFT; ++mode) {
            isp_eval_module_result r = band_eval(c, (kind)mode, 64);
            if (mode == BAND_TRANSIENT) {
                CHECK(r.side_effect_status != ISP_EVAL_SIDE_EFFECT_COST);
                CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED || r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                continue;
            }
            CHECK(get(&r, "weak_y_detail")->valid);
            if (mode == BAND_ERASE) {
                CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
                CHECK(strstr(r.side_effect_note, "y_weak_texture@") != NULL);
                CHECK(strstr(r.side_effect_note, "stable_detail_loss") != NULL);
                CHECK(get(&r, "y_weak_coefficients")->a_value >= 64);
            } else CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
        }
    }
}

static int short_matrix(void)
{
    static const unsigned lengths[] = {4,6,7,8,10,12,15,16,24};
    static const unsigned seeds[] = {173, 2767, 5701, 8819};
    static const char *const names[] = {"gain","reverse","identity","independent_null","near_margin",
        "texture_cost","small_cost","row_corr","block_corr","phase_corr","mix","trend","variance_envelope","floor",
        "few_active","replay","offset","motion","anti_lag","eight_blocks","six_blocks","delayed_mix"};
    puts("case,n,seed,verdict,side,reason,target_valid,guard_valid,raw_a,raw_b,note");
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
        for (size_t j = 0; j < sizeof lengths / sizeof lengths[0]; ++j)
            for (size_t k = 0; k < sizeof seeds / sizeof seeds[0]; ++k) {
                isp_eval_manifest m = fixture((kind)(SHORT_GAIN + i), lengths[j], seeds[k], 0, true);
                if (SHORT_GAIN + i == SHORT_OFFSET) b.temporal_offset = k % 2 == 0 ? 1 : -4;
                isp_eval_module_result r = evaluate(&m);
                const isp_eval_metric_result *t = get(&r, "luma_temporal_noise"), *w = get(&r, "weak_y_detail");
                const isp_eval_metric_result *raw = find_metric(&r, "y_window_temporal_rms");
                if (!raw) raw = t; /* Baseline d74ed0d did not have a separate raw diagnostic. */
                printf("%s,%u,%u,%s,%s,%s,%d,%d,%.8g,%.8g,\"%s\"\n", names[i], lengths[j], seeds[k],
                       isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status),r.verdict_reason,
                       (int)t->valid,(int)w->valid,raw->a_value,raw->b_value,r.side_effect_note);
            }
    return fails ? 1 : 0;
}

typedef struct timing_case {
    const char *label;
    kind type;
    unsigned x, y, w, h;
    int offset;
    bool loss;
} timing_case;

static const timing_case timing_cases[] = {
    {"pair_top_left",     LOCAL_TIME_PAIR,     4,  4, 22, 20, +1, false},
    {"pair_top_right",    LOCAL_TIME_PAIR,    22,  8, 24, 22, -1, false},
    {"pair_center",       LOCAL_TIME_PAIR,    13, 10, 22, 25, +1, false},
    {"pair_second_cost",  LOCAL_TIME_PAIR,    12, 65, 24, 25, -1, true},
    {"pair_short_far",    LOCAL_TIME_PAIR,     4, 58, 23, 23, +2, false},
    {"pair_small",        LOCAL_TIME_PAIR,     7,  9,  8,  8, -1, false},
    {"pair_one_fold",     LOCAL_TIME_SPLIT,    4,  4, 22, 20, +1, false},
    {"history_corner",    LOCAL_TIME_HISTORY,  4,  4, 22, 20,  0, false},
    {"history_center",    LOCAL_TIME_HISTORY, 11, 11, 24, 24,  0, false},
    {"history_lower_cost",LOCAL_TIME_HISTORY, 20, 66, 24, 24,  0, true},
    {"history_small",     LOCAL_TIME_HISTORY,  7,  9,  8,  8,  0, false},
    {"weak_history",      LOCAL_TIME_WEAK,     6, 12, 24, 22,  0, false},
    {"ordinary",          LOCAL_TIME_CONTROL,  6, 12, 24, 22,  0, false},
    {"reverse",           LOCAL_TIME_REVERSE,  6, 12, 24, 22,  0, false},
};

static isp_eval_module_result timing_eval(const timing_case *c, unsigned n, unsigned seed)
{
    isp_eval_manifest m = fixture(c->type, n, seed, 0, true);
    a.band_x = b.band_x = c->x; a.band_y = b.band_y = c->y;
    a.band_w = b.band_w = c->w; a.band_h = b.band_h = c->h;
    b.temporal_offset = c->offset; b.local_loss = c->loss;
    return evaluate(&m);
}

static int timing_matrix(void)
{
    static const unsigned lengths[] = {7,8,10,12,15,16,24,32,64};
    static const unsigned seeds[] = {167, 1117, 6029, 7237};
    puts("case,n,seed,verdict,side,reason,target_valid,guard_valid,raw_a,raw_b,note");
    for (size_t i = 0; i < sizeof timing_cases / sizeof timing_cases[0]; ++i)
        for (size_t j = 0; j < sizeof lengths / sizeof lengths[0]; ++j)
            for (size_t k = 0; k < sizeof seeds / sizeof seeds[0]; ++k) {
                isp_eval_module_result r = timing_eval(&timing_cases[i], lengths[j], seeds[k]);
                const isp_eval_metric_result *t = get(&r, "luma_temporal_noise"), *w = get(&r, "weak_y_detail");
                const isp_eval_metric_result *raw = get(&r, "y_window_temporal_rms");
                printf("%s,%u,%u,%s,%s,%s,%d,%d,%.8g,%.8g,\"%s\"\n", timing_cases[i].label, lengths[j], seeds[k],
                       isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status),r.verdict_reason,
                       (int)t->valid,(int)w->valid,raw->a_value,raw->b_value,r.side_effect_note);
            }
    return fails ? 1 : 0;
}

static void timing_regression(void)
{
    static const struct {
        unsigned index, n;
        isp_eval_verdict verdict;
        const char *reason;
        bool cost;
    } controls[] = {
        {0,  8, ISP_EVAL_VERDICT_UNVERIFIED, "local_cross_arm_temporal_offset:lag=-1:y_flat:", false},
        {1, 24, ISP_EVAL_VERDICT_UNVERIFIED, "local_cross_arm_temporal_offset:lag=+1:y_flat:", false},
        {3,  8, ISP_EVAL_VERDICT_UNVERIFIED, "local_cross_arm_temporal_offset:lag=+1:y_flat_7:", true},
        {4,  7, ISP_EVAL_VERDICT_UNVERIFIED, "local_cross_arm_temporal_offset:lag=-2:y_flat_7:", false},
        {5,  8, ISP_EVAL_VERDICT_IMPROVED, NULL, false},
        {6, 16, ISP_EVAL_VERDICT_IMPROVED, NULL, false},
        {7,  8, ISP_EVAL_VERDICT_UNVERIFIED, "local_luma_temporal_dependence:arm_b:lag=1:y_flat:", false},
        {9, 10, ISP_EVAL_VERDICT_UNVERIFIED, "local_luma_temporal_dependence:arm_b:lag=1:y_flat_7:", true},
        {11, 8, ISP_EVAL_VERDICT_IMPROVED, NULL, false},
        {12,32, ISP_EVAL_VERDICT_IMPROVED, NULL, false},
        {13, 8, ISP_EVAL_VERDICT_WORSE, NULL, false},
        {13,24, ISP_EVAL_VERDICT_WORSE, NULL, false},
    };
    for (size_t i = 0; i < sizeof controls / sizeof controls[0]; ++i) {
        isp_eval_module_result r = timing_eval(&timing_cases[controls[i].index], controls[i].n, 167);
        const isp_eval_metric_result *t = get(&r, "luma_temporal_noise"), *w = get(&r, "weak_y_detail");
        CHECK(r.verdict == controls[i].verdict);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == controls[i].cost);
        CHECK(t->valid == (controls[i].reason == NULL));
        CHECK(get(&r, "y_window_temporal_rms")->valid && w->valid);
        if (controls[i].reason)
            CHECK(strstr(r.verdict_reason, controls[i].reason) != NULL);
        if (controls[i].cost)
            CHECK(w->b_value < w->a_value && strstr(r.side_effect_note, "measured:y_weak_texture@") != NULL);
    }
}

static void short_regression(void)
{
    static const struct {
        kind type;
        unsigned frames;
        isp_eval_verdict verdict;
        const char *reason;
        bool valid, cost;
    } controls[] = {
        {SHORT_GAIN,       6, ISP_EVAL_VERDICT_UNVERIFIED, "two_three_pair_folds", false, false},
        {SHORT_GAIN,       7, ISP_EVAL_VERDICT_IMPROVED, NULL, true, false},
        {SHORT_REVERSE,   10, ISP_EVAL_VERDICT_WORSE, NULL, true, false},
        {SHORT_SAME,       8, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE, NULL, true, false},
        {SHORT_NULL,      10, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE, NULL, true, false},
        {SHORT_WEAK_EFFECT,12, ISP_EVAL_VERDICT_UNVERIFIED, "short_sequence", false, false},
        {SHORT_COST,      10, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, NULL, true, true},
        {SHORT_SMALL_COST,10, ISP_EVAL_VERDICT_UNVERIFIED, "separated_spatial_support:y_flat_7", false, true},
        {SHORT_ROW,       10, ISP_EVAL_VERDICT_UNVERIFIED, "spatial_dependence", false, false},
        {SHORT_BLOCK,     10, ISP_EVAL_VERDICT_UNVERIFIED, "spatial_dependence", false, false},
        {SHORT_PHASE,     10, ISP_EVAL_VERDICT_UNVERIFIED, "spatial_dependence", false, false},
        {SHORT_MIX,        7, ISP_EVAL_VERDICT_UNVERIFIED, "temporal_dependence", false, false},
        {SHORT_ANTI,       7, ISP_EVAL_VERDICT_UNVERIFIED, "temporal_dependence", false, false},
        {SHORT_DRIFT,     10, ISP_EVAL_VERDICT_UNVERIFIED, "luma_drift", false, true},
        {SHORT_ENVELOPE,  10, ISP_EVAL_VERDICT_UNVERIFIED, "split_or_window_disagreement", false, false},
        {SHORT_FLOOR,     10, ISP_EVAL_VERDICT_UNVERIFIED, "quantization_or_noise_floor", false, false},
        {SHORT_FEW_ACTIVE,10, ISP_EVAL_VERDICT_UNVERIFIED, "short_sequence", false, false},
        {SHORT_REPLAY_ADV,10, ISP_EVAL_VERDICT_UNVERIFIED, "repeated_roi", false, false},
        {SHORT_OFFSET,     7, ISP_EVAL_VERDICT_UNVERIFIED, "cross_arm_temporal_offset:lag=+4", false, false},
        {SHORT_SHIFT,     10, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift", false, false},
        {SHORT_EIGHT_BLOCKS,10, ISP_EVAL_VERDICT_IMPROVED, NULL, true, false},
        {SHORT_SIX_BLOCKS,10, ISP_EVAL_VERDICT_UNVERIFIED, "separated_spatial_support:y_flat_7", false, false},
        {SHORT_DELAYED_MIX,10, ISP_EVAL_VERDICT_UNVERIFIED, "temporal_dependence", false, false},
        {SHORT_GAIN,      16, ISP_EVAL_VERDICT_IMPROVED, NULL, true, false},
    };
    size_t i;
    for (i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        isp_eval_manifest m = fixture(controls[i].type, controls[i].frames, 173, 0, true);
        isp_eval_module_result r;
        b.temporal_offset = -4;
        r = evaluate(&m);
        if (r.verdict != controls[i].verdict || (controls[i].reason && !strstr(r.verdict_reason, controls[i].reason))) {
            fprintf(stderr, "short case %u (%u): %s [%s]\n", (unsigned)i, controls[i].frames, r.verdict_reason,
                    r.side_effect_note);
            ++fails;
        }
        CHECK(get(&r, "luma_temporal_noise")->valid == controls[i].valid);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == controls[i].cost);
        CHECK(get(&r, "y_window_temporal_rms")->valid);
        if (controls[i].type == SHORT_SMALL_COST) CHECK(get(&r, "weak_y_detail")->valid);
        if (controls[i].valid && controls[i].frames < 16)
            CHECK(strstr(r.side_effect_note, "two_folds:min_blocks=") != NULL);
    }
}

static void revision_regression(void)
{
    for (size_t i = 0; i < sizeof revision_cases / sizeof revision_cases[0]; ++i) {
        const revision_case *c = &revision_cases[i];
        isp_eval_module_result r = revision_eval(c, 64);
        const isp_eval_metric_result *w = get(&r, "weak_y_detail"), *t = get(&r, "luma_temporal_noise");
        switch (c->type) {
        case RIB_KEEP: case ANTI_LAG: case RANDOM_MEAN: case KEEP:
            CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED && w->valid && t->valid);
            if (c->type == ANTI_LAG) CHECK(get(&r, "y_lag_departure")->b_value > 1);
            break;
        case RIB_LOSS: case RIB_LOCAL:
            CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST && w->valid && w->b_value < w->a_value);
            CHECK(strstr(r.side_effect_note, "y_weak_texture@") != NULL);
            break;
        case RIB_TINY:
            CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && t->valid && !w->valid);
            break;
        case RIB_FALSE_FLAT:
            CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && !t->valid && w->valid);
            CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST && strstr(r.side_effect_note, "stable_detail_loss"));
            CHECK(get(&r, "y_window_temporal_rms")->valid);
            break;
        case ADJACENT_MIX: case FROZEN: case REPLAY: case DRIFT:
            CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && !t->valid);
            CHECK(get(&r, "y_window_temporal_rms")->valid);
            break;
        case SHIFTED_NOISE:
            if (!c->offset) {
                CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED && t->valid);
                CHECK(strstr(r.side_effect_note, " zero=0.") != NULL);
                CHECK(get(&r, "y_cross_arm_correlation")->valid);
            } else {
                static const unsigned sizes[] = {16, 24, 32, 64};
                for (size_t j = 0; j < sizeof sizes / sizeof sizes[0]; ++j) {
                    const isp_eval_metric_result *lag;
                    r = revision_eval(c, sizes[j]);
                    lag = get(&r, "y_cross_arm_peak_lag");
                    CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
                    CHECK(strstr(r.verdict_reason, "cross_arm_temporal_offset") != NULL);
                    CHECK(lag->valid && lag->a_value == -c->offset && lag->a_value == lag->b_value);
                    CHECK(!get(&r, "luma_temporal_noise")->valid && get(&r, "y_window_temporal_rms")->valid);
                }
            }
            break;
        case SAME:
            CHECK(r.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
            for (size_t j = 0; j < r.metric_count; ++j)
                CHECK(!r.metrics[j].valid || isp_eval_metric_delta(&r.metrics[j]) == 0.0);
            break;
        case WORSE:
            CHECK(r.verdict == ISP_EVAL_VERDICT_WORSE && t->valid);
            break;
        default:
            CHECK(false);
        }
    }
}

static int spatial_matrix(void)
{
    static const unsigned ns[] = {8, 16, 32, 64}, seeds[] = {257, 1362, 3255, 8004};
    puts("case,n,seed,verdict,side,target,weak,strong,eligible,reason,note");
    for (unsigned k = 0; k < SP_N; ++k)
        for (size_t i = 0; i < sizeof ns / sizeof ns[0]; ++i)
            for (size_t j = 0; j < sizeof seeds / sizeof seeds[0]; ++j) {
                isp_eval_manifest m = fixture(SPATIAL_SCOPE, ns[i], seeds[j], 0, true);
                set_spatial((spatial_case)k, &m);
                isp_eval_module_result r = evaluate(&m);
                printf("%s,%u,%u,%s,%s,%d,%d,%d,%.0f,%s,\"%s\"\n", spatial_names[k], ns[i], seeds[j],
                       isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status),
                       get(&r, "luma_temporal_noise")->valid, get(&r, "weak_y_detail")->valid,
                       get(&r, "strong_y_detail")->valid, get(&r, "y_flat_pixels_eligible")->a_value,
                       r.verdict_reason, r.side_effect_note);
            }
    return fails ? 1 : 0;
}

static int uv_matrix(void)
{
    static const unsigned ns[] = {8, 16, 32, 64}, seeds[] = {257, 1362, 3255, 8004};
    puts("case,n,seed,verdict,side,target,weak,strong,reason,note");
    for (unsigned k = 1; k < UV_COUNT; ++k)
        for (size_t i = 0; i < sizeof ns / sizeof ns[0]; ++i)
            for (size_t j = 0; j < sizeof seeds / sizeof seeds[0]; ++j) {
                isp_eval_manifest m = fixture(SPATIAL_SCOPE, ns[i], seeds[j], 0, true);
                set_spatial(SP_FLAT_HIGH, &m);
                a.uv_case_id = b.uv_case_id = (uv_case)k;
                isp_eval_module_result r = evaluate(&m);
                printf("%s,%u,%u,%s,%s,%d,%d,%d,%s,\"%s\"\n", uv_names[k], ns[i], seeds[j],
                       isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status),
                       get(&r, "luma_temporal_noise")->valid, get(&r, "weak_y_detail")->valid,
                       get(&r, "strong_y_detail")->valid, r.verdict_reason, r.side_effect_note);
            }
    return fails ? 1 : 0;
}

static int local_geo_matrix(void)
{
    static const unsigned ns[] = {8, 16, 32, 64}, seeds[] = {259, 1364, 3257, 8006};
    puts("case,n,seed,verdict,side,target,weak,strong,reason,note");
    for (unsigned k = 1; k < LG_N; ++k)
        for (size_t i = 0; i < sizeof ns / sizeof ns[0]; ++i)
            for (size_t j = 0; j < sizeof seeds / sizeof seeds[0]; ++j) {
                isp_eval_manifest m = fixture(SPATIAL_SCOPE, ns[i], seeds[j], 0, true);
                set_spatial(SP_FLAT_HIGH, &m);
                a.local_geo = b.local_geo = (local_geo_case)k;
                if (k == LG_SHIFT_OTHER) {
                    roi(&m.rois[m.roi_count++], "y_weak_texture_9", 128, 8, 28, 28, ISP_EVAL_ROI_GUARD);
                }
                isp_eval_module_result r = evaluate(&m);
                printf("%s,%u,%u,%s,%s,%d,%d,%d,%s,\"%s\"\n", local_geo_names[k], ns[i], seeds[j],
                       isp_eval_verdict_name(r.verdict), isp_eval_side_effect_name(r.side_effect_status),
                       get(&r, "luma_temporal_noise")->valid, get(&r, "weak_y_detail")->valid,
                       get(&r, "strong_y_detail")->valid, r.verdict_reason, r.side_effect_note);
            }
    return fails ? 1 : 0;
}

static void local_geo_regression(void)
{
    for (unsigned k = 1; k <= LG_WHOLE; ++k) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, 32, 3257, 0, true);
        bool shift = k == LG_SHIFT || k == LG_SHIFT_LOSS || k == LG_SHIFT_OTHER || k == LG_WHOLE;
        bool cost = k == LG_LOSS || k == LG_SHIFT_LOSS || k == LG_SHIFT_OTHER;
        set_spatial(SP_FLAT_HIGH, &m);
        a.local_geo = b.local_geo = (local_geo_case)k;
        if (k == LG_SHIFT_OTHER)
            roi(&m.rois[m.roi_count++], "y_weak_texture_9", 128, 8, 28, 28, ISP_EVAL_ROI_GUARD);
        isp_eval_module_result r = evaluate(&m);
        CHECK(r.verdict == (shift ? ISP_EVAL_VERDICT_UNVERIFIED :
                            (cost ? ISP_EVAL_VERDICT_IMPROVED_WITH_COST : ISP_EVAL_VERDICT_IMPROVED)));
        CHECK(get(&r, "luma_temporal_noise")->valid == !shift);
        CHECK(get(&r, "y_window_temporal_rms")->valid);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == cost);
        if (shift) CHECK(strstr(r.verdict_reason, "luma_alignment_shift:y_weak_texture:local_guard") != NULL);
        if (cost) {
            const isp_eval_metric_result *w = get(&r, "weak_y_detail");
            CHECK(w->valid && w->b_value < w->a_value);
            CHECK(strstr(r.side_effect_note, k == LG_SHIFT_OTHER ? "measured:y_weak_texture_9@" :
                         "measured:y_weak_texture@") != NULL);
        }
    }
}

static void compact_geometry_regression(void)
{
    isp_eval_module_result crop_move = {0};
    for (unsigned n = 8; n <= 32; n *= 4) for (unsigned k = LG_SLIVER; k < LG_N; ++k) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, n, 3257, 0, true);
        bool loss = k == LG_SLIVER_LOSS || k == LG_DOT_LOSS, mixed = k == LG_DOT_MIX;
        bool crop = k == LG_CROP || k == LG_CROP_ERASE;
        set_spatial(SP_FLAT_HIGH, &m);
        a.local_geo = b.local_geo = (local_geo_case)k;
        isp_eval_module_result r = evaluate(&m);
        CHECK(r.verdict == (loss ? ISP_EVAL_VERDICT_IMPROVED_WITH_COST : ISP_EVAL_VERDICT_UNVERIFIED));
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == (loss || mixed));
        CHECK(get(&r, "y_window_temporal_rms")->valid);
        CHECK(get(&r, "luma_temporal_noise")->valid == (loss || crop));
        if (loss || mixed) {
            CHECK(get(&r, "weak_y_detail")->valid);
            CHECK(strstr(r.side_effect_note, "stable_detail_loss") != NULL);
        } else if (crop) {
            CHECK(!get(&r, "weak_y_detail")->valid);
            CHECK(strstr(r.verdict_reason, "guard_local_alignment_unverified:y_weak_texture") != NULL);
            CHECK(strstr(r.side_effect_note, "detail_difference_not_comparable") != NULL);
            if (k == LG_CROP) crop_move = r;
            else {
                CHECK(r.metric_count == crop_move.metric_count);
                CHECK(!strcmp(r.verdict_reason, crop_move.verdict_reason));
                CHECK(!strcmp(r.side_effect_note, crop_move.side_effect_note));
                for (size_t j = 0; j < r.metric_count && j < crop_move.metric_count; ++j) {
                    CHECK(r.metrics[j].valid == crop_move.metrics[j].valid);
                    if (r.metrics[j].valid)
                        CHECK(r.metrics[j].a_value == crop_move.metrics[j].a_value &&
                              r.metrics[j].b_value == crop_move.metrics[j].b_value);
                }
            }
        } else if (k == LG_RAMP) CHECK(strstr(r.verdict_reason, "stable_structure_in_flat:y_flat") != NULL);
        else CHECK(strstr(r.verdict_reason, "luma_alignment_shift:y_weak_texture:local_guard@") != NULL);
    }
}

static void uv_regression(void)
{
    static const struct {
        uv_case k;
        unsigned n;
        isp_eval_verdict verdict;
        const char *reason;
        bool cost, weak, tone;
    } cases[] = {
        {UV_NOISE, 8, ISP_EVAL_VERDICT_IMPROVED, "target_improved", false, true, false},
        {UV_PULSE, 8, ISP_EVAL_VERDICT_IMPROVED, "target_improved", false, true, false},
        {UV_PULSE_LOSS, 32, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, "target_improved", true, true, false},
        {UV_COMMON_MOVE, 8, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_temporal_motion", false, false, false},
        {UV_COMMON_PULSE, 32, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_temporal_motion", false, false, false},
        {UV_A_PULSE, 32, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_alignment_shift", false, false, false},
        {UV_B_MOVE, 8, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_alignment_shift", false, false, false},
        {UV_COMMON_Y, 8, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift", false, false, false},
        {TONE_GEOM, 32, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift", false, true, false},
        {TONE_GEOM_LOSS, 32, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift", true, true, false},
        {TONE_GEOM_TONE, 32, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift", true, true, true},
        {TONE_TRUE, 8, ISP_EVAL_VERDICT_UNVERIFIED, "luma_level_or_contrast_change", true, true, true},
        {TONE_RAMP, 32, ISP_EVAL_VERDICT_UNVERIFIED, "luma_drift", true, true, true},
        {UV_UNKNOWN, 32, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_alignment_shift", false, false, false}
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, cases[i].n, 257, 0, true);
        set_spatial(SP_FLAT_HIGH, &m);
        a.uv_case_id = b.uv_case_id = cases[i].k;
        isp_eval_module_result r = evaluate(&m);
        CHECK(r.verdict == cases[i].verdict);
        CHECK(strstr(r.verdict_reason, cases[i].reason) != NULL);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == cases[i].cost);
        CHECK(get(&r, "weak_y_detail")->valid == cases[i].weak);
        CHECK((strstr(r.side_effect_note, "y_level_or_contrast_cost") != NULL) == cases[i].tone);
        CHECK(get(&r, "y_window_temporal_rms")->valid && get(&r, "y_anchor_mean")->valid);
        if (cases[i].k == TONE_GEOM) {
            const isp_eval_metric_result *raw = get(&r, "y_anchor_mean");
            CHECK(fabs(raw->b_value - raw->a_value) > 2.0 && !get(&r, "luma_temporal_noise")->valid);
        }
    }
}

static void uv_cost_regression(void)
{
    for (unsigned k = UV_EDGE; k < UV_COUNT; ++k) for (unsigned n = 8; n <= 32; n *= 4) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, n, 257, 0, true);
        bool cast = k == UV_CAST || k == UV_EDGE_CAST;
        bool y_loss = k == UV_EDGE_Y_LOSS;
        set_spatial(SP_FLAT_HIGH, &m);
        a.uv_case_id = b.uv_case_id = (uv_case)k;
        isp_eval_module_result r = evaluate(&m);
        CHECK(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK(strstr(r.verdict_reason, k <= UV_EDGE_CAST ? "chroma_alignment_shift:y_strong_texture" :
                     "chroma_level_change_or_drift:y_flat") != NULL);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == (cast || y_loss));
        CHECK((strstr(r.side_effect_note, "uv_level_cost:y_flat;") != NULL) == cast);
        CHECK(strstr(r.side_effect_note, "uv_level_cost:y_strong_texture") == NULL);
        CHECK((strstr(r.side_effect_note, "stable_detail_loss") != NULL) == y_loss);
        CHECK(!get(&r, "luma_temporal_noise")->valid);
        CHECK(get(&r, "y_window_temporal_rms")->valid && get(&r, "weak_y_detail")->valid);
    }
}

static void spatial_regression(void)
{
    static const struct {
        spatial_case k;
        unsigned n;
        isp_eval_verdict verdict;
        bool cost, weak, strong;
        const char *reason;
    } cases[] = {
        {SP_FLAT_HIGH, 8, ISP_EVAL_VERDICT_IMPROVED, false, true, true, NULL},
        {SP_FLAT_HIGH, 32, ISP_EVAL_VERDICT_IMPROVED, false, true, true, NULL},
        {SP_RAMP_X, 8, ISP_EVAL_VERDICT_UNVERIFIED, true, true, true, "stable_structure_in_flat:y_flat"},
        {SP_PERIOD, 32, ISP_EVAL_VERDICT_UNVERIFIED, true, true, true, "stable_structure_in_flat:y_flat"},
        {SP_PATCH, 32, ISP_EVAL_VERDICT_UNVERIFIED, true, true, true, "stable_structure_in_flat:y_flat"},
        {SP_SINGLE, 32, ISP_EVAL_VERDICT_IMPROVED, false, true, true, NULL},
        {SP_B_ONLY, 32, ISP_EVAL_VERDICT_UNVERIFIED, false, true, true, "stable_structure_in_flat:y_flat"},
        {SP_EXPOSURE, 32, ISP_EVAL_VERDICT_UNVERIFIED, true, true, true, "luma_level_or_contrast_change"},
        {SP_OTHER_SHIFT_KEEP, 8, ISP_EVAL_VERDICT_UNVERIFIED, false, true, false, "luma_alignment_shift:y_strong_texture"},
        {SP_OTHER_SHIFT_LOSS, 32, ISP_EVAL_VERDICT_UNVERIFIED, true, true, false, "luma_alignment_shift:y_strong_texture"},
        {SP_OTHER_SHIFT_PATCH, 8, ISP_EVAL_VERDICT_UNVERIFIED, false, false, false, "luma_alignment_shift:y_strong_texture"},
        {SP_OTHER_SHIFT_PATCH, 32, ISP_EVAL_VERDICT_UNVERIFIED, true, true, false, "luma_alignment_shift:y_strong_texture"},
        {SP_OTHER_SHIFT_ERASE, 32, ISP_EVAL_VERDICT_UNVERIFIED, false, false, false, "luma_alignment_shift:y_strong_texture"},
        {SP_WEAK_SHIFT, 32, ISP_EVAL_VERDICT_UNVERIFIED, false, false, true, "luma_alignment_shift:y_weak_texture"},
        {SP_WEAK_SHIFT_TWO, 8, ISP_EVAL_VERDICT_UNVERIFIED, false, false, true, "luma_alignment_shift:y_weak_texture"},
        {SP_BOTH_SHIFT, 32, ISP_EVAL_VERDICT_UNVERIFIED, false, false, false, "luma_alignment_shift:y_weak_texture"},
        {SP_ERASE, 32, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, true, true, true, NULL},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, cases[i].n, 257, 0, true);
        set_spatial(cases[i].k, &m);
        isp_eval_module_result r = evaluate(&m);
        CHECK(r.verdict == cases[i].verdict);
        CHECK((r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST) == cases[i].cost);
        CHECK(get(&r, "luma_temporal_noise")->valid == (cases[i].reason == NULL));
        CHECK(get(&r, "weak_y_detail")->valid == cases[i].weak);
        CHECK(get(&r, "strong_y_detail")->valid == cases[i].strong);
        CHECK(get(&r, "y_window_temporal_rms")->valid);
        if (cases[i].reason && !strstr(r.verdict_reason, cases[i].reason)) {
            fprintf(stderr, "%s: got %s, expected %s\n", spatial_names[cases[i].k], r.verdict_reason, cases[i].reason);
            ++fails;
        }
        if (cases[i].reason && strstr(cases[i].reason, "stable_structure_in_flat"))
            CHECK(get(&r, "y_flat_pixels_eligible")->a_value == 1680);
    }
    /* The NV12 cells inside all declared ROIs are identical across these
     * two evaluations, but the second B's outside UV varies in space/time. */
    for (unsigned n = 8; n <= 32; n *= 4) {
        isp_eval_manifest m = fixture(SPATIAL_SCOPE, n, 257, 0, true);
        set_spatial(SP_FLAT_HIGH, &m);
        a.uv_scope = b.uv_scope = 1;
        isp_eval_module_result inside = evaluate(&m);
        b.uv_scope = 2;
        isp_eval_module_result changed = evaluate(&m);
        CHECK(inside.verdict == ISP_EVAL_VERDICT_IMPROVED && changed.verdict == inside.verdict);
        CHECK(changed.side_effect_status == inside.side_effect_status);
        CHECK(!strcmp(changed.verdict_reason, inside.verdict_reason));
        CHECK(!strcmp(changed.side_effect_note, inside.side_effect_note));
        for (size_t i = 0; i < inside.metric_count; ++i) {
            CHECK(inside.metrics[i].valid == changed.metrics[i].valid);
            if (inside.metrics[i].valid)
                CHECK(inside.metrics[i].a_value == changed.metrics[i].a_value &&
                      inside.metrics[i].b_value == changed.metrics[i].b_value);
        }
    }
}

int main(int argc, char **argv)
{
    isp_eval_module_result r;
    isp_eval_manifest m;
    if (argc == 3 && !strcmp(argv[1], "dump")) return dump(argv[2]);
    if (argc == 2 && !strcmp(argv[1], "revision-matrix")) return revision_matrix();
    if (argc == 2 && !strcmp(argv[1], "band-matrix")) return band_matrix();
    if (argc == 2 && !strcmp(argv[1], "short-matrix")) return short_matrix();
    if (argc == 2 && !strcmp(argv[1], "timing-matrix")) return timing_matrix();
    if (argc == 2 && !strcmp(argv[1], "spatial-matrix")) return spatial_matrix();
    if (argc == 2 && !strcmp(argv[1], "uv-matrix")) return uv_matrix();
    if (argc == 2 && !strcmp(argv[1], "local-geo-matrix")) return local_geo_matrix();
    revision_regression();
    band_regression();
    short_regression();
    timing_regression();
    spatial_regression();
    uv_regression();
    uv_cost_regression();
    local_geo_regression();
    compact_geometry_regression();
    expect(KEEP, 32, 317, 0, true, ISP_EVAL_VERDICT_IMPROVED, NULL);
    expect(KEEP, 64, 4261, 0, true, ISP_EVAL_VERDICT_IMPROVED, NULL);
    expect(MIXED_LOSS, 32, 317, 0, true, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, NULL);
    expect(MIXED_LOSS, 64, 1729, 0, false, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, NULL);
    expect(LOSS_NO_GAIN, 64, 317, 0, true, ISP_EVAL_VERDICT_WORSE, "side_effect_cost");
    expect(WORSE, 32, 317, 0, true, ISP_EVAL_VERDICT_WORSE, NULL);
    r = expect(LOCAL_NOISE, 64, 2048, 0, true, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, NULL);
    CHECK(strstr(r.side_effect_note, "local_temporal_noise_increase:y_flat_7") != NULL);
    expect(SAME, 32, 317, 0, true, ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE, NULL);
    expect(KEEP, 4, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "short_sequence");
    expect(SMALL, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "flat_support");
    expect(SHIFT, 32, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift");
    expect(WOBBLE, 32, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "luma_alignment_shift");
    expect(UV_SHIFT, 32, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "chroma_alignment_shift");
    expect(DRIFT, 32, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "luma_drift");
    r = expect(CONTRAST, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "luma_level_or_contrast_change");
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(!get(&r, "luma_temporal_noise")->valid && get(&r, "y_window_temporal_rms")->valid);
    expect(AR, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "temporal_dependence");
    r = expect(GUARD_AR, 64, 8641, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "nonstationarity:y_weak_texture");
    CHECK(get(&r, "luma_temporal_noise")->valid && !get(&r, "weak_y_detail")->valid);
    expect(FROZEN, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "frozen_or_quantized");
    expect(QUANTIZED, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "frozen_or_quantized");
    expect(QUANTIZED_NEAR, 64, 7529, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "candidate_temporal_noise");
    {
        const unsigned periods[] = {2, 5, 9, 17, 29, 57, 63};
        for (size_t i = 0; i < sizeof(periods) / sizeof(periods[0]); ++i)
            expect(REPLAY, 64, 311u + (unsigned)i, periods[i], true, ISP_EVAL_VERDICT_UNVERIFIED, "repeated_roi");
    }
    expect(OUTSIDE_EDIT_REPLAY, 32, 9323, 13, true, ISP_EVAL_VERDICT_UNVERIFIED, "repeated_roi");
    expect(LOCAL_REPLAY, 64, 11447, 61, true, ISP_EVAL_VERDICT_UNVERIFIED, "repeated_roi_luma_local");
    expect(ORDER, 32, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "cross_arm_replay");
    expect(FIXED_FLAT, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "stable_structure_in_flat");
    expect(NO_ANCHOR, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, NULL);
    expect(NO_WEAK, 64, 8677, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, "insufficient_weak_texture");
    r = expect(CLIP, 64, 317, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, NULL);
    CHECK(r.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST && strstr(r.side_effect_note, "b_clipping_increase"));
    r = expect(EXTREME, 64, 9121, 0, true, ISP_EVAL_VERDICT_UNVERIFIED, NULL);
    CHECK(!get(&r, "luma_temporal_noise")->valid && get(&r, "y_window_temporal_rms")->b_value > 95);
    expect(SOFT_EDGE, 64, 1163, 0, true, ISP_EVAL_VERDICT_IMPROVED_WITH_COST, NULL);
    /* An exactly compensating pattern is observationally identical; do not split by manifest labels. */
    {
        isp_eval_module_result k = expect(KEEP, 64, 317, 0, true, ISP_EVAL_VERDICT_IMPROVED, NULL);
        r = expect(FIXED_ALIAS, 64, 317, 0, true, ISP_EVAL_VERDICT_IMPROVED, NULL);
        CHECK(get(&r, "weak_y_detail")->a_value == get(&k, "weak_y_detail")->a_value);
        CHECK(get(&r, "weak_y_detail")->b_value == get(&k, "weak_y_detail")->b_value);
        CHECK(strstr(r.side_effect_note, "history/FPN not proven") != NULL);
    }
    m = fixture(KEEP, 65, 317, 0, true);
    r = evaluate(&m); CHECK(strstr(r.verdict_reason, "unsupported_frame_count") != NULL);
    m.frame_count = 32; m.static_scene_confirmed = false;
    r = evaluate(&m); CHECK(strstr(r.verdict_reason, "missing_affirmative_declaration") != NULL);
    m = fixture(KEEP, 32, 317, 0, true);
    a.fail_at = 19;
    r = evaluate(&m); CHECK(strstr(r.verdict_reason, "mock_read_failure") != NULL);
    CHECK(!get(&r, "luma_temporal_noise")->valid && get(&r, "y_scoring_frames")->valid);
    a.fail_at = 99; b.bad_view = 10;
    r = evaluate(&m); CHECK(strstr(r.verdict_reason, "frame_metadata_mismatch") != NULL);
    b.bad_view = 99;
    a.bad_warmup = b.bad_warmup = true;
    r = evaluate(&m); CHECK(r.verdict == ISP_EVAL_VERDICT_IMPROVED);
    return fails ? 1 : 0;
}
