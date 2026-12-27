#include "y_stats.h"

#include <math.h>

enum { MAX_BLOCKS = Y_SHORT_MAX_AXIS * Y_SHORT_MAX_AXIS };
_Static_assert(MAX_BLOCKS <= 16 && Y_SHORT_SIDE * Y_SHORT_SIDE == Y_SHORT_BLOCK_SAMPLES,
               "short-window block geometry and exact sign tail budget");

static double variance(const uint8_t *v, unsigned start, unsigned n, unsigned step, unsigned count)
{
    unsigned k, t;
    double sse = 0.0;
    for (k = 0; k < count; ++k) {
        unsigned sum = 0, sq = 0;
        for (t = start; t < start + n; ++t) {
            unsigned z = v[t * step + k];
            sum += z; sq += z * z;
        }
        sse += sq - (double)sum * sum / n;
    }
    return fmax(0.0, sse / ((double)count * (n - 1)));
}

static double cos_abs(double ab, double aa, double bb)
{
    return aa > 0.0 && bb > 0.0 ? fabs(ab) / sqrt(aa * bb) : 0.0;
}

/* Check innovations rather than fixed scene structure. Stencils are not
 * independent observations; these diagnostics only disqualify evident
 * row/column, common-mode, phase-locked or correlated block patterns. */
static bool spatial_dependence(const uint8_t *v, unsigned n, unsigned blocks)
{
    double block_cov[MAX_BLOCKS][MAX_BLOCKS] = {{0}};
    double products[2] = {0}, left[2] = {0}, right[2] = {0};
    double common = 0, power = 0;
    unsigned t, b, c, k;
    unsigned step = blocks * Y_SHORT_BLOCK_SAMPLES;
    for (t = 1; t < n; ++t) {
        int innovation[MAX_BLOCKS][Y_SHORT_BLOCK_SAMPLES];
        double sum = 0;
        for (b = 0; b < blocks; ++b) for (k = 0; k < Y_SHORT_BLOCK_SAMPLES; ++k) {
            unsigned i = b * Y_SHORT_BLOCK_SAMPLES + k;
            int z = v[t * step + i] - v[(t - 1) * step + i];
            innovation[b][k] = z;
            sum += z; power += z * z;
        }
        common += sum * sum / step;
        for (b = 0; b < blocks; ++b) for (k = 0; k < Y_SHORT_BLOCK_SAMPLES; ++k) {
            unsigned d;
            double z = innovation[b][k];
            for (c = 0; c <= b; ++c) block_cov[b][c] += z * innovation[c][k];
            for (d = 0; d < 2; ++d) {
                if (d == 0 ? (k % Y_SHORT_SIDE + 1u < Y_SHORT_SIDE) :
                            (k + Y_SHORT_SIDE < Y_SHORT_BLOCK_SAMPLES)) {
                    double next = innovation[b][k + (d == 0 ? 1u : Y_SHORT_SIDE)];
                    products[d] += z * next;
                    left[d] += z * z;
                    right[d] += next * next;
                }
            }
        }
    }
    if (common > .10 * power || cos_abs(products[0], left[0], right[0]) > .40 ||
                               cos_abs(products[1], left[1], right[1]) > .40) return true;
    for (b = 0; b < blocks; ++b) for (c = 0; c < b; ++c)
        if (cos_abs(block_cov[b][c], block_cov[b][b], block_cov[c][c]) > .55) return true;
    return false;
}

static bool temporal_dependence(const uint8_t *v, unsigned n, unsigned step, double var)
{
    unsigned lag, t, k;
    /* A short window cannot infer decorrelation. Reject large two-sided
     * departure with at least four differences, plus near-recurrence at
     * all observable lags. Do not grant safety merely because mixing skips
     * the preceding frame. */
    for (lag = 1; lag < n; ++lag) {
        double ss = 0;
        unsigned pairs = n - lag;
        for (t = lag; t < n; ++t) for (k = 0; k < step; ++k) {
            int d = v[t * step + k] - v[(t - lag) * step + k];
            ss += d * d;
        }
        {
            double ratio = ss / (2.0 * pairs * step * var);
            if (ratio < .12 || (pairs >= 4 && (ratio < .70 || ratio > 1.30))) return true;
        }
    }
    return false;
}

/* Exact upper tail at p=.5, fixed support <=16. Ties never count; use
 * conservative tails on each boundary rather than multiplying the two
 * folds' p-values (the windows can share capture history). */
static bool signs(unsigned n, unsigned successes)
{
    unsigned k, choose = 1, favorable = 0;
    for (k = 0; k <= n; ++k) {
        if (k >= successes) favorable += choose;
        if (k != n) choose = choose * (n - k) / (k + 1u);
    }
    return favorable * 100u <= (1u << n);
}

y_short_result y_short_direction(double a, double b)
{
    double threshold = fmax(.25, .10 * a);
    return a - b >= threshold ? Y_SHORT_GAIN :
        (b - a >= threshold ? Y_SHORT_REVERSE : Y_SHORT_SAME);
}

static bool fold(const y_patch *p, unsigned blocks, unsigned start, unsigned n, const double full[2],
                 y_short_result expected, y_short_result *failure)
{
    unsigned step = blocks * Y_SHORT_BLOCK_SAMPLES, k, a;
    unsigned lower = 0, upper = 0, gain = 0, reverse = 0;
    double pooled[2] = {0};
    for (k = 0; k < blocks; ++k) {
        double v[2], delta, margin;
        for (a = 0; a < 2; ++a) {
            double var = variance(p->short_samples[a] + k * Y_SHORT_BLOCK_SAMPLES, start, n, step,
                                  Y_SHORT_BLOCK_SAMPLES);
            pooled[a] += var;
            v[a] = sqrt(var);
        }
        delta = v[0] - v[1];
        margin = fmax(.25, .10 * v[0]);
        if (v[0] < .20 || v[1] < .15) continue;
        gain += delta > margin; reverse += delta < -margin;
        lower += delta > -margin; upper += delta < margin;
    }
    for (a = 0; a < 2; ++a) {
        pooled[a] = sqrt(pooled[a] / blocks);
        if (fabs(pooled[a] - full[a]) > fmax(.20, .20 * full[a])) {
            *failure = Y_SHORT_SPLIT_DISAGREEMENT;
            return false;
        }
    }
    if (y_short_direction(pooled[0], pooled[1]) != expected) {
        *failure = Y_SHORT_SPLIT_DISAGREEMENT;
        return false;
    }
    *failure = Y_SHORT_NO_CONSENSUS;
    if (expected == Y_SHORT_GAIN) return signs(blocks, gain);
    if (expected == Y_SHORT_REVERSE) return signs(blocks, reverse);
    return signs(blocks, lower) && signs(blocks, upper);
}

y_short_result y_patch_short(const y_patch *p, unsigned n, const double full[2])
{
    unsigned a, blocks = p->short_cols * p->short_rows;
    unsigned first = (n - 1u) / 2u, last = n - first - 1u;
    y_short_result expected = y_short_direction(full[0], full[1]), failure;
    if (first < 3 || last < 3) return Y_SHORT_TOO_FEW_FRAMES;
    if (!p->short_samples[0] || blocks < Y_SHORT_MIN_BLOCKS) return Y_SHORT_SPATIAL_SUPPORT;
    for (a = 0; a < 2; ++a) {
        const uint8_t *v = p->short_samples[a];
        unsigned step = blocks * Y_SHORT_BLOCK_SAMPLES;
        double var = variance(v, 0, n, step, step);
        /* Require robust code excursions on the fixed sample, even if the
         * whole ROI has a handful of noisy pixels or quantization toggles. */
        if (var < .25 || full[a] < .50) return Y_SHORT_NEAR_FLOOR;
        if (spatial_dependence(v, n, blocks)) return Y_SHORT_SPATIAL_DEPENDENCE;
        if (temporal_dependence(v, n, step, var)) return Y_SHORT_TEMPORAL_DEPENDENCE;
    }
    if (!fold(p, blocks, 0, first, full, expected, &failure) ||
        !fold(p, blocks, first + 1u, last, full, expected, &failure)) return failure;
    return expected;
}

const char *y_short_reason(y_short_result result)
{
    switch (result) {
    case Y_SHORT_TOO_FEW_FRAMES: return "short_sequence:need_two_three_pair_folds_with_gap";
    case Y_SHORT_SPATIAL_SUPPORT: return "short_sequence:insufficient_separated_spatial_support";
    case Y_SHORT_SPATIAL_DEPENDENCE: return "short_sequence:spatial_dependence";
    case Y_SHORT_TEMPORAL_DEPENDENCE: return "short_sequence:temporal_dependence";
    case Y_SHORT_SPLIT_DISAGREEMENT: return "short_sequence:split_or_window_disagreement";
    case Y_SHORT_NEAR_FLOOR: return "short_sequence:quantization_or_noise_floor";
    default: return "short_sequence:insufficient_block_consensus";
    }
}
