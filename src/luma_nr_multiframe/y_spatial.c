#include "y_stats.h"

#include <math.h>

typedef struct block {
    double mean[2], mean_variance;
} block;

static block block_stats(const y_patch *p, y_phase ph, unsigned n, unsigned a,
                         unsigned x0, unsigned y0, unsigned w, unsigned h)
{
    double sum[2] = {0}, sse = 0, pixels = (double)w * h;
    unsigned x, y;
    for (y = y0; y < y0 + h; ++y) for (x = x0; x < x0 + w; ++x) {
        size_t i = (size_t)y * p->roi->width + x;
        double z = p->total[a][i];
        sum[0] += p->group[a][0][i];
        sum[1] += p->group[a][1][i];
        sse += p->squares[a][i] - z * z / n;
    }
    /* Adjacent pixels need not supply independent evidence. Use a wider
     * working margin (four sites per effective spatial sample), not a p-value. */
    return (block){{sum[0] / (pixels * ph.first), sum[1] / (pixels * ph.last)},
                   4.0 * fmax(0.0, sse) / ((n - 1u) * pixels * pixels)};
}

static bool repeat_contrast(block a, block b, y_phase ph)
{
    double first = a.mean[0] - b.mean[0], last = a.mean[1] - b.mean[1];
    double margin = 3.5 * sqrt((a.mean_variance + b.mean_variance) / ph.first);
    return first * last > 0 && fmin(fabs(first), fabs(last)) > fmax(1.5, margin);
}

static bool contrast_at(const y_patch *p, y_phase ph, unsigned n, unsigned arm,
                        unsigned x, unsigned y, unsigned w, unsigned h, bool vertical)
{
    return repeat_contrast(block_stats(p, ph, n, arm, x, y, w, h),
                           block_stats(p, ph, n, arm, x + (vertical ? 0 : w),
                                       y + (vertical ? h : 0), w, h), ph);
}

static double fold_delta(const y_patch *p, unsigned arm, unsigned g, unsigned x, unsigned y,
                         unsigned s, bool vertical)
{
    unsigned dx = vertical ? 0 : s, dy = vertical ? s : 0, i, j;
    const uint16_t *v = p->group[arm][g];
    int sum = 0;
    for (j = y; j < y + s; ++j) for (i = x; i < x + s; ++i)
        sum += (int)v[(size_t)j * p->roi->width + i] - v[(size_t)(j + dy) * p->roi->width + i + dx];
    return sum;
}

static bool periodic_contrast(const y_patch *p, y_phase ph, unsigned arm, unsigned s, bool vertical)
{
    unsigned w = p->roi->width, h = p->roi->height, x, y, count = 0;
    unsigned sw = vertical ? s : 2 * s, sh = vertical ? 2 * s : s;
    double cross = 0, aa = 0, bb = 0, physical = (double)s * s;
    /* Non-overlapping cell pairs; their signs need not all point the same
     * way. The cross-fold product keeps coherent spatial variation, while
     * an independent random fold does not have systematic signed agreement. */
    for (y = 0; y + sh <= h; y += sh) for (x = 0; x + sw <= w; x += sw) {
        double a = fold_delta(p, arm, 0, x, y, s, vertical);
        double b = fold_delta(p, arm, 1, x, y, s, vertical);
        cross += a * b;
        aa += a * a;
        bb += b * b;
        ++count;
    }
    return count >= 16 && cross > 1.5 * 1.5 * physical * physical * ph.first * ph.last * count &&
        cross > 4.0 * sqrt(aa * bb / (count / 4.0));
}

bool y_patch_coarse_structure(const y_patch *p, y_phase ph, unsigned n)
{
    unsigned w = p->roi->width, h = p->roi->height, arm, side, x, y;
    for (arm = 0; arm < 2; ++arm) {
        /* First check macroscopic gradients/steps, including rectangles. */
        if (w >= 8 && h >= 8 &&
            (contrast_at(p, ph, n, arm, 0, 0, w / 2, h, false) ||
             contrast_at(p, ph, n, arm, 0, 0, w, h / 2, true))) return true;
        for (side = 2; side <= 4; side *= 2)
            if (periodic_contrast(p, ph, arm, side, false) ||
                periodic_contrast(p, ph, arm, side, true)) return true;
        /* Then neighboring averages at several physical scales. Half-tile
         * offsets plus a far-edge start avoid a fixed transform grid.
         * The comparison always joins disjoint supports of equal geometry. */
        for (side = 8; side <= 32; side *= 2) {
            unsigned dir;
            for (dir = 0; dir < 2; ++dir) {
                unsigned sw = dir == 0 ? 2 * side : side, sh = dir == 1 ? 2 * side : side;
                if (sw > w || sh > h) continue;
                for (y = 0;; y = h - sh - y < side / 2 ? h - sh : y + side / 2) {
                    for (x = 0;; x = w - sw - x < side / 2 ? w - sw : x + side / 2) {
                        if (contrast_at(p, ph, n, arm, x, y, side, side, dir != 0)) return true;
                        if (x == w - sw) break;
                    }
                    if (y == h - sh) break;
                }
            }
        }
    }
    return false;
}

bool y_interior_level(const y_patch *p, y_phase ph, double change)
{
    unsigned w = p->roi->width, h = p->roi->height, g;
    double inner = 0, outer = 0, pixels;
    if (w < 8 || h < 8) return false;
    pixels = (double)(w - 4u) * (h - 4u);
    for (g = 0; g < 2; ++g) {
        unsigned x, y;
        double a = 0, b = 0, n = g ? ph.last : ph.first;
        const uint16_t *before = p->group[0][g], *after = p->group[1][g];
        for (y = 0; y < h; ++y) for (x = 0; x < w; ++x) {
            size_t i = (size_t)y * w + x;
            double d = (double)after[i] - before[i];
            b += d;
            if (x >= 2 && y >= 2 && x + 2 < w && y + 2 < h) a += d;
        }
        inner += a / (n * pixels);
        outer += b / (n * p->pixels);
    }
    /* A coordinate-only change at a crop fringe is not independent tone
     * evidence. Keep the original whole-ROI contrast and limits as raw
     * diagnostics. The interior is a corroboration, not a scored crop. */
    return fabs(inner - outer) <= 2.0 && (fabs(change) <= 2.0 || inner * change > 0);
}

enum { MAX_SHIFT = 2, BORDER = MAX_SHIFT + 1, MAX_SITES = 16 };

bool y_detail_crop_ambiguous(const y_patch *p, y_phase ph, const y_detail *d)
{
    unsigned x, y, right = d->local_x + d->width, bottom = d->local_y + d->height;
    unsigned w = p->roi->width, h = p->roi->height, count = 0;
    double all = 0, edge = 0;
    if (d->local_x >= MAX_SHIFT && d->local_y >= MAX_SHIFT &&
        right + MAX_SHIFT <= w && bottom + MAX_SHIFT <= h) return false;
    for (y = d->local_y; y < bottom; ++y) for (x = d->local_x; x < right; ++x) {
        size_t i = (size_t)y * w + x;
        double a = ((double)p->group[1][0][i] - p->group[0][0][i]) / ph.first;
        double b = ((double)p->group[1][1][i] - p->group[0][1][i]) / ph.last;
        double z = fmin(fabs(a), fabs(b));
        if (a * b <= 0.0 || z < 2.0) continue;
        ++count;
        all += z * z;
        if (x < MAX_SHIFT || y < MAX_SHIFT || x + MAX_SHIFT >= w || y + MAX_SHIFT >= h) edge += z * z;
    }
    /* In the capture-facing margin, outgoing detail could have left the
     * measured ROI. A matching interior elsewhere cannot identify that
     * detail. This is an unknown, never an identified displacement. */
    return count >= 4 && edge > .60 * all;
}

/* Compare derivative vectors across opposite temporal groups. Fixed interior
 * sites in A and the matching B crop for all candidates; suppress additive
 * offsets without normalizing measurements or choosing a new scored crop. */
typedef struct grad_cell {
    double aa, bb, ab;
    unsigned count;
} grad_cell;

static double gradient_corr(const y_patch *p, y_phase ph, const y_detail *d,
                            unsigned g, int dx, int dy, bool normalized, bool unit_match)
{
    unsigned stride = p->roi->width;
    unsigned left = d->local_x > BORDER ? d->local_x : BORDER;
    unsigned top = d->local_y > BORDER ? d->local_y : BORDER;
    unsigned right = d->local_x + d->width, bottom = d->local_y + d->height;
    unsigned w, h, sx, sy, count = 0;
    const uint16_t *a = p->group[0][g], *b = p->group[1][1 - g];
    grad_cell cells[16] = {{0}};
    double aa = 0, bb = 0, ab = 0;
    unsigned x, y;
    if (right > stride - BORDER) right = stride - BORDER;
    if (bottom > p->roi->height - BORDER) bottom = p->roi->height - BORDER;
    if (right <= left || bottom <= top) return -2.0;
    w = right - left; h = bottom - top;
    sx = w < MAX_SITES ? w : MAX_SITES; sy = h < MAX_SITES ? h : MAX_SITES;
    for (y = 0; y < sy; ++y) for (x = 0; x < sx; ++x) {
        unsigned ax = left + (2 * x + 1) * w / (2 * sx), ay = top + (2 * y + 1) * h / (2 * sy);
        size_t i = (size_t)ay * stride + ax;
        size_t j = (size_t)((int)ay + dy) * stride + (unsigned)((int)ax + dx);
        unsigned dir;
        for (dir = 0; dir < 2; ++dir) {
            grad_cell *cell = &cells[(y * 4 / sy) * 4 + x * 4 / sx];
            size_t step = dir == 0 ? 1u : stride;
            double v0, v1;
            /* As with the weak detail itself, the main step is not the
             * purported weak texture's own geometric witness. */
            if (p->edge && ((p->edge[i - step] | p->edge[i] | p->edge[i + step]) & (1u << dir))) continue;
            v0 = (double)a[i + step] - a[i]; v1 = (double)b[j + step] - b[j];
            aa += v0 * v0; bb += v1 * v1; ab += v0 * v1;
            ++count;
            if (normalized) {
                cell->aa += v0 * v0; cell->bb += v1 * v1; cell->ab += v0 * v1;
                ++cell->count;
            }
        }
    }
    {
        double n0 = g == 0 ? ph.first : ph.last, n1 = g == 0 ? ph.last : ph.first;
        double floor = .75 * .75 * count;
        if (normalized) {
            double sum = 0;
            unsigned i, supported = 0;
            for (i = 0; i < 16; ++i) {
                grad_cell c = cells[i];
                double f = .75 * .75 * c.count;
                if (c.count >= 8 && c.aa >= f * n0 * n0 && c.bb >= f * n1 * n1) {
                    sum += c.count * c.ab / sqrt(c.aa * c.bb);
                    supported += c.count;
                }
            }
            return supported >= 72 && supported * 4 >= count * 3 ? sum / supported : -2.0;
        }
        if (unit_match) {
            double left = aa / (n0 * n0), right = bb / (n1 * n1), dot = ab / (n0 * n1);
            /* A better phase by itself isn't evidence for translation.
             * The same structure has to explain approximately the same
             * gradient energy without allowing arbitrary local gain. */
            if (fmin(left, right) < .64 * fmax(left, right) ||
                left + right - 2.0 * dot > .12 * (left + right)) return -2.0;
        }
        return count < 72 || aa < floor * n0 * n0 || bb < floor * n1 * n1 ? -2.0 : ab / sqrt(aa * bb);
    }
}

static y_geometry compare_gradients(const y_patch *p, y_phase ph, const y_detail *d,
                                    bool normalized, bool unit_match)
{
    double zero[2], best[2] = {-2, -2};
    int dx, dy;
    if (p->roi->width <= 2 * BORDER || p->roi->height <= 2 * BORDER)
        return Y_GEOMETRY_UNKNOWN;
    zero[0] = gradient_corr(p, ph, d, 0, 0, 0, normalized, false);
    zero[1] = gradient_corr(p, ph, d, 1, 0, 0, normalized, false);
    if (unit_match && (zero[0] < -1.0 || zero[1] < -1.0)) return Y_GEOMETRY_UNKNOWN;
    for (dy = -MAX_SHIFT; dy <= MAX_SHIFT; ++dy) for (dx = -MAX_SHIFT; dx <= MAX_SHIFT; ++dx) {
        double a, b;
        if (dx == 0 && dy == 0) continue;
        a = gradient_corr(p, ph, d, 0, dx, dy, normalized, unit_match);
        b = gradient_corr(p, ph, d, 1, dx, dy, normalized, unit_match);
        if (a >= .90 && b >= .90 && a - zero[0] >= .12 && b - zero[1] >= .12) return Y_GEOMETRY_SHIFT;
        best[0] = fmax(best[0], a);
        best[1] = fmax(best[1], b);
    }
    return zero[0] >= .90 && zero[1] >= .90 && zero[0] - best[0] >= .08 && zero[1] - best[1] >= .08 ?
        Y_GEOMETRY_SAME : Y_GEOMETRY_UNKNOWN;
}

y_geometry y_detail_geometry(const y_patch *p, y_phase ph, const y_detail *d)
{
    y_geometry v = compare_gradients(p, ph, d, false, false);
    /* Heterogeneous strength within a still-resolved loss support can
     * lower the pooled cosine without changing phase. Check zero in
     * disjoint supported cells before abandoning the local measurement.
     * Never use this fallback to override an observed displacement. */
    if (v == Y_GEOMETRY_UNKNOWN && d->loss)
        return compare_gradients(p, ph, d, true, false);
    return v;
}

enum { COMPACT_SIDE = 8 };

/* Unlike a pooled gradient cosine, this test conditions on locations
 * where the same A/B change survives both held-out time segments. Require
 * incoming and outgoing signal and agreement in both directions using
 * the original code values. A constant gain or a one-sided disappearance
 * alone cannot satisfy this transport test. No measured values use it
 * to shift B. */
static bool compact_displacement(const y_patch *p, y_phase ph, unsigned left, unsigned top,
                                 unsigned w, unsigned h)
{
    size_t sites[COMPACT_SIDE * COMPACT_SIDE];
    double total[2] = {0}, tails[2] = {0};
    const double ni[2] = {1.0 / ph.first, 1.0 / ph.last};
    unsigned stride = p->roi->width, x, y, count = 0;
    int dx, dy;
    for (y = top; y < top + h; ++y) for (x = left; x < left + w; ++x) {
        size_t i = (size_t)y * stride + x;
        double d0 = ((double)p->group[1][0][i] - p->group[0][0][i]) * ni[0];
        double d1 = ((double)p->group[1][1][i] - p->group[0][1][i]) * ni[1];
        double small = fmin(fabs(d0), fabs(d1)), large = fmax(fabs(d0), fabs(d1));
        if (d0 * d1 <= 0 || small < 2.0 || small * 2.0 < large) continue;
        sites[count++] = i;
        tails[d0 > 0] += small * small;
        total[0] += d0 * d0; total[1] += d1 * d1;
    }
    if (count < 6 || fmin(tails[0], tails[1]) < .10 * (tails[0] + tails[1])) return false;
    for (dy = -MAX_SHIFT; dy <= MAX_SHIFT; ++dy) for (dx = -MAX_SHIFT; dx <= MAX_SHIFT; ++dx) {
        ptrdiff_t step = (ptrdiff_t)dy * stride + dx;
        double err[2][2] = {{0}};
        unsigned j, g;
        if (dx == 0 && dy == 0) continue;
        for (j = 0; j < count; ++j) {
            ptrdiff_t i = (ptrdiff_t)sites[j];
            for (g = 0; g < 2; ++g) {
                const uint16_t *a = p->group[0][g], *b = p->group[1][g];
                double forward = ((double)b[i] - a[i - step]) * ni[g];
                double backward = ((double)b[i + step] - a[i]) * ni[g];
                err[g][0] += forward * forward; err[g][1] += backward * backward;
            }
        }
        if (fmax(err[0][0], err[0][1]) <= .12 * total[0] &&
            fmax(err[1][0], err[1][1]) <= .12 * total[1]) return true;
    }
    return false;
}

static void mark_shift(y_patch *p, unsigned x, unsigned y, unsigned side)
{
    unsigned i, j, w = p->roi->width, h = p->roi->height;
    unsigned ex = x + side + MAX_SHIFT, ey = y + side + MAX_SHIFT;
    if (ex > w) ex = w;
    if (ey > h) ey = h;
    for (j = y < MAX_SHIFT ? 0 : y - MAX_SHIFT; j < ey; ++j)
        for (i = x < MAX_SHIFT ? 0 : x - MAX_SHIFT; i < ex; ++i)
            p->edge[(size_t)j * w + i] |= Y_LOCAL_SHIFT_MASK;
}

bool y_mask_local_shift(y_patch *p, y_phase ph, unsigned *first_x, unsigned *first_y)
{
    unsigned w = p->roi->width, h = p->roi->height, x, y;
    enum { SIDE = 12, STEP = SIDE / 2, COMPACT_STEP = COMPACT_SIDE / 2 };
    bool found = false;
    if (!p->edge) return false;
    /* Run only for an otherwise suspicious weak measurement. Fixed-size
     * search supports, half-overlap and remainder coverage; no view cache. */
    if (w >= SIDE && h >= SIDE) for (y = 0;; y = h - SIDE - y < STEP ? h - SIDE : y + STEP) {
        for (x = 0;; x = w - SIDE - x < STEP ? w - SIDE : x + STEP) {
            y_detail box = {0};
            box.local_x = x; box.local_y = y;
            box.width = box.height = SIDE;
            if (compare_gradients(p, ph, &box, false, true) == Y_GEOMETRY_SHIFT) {
                mark_shift(p, x, y, SIDE);
                if (!found) { *first_x = x; *first_y = y; }
                found = true;
            }
            if (x == w - SIDE) break;
        }
        if (y == h - SIDE) break;
    }
    if (w >= COMPACT_SIDE + 2 * MAX_SHIFT && h >= COMPACT_SIDE + 2 * MAX_SHIFT) {
        unsigned far_x = w - MAX_SHIFT - COMPACT_SIDE, far_y = h - MAX_SHIFT - COMPACT_SIDE;
        for (y = MAX_SHIFT;; y = far_y - y < COMPACT_STEP ? far_y : y + COMPACT_STEP) {
            for (x = MAX_SHIFT;; x = far_x - x < COMPACT_STEP ? far_x : x + COMPACT_STEP) {
                if (compact_displacement(p, ph, x, y, COMPACT_SIDE, COMPACT_SIDE)) {
                    mark_shift(p, x, y, COMPACT_SIDE);
                    if (!found) { *first_x = x; *first_y = y; }
                    found = true;
                }
                if (x == far_x) break;
            }
            if (y == far_y) break;
        }
    }
    return found;
}
