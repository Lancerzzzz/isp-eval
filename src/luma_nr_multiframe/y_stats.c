#include "y_stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* All per-pixel sums fit by the public 64-frame, 8-bit limits. */
_Static_assert(ISP_EVAL_P0_MAX_NR_FRAMES * 255u <= UINT16_MAX, "luma sum type");
_Static_assert(ISP_EVAL_P0_MAX_NR_FRAMES * 255u * 255u <= UINT32_MAX, "luma square type");

static unsigned min_u(unsigned a, unsigned b) { return a < b ? a : b; }

y_phase y_group_phase(unsigned n)
{
    y_phase p = {n / 4u, 0, min_u(8u, n / 4u), 0};
    p.first = (n - p.select - p.gap) / 2u;
    p.last = n - p.select - p.gap - p.first;
    return p;
}

static void *alloc(size_t n, size_t item, size_t *used)
{
    void *mem;
    if (*used > ISP_EVAL_P0_MAX_SCRATCH_BYTES || n > (ISP_EVAL_P0_MAX_SCRATCH_BYTES - *used) / item) {
        return NULL;
    }
    mem = calloc(n, item);
    if (mem != NULL) *used += n * item;
    return mem;
}

bool y_patch_init(y_patch *p, const isp_eval_p0_region *r, unsigned n, size_t *bytes)
{
    unsigned a, k;
    p->roi = r->roi;
    p->kind = r->kind;
    /* Core already limits all ROIs and aggregate area before this allocation. */
    p->pixels = (size_t)r->roi->width * r->roi->height;
    p->samples = (size_t)min_u(Y_SAMPLE_SIDE, r->roi->width) * min_u(Y_SAMPLE_SIDE, r->roi->height);
    if (n < Y_MIN_SCORING && n >= 7 && p->kind == ISP_EVAL_P0_ROI_Y_FLAT) {
        p->short_cols = min_u(Y_SHORT_MAX_AXIS, r->roi->width / 10u);
        p->short_rows = min_u(Y_SHORT_MAX_AXIS, r->roi->height / 10u);
    }
    if (p->kind == ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE) {
        p->select = alloc(p->pixels, sizeof(*p->select), bytes);
        p->edge = alloc(p->pixels, sizeof(*p->edge), bytes);
        if (!p->select || !p->edge) return false;
    }
    for (a = 0; a < 2; ++a) {
        for (k = 0; k < 3; ++k) {
            p->mean_min[k][a] = INFINITY;
            p->mean_max[k][a] = -INFINITY;
        }
        for (k = 0; k < 2; ++k) {
            p->group[a][k] = alloc(p->pixels, sizeof(*p->group[a][k]), bytes);
            if (!p->group[a][k]) return false;
        }
        p->history[a] = alloc(n * p->samples, sizeof(*p->history[a]), bytes);
        if (!p->history[a]) return false;
        if (p->kind == ISP_EVAL_P0_ROI_Y_FLAT) {
            p->total[a] = alloc(p->pixels, sizeof(*p->total[a]), bytes);
            p->squares[a] = alloc(p->pixels, sizeof(*p->squares[a]), bytes);
            if (!p->total[a] || !p->squares[a]) return false;
            if (p->short_cols * p->short_rows >= Y_SHORT_MIN_BLOCKS) {
                size_t count = (size_t)n * p->short_cols * p->short_rows * Y_SHORT_BLOCK_SAMPLES;
                p->short_samples[a] = alloc(count, sizeof(*p->short_samples[a]), bytes);
                if (!p->short_samples[a]) return false;
            }
        }
    }
    return true;
}

void y_patch_free(y_patch *p)
{
    unsigned a, g;
    free(p->select);
    free(p->edge);
    for (a = 0; a < 2; ++a) {
        free(p->total[a]);
        free(p->squares[a]);
        free(p->history[a]);
        free(p->short_samples[a]);
        for (g = 0; g < 2; ++g) free(p->group[a][g]);
    }
}

uint64_t y_patch_push(y_patch *p, const isp_eval_frame_view *v, unsigned arm, unsigned t,
                      y_phase phase, uint64_t h)
{
    const isp_eval_roi *r = p->roi;
    unsigned x, y, k, clip = 0;
    uint64_t sum[3] = {0};
    uint64_t quadrants[4] = {0};
    unsigned lo = v->range == ISP_EVAL_RANGE_LIMITED ? 16u : 0u;
    unsigned hi = v->range == ISP_EVAL_RANGE_LIMITED ? 235u : 255u;
    if (p->short_samples[arm]) {
        unsigned gx, gy, j;
        uint8_t *dst = p->short_samples[arm] + t * p->short_cols * p->short_rows * Y_SHORT_BLOCK_SAMPLES;
        for (gy = 0; gy < p->short_rows; ++gy) for (gx = 0; gx < p->short_cols; ++gx) {
            unsigned xx = (2u * gx + 1u) * r->width / (2u * p->short_cols) - Y_SHORT_SIDE / 2u;
            unsigned yy = (2u * gy + 1u) * r->height / (2u * p->short_rows) - Y_SHORT_SIDE / 2u;
            for (j = 0; j < Y_SHORT_SIDE; ++j) {
                const uint8_t *row = v->data[0] + (size_t)(r->y + yy + j) * v->stride[0] + r->x + xx;
                memcpy(dst, row, Y_SHORT_SIDE);
                dst += Y_SHORT_SIDE;
            }
        }
    }
    uint16_t *group = t < phase.select ? (arm == 0 ? p->select : NULL) :
        (t < phase.select + phase.first ? p->group[arm][0] :
         (t >= phase.select + phase.first + phase.gap ? p->group[arm][1] : NULL));
    for (y = 0; y < r->height; ++y) {
        const uint8_t *row = v->data[0] + (size_t)(r->y + y) * v->stride[0] + r->x;
        size_t i = (size_t)y * r->width;
        uint64_t left = 0, right = 0;
        for (x = 0; x < r->width; ++x, ++i) {
            unsigned z = row[x];
            h = (h ^ z) * UINT64_C(1099511628211);
            if (x < r->width / 2) left += z;
            else right += z;
            clip += z <= lo || z >= hi;
            if (group) group[i] = (uint16_t)(group[i] + z);
            if (p->total[arm]) {
                p->total[arm][i] = (uint16_t)(p->total[arm][i] + z);
                p->squares[arm][i] += z * z;
            }
        }
        sum[0] += left + right;
        k = y < r->height / 2 ? 0u : 2u;
        quadrants[k] += left;
        quadrants[k + 1] += right;
    }
    for (k = 0; k < 4; ++k) p->quadrants[arm][t][k] = (double)quadrants[k] / (double)(p->pixels / 4);
    for (y = 0; y < r->height / 2; ++y) {
        const uint8_t *row = v->data[1] + (size_t)(r->y / 2 + y) * v->stride[1] + r->x;
        for (x = 0; x < r->width; x += 2) {
            sum[1] += row[x];
            sum[2] += row[x + 1];
        }
    }
    if (t >= phase.select && t < phase.select + phase.first) {
        p->uv_split_sum[0][arm][0] += sum[1];
        p->uv_split_sum[1][arm][0] += sum[2];
    } else if (t >= phase.select + phase.first + phase.gap) {
        p->uv_split_sum[0][arm][1] += sum[1];
        p->uv_split_sum[1][arm][1] += sum[2];
    }
    for (k = 0; k < 3; ++k) {
        double m = (double)sum[k] / (double)(p->pixels / (k == 0 ? 1u : 4u));
        p->mean_sum[k][arm] += sum[k];
        p->mean_min[k][arm] = fmin(p->mean_min[k][arm], m);
        p->mean_max[k][arm] = fmax(p->mean_max[k][arm], m);
    }
    {
        double frac = (double)clip / (double)p->pixels;
        p->max_clip[arm] = fmax(p->max_clip[arm], frac);
    }
    {
        uint8_t *dst = p->history[arm] + t * p->samples;
        unsigned nx = min_u(Y_SAMPLE_SIDE, r->width), ny = min_u(Y_SAMPLE_SIDE, r->height);
        for (y = 0; y < ny; ++y) {
            const uint8_t *row = v->data[0] + (size_t)(r->y + (2 * y + 1) * r->height / (2 * ny)) *
                v->stride[0] + r->x;
            for (x = 0; x < nx; ++x) *dst++ = row[(2 * x + 1) * r->width / (2 * nx)];
        }
    }
    return h;
}

/* Native 3x3 average on the selected grid. For UV, x is a UV-cell index;
 * no interpolation or conversion of chroma onto the luma grid. */
static unsigned anchor_sample(const isp_eval_frame_view *v, unsigned k, unsigned x, unsigned y)
{
    unsigned j, sum = 0, step = k == 0 ? 1u : 2u, plane = k == 0 ? 0u : 1u;
    const uint8_t *b = v->data[plane] + (size_t)(y - 1) * v->stride[plane] +
        step * (x - 1) + (k == 2 ? 1u : 0u);
    for (j = 0; j < 3; ++j) {
        const uint8_t *row = b + (size_t)j * v->stride[plane];
        sum += (unsigned)row[0] + row[step] + row[2u * step];
    }
    return sum;
}

typedef struct anchor_grid { unsigned x, y, w, h, nx, ny; } anchor_grid;

static anchor_grid grid(const y_patch *p, unsigned k)
{
    unsigned step = k == 0 ? 1u : 2u;
    const isp_eval_roi *r = p->roi;
    anchor_grid g = {r->x / step + 2, r->y / step + 2, r->width / step, r->height / step, 0, 0};
    if (g.w < 6 || g.h < 6) return g;
    g.w -= 4;
    g.h -= 4;
    g.nx = min_u(12, g.w);
    g.ny = min_u(12, g.h);
    return g;
}

static unsigned anchor_position(unsigned start, unsigned span, unsigned bins, unsigned i, unsigned orth)
{
    unsigned lo = i * span / bins;
    unsigned width = (i + 1) * span / bins - lo;
    /* Stagger in each dimension across orthogonal bins, avoiding exact phase
     * alignment with equal-width scene tiles. Deterministic and A/B identical. */
    unsigned phase = (i * 29u + orth * 37u) ^ (orth * orth * 13u + i * 7u);
    return start + lo + phase % width;
}

void y_anchor_take(const y_patch *p, const isp_eval_frame_view *v, unsigned k, uint16_t *dst)
{
    anchor_grid g = grid(p, k);
    unsigned x, y;
    for (y = 0; y < g.ny; ++y) for (x = 0; x < g.nx; ++x) {
        unsigned ax = anchor_position(g.x, g.w, g.nx, x, y);
        unsigned ay = anchor_position(g.y, g.h, g.ny, y, x);
        *dst++ = (uint16_t)anchor_sample(v, k, ax, ay);
    }
}

/* A translated affine ramp changes only its intercept, which the anchor
 * correlation subtracts. Require transverse residual structure before
 * a declared primary can vote for a displacement. This does not establish
 * flatness and does not change the correlation/advantage thresholds. */
static bool planar_anchor(anchor_grid g, const uint16_t *ref, double mean, double power)
{
    unsigned x, y, i = 0, n = g.nx * g.ny;
    double sx = 0, sy = 0, xx = 0, yy = 0, xy = 0, xz = 0, yz = 0;
    for (y = 0; y < g.ny; ++y) for (x = 0; x < g.nx; ++x) {
        double ax = anchor_position(g.x, g.w, g.nx, x, y) - g.x;
        double ay = anchor_position(g.y, g.h, g.ny, y, x) - g.y;
        double z = ref[i++] - mean;
        sx += ax; sy += ay; xx += ax * ax; yy += ay * ay; xy += ax * ay;
        xz += ax * z; yz += ay * z;
    }
    xx -= sx * sx / n; yy -= sy * sy / n; xy -= sx * sy / n;
    {
        double det = xx * yy - xy * xy;
        return det > 0.0 && power - (yy * xz * xz + xx * yz * yz - 2.0 * xy * xz * yz) / det < 324.0 * n;
    }
}

y_anchor_vote y_anchor(const y_patch *p, const isp_eval_frame_view *v, unsigned k, const uint16_t *ref)
{
    anchor_grid g = grid(p, k);
    y_anchor_vote result = {0};
    unsigned x, y, n = g.nx * g.ny, i;
    double ma = 0, va = 0, zero = -2, best = -2;
    int dx, dy;
    if (n < 36) return result;
    for (i = 0; i < n; ++i) {
        double a = ref[i];
        ma += a;
        va += a * a;
    }
    va -= ma * ma / n;
    if (va < (k == 0 ? 324.0 : 729.0) * n) return result;
    if (k == 0 && p->kind == ISP_EVAL_P0_ROI_Y_FLAT && planar_anchor(g, ref, ma / n, va)) return result;
    for (dy = -1; dy <= 1; ++dy) for (dx = -1; dx <= 1; ++dx) {
        double mb = 0, vb = 0, ab = 0, corr = -2;
        i = 0;
        for (y = 0; y < g.ny; ++y) for (x = 0; x < g.nx; ++x) {
            unsigned ax = (unsigned)((int)anchor_position(g.x, g.w, g.nx, x, y) + dx);
            unsigned ay = (unsigned)((int)anchor_position(g.y, g.h, g.ny, y, x) + dy);
            double b = anchor_sample(v, k, ax, ay);
            mb += b;
            vb += b * b;
            ab += b * ref[i++];
        }
        vb -= mb * mb / n;
        if (vb >= (k == 0 ? 324.0 : 729.0) * n) corr = (ab - ma * mb / n) / sqrt(va * vb);
        if (dx == 0 && dy == 0) zero = corr;
        else if (corr > best) {
            best = corr;
            result.offset = (unsigned)((dy + 1) * 3 + dx + 1);
        }
    }
    result.agree = zero >= .93 && zero - best >= .008;
    result.shift = best >= .91 && best - zero >= .012;
    return result;
}

typedef struct anchor_moments {
    double a, b, aa, bb, ab;
    unsigned n;
} anchor_moments;

static void anchor_add(anchor_moments *m, double a, double b)
{
    m->a += a; m->b += b;
    m->aa += a * a; m->bb += b * b; m->ab += a * b;
    ++m->n;
}

static double uv_anchor_corr(anchor_moments m)
{
    double aa, bb;
    if (m.n < 18) return -2;
    aa = m.aa - m.a * m.a / m.n;
    bb = m.bb - m.b * m.b / m.n;
    if (fmin(aa, bb) < 729.0 * m.n) return -2;
    return (m.ab - m.a * m.b / m.n) / sqrt(aa * bb);
}

bool y_uv_spatial_vote(const y_patch *p, const isp_eval_frame_view *v, unsigned k,
                      const uint16_t *ref, unsigned offset)
{
    anchor_grid g = grid(p, k);
    anchor_moments zero[4] = {{0}}, shifted[4] = {{0}};
    unsigned x, y, i = 0;
    int dx = (int)(offset % 3u) - 1, dy = (int)(offset / 3u) - 1;
    for (y = 0; y < g.ny; ++y) for (x = 0; x < g.nx; ++x, ++i) {
        unsigned ax = anchor_position(g.x, g.w, g.nx, x, y);
        unsigned ay = anchor_position(g.y, g.h, g.ny, y, x);
        unsigned b = anchor_sample(v, k, ax, ay);
        unsigned s = anchor_sample(v, k, (unsigned)((int)ax + dx), (unsigned)((int)ay + dy));
        unsigned col = x < g.nx / 2 ? 0u : 1u, row = y < g.ny / 2 ? 2u : 3u;
        anchor_add(&zero[col], ref[i], b); anchor_add(&shifted[col], ref[i], s);
        anchor_add(&zero[row], ref[i], b); anchor_add(&shifted[row], ref[i], s);
    }
    /* Left/right and top/bottom are two tests, not four independent votes.
     * Each partition has disjoint supports; a single strip cannot vouch
     * for a displacement wherever there is informative opposing support. */
    for (i = 0; i < 4; ++i) {
        double q = uv_anchor_corr(shifted[i]), z = uv_anchor_corr(zero[i]);
        if (q < .94 || z < -1 || q - z < .012) return false;
    }
    return true;
}

double y_patch_sse(const y_patch *p, unsigned a, unsigned n)
{
    size_t i;
    double sse = 0;
    for (i = 0; i < p->pixels; ++i) {
        double s = p->total[a][i];
        sse += (double)p->squares[a][i] - s * s / n;
    }
    return fmax(0.0, sse);
}

/* Maximum two-sided departure remains a diagnostic. Only near recurrence
 * or positive dependence close to zero is a comparability warning. */
y_temporal y_patch_temporal(const y_patch *p, unsigned a, unsigned n)
{
    y_temporal r = {0};
    double sse = 0, lag2 = 1, lag3 = 1;
    unsigned t, lag;
    size_t k;
    const uint8_t *h = p->history[a];
    for (k = 0; k < p->samples; ++k) {
        double sum = 0, square = 0;
        for (t = 0; t < n; ++t) {
            double z = h[t * p->samples + k];
            sum += z;
            square += z * z;
        }
        sse += square - sum * sum / n;
    }
    if (n < 5 || sse < .04 * (double)p->samples * (n - 1)) return r;
    r.valid = true;
    for (lag = 1; lag < n; ++lag) {
        double d2 = 0;
        for (t = lag; t < n; ++t) {
            const uint8_t *q = h + t * p->samples, *r = h + (t - lag) * p->samples;
            for (k = 0; k < p->samples; ++k) {
                int d = q[k] - r[k];
                d2 += d * d;
            }
        }
        /* Conservative tolerance for short support, not a p-value. */
        {
            double ratio = d2 * (n - 1) / (2.0 * (n - lag) * sse);
            double tolerance = .20 + 2.0 / sqrt(fmin(64, (double)p->samples / 4) * (n - lag));
            double signed_departure = (ratio - 1.0) / tolerance;
            if (n - lag >= 4 && fabs(signed_departure) > fabs(r.departure)) r.departure = signed_departure;
            if (ratio < .12) r.dependent = true;
            if (lag == 1 && n - lag >= 7 && ratio < 1.0 - tolerance) r.dependent = true;
            if (lag == 2) lag2 = ratio;
            if (lag == 3) lag3 = ratio;
        }
    }
    if (n >= 10 && lag2 < .70 && lag3 < .70) r.dependent = true;
    return r;
}

bool y_patch_common_drift(const y_patch *p, unsigned arm, unsigned n)
{
    double mean[4] = {0}, sum[4] = {0}, cross[4][4] = {{0}};
    double shared = 0, variance = 0;
    unsigned t, j, k, supporting = 0;
    if (n < 4 || p->pixels < 64 || p->mean_max[0][arm] - p->mean_min[0][arm] <= 2.5) return false;
    for (t = 0; t < n; ++t) for (j = 0; j < 4; ++j) mean[j] += p->quadrants[arm][t][j] / n;
    for (t = 0; t < n; ++t) for (j = 0; j < 4; ++j) {
        double u = p->quadrants[arm][t][j] - mean[j];
        sum[j] += u * u;
        for (k = 0; k < j; ++k) cross[j][k] += u * (p->quadrants[arm][t][k] - mean[k]);
    }
    for (j = 0; j < 4; ++j) {
        variance += sum[j] / (4.0 * (n - 1));
        for (k = 0; k < j; ++k) {
            double c = cross[j][k] / (n - 1);
            shared += c / 6.0;
            if (c > .25 && c * (n - 1) >= .35 * sqrt(sum[j] * sum[k])) ++supporting;
        }
    }
    return supporting >= 5 && shared > fmax(.36, .45 * variance);
}

/* A first difference removes stable spatial structure; per-frame spatial
 * centering removes common level changes. Two interleaved sample groups
 * must independently support a peak. Never use the lag to re-pair. */
y_pairing y_patch_pairing(const y_patch *p, unsigned n)
{
    y_pairing r = {0};
    double moments[2][ISP_EVAL_P0_MAX_NR_FRAMES][2] = {{{0}}};
    double second = -1.0, peaks[2] = {0};
    unsigned minimum_pairs = n < Y_MIN_SCORING && p->samples >= 128 ? 2u : 5u;
    int lag, limit = (int)n - (int)minimum_pairs - 1;
    unsigned a, t, g;
    size_t k, samples = p->samples;
    if (limit < 0 || samples < 64) return r;
    for (a = 0; a < 2; ++a) for (t = 1; t < n; ++t) {
        const uint8_t *old = p->history[a] + (t - 1u) * samples, *now = old + samples;
        for (k = 0; k < samples; ++k) moments[a][t][k % 2] += (int)now[k] - old[k];
        for (g = 0; g < 2; ++g) moments[a][t][g] /= (double)((samples + 1u - g) / 2u);
    }
    r.peak = -1.0;
    for (lag = -limit; lag <= limit; ++lag) {
        double aa[2] = {0}, bb[2] = {0}, ab[2] = {0}, rho[2];
        unsigned ta = lag < 0 ? (unsigned)(1 - lag) : 1u;
        unsigned tb = lag > 0 ? (unsigned)(1 + lag) : 1u;
        unsigned pairs = n - (ta > tb ? ta : tb);
        unsigned i;
        for (i = 0; i < pairs; ++i, ++ta, ++tb) {
            const uint8_t *ao = p->history[0] + (ta - 1) * samples, *ac = ao + samples;
            const uint8_t *bo = p->history[1] + (tb - 1) * samples, *bc = bo + samples;
            for (k = 0; k < samples; ++k) {
                double u = (int)ac[k] - ao[k] - moments[0][ta][k % 2];
                double v = (int)bc[k] - bo[k] - moments[1][tb][k % 2];
                aa[k % 2] += u * u; bb[k % 2] += v * v; ab[k % 2] += u * v;
            }
        }
        for (g = 0; g < 2; ++g) {
            double minimum = .10 * pairs * (double)((samples + 1u - g) / 2u);
            rho[g] = fmin(aa[g], bb[g]) >= minimum ? ab[g] / sqrt(aa[g] * bb[g]) : -2;
        }
        if (lag == 0 && fmin(rho[0], rho[1]) > -2) {
            r.zero = .5 * (rho[0] + rho[1]);
            r.valid = true;
        } else if (lag != 0 && fmin(rho[0], rho[1]) > -2) {
            double peak = .5 * (rho[0] + rho[1]);
            if (peak > r.peak) {
                second = r.peak; r.peak = peak; r.lag = lag;
                peaks[0] = rho[0]; peaks[1] = rho[1];
            } else second = fmax(second, peak);
        }
    }
    if (!r.lag) r.valid = false;
    r.suspect = r.valid && fmin(peaks[0], peaks[1]) >= .65 &&
        r.peak >= r.zero + .20 && r.peak >= second + .08;
    /* With fewer than five differences on a strong spatial support use
     * larger peak/uniqueness margins. This only supplies a veto. */
    if (r.suspect && n - 1u - (unsigned)abs(r.lag) < 5u)
        r.suspect = fmin(peaks[0], peaks[1]) >= .80 && r.peak >= r.zero + .30 && r.peak >= second + .12;
    return r;
}

static double diff2(const uint16_t *v, size_t i, size_t d)
{
    return (double)v[i] - 2.0 * v[i + d] + v[i + 2 * d];
}

/* A persistent coherent step is a large difference of two bands, remains
 * after widening both bands, and is dominant over fluctuations within
 * them. A single large derivative (e.g. a periodic rib) is not a veto. */
static void weak_edges(y_patch *p, unsigned n)
{
    unsigned dir, line, cut;
    for (dir = 0; dir < 2; ++dir) {
        unsigned len = dir == 0 ? p->roi->width : p->roi->height;
        unsigned lines = dir == 0 ? p->roi->height : p->roi->width;
        size_t d = dir == 0 ? 1u : p->roi->width;
        for (line = 0; line < lines; ++line) for (cut = 2; cut + 3 <= len; ++cut) {
            size_t i = (dir == 0 ? (size_t)line * p->roi->width : line) + (size_t)cut * d;
            unsigned q = min_u(12, min_u(cut + 1, len - cut - 1)), j, q0 = min_u(q, 4);
            double step = ((double)p->select[i + d] - p->select[i]) / n;
            double dr = 0, db = 0, l = 0, r = 0, vars = 0;
            if (q < 4 || fabs(step) < 6) continue; /* no wide band, or too small to be its transition center */
            for (j = 0; j < q; ++j) {
                double u = (double)p->select[i - j * d] / n;
                double v = (double)p->select[i + (j + 1) * d] / n;
                if (j < q0) dr += (v - u) / q0;
                l += u; r += v; vars += u * u + v * v;
            }
            db = (r - l) / q;
            vars = fmax(0, (vars - (l * l + r * r) / q) / (2.0 * q));
            if (fabs(db) >= 18 && db * dr > 0 && db * step > 0 &&
                fabs(db) >= .72 * fabs(dr) && fabs(step) >= .35 * fabs(db) &&
                db * db >= 9 * vars) p->edge[i] |= (uint8_t)(1u << dir);
        }
    }
}

static bool weak_support(const y_patch *p, size_t i, size_t d, unsigned dir, unsigned span)
{
    unsigned j;
    if (!p->edge) return true;
    for (j = 0; j < span; ++j) if (p->edge[i + j * d] & (1u << dir)) return false;
    return true;
}

static y_detail detail(const y_patch *p, y_phase ph, unsigned x0, unsigned y0, unsigned w, unsigned h,
                       unsigned scale, bool corroborate)
{
    y_detail r = {{0, 0}, {0, 0}, 1, 0, false, false, false, x0, y0, scale, w, h, p->roi};
    unsigned dir, x, y, a;
    double cross = 0, proj[2][2] = {{0, 0}, {0, 0}}, template_power = 0, template_fourth = 0;
    double loss_sum = 0, loss_square = 0;
    for (dir = 0; dir < 2; ++dir) {
        size_t d = dir == 0 ? 1u : p->roi->width;
        unsigned span = 2u * scale;
        unsigned pad_y = dir == 0 ? 0u : span, pad_x = dir == 0 ? span : 0u;
        if (w <= pad_x || h <= pad_y) continue;
        for (y = y0; y < y0 + h - pad_y; ++y)
            for (x = x0; x < x0 + w - pad_x; ++x) {
                size_t i = (size_t)y * p->roi->width + x;
                double q[2][2], template = 0;
                if (!weak_support(p, i, d, dir, span)) continue;
                if (corroborate) {
                    /* Stay clear of the immediate edge fringe on either
                     * side. The widening here protects the *local* test
                     * against subpixel edge spill, not against fine ribs. */
                    unsigned pos = dir == 0 ? x : y;
                    unsigned len = dir == 0 ? p->roi->width : p->roi->height;
                    if ((pos > 0 && (p->edge[i - d] & (1u << dir))) ||
                        (pos + span + 1 < len && (p->edge[i + span * d] & (1u << dir)))) continue;
                    template = diff2(p->select, i, d * scale) / ph.select;
                    template_power += template * template;
                    template_fourth += (template * template) * (template * template);
                }
                ++r.coeff;
                for (a = 0; a < 2; ++a) {
                    q[a][0] = diff2(p->group[a][0], i, d * scale) / ph.first;
                    q[a][1] = diff2(p->group[a][1], i, d * scale) / ph.last;
                    r.power[a] += q[a][0] * q[a][1];
                    r.disagreement[a] += .5 * (q[a][0] - q[a][1]) * (q[a][0] - q[a][1]);
                    if (corroborate) {
                        proj[a][0] += template * q[a][0];
                        proj[a][1] += template * q[a][1];
                    }
                }
                if (corroborate) {
                    double d0 = template * (q[0][0] - q[1][0]), d1 = template * (q[0][1] - q[1][1]);
                    double supported = fmax(0.0, fmin(d0, d1) - .20 * template * template);
                    loss_sum += supported;
                    loss_square += supported * supported;
                }
                cross += .5 * (q[0][0] * q[1][1] + q[0][1] * q[1][0]);
            }
    }
    if (r.coeff) for (a = 0; a < 2; ++a) {
        r.power[a] /= (6.0 * (double)r.coeff);
        r.disagreement[a] /= (6.0 * (double)r.coeff);
    }
    r.evidence = r.coeff >= 64 && r.power[0] >= fmax(.25, 2.0 * r.disagreement[0]);
    if (r.evidence) {
        double a0 = sqrt(r.power[0]), b0 = sqrt(fmax(0, r.power[1]));
        double bpad = sqrt(fmax(0, r.power[1]) + r.disagreement[1]);
        double apad = sqrt(r.power[0] + r.disagreement[0]);
        r.loss = a0 - bpad >= .20 && bpad <= .80 * a0;
        if (r.power[1] >= fmax(.25, 2.0 * r.disagreement[1]))
            r.shape = cross / (6.0 * (double)r.coeff * sqrt(r.power[0] * r.power[1]));
        r.artifact = r.shape < .80 || (b0 - apad >= .20 && b0 >= 1.20 * apad);
        if (corroborate) {
            /* Selecting the most limiting small window is a multiple look.
             * Use the independent A-only template to confirm attenuation
             * separately in both held-out time groups; an isolated drop in
             * one group's energy/shape does not become a local cost. */
            unsigned g;
            double norm = sqrt(6.0 * (double)r.coeff * template_power);
            /* Overlapping stencils and neighbouring samples are not
             * independent. Penalize noisy small supports using split
             * disagreement and a conservative capped effective count.
             * This is a working margin, not a confidence statement. */
            double margin = 3.0 * sqrt((r.disagreement[0] + r.disagreement[1]) /
                                       fmin(32.0, (double)r.coeff / 8.0));
            r.artifact = false;
            /* Nominal count alone can hide an isolated impulse even amid
             * real background detail. Both the reference and the sign-
             * consistent attenuation must occupy multiple stencils. */
            if (template_power * template_power < 12.0 * template_fourth ||
                loss_square == 0.0 || loss_sum * loss_sum < 12.0 * loss_square) r.loss = false;
            for (g = 0; g < 2; ++g) {
                double lhs = proj[0][g], rhs = fabs(proj[1][g]);
                if (norm == 0.0 || lhs < .50 * norm || rhs > .80 * lhs ||
                    lhs - rhs < (.20 + margin) * norm)
                    r.loss = false;
            }
        }
    }
    return r;
}

bool y_better_detail(y_detail a, y_detail b)
{
    if (!a.evidence) return false;
    if (!b.evidence) return true;
    if ((a.loss || a.artifact) != (b.loss || b.artifact)) return a.loss || a.artifact;
    if (a.loss != b.loss) return a.loss;
    if (a.artifact != b.artifact) return a.artifact;
    return fmax(0, a.power[1]) / a.power[0] < fmax(0, b.power[1]) / b.power[0];
}

typedef struct extent { unsigned w, h; } extent;

static bool touches_shift(const y_patch *p, unsigned x0, unsigned y0, unsigned w, unsigned h)
{
    unsigned x, y;
    for (y = y0; y < y0 + h; ++y) for (x = x0; x < x0 + w; ++x)
        if (p->edge[(size_t)y * p->roi->width + x] & Y_LOCAL_SHIFT_MASK) return true;
    return false;
}

static y_detail scan_windows(const y_patch *p, y_phase ph, y_detail r, unsigned scale,
                             unsigned ww, unsigned hh, bool corroborate, bool independent)
{
    unsigned w = p->roi->width, h = p->roi->height, x, y;
    for (y = 0;; y = min_u(y + hh / 2u, h - hh)) {
        for (x = 0;; x = min_u(x + ww / 2u, w - ww)) {
            if (!independent || !touches_shift(p, x, y, ww, hh)) {
                y_detail q = detail(p, ph, x, y, ww, hh, scale, corroborate);
                if ((q.loss || (!corroborate && (q.artifact || !r.evidence))) &&
                    y_better_detail(q, r) &&
                    (!independent || (!y_detail_crop_ambiguous(p, ph, &q) &&
                                      y_detail_geometry(p, ph, &q) == Y_GEOMETRY_SAME))) r = q;
            }
            if (x == w - ww) break;
        }
        if (y == h - hh) break;
    }
    return r;
}

static y_detail patch_detail(const y_patch *p, y_phase ph, bool independent)
{
    static const extent supports[] = {
        {4, 24}, {8, 24}, {16, 24}, {24, 4}, {24, 8}, {24, 16},
        {8, 8}, {8, 16}, {16, 8}, {16, 16}
    };
    unsigned w = p->roi->width, h = p->roi->height, scale, cap;
    y_detail r = {0};
    if (!independent) r = detail(p, ph, 0, 0, w, h, 1, false);
    cap = p->select ? 4u : 1u;
    /* Overlapping support only for local guard costs, never a flat/registration
     * estimator. Remainders touch the far edge; no 8x8 or codec-grid dependence. */
    for (scale = 1; scale <= cap; scale *= 2) {
        unsigned ww = min_u(24, w), hh = min_u(24, h);
        size_t i;
        if (!independent && scale != 1) {
            y_detail full = detail(p, ph, 0, 0, w, h, scale, false);
            if ((full.loss || full.artifact || !r.evidence) && y_better_detail(full, r)) r = full;
        }
        if (p->kind == ISP_EVAL_P0_ROI_Y_FLAT) continue;
        if (ww != w || hh != h) r = scan_windows(p, ph, r, scale, ww, hh, false, independent);
        /* An A/B comparison on any independently corroborated window is
         * sufficient to preserve a local cost. Geometry is a small bank
         * of aspect ratios and extents, never a substituted manifest ROI. */
        if (p->select && !r.loss) for (i = 0; i < sizeof supports / sizeof supports[0]; ++i) {
            unsigned sw = supports[i].w, sh = supports[i].h;
            if (sw <= w && sh <= h) r = scan_windows(p, ph, r, scale, sw, sh, true, independent);
        }
    }
    return r;
}

y_detail y_patch_detail(y_patch *p, y_phase ph)
{
    if (p->select) weak_edges(p, ph.select);
    return patch_detail(p, ph, false);
}

y_detail y_patch_unshifted_detail(const y_patch *p, y_phase ph)
{
    return patch_detail(p, ph, true);
}
