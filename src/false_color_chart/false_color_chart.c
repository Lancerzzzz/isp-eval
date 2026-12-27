#include "isp_eval/p0.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Output-code uncertainty for this supported chart protocol, not a device or
 * perceptual threshold. Each arm may differ by one code per channel. */
static const double y_bound = 2.0;
static const double c_bound = 2.8284271247461901; /* 2 sqrt(2) */
enum { MIN_UV_SIDE = 8, MAX_REPEAT_LAG = 16 };

typedef struct vec {
    double u, v;
} vec;

typedef struct tile {
    const uint8_t *p;
    size_t w, h, stride;
} tile;

typedef struct uv_stats {
    vec mean;
    double ac;
    double repeat;
    bool edge_linked;
} uv_stats;

/* Sufficient statistics for exact common-support centering. Inputs are
 * bounded 8-bit differences and the shared ROI area cap bounds all sums. */
typedef struct relation {
    vec sx, sy;
    double xx, xy, yy, n;
} relation;

typedef struct measurement {
    bool measured, same_y_shape;
    uv_stats uv[2];
    double y[2], y_structure[2], y_delta, uv_delta, ac_delta, phase;
} measurement;

static vec minus(vec a, vec b)
{
    return (vec){a.u - b.u, a.v - b.v};
}

static double dot(vec a, vec b)
{
    return a.u * b.u + a.v * b.v;
}

static double length(vec a)
{
    return sqrt(dot(a, a));
}

static bool value_finite(double v)
{
    return v >= -DBL_MAX && v <= DBL_MAX;
}

static vec uv_at(tile t, size_t x, size_t y)
{
    const uint8_t *p = t.p + y * t.stride + 2u * x;
    return (vec){(int)p[0] - 128, (int)p[1] - 128};
}

static tile uv_tile(const isp_eval_frame_view *f, const isp_eval_roi *r)
{
    return (tile){f->data[1] + (size_t)(r->y / 2u) * f->stride[1] + r->x,
                  r->width / 2u, r->height / 2u, f->stride[1]};
}

static tile y_tile(const isp_eval_frame_view *f, const isp_eval_roi *r)
{
    return (tile){f->data[0] + (size_t)r->y*f->stride[0] + r->x,
                  r->width, r->height, f->stride[0]};
}

static void add_pair(relation *q, vec a, vec b)
{
    q->sx.u += a.u;
    q->sx.v += a.v;
    q->sy.u += b.u;
    q->sy.v += b.v;
    q->xx += dot(a, a);
    q->xy += dot(a, b);
    q->yy += dot(b, b);
    q->n += 1.0;
}

static void center(relation *q)
{
    q->xx = fmax(0.0, q->xx - dot(q->sx, q->sx) / q->n);
    q->xy -= dot(q->sx, q->sy) / q->n;
    q->yy = fmax(0.0, q->yy - dot(q->sy, q->sy) / q->n);
}

/* Look for a trough followed by a recurrence in at least one direction.
 * Opposite lobes and >=3 repeats reject most flat tilts and unstructured noise.
 * This is not the legacy neighbor/phase vote and is not used outside opt-in. */
static double repeatability(tile t)
{
    unsigned axis;
    double best = 0.0;
    for (axis = 0; axis < 2; ++axis) {
        const size_t dim = axis == 0 ? t.w : t.h;
        size_t lag;
        bool trough = false;
        for (lag = 1; lag <= MAX_REPEAT_LAG && lag <= dim / 3u; ++lag) {
            const size_t dx = axis == 0 ? lag : 0, dy = axis == 1 ? lag : 0;
            relation q = {0};
            size_t x, y;
            for (y = 0; y < t.h - dy; ++y)
                for (x = 0; x < t.w - dx; ++x)
                    add_pair(&q, uv_at(t, x, y), uv_at(t, x + dx, y + dy));
            center(&q);
            if (q.xx > 0.0 && q.yy > 0.0) {
                const double rho = q.xy / sqrt(q.xx * q.yy);
                if (trough) best = fmax(best, rho);
                if (rho <= -0.25) trough = true;
            }
        }
    }
    return fmin(1.0, best);
}

/* Field comparison at the SAME coordinates always supplies the scores.
 * These diagnostics only ask whether some difference is consistent with
 * phase: an odd part along an A spatial derivative (after removing DC and
 * gain), or lower residual against an integer neighbor inside the ROI.
 * Neither estimates a corrected frame nor changes measurement coordinates. */
static double phase_difference(tile a, tile b)
{
    relation base = {0};
    relation delta_grad[2] = {0};
    relation base_grad[2] = {0};
    relation neighbors[3][3] = {0};
    double phase = 0.0;
    size_t x, y, i, j;
    for (y = 1; y + 1 < a.h; ++y) {
        for (x = 1; x + 1 < a.w; ++x) {
            const vec u = uv_at(a, x, y), v = uv_at(b, x, y);
            const vec d = minus(v, u);
            const vec g[2] = {minus(uv_at(a, x+1, y), uv_at(a, x-1, y)),
                              minus(uv_at(a, x, y+1), uv_at(a, x, y-1))};
            add_pair(&base, u, d);
            for (i = 0; i < 2; ++i) {
                add_pair(&delta_grad[i], d, g[i]);
                add_pair(&base_grad[i], u, g[i]);
            }
            for (i = 0; i < 3; ++i)
                for (j = 0; j < 3; ++j)
                    add_pair(&neighbors[i][j], uv_at(a, x+i-1, y+j-1), v);
        }
    }
    center(&base);
    for (i = 0; i < 2; ++i) {
        relation d = delta_grad[i], u = base_grad[i];
        double gg, dg;
        center(&d);
        center(&u);
        if (base.xx <= 0.0) continue;
        gg = d.yy - u.xy * u.xy / base.xx;
        dg = d.xy - u.xy * base.xy / base.xx;
        /* Ignore unresolved derivatives (g is a two-sided difference). */
        if (gg > d.n * c_bound * c_bound)
            phase = fmax(phase, fabs(dg) / sqrt(gg * d.n));
    }
    for (i = 0; i < 3; ++i) {
        for (j = 0; j < 3; ++j) {
            relation q = neighbors[i][j];
            double delta;
            if (i == 1 && j == 1) continue;
            center(&q);
            delta = sqrt(fmax(0.0, (q.xx + q.yy - 2.0 * q.xy) / q.n));
            phase = fmax(phase, sqrt(base.yy / base.n) - delta);
        }
    }
    return phase;
}

/* Optional Y check: a common displacement must explain the full luma cells
 * as well as UV. Comparing only cell means can alias Y lines inside cells. */
static bool y_position_fits(const tile y[2], size_t dx, size_t dy)
{
    double sq = 0.0;
    const double limit = (double)(y[0].w-4u)*(y[0].h-4u)*y_bound*y_bound;
    size_t x, row;
    for (row=2; row+2u<y[0].h; ++row) {
        const uint8_t *a=y[0].p+(row+2u*dy-2u)*y[0].stride;
        const uint8_t *b=y[1].p+row*y[1].stride;
        for (x=2; x+2u<y[0].w; ++x) {
            const double d=(int)a[x+2u*dx-2u]-(int)b[x];
            sq+=d*d;
        }
    }
    return sq<=limit;
}

/* Check a whole-cell positional alternative on common interior support;
 * never align frames or recompute scored measurements. */
static bool uv_position_cue(tile a, tile b, const tile y_pair[2])
{
    double sq[3][3]={{0}};
    size_t x,y,i,j;
    const double n=(double)((a.w-2u)*(a.h-2u)), limit=n*c_bound*c_bound;
    for(y=1;y+1u<a.h;++y)
        for(x=1;x+1u<a.w;++x) {
            const vec p=uv_at(b,x,y);
            for(i=0;i<3;++i)
                for(j=0;j<3;++j) {
                    const vec d=minus(p,uv_at(a,x+i-1u,y+j-1u));
                    sq[i][j]+=dot(d,d);
                }
        }
    if(sq[1][1]<=limit) return false;
    for(i=0;i<3;++i)
        for(j=0;j<3;++j)
            if((i!=1 || j!=1) && sq[i][j]<=limit &&
               sqrt(sq[1][1]/n)-sqrt(sq[i][j]/n)>c_bound &&
               (!y_pair || y_position_fits(y_pair,i,j))) return true;
    return false;
}

static void sample(const isp_eval_pair_frame *f, const isp_eval_p0_region *r, measurement *m)
{
    const isp_eval_roi roi = *r->roi;
    const tile a = uv_tile(&f->a, &roi), b = uv_tile(&f->b, &roi);
    relation q = {0}, luma = {0};
    double y_delta2 = 0.0;
    double y_edge2[2][2] = {{0}};
    double y_edge_sum[2][2] = {{0}};
    size_t x, y, k;
    const isp_eval_frame_view *const fs[] = {&f->a, &f->b};
    if (a.w < MIN_UV_SIDE || a.h < MIN_UV_SIDE) return;
    m->measured = true;
    for (y = 0; y < roi.height; ++y) {
        const uint8_t *p[2];
        for (k = 0; k < 2; ++k)
            p[k] = fs[k]->data[0] + (y + roi.y) * fs[k]->stride[0] + roi.x;
        for (x = 0; x < roi.width; ++x) {
            const double d = (int)p[1][x] - p[0][x];
            y_delta2 += d * d;
            add_pair(&luma,(vec){p[0][x],0.0},(vec){p[1][x],0.0});
            for (k = 0; k < 2; ++k) {
                if (x + 1 < roi.width) {
                    const double dx = (int)p[k][x+1] - p[k][x];
                    y_edge2[k][0] += dx * dx;
                    y_edge_sum[k][0] += dx;
                }
                if (y + 1 < roi.height) {
                    const double dy = (int)p[k][x+fs[k]->stride[0]] - p[k][x];
                    y_edge2[k][1] += dy * dy;
                    y_edge_sum[k][1] += dy;
                }
            }
        }
    }
    for (k = 0; k < 2; ++k) {
        const double nx = (roi.width-1.0)*roi.height, ny = (roi.height-1.0)*roi.width;
        const double xx = y_edge2[k][0]/nx, yy = y_edge2[k][1]/ny;
        const double dx = y_edge_sum[k][0]/nx, dy = y_edge_sum[k][1]/ny;
        m->y[k] = sqrt(fmax(xx,yy));
        m->y_structure[k] = sqrt(fmax(0.0,fmax(xx-dx*dx,yy-dy*dy)));
    }
    m->y_delta = sqrt(y_delta2 / ((double)roi.width * roi.height));
    if (m->y_delta > y_bound && fmin(m->y_structure[0],m->y_structure[1]) > y_bound) {
        /* Positive, nondegenerate affine photometry in BOTH directions.
         * This supports an actual level/contrast change at fixed positions
         * instead of declaring any same-coordinate difference a loss. */
        center(&luma);
        if (luma.xx > 0.0 && luma.yy > 0.0 && luma.xy > 0.0) {
            const double covariance2=luma.xy*luma.xy;
            m->same_y_shape=fmax(luma.xx-covariance2/luma.yy,luma.yy-covariance2/luma.xx) <=
                            luma.n*y_bound*y_bound;
        }
    }
    for (y = 0; y < a.h; ++y)
        for (x = 0; x < a.w; ++x)
            add_pair(&q, uv_at(a, x, y), uv_at(b, x, y));
    m->uv_delta = sqrt(fmax(0.0, (q.xx + q.yy - 2.0 * q.xy) / q.n));
    m->uv[0].mean = (vec){q.sx.u / q.n, q.sx.v / q.n};
    m->uv[1].mean = (vec){q.sy.u / q.n, q.sy.v / q.n};
    center(&q);
    m->uv[0].ac = sqrt(q.xx / q.n);
    m->uv[1].ac = sqrt(q.yy / q.n);
    m->ac_delta = sqrt(fmax(0.0, (q.xx + q.yy - 2.0 * q.xy) / q.n));
    if (r->kind == ISP_EVAL_P0_ROI_NEUTRAL_FINE) {
        if (m->uv[0].ac > c_bound) m->uv[0].repeat = repeatability(a);
        if (m->uv[1].ac > c_bound) m->uv[1].repeat = repeatability(b);
    }
    if (r->kind == ISP_EVAL_P0_ROI_COLOR_FINE && m->ac_delta > c_bound)
        m->phase = phase_difference(a, b);
}

typedef struct luma_cell {
    double mean, edge[2];
} luma_cell;

static luma_cell y_at(tile y, size_t x, size_t z)
{
    const uint8_t *p = y.p + 2u * z * y.stride + 2u * x;
    const uint8_t *q = p + y.stride;
    return (luma_cell){(p[0]+p[1]+q[0]+q[1])*0.25,
            {fmax(abs((int)p[0]-p[1]), abs((int)q[0]-q[1])),
             fmax(abs((int)p[0]-q[0]), abs((int)p[1]-q[1]))}};
}

/* Alternative to a period search for a known neutral line. Compare signed
 * UV differences on two adjacent traces on the same native Y boundaries.
 * Require signal excess over off-edge noise and cross-trace agreement
 * separately in both transverse halves. One long edge can supply this
 * evidence, but isolated points and unrelated gradients cannot. */
static bool neutral_edge_link(tile uv, tile y)
{
    unsigned axis;
    for (axis=0; axis<2; ++axis) {
        const size_t along=axis==0 ? uv.w : uv.h, across=axis==0 ? uv.h : uv.w;
        const size_t split[3]={0,across/2u,across};
        unsigned half;
        for(half=0;half<2;++half) {
            relation edge={0};
            double background=0.0, n=0.0;
            size_t x,z;
            for(z=split[half];z+1u<split[half+1u];++z) {
                for(x=0;x+1u<along;++x) {
                    const size_t i=axis==0 ? x : z, j=axis==0 ? z : x;
                    const size_t dx=axis==0, dy=axis==1;
                    const vec a=minus(uv_at(uv,i+dx,j+dy),uv_at(uv,i,j));
                    const vec b=minus(uv_at(uv,i+1u,j+1u),uv_at(uv,i+dy,j+dx));
                    const double ga=y_at(y,i+dx,j+dy).mean-y_at(y,i,j).mean;
                    const double gb=y_at(y,i+1u,j+1u).mean-y_at(y,i+dy,j+dx).mean;
                    if (fabs(ga)>y_bound && fabs(gb)>y_bound && ga*gb>0.0)
                        add_pair(&edge,a,b);
                    else if (fabs(ga)<=y_bound && fabs(gb)<=y_bound) {
                        background+=dot(a,a)+dot(b,b);
                        n+=2.0;
                    }
                }
            }
            if (edge.n<MIN_UV_SIDE || n<2.0*MIN_UV_SIDE) break;
            {
                const double limit=sqrt(background/n)+c_bound;
                if (fmin(edge.xx,edge.yy)<=edge.n*limit*limit || edge.xy<0.5*sqrt(edge.xx*edge.yy)) break;
            }
        }
        if (half==2) return true;
    }
    return false;
}

typedef struct color_span {
    bool present;
    double low_y, high_y;
} color_span;

/* Declared fine and wide may differ in mixtures and light/dark duty cycle.
 * Verify observable material-compatible cells, not just a mean angle.
 * A sizeable opposite lobe is not evidence of this same color. */
static color_span color_population(tile fine, tile luma, vec unit)
{
    color_span s = {false, 255.0, 0.0};
    size_t x, y, support = 0, opposite = 0;
    for (y = 0; y < fine.h; ++y) {
        for (x = 0; x < fine.w; ++x) {
            const vec p = uv_at(fine, x, y);
            const double projection = dot(p, unit);
            const double across = fabs(p.u * unit.v - p.v * unit.u);
            if (projection > c_bound && projection >= across) {
                size_t i, j;
                /* NV12 does not identify Y/UV sampling phase. Check the
                 * nearby Y support envelope in A, not just the brightness
                 * at one selected UV coordinate or in an unrelated patch. */
                for (i = y > 0 ? y-1u : y; i <= y+1u && i < fine.h; ++i)
                    for (j = x > 0 ? x-1u : x; j <= x+1u && j < fine.w; ++j) {
                        const double ym = y_at(luma,j,i).mean;
                        s.low_y = fmin(s.low_y,ym);
                        s.high_y = fmax(s.high_y,ym);
                    }
                ++support;
            } else if (projection < -c_bound && -projection >= across) {
                ++opposite;
            }
        }
    }
    s.present = support*8u >= fine.w*fine.h && opposite*8u < fine.w*fine.h;
    return s;
}

typedef struct fine_evidence {
    bool some, covered;
    double local_loss, local_change, local_phase;
} fine_evidence;

typedef enum band_witness { BAND_NONE, BAND_COLOR, BAND_JOINT } band_witness;

/* In an axis band, measure signed contrast along the axis in two adjacent
 * traces (optionally displaced by one cell for an oblique structure).
 * No period or returning lobe is required: scale grows with shared support.
 * Subtracting each trace's average gradient rejects a linear ramp. Requiring
 * same-sign resolvable contrast on >=1/8 of pairs rejects an isolated point.
 * Joint support additionally needs overlapping Y, not exact sample phase. */
static band_witness fine_band(tile t, tile ly, vec unit, unsigned axis, size_t reach, int lean,
                              size_t lo, size_t hi)
{
    const size_t width = axis == 0 ? t.w : t.h;
    const size_t start = lean < 0 ? 1u : 0u, end = width - reach - (lean > 0 ? 1u : 0u);
    double a = 0, b = 0, aa = 0, bb = 0, ab = 0, n = 0;
    size_t x, z, color = 0, joint = 0;
    if (end <= start) return BAND_NONE;
    for (z = lo; z+1u < hi; ++z) {
        for (x = start; x < end; ++x) {
            const size_t x2 = lean < 0 ? x-1u : x+(size_t)lean;
            const size_t p = axis == 0 ? x : z, q = axis == 0 ? z : x;
            const size_t u = axis == 0 ? x2 : z+1u, v = axis == 0 ? z+1u : x2;
            const size_t dx = axis == 0 ? reach : 0u, dy = axis == 0 ? 0u : reach;
            const double g = dot(minus(uv_at(t,p+dx,q+dy), uv_at(t,p,q)),unit);
            const double h = dot(minus(uv_at(t,u+dx,v+dy), uv_at(t,u,v)),unit);
            a += g; b += h; aa += g*g; bb += h*h; ab += g*h; n += 1.0;
            if (fabs(g) > c_bound && fabs(h) > c_bound && g*h > 0.0) {
                const luma_cell ys = y_at(ly,p,q), ye = y_at(ly,p+dx,q+dy);
                const luma_cell zs = y_at(ly,u,v), ze = y_at(ly,u+dx,v+dy);
                ++color;
                if (fmax(fabs(ye.mean-ys.mean), fmax(ys.edge[axis],ye.edge[axis])) > y_bound &&
                    fmax(fabs(ze.mean-zs.mean), fmax(zs.edge[axis],ze.edge[axis])) > y_bound)
                    ++joint;
            }
        }
    }
    if (n < 2.0*MIN_UV_SIDE || (double)color*8.0 < n) return BAND_NONE;
    aa -= a*a/n;
    bb -= b*b/n;
    ab -= a*b/n;
    if (aa <= n*c_bound*c_bound || bb <= n*c_bound*c_bound || ab < 0.5*sqrt(aa*bb))
        return BAND_NONE;
    return (double)joint*8.0 >= n ? BAND_JOINT : BAND_COLOR;
}

static tile slice(tile t, unsigned axis, size_t lo, size_t hi)
{
    if (axis == 0) {
        t.p += lo*t.stride;
        t.h = hi-lo;
    } else {
        t.p += 2u*lo;
        t.w = hi-lo;
    }
    return t;
}

static void band_deltas(tile a, tile b, fine_evidence *evidence, bool *resolved)
{
    relation q = {0};
    size_t x, y;
    double ac_a, change;
    for (y = 0; y < a.h; ++y)
        for (x = 0; x < a.w; ++x)
            add_pair(&q,uv_at(a,x,y),uv_at(b,x,y));
    center(&q);
    ac_a = sqrt(q.xx/q.n);
    *resolved = ac_a > c_bound;
    if (!*resolved) return;
    change = sqrt(fmax(0.0,(q.xx+q.yy-2.0*q.xy)/q.n));
    evidence->local_loss = fmax(evidence->local_loss,ac_a-sqrt(q.yy/q.n));
    evidence->local_change = fmax(evidence->local_change,change);
    if (change > c_bound)
        evidence->local_phase = fmax(evidence->local_phase,phase_difference(a,b));
}

/* The retention claim needs luma structure spanning this band, rather than
 * the lone boundary between a textured half and a flat half. Require
 * resolvable native axial differences along at least two transverse traces
 * in each axial half, without using the split seam as a witness. */
static bool luma_coverage(tile y, unsigned axis, size_t span, size_t lo, size_t hi)
{
    const size_t cuts[3] = {0,span/2u,span};
    unsigned half;
    for (half = 0; half < 2; ++half) {
        size_t z, runs = 0;
        for (z = lo; z < hi && runs < 2; ++z) {
            size_t x;
            for (x = cuts[half]; x+1u < cuts[half+1u]; ++x) {
                const size_t p = axis == 0 ? x : z, q = axis == 0 ? z : x;
                const luma_cell c = y_at(y,p,q), d = y_at(y,p+(axis==0),q+(axis==1));
                if (fmax(fabs(c.mean-d.mean),fmax(c.edge[axis],d.edge[axis])) > y_bound) {
                    ++runs;
                    break;
                }
            }
        }
        if (runs < 2) return false;
    }
    return true;
}

static fine_evidence fine_structure(tile a, tile b, tile y, vec unit)
{
    static const int lean[] = {0,-1,1};
    fine_evidence evidence = {0};
    unsigned axis;
    for (axis = 0; axis < 2; ++axis) {
        const size_t span = axis == 0 ? a.w : a.h, cross = axis == 0 ? a.h : a.w;
        const size_t cuts[3] = {0,cross/2u,cross};
        unsigned band, witnessed = 0;
        for (band = 0; band < 2; ++band) {
            size_t reach;
            band_witness found = BAND_NONE;
            const band_witness needed = luma_coverage(y,axis,span,cuts[band],cuts[band+1u]) ? BAND_JOINT : BAND_COLOR;
            for (reach = 1; reach <= span/2u && found < needed; reach *= 2u) {
                size_t i;
                for (i = 0; i < sizeof lean/sizeof lean[0] && found < needed; ++i) {
                    const band_witness witness = fine_band(a,y,unit,axis,reach,lean[i],cuts[band],cuts[band+1u]);
                    if (witness > found) found = witness;
                }
            }
            if (found != BAND_NONE) {
                bool resolved;
                band_deltas(slice(a,axis,cuts[band],cuts[band+1u]),slice(b,axis,cuts[band],cuts[band+1u]),&evidence,
                            &resolved);
                if (resolved) {
                    evidence.some = true;
                    if (found == BAND_JOINT && needed == BAND_JOINT) ++witnessed;
                }
            }
        }
        if (witnessed == 2) evidence.covered = true;
    }
    return evidence;
}

typedef struct wide_stats {
    bool measured, uniform;
    vec color[2];
    double ac[2], luma;
    size_t samples;
} wide_stats;

static vec unit_vector(vec v, double radius)
{
    return (vec){v.u/radius, v.v/radius};
}

static bool in_cone(vec p, vec unit)
{
    const double along = dot(p,unit);
    return along > c_bound && along >= fabs(p.u*unit.v-p.v*unit.u);
}

/* Wide color may have a neutral surround. Its full ROI mean luma is not
 * the color material's luma. Measure the resolved chromatic population on
 * fixed A-defined coordinates in both arms. A 4x4 interior (half the
 * minimum UV side) makes this a wide plateau, not high-DC narrow stripes. */
static wide_stats wide_support(const isp_eval_pair_frame *frame, const isp_eval_roi *r, const measurement *m)
{
    enum { PLATEAU_SIDE = MIN_UV_SIDE/2 };
    wide_stats s = {0};
    const double radius = length(m->uv[0].mean);
    const tile a = uv_tile(&frame->a,r), b = uv_tile(&frame->b,r);
    const tile ly = {frame->a.data[0] + (size_t)r->y*frame->a.stride[0]+r->x,
                     r->width,r->height,frame->a.stride[0]};
    relation q = {0};
    double sum_y = 0.0, sum_yy = 0.0;
    bool plateau = false, foreign = false;
    size_t x, y;
    vec unit;
    if (!m->measured || radius <= c_bound) return s;
    unit = unit_vector(m->uv[0].mean,radius);
    for (y = 0; y < a.h; ++y) {
        for (x = 0; x < a.w; ++x) {
            const vec p = uv_at(a,x,y);
            if (!in_cone(p,unit)) {
                if (length(p) > c_bound) foreign = true;
                continue;
            }
            {
                const double ym = y_at(ly,x,y).mean;
                add_pair(&q,p,uv_at(b,x,y));
                sum_y += ym;
                sum_yy += ym*ym;
            }
            if (!plateau && x+PLATEAU_SIDE <= a.w && y+PLATEAU_SIDE <= a.h) {
                size_t i, j;
                bool full = true;
                for (i = 0; i < PLATEAU_SIDE && full; ++i)
                    for (j = 0; j < PLATEAU_SIDE && full; ++j)
                        full = in_cone(uv_at(a,x+j,y+i),unit);
                plateau = full;
            }
        }
    }
    if (!plateau || q.n*8.0 < (double)(a.w*a.h)) return s;
    s.color[0] = (vec){q.sx.u/q.n,q.sx.v/q.n};
    s.color[1] = (vec){q.sy.u/q.n,q.sy.v/q.n};
    center(&q);
    s.ac[0] = sqrt(q.xx/q.n);
    s.ac[1] = sqrt(q.yy/q.n);
    s.luma = sum_y/q.n;
    s.samples = (size_t)q.n;
    s.measured = length(s.color[0]) > s.ac[0]+c_bound;
    s.uniform = !foreign && s.ac[0] <= c_bound && sum_yy/q.n-s.luma*s.luma <= y_bound*y_bound;
    return s;
}

enum row {
    TARGET, NEUTRAL_Y, FINE_AC, WIDE_RADIUS, FLAT_RADIUS,
    NEUTRAL_NOMINAL, LINE_DC, LINE_DELTA, REPEAT, FINE_DELTA,
    FINE_AC_DELTA, PHASE, WIDE_DELTA, HUE, Y_DELTA, RAW_NEUTRAL_AC, ROWS
};

static const struct {
    const char *id, *label, *unit;
    isp_eval_metric_direction direction;
} rows[ROWS] = {
    {"neutral_false_chroma", "Eligible neutral fine UV spatial RMS around its mean", "C code", ISP_EVAL_DIR_LOWER_IS_BETTER},
    {"neutral_y_detail", "Neutral fine luma directional gradient RMS", "Y code", ISP_EVAL_DIR_HIGHER_IS_BETTER},
    {"color_fine_detail", "True-color fine UV spatial RMS around its mean", "C code", ISP_EVAL_DIR_HIGHER_IS_BETTER},
    {"color_wide_chroma", "True-color wide plateau mean UV vector radius", "C code", ISP_EVAL_DIR_NONE},
    {"neutral_flat_chroma", "Neutral flat mean UV vector radius", "C code", ISP_EVAL_DIR_NONE},
    {"neutral_nominal_chroma", "Neutral fine UV RMS around nominal neutral", "C code", ISP_EVAL_DIR_NONE},
    {"neutral_local_dc", "Neutral fine mean UV distance to its control or nominal center", "C code", ISP_EVAL_DIR_NONE},
    {"neutral_uv_ac_change", "Worst paired neutral fine centered UV change", "C code", ISP_EVAL_DIR_NONE},
    {"neutral_repeat_score", "Best per-ROI neutral fine repeat score, then least across ROIs", "fraction", ISP_EVAL_DIR_NONE},
    {"color_fine_uv_change", "Worst raw paired fine UV difference RMS", "C code", ISP_EVAL_DIR_NONE},
    {"color_fine_uv_ac_change", "Worst paired centered fine UV difference RMS", "C code", ISP_EVAL_DIR_NONE},
    {"color_fine_phase_change", "Worst uncorrected fine UV phase cue", "C code", ISP_EVAL_DIR_NONE},
    {"color_wide_uv_change", "Worst raw paired wide UV difference RMS", "C code", ISP_EVAL_DIR_NONE},
    {"color_wide_hue_angle", "Largest angular change of a supported wide UV mean vector", "degree", ISP_EVAL_DIR_NONE},
    {"chart_luma_change", "Worst raw paired chart luma difference RMS", "Y code", ISP_EVAL_DIR_NONE},
    {"neutral_observed_chroma", "Raw neutral fine UV spatial RMS regardless of target eligibility", "C code", ISP_EVAL_DIR_NONE}
};

typedef struct score {
    double a, b, n;
} score;

typedef struct issue {
    const char *code, *roi;
} issue;

enum cost {
    COST_Y, COST_CAST, COST_FLAT_CAST, COST_NEUTRAL_UV, COST_FINE_LOSS, COST_PHASE, COST_FINE_AC_DROP, COST_FINE_UV,
    COST_WIDE_LOSS, COST_HUE, COST_WIDE_UV, COSTS
};
static const char *const cost_names[COSTS] = {
    "y_delta", "neutral_cast", "neutral_cast", "neutral_uv", "fine_loss", "fine_phase", "fine_ac_drop", "fine_uv",
    "wide_loss", "wide_hue", "wide_uv"
};

typedef struct assessment {
    score summary[ROWS];
    const char *costs[COSTS];
    const char *neutral_roi;
    const char *worse_roi;
    issue guard, target, flat_counterevidence;
    bool baseline, better, flat_declared, chart_geometry_uncertain;
} assessment;

static void identify(issue *i, const char *code, const char *roi)
{
    if (!i->code) *i = (issue){code, roi};
}

static void rms_push(score *s, double a, double b, double n)
{
    s->a += n * a * a;
    s->b += n * b * b;
    s->n += n;
}

static void peak_push(score *s, double b)
{
    s->b = fmax(s->b, b);
    s->n = 1.0;
}

static void diagnose(assessment *s, enum cost cost, const char *roi)
{
    if (!s->costs[cost]) s->costs[cost] = roi;
}

static size_t find(const isp_eval_p0_layout *layout, isp_eval_p0_roi_kind kind, unsigned group)
{
    size_t i;
    for (i = 0; i < layout->count; ++i)
        if (layout->regions[i].kind == kind && layout->regions[i].group == group) break;
    return i;
}

static size_t find_flat(const isp_eval_p0_layout *layout, const measurement *m, unsigned group)
{
    size_t i, index = find(layout, ISP_EVAL_P0_ROI_NEUTRAL_FLAT, group);
    if (index < layout->count && m[index].measured) return index;
    index=layout->count;
    /* Only one adequately sampled flat is an unambiguous common reference. */
    for (i = 0; i < layout->count; ++i) {
        if (layout->regions[i].kind != ISP_EVAL_P0_ROI_NEUTRAL_FLAT || !m[i].measured) continue;
        if (index < layout->count) return layout->count;
        index = i;
    }
    return index;
}

static double code_median(const size_t counts[256], size_t n)
{
    size_t lo = 0, hi, cumulative = counts[0];
    /* The histogram contains n > 0 samples. Average the two middle codes. */
    while (cumulative <= (n-1u)/2u) cumulative += counts[++lo];
    hi = lo;
    while (cumulative <= n/2u) cumulative += counts[++hi];
    return (lo+hi)*0.5 - 128.0;
}

/* An undersized window cannot set a background, but a coherent tint can
 * refute neutrality. The component medians keep even a severe opposing
 * outlier from steering the direction; require at least 3/4 local support. */
static bool small_flat_cast(tile t)
{
    size_t counts[2][256] = {{0}}, x, y, support = 0;
    const size_t n = t.w*t.h, needed = n - n/4u; /* ceil(3n/4) */
    vec direction;
    double radius;
    if (needed < 3u) return false;
    for (y = 0; y < t.h; ++y)
        for (x = 0; x < t.w; ++x) {
            const uint8_t *p = t.p + y*t.stride + 2u*x;
            ++counts[0][p[0]];
            ++counts[1][p[1]];
        }
    direction = (vec){code_median(counts[0], n), code_median(counts[1], n)};
    radius = length(direction);
    if (radius == 0.0) return false;
    for (y = 0; y < t.h; ++y)
        for (x = 0; x < t.w; ++x)
            if (dot(uv_at(t,x,y),direction) > c_bound*radius && ++support == needed) return true;
    return false;
}

static bool near_y_edge(const uint8_t *p, size_t step, size_t pos, size_t last)
{
    size_t x;
    const size_t stop = pos < last ? pos+1u : last;
    for (x = pos ? pos-1u : 0u; x <= stop; ++x)
        if (abs((int)p[(x+1u)*step]-p[x*step]) > y_bound) return true;
    return false;
}

/* Adjacent differences over budget on three consecutive parallel traces,
 * within one pixel of the middle edge, refute flatness. Two isolated
 * pixels can affect at most two traces in either orientation. */
static bool small_flat_texture(const isp_eval_frame_view *f, const isp_eval_roi *r)
{
    const uint8_t *p = f->data[0] + (size_t)r->y*f->stride[0] + r->x;
    unsigned axis;
    for (axis = 0; axis < 2; ++axis) {
        const size_t width = axis == 0 ? r->width : r->height;
        const size_t traces = axis == 0 ? r->height : r->width;
        const size_t step = axis == 0 ? 1u : f->stride[0];
        const size_t pitch = axis == 0 ? f->stride[0] : 1u;
        size_t y, x;
        for (y = 1; y+1u < traces; ++y) {
            const uint8_t *middle = p + y*pitch;
            for (x = 0; x+1u < width; ++x)
                if (abs((int)middle[(x+1u)*step]-middle[x*step]) > y_bound &&
                    near_y_edge(middle-pitch, step, x, width-2u) &&
                    near_y_edge(middle+pitch, step, x, width-2u)) return true;
        }
    }
    return false;
}

/* A nearby flat compensates local DC, but is not a color calibration.
 * Test for a resolved shared direction as well as a small line/flat
 * difference. Opposite or unrelated vectors should not be called common. */
static bool common_neutral_offset(vec line, vec flat, double local_dc)
{
    const vec sum = {line.u + flat.u, line.v + flat.v};
    const double radius = length(sum);
    return local_dc <= 2.0*c_bound && radius > 0.0 &&
           fmin(dot(line,sum),dot(flat,sum)) > c_bound*radius;
}

static void neutral(assessment *s, const measurement *m, const measurement *flat, const char *name,
                    const char *flat_name, double n, bool position_confounded)
{
    const uv_stats a = m->uv[0], b = m->uv[1];
    const bool compared = flat && flat->measured;
    const vec fa = compared ? flat->uv[0].mean : (vec){0.0,0.0};
    const vec fb = compared ? flat->uv[1].mean : (vec){0.0,0.0};
    const double ra = length(fa), rb = length(fb);
    const double da = length(minus(a.mean,fa)), db = length(minus(b.mean,fb));
    const double floor_a = compared ? flat->uv[0].ac : 0.0;
    const double floor_b = compared ? flat->uv[1].ac : 0.0;
    const double dc_bound = compared ? 2.0 * c_bound : c_bound;
    const double delta = b.ac - a.ac;
    const bool flat_anchored = compared && ra <= c_bound && rb <= c_bound && length(minus(fb,fa)) <= c_bound &&
                               floor_a <= c_bound && floor_b <= c_bound && flat->y[0] <= y_bound &&
                               flat->y_delta <= y_bound;
    const bool local_growth = db - da > dc_bound;
    const bool baseline = a.ac > floor_a + c_bound && (a.repeat >= 0.5 || a.edge_linked);
    const bool candidate = b.ac > floor_b + c_bound && (b.repeat >= 0.5 || b.edge_linked);
    issue qualification = {0};
    score *rep = &s->summary[REPEAT];

    rms_push(&s->summary[RAW_NEUTRAL_AC], a.ac, b.ac, n);
    rms_push(&s->summary[NEUTRAL_Y], m->y[0], m->y[1], 4.0*n);
    rms_push(&s->summary[NEUTRAL_NOMINAL], hypot(a.ac, length(a.mean)), hypot(b.ac, length(b.mean)), n);
    rms_push(&s->summary[LINE_DC], da, db, n);
    peak_push(&s->summary[LINE_DELTA], m->ac_delta);
    rep->a = rep->n ? fmin(rep->a, a.repeat) : a.repeat;
    rep->b = rep->n ? fmin(rep->b, b.repeat) : b.repeat;
    rep->n = 1.0;

    /* Don't attribute a changed flat vector to the fine ROI. A line-only
     * observation without a control can still record a nominal DC cost. */
    if (!position_confounded && local_growth && (!compared || flat_anchored)) diagnose(s, COST_CAST, name);
    if (compared && (floor_a>c_bound || flat->y[0]>y_bound))
        identify(&qualification, "neutral_flat_not_flat", flat_name);
    if (m->y_delta > y_bound || (compared && flat->y_delta > y_bound))
        identify(&qualification, "neutral_y_changed", name);
    else if (position_confounded)
        identify(&qualification, "neutral_uv_position_uncertain", name);
    else if (m->y_structure[0] <= y_bound + (compared ? flat->y[0] : 0.0) ||
             m->y_structure[1] <= y_bound + (compared ? flat->y[1] : 0.0))
        identify(&qualification, "neutral_y_not_resolved", name);
    if (compared && common_neutral_offset(a.mean,fa,da))
        identify(&qualification, "neutral_baseline_common_offset", name);
    else if (ra > c_bound)
        identify(&qualification, "neutral_baseline_flat_offset", flat_name);
    else if (length(a.mean) > c_bound || da > dc_bound)
        identify(&qualification, "neutral_baseline_offset", name);
    if (compared && common_neutral_offset(b.mean,fb,db))
        identify(&qualification, "neutral_candidate_common_offset", name);
    else if (rb > c_bound)
        identify(&qualification, "neutral_candidate_flat_offset", flat_name);
    else if (length(b.mean) > c_bound && !(flat_anchored && local_growth))
        identify(&qualification, "neutral_candidate_offset_unresolved", name);
    if ((a.ac > floor_a+c_bound && !baseline) || (b.ac > floor_b+c_bound && !candidate))
        identify(&qualification, baseline ? "neutral_candidate_residual_unattributed" :
                           "neutral_chroma_lacks_repeat_evidence", name);
    if (qualification.code) {
        identify(&s->target, qualification.code, qualification.roi);
        return;
    }
    if (!baseline && !candidate) return; /* Quiet ROIs cannot dilute a resolved one. */
    rms_push(&s->summary[TARGET], a.ac, b.ac, n);
    if (baseline) s->baseline = true;
    if (delta < -c_bound) {
        if (baseline) s->better = true;
    } else if (candidate && delta > c_bound) {
        if (!s->worse_roi) s->worse_roi = name;
    }
    /* A stable RMS can still hide motion of the pseudo-color. */
    if (baseline && m->ac_delta > c_bound && fabs(delta) <= c_bound)
        diagnose(s, COST_NEUTRAL_UV, name);
}

static void colors(assessment *s, const isp_eval_p0_layout *layout, const isp_eval_pair_frame *frame,
                   const measurement *m, const wide_stats *ws, size_t i, double n, bool position_confounded)
{
    const isp_eval_p0_region r = layout->regions[i];
    const char *name = r.roi->name;
    const measurement *p = &m[i];
    const double aa = p->uv[0].ac, bb = p->uv[1].ac;
    const bool position_uncertain = p->y_delta>y_bound;
    if (position_uncertain) identify(&s->guard,"color_y_changed",name);
    if (r.kind == ISP_EVAL_P0_ROI_COLOR_FINE) {
        const size_t wi = find(layout, ISP_EVAL_P0_ROI_COLOR_WIDE, r.group);
        const wide_stats *wide = &ws[wi]; /* P0 layout guarantees counterpart. */
        const isp_eval_roi rect = *r.roi;
        const tile a = uv_tile(&frame->a,&rect), b = uv_tile(&frame->b,&rect);
        const tile y = y_tile(&frame->a,&rect);
        const double radius = length(p->uv[0].mean);
        color_span overlap = {0}, self = {0};
        fine_evidence evidence = {0}, independent = {0};
        bool phase, loss;
        rms_push(&s->summary[FINE_AC], aa, bb, n);
        peak_push(&s->summary[FINE_DELTA], p->uv_delta);
        peak_push(&s->summary[FINE_AC_DELTA], p->ac_delta);

        if (wide->measured) {
            const vec unit = unit_vector(wide->color[0],length(wide->color[0]));
            overlap = color_population(a,y,unit);
            if (overlap.present) evidence = fine_structure(a,b,y,unit);
        }
        if (!m[wi].measured) identify(&s->guard, "roi_needs_8x8_uv", layout->regions[wi].roi->name);
        else if (!wide->measured) identify(&s->guard, "wide_color_not_resolved", layout->regions[wi].roi->name);
        else if (!wide->uniform) identify(&s->guard, "wide_not_flat", layout->regions[wi].roi->name);
        else if (!overlap.present)
            identify(&s->guard, "color_group_not_supported", name);
        else if (wide->luma < overlap.low_y-y_bound || wide->luma > overlap.high_y+y_bound)
            identify(&s->guard, "wide_luma_outside_fine_color_support", layout->regions[wi].roi->name);
        else if (!evidence.covered)
            identify(&s->guard, "fine_detail_not_resolved", name);

        /* Certifying retention is stronger than showing damage. One coherent
         * band is sufficient to report local loss. If the wide declaration
         * does not establish the match, the fine region's own resolved color
         * can still supply independent protection evidence. */
        if (!evidence.some && radius > c_bound && p->uv_delta > 0.0) {
            const vec unit = unit_vector(p->uv[0].mean,radius);
            self = color_population(a,y,unit);
            if (self.present) independent = fine_structure(a,b,y,unit);
        }
        {
            const double phase_code = fmax(p->phase,fmax(evidence.local_phase,independent.local_phase));
            peak_push(&s->summary[PHASE],phase_code);
            phase = (evidence.some || independent.some) && phase_code > c_bound;
        }
        if (position_confounded) return; /* Keep every fixed-position observation above. */
        loss = !position_uncertain && !phase && (evidence.some || independent.some) &&
               fmax(aa-bb, fmax(evidence.local_loss,independent.local_loss)) > c_bound;
        if (phase) {
            diagnose(s, COST_PHASE, name);
            /* A phase cue does not erase an observed full-window drop. With
             * both present, neither tells us what a phase-corrected device
             * would have produced, so don't label the drop as desaturation. */
            if (aa-bb > c_bound) diagnose(s, COST_FINE_AC_DROP, name);
        }
        if (loss) diagnose(s, COST_FINE_LOSS, name);
        if (!phase && !loss &&
            (((evidence.some || independent.some) &&
              fmax(p->uv_delta,fmax(evidence.local_change,independent.local_change)) > c_bound) ||
             ((overlap.present || self.present) && length(minus(p->uv[1].mean,p->uv[0].mean)) > c_bound)))
            diagnose(s, COST_FINE_UV, name);
    } else {
        const wide_stats *wide = &ws[i];
        const vec a = wide->color[0], b = wide->color[1];
        const double ra = length(a), rb = length(b);
        const bool uv_position = !position_uncertain && p->ac_delta>c_bound &&
            uv_position_cue(uv_tile(&frame->a,r.roi),uv_tile(&frame->b,r.roi),NULL);
        bool angular_cost = false;
        if(uv_position) identify(&s->guard,"wide_uv_position_uncertain",name);
        peak_push(&s->summary[WIDE_DELTA], p->uv_delta);
        if (!wide->measured) {
            identify(&s->guard, "wide_color_not_resolved", name);
            return;
        }
        rms_push(&s->summary[WIDE_RADIUS], ra, rb, (double)wide->samples);
        /* A UV-only positional alternative can change which material lands
         * in the fixed A support: do not call it radius loss or hue rotation.
         * As with fine color, the shared local Y/UV check, not chart-wide
         * uncertainty alone, decides whether to withhold the observed cost. */
        if (position_uncertain || uv_position) {
            if (!position_confounded && p->uv_delta>c_bound) diagnose(s,COST_WIDE_UV,name);
            return;
        }
        if (position_confounded) return;
        if (!wide->uniform) identify(&s->guard, "wide_not_flat", name);
        if (ra - rb > c_bound) diagnose(s, COST_WIDE_LOSS, name);
        if (rb > wide->ac[1] + c_bound) {
            const double rad = atan2(fabs(a.u*b.v - a.v*b.u), dot(a, b));
            peak_push(&s->summary[HUE], rad * (180.0 / acos(-1.0)));
            angular_cost = 2.0 * fmin(ra, rb) * sin(rad / 2.0) > c_bound;
            if (angular_cost) diagnose(s, COST_HUE, name);
        }
        if (p->uv_delta > c_bound && ra - rb <= c_bound && !angular_cost)
            diagnose(s, COST_WIDE_UV, name);
    }
}

static bool chart_shape_mismatch(const measurement *p)
{
    return p->measured && p->y_delta > y_bound && !p->same_y_shape &&
           fmax(p->y_structure[0],p->y_structure[1]) > y_bound;
}

static bool chart_position_confound(const isp_eval_pair_frame *f, const isp_eval_roi *r, const measurement *p)
{
    const tile y[2] = {y_tile(&f->a,r), y_tile(&f->b,r)};
    if (p->y_delta > y_bound && !p->same_y_shape) return true;
    /* The Y difference can be small in a direction along a line. An
     * alternate common Y/UV position then refutes relative-phase attribution. */
    return p->ac_delta > c_bound && uv_position_cue(uv_tile(&f->a,r),uv_tile(&f->b,r),y);
}

static void inspect(assessment *s, const isp_eval_p0_layout *l, const isp_eval_pair_frame *f)
{
    measurement m[ISP_EVAL_MAX_ROIS] = {0};
    wide_stats ws[ISP_EVAL_MAX_ROIS] = {0};
    size_t mismatches = 0;
    const char *first_mismatch = NULL;
    size_t i;
    for (i = 0; i < l->count; ++i) {
        sample(f, &l->regions[i], &m[i]);
        if (l->regions[i].kind == ISP_EVAL_P0_ROI_COLOR_WIDE)
            ws[i] = wide_support(f,l->regions[i].roi,&m[i]);
        if (m[i].measured && l->regions[i].kind == ISP_EVAL_P0_ROI_NEUTRAL_FINE) {
            const isp_eval_roi *r=l->regions[i].roi;
            const isp_eval_frame_view *const fs[]={&f->a,&f->b};
            unsigned arm;
            for(arm=0;arm<2;++arm) {
                if(m[i].uv[arm].ac>c_bound && m[i].uv[arm].repeat<0.5) {
                    const tile y=y_tile(fs[arm],r);
                    m[i].uv[arm].edge_linked=neutral_edge_link(uv_tile(fs[arm],r),y);
                }
            }
        }
        if (l->regions[i].kind != ISP_EVAL_P0_ROI_NEUTRAL_FLAT && chart_shape_mismatch(&m[i])) {
            if (!first_mismatch) first_mismatch = l->regions[i].roi->name;
            ++mismatches;
        }
    }
    s->chart_geometry_uncertain = mismatches >= 2u;
    if (s->chart_geometry_uncertain)
        identify(&s->guard,"chart_y_geometry_uncertain",first_mismatch);
    for (i = 0; i < l->count; ++i) {
        const isp_eval_p0_region r = l->regions[i];
        const char *name = r.roi->name;
        const double n = (double)r.roi->width * r.roi->height / 4.0;
        const measurement *p = &m[i];
        bool position_confounded;
        if (r.kind == ISP_EVAL_P0_ROI_NEUTRAL_FINE && !s->neutral_roi) s->neutral_roi = name;
        if(r.kind==ISP_EVAL_P0_ROI_NEUTRAL_FLAT) s->flat_declared=true;
        if (!p->measured) {
            if(r.kind==ISP_EVAL_P0_ROI_NEUTRAL_FLAT) {
                if(small_flat_texture(&f->a,r.roi))
                    identify(&s->flat_counterevidence,"neutral_flat_not_flat",name);
                else if(small_flat_texture(&f->b,r.roi))
                    identify(&s->flat_counterevidence,"neutral_candidate_flat_not_flat",name);
                else if(small_flat_cast(uv_tile(&f->a,r.roi)))
                    identify(&s->flat_counterevidence,"neutral_baseline_flat_offset",name);
                else if(small_flat_cast(uv_tile(&f->b,r.roi)))
                    identify(&s->flat_counterevidence,"neutral_candidate_flat_offset",name);
            } else {
                identify(r.kind==ISP_EVAL_P0_ROI_NEUTRAL_FINE ? &s->target : &s->guard,"roi_needs_8x8_uv",name);
            }
            continue;
        }
        position_confounded = s->chart_geometry_uncertain && chart_position_confound(f,r.roi,p);
        peak_push(&s->summary[Y_DELTA], p->y_delta);
        if (p->y_delta > y_bound && !position_confounded) diagnose(s, COST_Y, name);
        switch (r.kind) {
        case ISP_EVAL_P0_ROI_NEUTRAL_FINE: {
            const size_t j = find_flat(l, m, r.group);
            neutral(s, p, j < l->count ? &m[j] : NULL, name, j < l->count ? l->regions[j].roi->name : NULL,
                    n,position_confounded);
            break;
        }
        case ISP_EVAL_P0_ROI_NEUTRAL_FLAT: {
            const double a = length(p->uv[0].mean), b = length(p->uv[1].mean);
            rms_push(&s->summary[FLAT_RADIUS], a, b, n);
            if (!position_confounded && (b-a > c_bound || p->ac_delta > c_bound || (b >= a && p->uv_delta > c_bound)))
                diagnose(s, COST_FLAT_CAST, name);
            if (p->uv[0].ac > c_bound || p->y[0] > y_bound)
                identify(&s->flat_counterevidence, "neutral_flat_not_flat", name);
            if (p->y_delta > y_bound) identify(&s->flat_counterevidence, "neutral_flat_y_changed", name);
            if (a>c_bound) identify(&s->flat_counterevidence,"neutral_baseline_flat_offset",name);
            if (b>c_bound) identify(&s->flat_counterevidence,"neutral_candidate_flat_offset",name);
            break;
        }
        default:
            colors(s, l, f, m, ws, i, n,position_confounded);
            break;
        }
    }
}

static bool is_peak(enum row r)
{
    return r == LINE_DELTA || (r >= FINE_DELTA && r <= Y_DELTA);
}

static isp_eval_status finish(isp_eval_module_result *out, const assessment *s, const char *input_problem,
                              isp_eval_error *err)
{
    char reason[ISP_EVAL_REASON_MAX] = {0}, target_reason[ISP_EVAL_REASON_MAX] = {0}, note[ISP_EVAL_REASON_MAX] = {0};
    size_t i, len = 0;
    bool costed = false;
    issue target_fault = s->target.code ? s->target : s->flat_counterevidence, fault;
    /* A measured quiet baseline cannot establish a benefit, but paired
     * measurements with a resolved, above-budget B increase can establish
     * worsening. With neither form of evidence, leave the target invalid
     * and keep the raw neutral observations in their non-target rows. */
    if (!target_fault.code && !s->baseline && !s->worse_roi)
        target_fault = (issue){"no_baseline_false_color_evidence", s->neutral_roi ? s->neutral_roi : "neutral_fine"};
    if (target_fault.code)
        (void)snprintf(target_reason,sizeof(target_reason),"%s:%s",target_fault.code,target_fault.roi);
    fault = s->target.code || s->flat_counterevidence.code ? target_fault : s->guard.code ? s->guard : target_fault;
    for (i = 0; i < ROWS; ++i) {
        const score q = s->summary[i];
        isp_eval_metric_result *m = isp_eval_module_result_add_metric(out, rows[i].id, rows[i].label,
            i == TARGET ? ISP_EVAL_METRIC_ROLE_TARGET : ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
            rows[i].direction, rows[i].unit);
        if (!m) return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "chart_metric_capacity");
        if (i == TARGET && (input_problem || target_fault.code)) {
            isp_eval_metric_set_invalid(m,input_problem ? input_problem : target_reason);
        } else if (q.n > 0.0) {
            const bool plain = is_peak((enum row)i) || i == REPEAT;
            const double a = plain ? q.a : sqrt(q.a / q.n);
            const double b = plain ? q.b : sqrt(q.b / q.n);
            if (!value_finite(a) || !value_finite(b) || !value_finite(b-a))
                return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "chart_nonfinite_measurement");
            isp_eval_metric_set_valid(m, a, b);
        } else {
            const char *why = input_problem ? input_problem : "insufficient_roi_support";
            if (!input_problem && i == FLAT_RADIUS)
                why = s->flat_declared ? "optional_flat_undersupported" : "optional_flat_absent";
            if (!input_problem && i == WIDE_RADIUS) why = "wide_chroma_no_resolved_plateau";
            if (!input_problem && i == HUE) why = "wide_hue_not_resolved_in_both_arms";
            isp_eval_metric_set_invalid(m, why);
        }
    }
    for (i = 0; i < COSTS; ++i) {
        if (s->costs[i]) {
            const int wrote = snprintf(note + len, sizeof(note) - len, "%s%s:%s",
                                       costed ? ";" : "", cost_names[i], s->costs[i]);
            costed = true;
            if (wrote > 0) {
                const size_t size = (size_t)wrote;
                len += size < sizeof(note) - len ? size : sizeof(note) - len - 1u;
            }
        }
    }
    if (s->guard.code) {
        if (costed && s->chart_geometry_uncertain)
            (void)snprintf(note + len, sizeof(note) - len, ";guard:%s:%s", s->guard.code, s->guard.roi);
        else if (costed) (void)snprintf(note + len, sizeof(note) - len, ";guard:%s", s->guard.roi);
        else (void)snprintf(note, sizeof(note), "guard:%s:%s", s->guard.code, s->guard.roi);
    } else if (s->worse_roi) {
        if (costed) (void)snprintf(note + len, sizeof(note) - len, ";target_worse:%s", s->worse_roi);
        else (void)snprintf(note, sizeof(note), "measured_guards_within_budget;target_worse:%s", s->worse_roi);
    }
    if (costed) isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_COST, note);
    else if (s->guard.code || input_problem)
        isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, input_problem ? input_problem : note);
    else isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_CLEAN,
                                                note[0] ? note : "measured_chart_regions_within_code_budget");

    if (input_problem) {
        isp_eval_module_result_set_unverified(out, input_problem);
    } else {
        /* Required guard failure prohibits improvement even if another guard
         * found a cost, without suppressing an independently valid target. */
        if (fault.code) {
            (void)snprintf(reason, sizeof(reason), "%s:%s", fault.code, fault.roi);
            isp_eval_module_result_set_unverified(out, reason);
        } else if (s->worse_roi) {
            out->target_outcome = ISP_EVAL_OUTCOME_WORSE;
        } else if (s->better && out->metrics[TARGET].a_value - out->metrics[TARGET].b_value > c_bound) {
            out->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
        } else {
            out->target_outcome = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
        }
    }
    isp_eval_error_clear(err);
    return isp_eval_module_result_finalize(out, err);
}

isp_eval_status isp_eval_eval_false_color_chart(const isp_eval_eval_input *input, isp_eval_module_result *out,
                                               isp_eval_error *err)
{
    isp_eval_p0_layout layout;
    isp_eval_p0_reader reader;
    isp_eval_pair_frame frame;
    isp_eval_error local;
    assessment s = {0};
    isp_eval_status st;
    bool scored = false;
    if (!input || !out) return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "chart_null_input_or_result");
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_FALSE_COLOR_CHART);
    isp_eval_error_clear(&local);
    st = isp_eval_p0_open(input, ISP_EVAL_MODULE_FALSE_COLOR_CHART, &layout, &reader, &local);
    if (st == ISP_EVAL_OK) {
        while ((st = isp_eval_p0_next(&reader, &frame, &local)) == ISP_EVAL_OK) {
            if (frame.is_warmup) continue;
            if (scored || frame.frame_index != input->manifest->start_frame)
                return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "chart_unexpected_scoring_scope");
            inspect(&s, &layout, &frame);
            scored = true;
        }
        if (st == ISP_EVAL_EOF && scored) return finish(out, &s, NULL, err);
    }
    if (st == ISP_EVAL_ERR_INTERNAL || st == ISP_EVAL_ERR_INVALID_ARG || st == ISP_EVAL_ERR_NO_MEMORY)
        return isp_eval_error_set(err, st, local.message);
    return finish(out, &s, local.message[0] ? local.message : "missing_chart_scoring_pair", err);
}
