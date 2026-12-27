#include "y_stats.h"

#include <math.h>
#include <string.h>

enum { SIDE = 4, SITES = SIDE * SIDE, FRAME_MAX = ISP_EVAL_P0_MAX_NR_FRAMES };
typedef struct evidence {
    double energy;
    unsigned tiles, first_x, first_y;
} evidence;

/* Owned once per evaluator. No views or sequence-sized frames are retained.
 * Per-tile centered innovations have 16x scale, bounded by 4080. */
struct y_local_work {
    uint8_t sample[2][FRAME_MAX][SITES];
    int16_t diff[2][FRAME_MAX][SITES];
    double energy[2][FRAME_MAX + 1];
    evidence shifts[2 * FRAME_MAX - 1], history[2][FRAME_MAX];
};

size_t y_local_work_size(void) { return sizeof(y_local_work); }

static unsigned min_u(unsigned a, unsigned b) { return a < b ? a : b; }

static void take_tile(const y_patch *p, unsigned n, unsigned pitch, unsigned x, unsigned y, y_local_work *w)
{
    unsigned a, t, i, j;
    for (a = 0; a < 2; ++a) {
        w->energy[a][0] = w->energy[a][1] = 0.0;
        for (t = 0; t < n; ++t) {
            const uint8_t *src = p->history[a] + t * p->samples + y * pitch + x;
            for (j = 0; j < SIDE; ++j) memcpy(w->sample[a][t] + j * SIDE, src + j * pitch, SIDE);
            if (t > 0) {
                int dc = 0;
                double e = 0;
                for (i = 0; i < SITES; ++i) dc += w->sample[a][t][i] - w->sample[a][t - 1][i];
                for (i = 0; i < SITES; ++i) {
                    int z = SITES * (w->sample[a][t][i] - w->sample[a][t - 1][i]) - dc;
                    w->diff[a][t][i] = (int16_t)z;
                    e += z * z;
                }
                w->energy[a][t + 1] = w->energy[a][t] + e;
            }
        }
    }
}

static double corr(const y_local_work *w, unsigned a, unsigned b, unsigned n)
{
    double aa = w->energy[0][a + n] - w->energy[0][a], bb = w->energy[1][b + n] - w->energy[1][b];
    double dot = 0;
    unsigned t, k;
    /* Require enough moving code values in both splits before normalizing. */
    if (fmin(aa, bb) < .25 * n * SITES * SITES * SITES) return -2.0;
    for (t = 0; t < n; ++t) for (k = 0; k < SITES; ++k)
        dot += (int)w->diff[0][a + t][k] * w->diff[1][b + t][k];
    return dot / sqrt(aa * bb);
}

static double signed_score(const y_local_work *w, unsigned n, int lag, bool upper)
{
    unsigned a = lag < 0 ? (unsigned)(1 - lag) : 1u;
    unsigned b = lag > 0 ? (unsigned)(1 + lag) : 1u;
    unsigned pairs = n - (a > b ? a : b), first = (pairs - 1u) / 2u, second = pairs - first - 1u;
    double v0 = corr(w, a, b, first), v1 = corr(w, a + first + 1u, b + first + 1u, second);
    return upper ? fmax(v0, v1) : fmin(v0, v1);
}

static int tile_delay(const y_local_work *w, unsigned n)
{
    /* Don't search the vanishing overlaps of long windows as if they
     * were as informative as an offset sustained through the window. */
    unsigned min_pairs = (n + 1u) / 3u;
    int lag, best_lag = 0, limit = (int)(n - 1u - (min_pairs > 4u ? min_pairs : 4u));
    double best = .74, next = -2.0, zero = signed_score(w, n, 0, true);
    for (lag = -limit; lag <= limit; ++lag) if (lag != 0) {
        double r = signed_score(w, n, lag, false);
        if (min_pairs <= 4u && (lag == -limit || lag == limit) && (r < .84 || r < zero + .32)) {
            next = fmax(next, r);
            continue;
        }
        if (r > best) {
            if (best_lag != 0) next = best;
            best = r;
            best_lag = lag;
        } else next = fmax(next, r);
    }
    return best_lag != 0 && best >= zero + .25 && best >= next + .10 ? best_lag : 0;
}

static double tile_sse(const y_local_work *w, unsigned a, unsigned start, unsigned n)
{
    double z = 0;
    unsigned k, t;
    for (k = 0; k < SITES; ++k) {
        unsigned sum = 0, square = 0;
        for (t = start; t < start + n; ++t) {
            unsigned u = w->sample[a][t][k];
            sum += u;
            square += u * u;
        }
        z += square - (double)sum * sum / n;
    }
    return fmax(0.0, z);
}

static double variogram(const y_local_work *w, unsigned arm, unsigned start, unsigned n, unsigned lag, double sse)
{
    double d2 = 0;
    unsigned t, k;
    for (t = start + lag; t < start + n; ++t) for (k = 0; k < SITES; ++k) {
        int d = w->sample[arm][t][k] - w->sample[arm][t - lag][k];
        d2 += d * d;
    }
    return d2 * (n - 1) / (2.0 * (n - lag) * sse);
}

static unsigned tile_history(const y_local_work *w, unsigned a, unsigned n, double full)
{
    unsigned first = (n - 1u) / 2u, last = n - first - 1u, lag;
    double begin, end;
    if (full < .12 * SITES * (n - 1u)) return 0;
    begin = tile_sse(w, a, 0, first);
    end = tile_sse(w, a, first + 1u, last);
    if (begin < .12 * SITES * (first - 1u) || end < .12 * SITES * (last - 1u)) return 0;
    for (lag = 1; lag + 2u <= first && lag + 2u <= last; ++lag) {
        if (variogram(w, a, 0, n, lag, full) < .62 &&
            variogram(w, a, 0, first, lag, begin) < .90 &&
            variogram(w, a, first + 1u, last, lag, end) < .90) return lag;
    }
    return 0;
}

static bool material(evidence e, unsigned support, double energy)
{
    return e.tiles >= 2 && 8u * e.tiles * SITES >= support && e.energy >= .08 * energy;
}

static void add_vote(evidence *v, double ca, unsigned x, unsigned y)
{
    if (v->tiles == 0u) { v->first_x = x; v->first_y = y; }
    ++v->tiles;
    v->energy += ca;
}

y_local_time y_patch_local_time(const y_patch *p, unsigned n, y_local_work *w)
{
    unsigned nx = min_u(Y_SAMPLE_SIDE, p->roi->width), ny = min_u(Y_SAMPLE_SIDE, p->roi->height);
    unsigned ox, oy, x, y, a, i;
    y_local_time best = {0};
    double total_energy = 0;
    if (!w || n < 7u || nx < 8u || ny < 8u) return best;
    for (i = 0; i < p->samples; ++i) {
        unsigned t, sum = 0, square = 0;
        for (t = 0; t < n; ++t) {
            unsigned u = p->history[0][t * p->samples + i];
            sum += u;
            square += u * u;
        }
        total_energy += square - (double)sum * sum / n;
    }
    if (total_energy <= 0.0) return best;

    /* Four tilings, shifted by half a tile. Overlap across tilings is
     * used only for localization: never pool their votes. */
    for (oy = 0; oy < SIDE; oy += SIDE / 2u) for (ox = 0; ox < SIDE; ox += SIDE / 2u) {
        memset(w->shifts, 0, sizeof(w->shifts));
        memset(w->history, 0, sizeof(w->history));
        for (y = oy; y + SIDE <= ny; y += SIDE) for (x = ox; x + SIDE <= nx; x += SIDE) {
            double ca;
            int shift;
            take_tile(p, n, nx, x, y, w);
            ca = tile_sse(w, 0, 0, n);
            shift = tile_delay(w, n);
            if (shift != 0) add_vote(&w->shifts[shift + FRAME_MAX - 1], ca, x, y);
            for (a = 0; a < 2; ++a) {
                double sse = a == 0 ? ca : tile_sse(w, a, 0, n);
                unsigned lag = tile_history(w, a, n, sse);
                if (lag != 0) add_vote(&w->history[a][lag], ca, x, y);
            }
        }
        for (i = 0; i < 2u * FRAME_MAX - 1u; ++i) {
            evidence v = w->shifts[i];
            if (material(v, nx * ny, total_energy) && (best.offset == 0 || v.tiles > best.tiles))
                best = (y_local_time){(int)i - (FRAME_MAX - 1), 0, 0, v.tiles, nx * ny, v.first_x, v.first_y};
        }
        if (best.offset != 0) continue;
        for (a = 0; a < 2; ++a) for (i = 1; i < FRAME_MAX; ++i) {
            evidence v = w->history[a][i];
            if (material(v, nx * ny, total_energy) && v.tiles > best.tiles)
                best = (y_local_time){0, i, a, v.tiles, nx * ny, v.first_x, v.first_y};
        }
    }
    return best;
}
