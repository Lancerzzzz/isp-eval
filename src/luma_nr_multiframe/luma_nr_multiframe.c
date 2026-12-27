#include "y_stats.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum metric_id {
    M_NOISE, M_WEAK, M_STRONG, M_MEAN, M_CONTRAST, M_SPAN, M_CLIP,
    M_LAG, M_FINGERPRINT, M_FRAME_COUNT, M_SUPPORT, M_SCRATCH,
    M_WINDOW_RMS, M_CROSS_CORR, M_CROSS_LAG, M_FLAT_SUPPORT, M_COUNT
} metric_id;

typedef struct y_metrics {
    isp_eval_metric_result *row[M_COUNT];
} y_metrics;

typedef struct y_state {
    y_patch patch[ISP_EVAL_MAX_ROIS];
    size_t count, bytes;
    uint64_t history[2][ISP_EVAL_P0_MAX_NR_FRAMES];
    unsigned n, dup[2], repeat_lag, repeat_arm;
    unsigned local_repeat_lag, local_repeat_arm;
    unsigned no_anchor[3];
    bool shift_y, shift_uv;
    const isp_eval_roi *first_shift, *first_uv_shift;
    unsigned uv_scope;
    const isp_eval_roi *local_repeat_roi;
    y_local_work *local_work;
} y_state;

static bool add_metrics(isp_eval_module_result *out, y_metrics *m)
{
    static const struct {
        const char *id, *label, *unit;
        isp_eval_metric_direction dir;
    } spec[] = {
        {"luma_temporal_noise", "Flat Y temporal RMS", "Y code", ISP_EVAL_DIR_LOWER_IS_BETTER},
        {"weak_y_detail", "Stable weak Y detail (limiting support)", "Y code", ISP_EVAL_DIR_HIGHER_IS_BETTER},
        {"strong_y_detail", "Stable strong Y detail (limiting support)", "Y code", ISP_EVAL_DIR_HIGHER_IS_BETTER},
        {"y_anchor_mean", "Y mean (largest A/B difference ROI)", "Y code", ISP_EVAL_DIR_NONE},
        {"y_anchor_contrast", "Y contrast between darkest/brightest A ROIs", "Y code", ISP_EVAL_DIR_NONE},
        {"y_anchor_span", "Max within-arm ROI brightness span", "Y code", ISP_EVAL_DIR_NONE},
        {"y_clipped_fraction", "Max ROI frame clipping fraction", "fraction", ISP_EVAL_DIR_NONE},
        {"y_lag_departure", "Signed largest ROI Y lag departure relative to tolerance", "ratio", ISP_EVAL_DIR_NONE},
        {"y_repeated_roi_frames", "Repeated Y ROI fingerprint frames", "frames", ISP_EVAL_DIR_NONE},
        {"y_scoring_frames", "Scoring frame pairs read", "frames", ISP_EVAL_DIR_NONE},
        {"y_weak_coefficients", "Coefficients in the limiting weak support", "coefficients", ISP_EVAL_DIR_NONE},
        {"y_eval_scratch", "Y evaluator owned scratch (excluding views)", "bytes", ISP_EVAL_DIR_NONE},
        {"y_window_temporal_rms", "Declared primary window RMS (raw diagnostic)", "Y code", ISP_EVAL_DIR_NONE},
        {"y_cross_arm_correlation", "Pair-level nonzero-lag peak correlation (same value both columns)", "ratio",
         ISP_EVAL_DIR_NONE},
        {"y_cross_arm_peak_lag", "Pair-level signed lag at peak (same value both columns)", "frames",
         ISP_EVAL_DIR_NONE},
        {"y_flat_pixels_eligible", "Primary pixels eligible for flat Y statistics", "pixels", ISP_EVAL_DIR_NONE}
    };
    size_t i;
    _Static_assert(sizeof(spec) / sizeof(spec[0]) == M_COUNT, "metric table");
    _Static_assert(M_COUNT <= ISP_EVAL_MAX_METRICS, "metric budget");
    for (i = 0; i < M_COUNT; ++i) {
        m->row[i] = isp_eval_module_result_add_metric(out, spec[i].id, spec[i].label,
            i == M_NOISE ? ISP_EVAL_METRIC_ROLE_TARGET : ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
            spec[i].dir, spec[i].unit);
        if (!m->row[i]) return false;
        isp_eval_metric_set_invalid(m->row[i], "not_measured");
    }
    return true;
}

static void metric(y_metrics m, metric_id id, double a, double b)
{
    if (isfinite(a) && isfinite(b) && isfinite(b - a)) isp_eval_metric_set_valid(m.row[id], a, b);
    else isp_eval_metric_set_invalid(m.row[id], "nonfinite_statistic");
}

static isp_eval_status unverified(isp_eval_module_result *out, y_metrics m, const char *reason, isp_eval_error *err)
{
    unsigned i;
    for (i = 0; i < M_COUNT; ++i)
        if (!m.row[i]->valid) isp_eval_metric_set_invalid(m.row[i], reason);
    isp_eval_module_result_set_unverified(out, reason);
    return isp_eval_module_result_finalize(out, err);
}

static void free_state(y_state *s)
{
    size_t i;
    if (!s) return;
    for (i = 0; i < s->count; ++i) y_patch_free(&s->patch[i]);
    free(s->local_work);
    free(s);
}

static y_state *open_state(const isp_eval_p0_layout *layout, unsigned n)
{
    size_t i;
    y_state *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->count = layout->count;
    /* Supported builds: reserve the evaluator's active call chain, not just
     * its own frame. See module docs for measured GCC chains and limits. */
    s->bytes = sizeof(*s) + 16u * 1024u;
    if (n >= 7u) {
        size_t bytes = y_local_work_size();
        if (bytes > ISP_EVAL_P0_MAX_SCRATCH_BYTES - s->bytes ||
            !(s->local_work = calloc(1, bytes))) {
            free_state(s);
            return NULL;
        }
        s->bytes += bytes;
    }
    for (i = 0; i < s->count; ++i) {
        if (!y_patch_init(&s->patch[i], &layout->regions[i], n, &s->bytes)) {
            free_state(s);
            return NULL;
        }
    }
    return s;
}

enum { UV_CROSS = 1u, UV_TIME = 2u };

static void merge_y(y_state *s, y_patch *p, y_anchor_vote v, bool cross)
{
    if (!v.shift) return;
    if (cross) p->cross_y = true;
    else p->motion_y = true;
    s->shift_y = true;
    if (!s->first_shift) s->first_shift = p->roi;
}

static void uv_confirm(y_patch *p, unsigned scope)
{
    p->uv_scope |= scope;
    p->shift_uv = true;
}

static void uv_vote(y_patch *p, const isp_eval_frame_view *v, unsigned k, const uint16_t *ref,
                    unsigned t, unsigned arm, bool cross, y_anchor_vote vote)
{
    if (!vote.shift) return;
    if (cross) {
        uint8_t *first = &p->uv_cross[k - 1][vote.offset];
        if (y_uv_spatial_vote(p, v, k, ref, vote.offset) ||
            (*first && t + 1u > (unsigned)*first + 1u)) uv_confirm(p, UV_CROSS);
        if (!*first) *first = (uint8_t)(t + 1u);
    } else if (y_uv_spatial_vote(p, v, k, ref, vote.offset)) {
        if (t < 2u) p->uv_epoch[k - 1][arm] = true;
        else uv_confirm(p, UV_TIME);
    }
}

static void uv_finish(y_state *s)
{
    for (size_t i = 0; i < s->count; ++i) {
        y_patch *p = &s->patch[i];
        if (!p->shift_uv) continue;
        if (!s->first_uv_shift || (!(s->uv_scope & UV_CROSS) && (p->uv_scope & UV_CROSS)))
            s->first_uv_shift = p->roi;
        s->uv_scope |= p->uv_scope;
        s->shift_uv = true;
    }
}

static void push(y_state *s, const isp_eval_pair_frame *f, y_phase phase)
{
    const isp_eval_frame_view *v[2] = {&f->a, &f->b};
    uint64_t h[2] = {UINT64_C(14695981039346656037), UINT64_C(14695981039346656037)};
    bool identified[3] = {false, false, false};
    unsigned a, j, c;
    size_t i;
    for (i = 0; i < s->count; ++i) {
        y_patch *p = &s->patch[i];
        for (a = 0; a < 2; ++a) {
            uint64_t q = y_patch_push(p, v[a], a, s->n, phase, UINT64_C(14695981039346656037));
            h[a] = (h[a] ^ q) * UINT64_C(1099511628211);
            for (j = s->n; j > 0 && !p->repeated; --j) if (p->fingerprints[a][j - 1] == q) {
                p->repeated = true;
                if (!s->local_repeat_lag) {
                    s->local_repeat_lag = s->n - (j - 1);
                    s->local_repeat_arm = a;
                    s->local_repeat_roi = p->roi;
                }
            }
            p->fingerprints[a][s->n] = q;
        }
        for (c = 0; c < 3; ++c) {
            uint16_t now[Y_ANCHOR_MAX];
            y_anchor_vote vote;
            y_anchor_take(p, v[0], c, now);
            if (s->n == 0) {
                y_anchor_take(p, v[0], c, p->anchor[c][0]);
                y_anchor_take(p, v[1], c, p->anchor[c][1]);
            } else for (a = 0; a < 2; ++a) {
                vote = y_anchor(p, v[a], c, p->anchor[c][a]);
                if (c == 0) {
                    identified[a] |= vote.agree;
                    merge_y(s, p, vote, false);
                } else {
                    uv_vote(p, v[a], c, p->anchor[c][a], s->n, a, false, vote);
                    if (s->n == 1) y_anchor_take(p, v[a], c, p->anchor[c][a]);
                    if (s->n >= 2 && vote.agree && p->uv_epoch[c - 1][a]) uv_confirm(p, UV_TIME);
                }
            }
            vote = y_anchor(p, v[1], c, now);
            if (c == 0) {
                identified[2] |= vote.agree;
                merge_y(s, p, vote, true);
            } else uv_vote(p, v[1], c, now, s->n, 1u, true, vote);
        }
    }
    for (a = 0; a < 3; ++a)
        if ((a == 2 || s->n != 0) && !identified[a]) ++s->no_anchor[a];
    for (a = 0; a < 2; ++a) {
        for (j = s->n; j > 0; --j) if (s->history[a][j - 1] == h[a]) {
            ++s->dup[a];
            if (!s->repeat_lag) {
                s->repeat_lag = s->n - (j - 1);
                s->repeat_arm = a;
            }
            break;
        }
        s->history[a][s->n] = h[a];
    }
    ++s->n;
}

static bool cross_lag(const y_state *s)
{
    unsigned i, j;
    for (i = 0; i < s->n; ++i) {
        if (s->history[0][i] == s->history[1][i]) continue;
        for (j = 0; j < s->n; ++j) {
            if (j != i && s->history[0][i] == s->history[1][j] &&
                          s->history[0][j] != s->history[1][j]) return true;
        }
    }
    return false;
}

typedef struct finding {
    const isp_eval_roi *not_flat, *weak_missing, *strong_missing;
    const isp_eval_roi *level_roi, *tone_roi, *drift_roi, *color_roi, *uv_cost_roi, *clip_roi;
    const isp_eval_roi *flat_history, *guard_history;
    const isp_eval_roi *flat_drift, *flat_clip, *flat_color, *flat_level;
    const isp_eval_roi *noisy_roi, *peak_roi, *short_roi;
    const isp_eval_roi *local_flat_roi, *local_guard_roi;
    const isp_eval_roi *weak_geometry, *strong_geometry, *split_guard_shift;
    const isp_eval_roi *local_guard_shift;
    y_detail weak, strong, weak_candidate, strong_candidate;
    y_pairing pairing;
    y_local_time local_flat, local_guard;
    double rms[2], window_rms[2], level[2], span[2], contrast[2], clip[2], lag[2];
    size_t pixels;
    unsigned short_blocks, shift_x, shift_y;
    y_short_result short_result;
    bool flat_small, contrast_valid, tone_cost, clip_cost, strong_seen, lag_valid[2];
} finding;

static bool local_bad(y_local_time t)
{
    return t.offset != 0 || t.lag != 0;
}

static bool better_local(y_local_time t, y_local_time current)
{
    if (!local_bad(t)) return false;
    if ((t.offset != 0) != (current.offset != 0)) return t.offset != 0;
    return t.tiles > current.tiles;
}

static double mean(const y_patch *p, unsigned a, unsigned k, unsigned n)
{
    return (double)p->mean_sum[k][a] / ((double)(p->pixels / (k == 0 ? 1u : 4u)) * n);
}

static bool uv_level_evidence(const y_patch *p, y_phase phase, unsigned n)
{
    for (unsigned k = 0; k < 2; ++k) {
        double delta = mean(p, 1, k + 1, n) - mean(p, 0, k + 1, n);
        double sign = delta < 0 ? -1.0 : 1.0;
        if (fabs(delta) <= 3.0 || p->mean_max[k + 1][0] - p->mean_min[k + 1][0] > 3.0 ||
                                 p->mean_max[k + 1][1] - p->mean_min[k + 1][1] > 3.0) continue;
        double first = (double)p->uv_split_sum[k][1][0] - (double)p->uv_split_sum[k][0][0];
        double last = (double)p->uv_split_sum[k][1][1] - (double)p->uv_split_sum[k][0][1];
        double sites = (double)(p->pixels / 4u);
        if (sign * first > 3.0 * sites * phase.first && sign * last > 3.0 * sites * phase.last) return true;
    }
    return false;
}

static bool geometry_evidence(const y_state *s);

typedef struct guard_observation {
    y_detail detail;
    y_geometry split;
    bool usable, flat, uv_comparable, edge_unknown;
} guard_observation;

static finding summarize(y_state *s, y_phase phase)
{
    finding r = {0};
    guard_observation guards[ISP_EVAL_MAX_ROIS];
    const y_patch *low = NULL, *high = NULL, *flat_low = NULL, *flat_high = NULL, *tone_low = NULL, *tone_high = NULL;
    size_t pixels = 0, i;
    unsigned a, k, n = s->n;
    double sse[2] = {0}, window_sse[2] = {0};
    r.short_result = Y_SHORT_NO_CONSENSUS;
    for (i = 0; i < s->count; ++i) {
        y_patch *p = &s->patch[i];
        double ma = mean(p, 0, 0, n), mb = mean(p, 1, 0, n);
        y_detail d = y_patch_detail(p, phase);
        y_pairing pair = y_patch_pairing(p, n);
        y_local_time local = y_patch_local_time(p, n, s->local_work);
        bool history = p->repeated, drift = false, structure = false, clipped = false, color_change = false;
        guard_observation *g = &guards[i];
        *g = (guard_observation){d, Y_GEOMETRY_UNKNOWN, false, false, false, false};
        if (pair.valid && (!r.pairing.valid || (pair.suspect && !r.pairing.suspect) ||
            (pair.suspect && r.pairing.suspect && pair.peak - pair.zero > r.pairing.peak - r.pairing.zero) ||
            (!pair.suspect && !r.pairing.suspect &&
             fmax(pair.zero, pair.peak) > fmax(r.pairing.zero, r.pairing.peak)))) {
            r.pairing = pair;
            r.peak_roi = p->roi;
        }
        if (!r.level_roi || fabs(mb - ma) > fabs(r.level[1] - r.level[0])) {
            r.level_roi = p->roi;
            r.level[0] = ma;
            r.level[1] = mb;
        }
        if (!low || ma < mean(low, 0, 0, n)) low = p;
        if (!high || ma > mean(high, 0, 0, n)) high = p;
        for (a = 0; a < 2; ++a) {
            double span = p->mean_max[0][a] - p->mean_min[0][a];
            y_temporal t = y_patch_temporal(p, a, n);
            r.span[a] = fmax(r.span[a], span);
            if (y_patch_common_drift(p, a, n)) drift = true;
            if (t.dependent) history = true;
            if (t.valid) {
                if (fabs(t.departure) > fabs(r.lag[a])) r.lag[a] = t.departure;
                r.lag_valid[a] = true;
            }
            if (p->max_clip[a] > .01 && !r.clip_roi) r.clip_roi = p->roi;
            if (p->max_clip[a] > .01) clipped = true;
            r.clip[a] = fmax(r.clip[a], p->max_clip[a]);
        }
        if (drift && !r.drift_roi) r.drift_roi = p->roi;
        if (p->max_clip[1] - p->max_clip[0] > .01) r.clip_cost = true;
        for (k = 1; k < 3; ++k) {
            if (p->mean_max[k][0] - p->mean_min[k][0] > 3 ||
                p->mean_max[k][1] - p->mean_min[k][1] > 3 ||
                fabs(mean(p, 1, k, n) - mean(p, 0, k, n)) > 3) {
                if (!r.color_roi) r.color_roi = p->roi;
                color_change = true;
            }
        }
        g->uv_comparable = !history && !drift && !clipped && !local_bad(local);
        if (p->kind == ISP_EVAL_P0_ROI_Y_FLAT) {
            double local_rms[2], q[2];
            y_short_result sr = Y_SHORT_NO_CONSENSUS;
            pixels += p->pixels;
            if (!flat_low || ma < mean(flat_low, 0, 0, n)) flat_low = p;
            if (!flat_high || ma > mean(flat_high, 0, 0, n)) flat_high = p;
            if (p->pixels < 64) r.flat_small = true;
            if (history && !r.flat_history) r.flat_history = p->roi;
            if (drift && !r.flat_drift) r.flat_drift = p->roi;
            if (clipped && !r.flat_clip) r.flat_clip = p->roi;
            if (color_change && !r.flat_color) r.flat_color = p->roi;
            if (fabs(mb - ma) > 2 && !r.flat_level) r.flat_level = p->roi;
            for (a = 0; a < 2; ++a) {
                q[a] = y_patch_sse(p, a, n);
                window_sse[a] += q[a];
                local_rms[a] = sqrt(q[a] / ((double)p->pixels * (n - 1)));
                if (d.power[a] > .85 * .85 && d.power[a] > 2 * d.disagreement[a]) structure = true;
            }
            if (!structure) structure = y_patch_coarse_structure(p, phase, n);
            g->flat = !structure;
            if (structure && !r.not_flat) r.not_flat = p->roi;
            if (better_local(local, r.local_flat)) {
                r.local_flat = local;
                r.local_flat_roi = p->roi;
            }
            if (n < Y_MIN_SCORING) {
                sr = y_patch_short(p, n, local_rms);
                if (!r.short_roi) {
                    if (sr < Y_SHORT_GAIN) { r.short_roi = p->roi; r.short_result = sr; }
                    else if (r.short_blocks && r.short_result != sr) {
                        r.short_roi = p->roi; r.short_result = Y_SHORT_SPLIT_DISAGREEMENT;
                    } else {
                        unsigned b = p->short_cols * p->short_rows;
                        r.short_result = sr;
                        if (!r.short_blocks || b < r.short_blocks) r.short_blocks = b;
                    }
                }
            }
            if (p->pixels >= 64 && !history && !drift && !structure && !clipped && !local_bad(local)) {
                r.pixels += p->pixels;
                sse[0] += q[0]; sse[1] += q[1];
                if ((n >= Y_MIN_SCORING || sr == Y_SHORT_REVERSE) &&
                    local_rms[1] - local_rms[0] >= fmax(.25, .10 * local_rms[0]) && !r.noisy_roi)
                    r.noisy_roi = p->roi;
            }
        } else {
            unsigned shift_x, shift_y;
            if (p->kind == ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE && !p->motion_y && !p->shift_uv &&
                (d.loss || d.artifact) && y_mask_local_shift(p, phase, &shift_x, &shift_y)) {
                p->local_y = true;
                if (!r.local_guard_shift) {
                    r.local_guard_shift = p->roi;
                    r.shift_x = p->roi->x + shift_x;
                    r.shift_y = p->roi->y + shift_y;
                }
                g->detail = y_patch_unshifted_detail(p, phase);
                g->split = g->detail.evidence ? Y_GEOMETRY_SAME : Y_GEOMETRY_SHIFT;
            } else if (!p->motion_y && !p->shift_uv && d.evidence) {
                g->split = y_detail_geometry(p, phase, &d);
                if (g->split != Y_GEOMETRY_SHIFT && (d.width != p->roi->width || d.height != p->roi->height)) {
                    y_detail whole = {0};
                    whole.width = p->roi->width;
                    whole.height = p->roi->height;
                    if (y_detail_geometry(p, phase, &whole) == Y_GEOMETRY_SHIFT) g->split = Y_GEOMETRY_SHIFT;
                }
                if (g->split == Y_GEOMETRY_SHIFT && !r.split_guard_shift) r.split_guard_shift = p->roi;
                if (p->kind == ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE && g->split != Y_GEOMETRY_SHIFT &&
                    (d.loss || d.artifact) && y_detail_crop_ambiguous(p, phase, &d)) {
                    g->edge_unknown = true;
                    if (!r.weak_geometry) r.weak_geometry = p->roi;
                    g->detail = y_patch_unshifted_detail(p, phase);
                    g->split = g->detail.evidence ? Y_GEOMETRY_SAME : Y_GEOMETRY_UNKNOWN;
                }
            }
            if (better_local(local, r.local_guard)) {
                r.local_guard = local;
                r.local_guard_roi = p->roi;
            }
            if (history && !r.guard_history) r.guard_history = p->roi;
            history |= local_bad(local);
            g->usable = !history && !drift && !clipped;
            if (p->kind == ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE) {
                if ((!d.evidence || history || drift || clipped) && !r.weak_missing) r.weak_missing = p->roi;
                if (y_better_detail(d, r.weak_candidate)) r.weak_candidate = d;
            } else {
                r.strong_seen = true;
                if ((!d.evidence || history || drift || clipped) && !r.strong_missing) r.strong_missing = p->roi;
                if (y_better_detail(d, r.strong_candidate)) r.strong_candidate = d;
            }
        }
    }
    /* Another ROI's shift invalidates the overall comparison, but not a
     * guard with its own corroborated zero-offset support. Source pairing
     * and arm instability are not overridden by this spatial evidence. */
    for (i = 0; i < s->count; ++i) {
        const y_patch *p = &s->patch[i];
        const guard_observation *g = &guards[i];
        bool shape = g->split != Y_GEOMETRY_SHIFT && !p->motion_y && !p->shift_uv;
        bool shape_only = g->detail.artifact && !g->detail.loss;
        bool geometry = shape &&
            (g->split == Y_GEOMETRY_SAME ||
             (!shape_only && geometry_evidence(s) && !r.split_guard_shift && !r.local_guard_shift));
        double ma = mean(p, 0, 0, n), delta = mean(p, 1, 0, n) - ma;
        /* Tone is a separate observation, not automatically the ROI that
         * maximizes the raw coordinate difference. A flat, uniform offset
         * in an independent interior can survive another ROI's veto. */
        if (fabs(r.level[1] - r.level[0]) >= 1.0 && shape && !p->local_y && !g->edge_unknown &&
            (geometry || (g->flat && !p->cross_y)) && y_interior_level(p, phase, delta)) {
            if (fabs(delta) > 2.0 && !r.tone_roi) r.tone_roi = p->roi;
            if (!tone_low || ma < mean(tone_low, 0, 0, n)) tone_low = p;
            if (!tone_high || ma > mean(tone_high, 0, 0, n)) tone_high = p;
        }
        if (!r.uv_cost_roi && g->uv_comparable && shape && !p->local_y && !g->edge_unknown &&
            (g->split == Y_GEOMETRY_SAME || (!p->cross_y && (geometry || g->flat))) &&
            uv_level_evidence(p, phase, n)) r.uv_cost_roi = p->roi;
        if (p->kind != ISP_EVAL_P0_ROI_Y_FLAT && g->detail.evidence) {
            bool weak = p->kind == ISP_EVAL_P0_ROI_Y_WEAK_TEXTURE;
            const isp_eval_roi **bad = weak ? &r.weak_geometry : &r.strong_geometry;
            y_detail *qualified = weak ? &r.weak : &r.strong;
            if (!geometry && !*bad) *bad = p->roi;
            if (geometry && g->usable && y_better_detail(g->detail, *qualified)) *qualified = g->detail;
        } else if (p->local_y && !r.weak_geometry) r.weak_geometry = p->roi;
    }
    for (a = 0; a < 2; ++a) {
        r.window_rms[a] = sqrt(window_sse[a] / ((double)pixels * (n - 1)));
        if (r.pixels) r.rms[a] = sqrt(sse[a] / ((double)r.pixels * (n - 1)));
        r.contrast[a] = mean(high, a, 0, n) - mean(low, a, 0, n);
    }
    r.contrast_valid = r.contrast[0] >= 16;
    if (flat_low && flat_high && !r.flat_level) {
        double ca = mean(flat_high, 0, 0, n) - mean(flat_low, 0, 0, n);
        double cb = mean(flat_high, 1, 0, n) - mean(flat_low, 1, 0, n);
        if (ca >= 16 && fabs(cb - ca) >= 2 && fabs(cb - ca) > .05 * ca) r.flat_level = flat_high->roi;
    }
    if (!r.tone_roi && tone_low && tone_high) {
        double ca = mean(tone_high, 0, 0, n) - mean(tone_low, 0, 0, n);
        double cb = mean(tone_high, 1, 0, n) - mean(tone_low, 1, 0, n);
        if (ca >= 16 && fabs(cb - ca) >= 2 && fabs(cb - ca) > .05 * ca) r.tone_roi = tone_high->roi;
    }
    r.tone_cost = r.tone_roi != NULL;
    return r;
}

static void roi_reason(char *text, const char *reason, const isp_eval_roi *roi);

static void diagnostic(y_metrics m, const finding *r, const y_state *s, const char *target_reason,
                       bool matching)
{
    char reason[ISP_EVAL_REASON_MAX];
    if (*target_reason) isp_eval_metric_set_invalid(m.row[M_NOISE], target_reason);
    else metric(m, M_NOISE, r->rms[0], r->rms[1]);
    metric(m, M_WINDOW_RMS, r->window_rms[0], r->window_rms[1]);
    metric(m, M_FLAT_SUPPORT, (double)r->pixels, (double)r->pixels);
    metric(m, M_MEAN, r->level[0], r->level[1]);
    metric(m, M_SPAN, r->span[0], r->span[1]);
    metric(m, M_CLIP, r->clip[0], r->clip[1]);
    if (r->lag_valid[0] && r->lag_valid[1]) metric(m, M_LAG, r->lag[0], r->lag[1]);
    else isp_eval_metric_set_invalid(m.row[M_LAG], "insufficient_temporal_variation_for_lag_ratio");
    if (r->pairing.valid) {
        metric(m, M_CROSS_CORR, r->pairing.peak, r->pairing.peak);
        metric(m, M_CROSS_LAG, r->pairing.lag, r->pairing.lag);
    } else {
        isp_eval_metric_set_invalid(m.row[M_CROSS_CORR], "insufficient_differenced_pairing_support");
        isp_eval_metric_set_invalid(m.row[M_CROSS_LAG], "insufficient_differenced_pairing_support");
    }
    metric(m, M_FINGERPRINT, s->dup[0], s->dup[1]);
    metric(m, M_FRAME_COUNT, s->n, s->n);
    metric(m, M_SCRATCH, (double)s->bytes, (double)s->bytes);
    if (r->contrast_valid) metric(m, M_CONTRAST, r->contrast[0], r->contrast[1]);
    else isp_eval_metric_set_invalid(m.row[M_CONTRAST], "insufficient_y_level_separation");
    if (r->weak.evidence && matching) {
        metric(m, M_WEAK, sqrt(r->weak.power[0]), sqrt(fmax(0, r->weak.power[1])));
        metric(m, M_SUPPORT, (double)r->weak.coeff, (double)r->weak.coeff);
    } else {
        roi_reason(reason, !matching ? "guard_source_pairing_unverified" :
            (r->weak_geometry ? "guard_local_alignment_unverified" :
            (r->weak_candidate.evidence ? "weak_detail_temporal_or_exposure_support_unverified" :
                                          "weak_detail_below_split_evidence_floor")),
            matching ? r->weak_geometry : NULL);
        isp_eval_metric_set_invalid(m.row[M_WEAK], reason);
        isp_eval_metric_set_invalid(m.row[M_SUPPORT], "no_measured_weak_support");
    }
    if (r->strong.evidence && matching)
        metric(m, M_STRONG, sqrt(r->strong.power[0]), sqrt(fmax(0, r->strong.power[1])));
    else {
        roi_reason(reason, !r->strong_seen ? "optional_strong_roi_missing" :
            (!matching ? "guard_source_pairing_unverified" :
            (r->strong_geometry ? "guard_local_alignment_unverified" : (r->strong_candidate.evidence ?
              "strong_detail_temporal_or_exposure_support_unverified" : "strong_detail_below_split_evidence_floor"))),
            matching ? r->strong_geometry : NULL);
        isp_eval_metric_set_invalid(m.row[M_STRONG], reason);
    }
}

static void roi_reason(char *text, const char *reason, const isp_eval_roi *roi)
{
    (void)snprintf(text, ISP_EVAL_REASON_MAX, "%s%s%s", reason, roi ? ":" : "", roi ? roi->name : "");
}

static bool geometry_evidence(const y_state *s)
{
    return !s->shift_y && !s->shift_uv && !s->no_anchor[0] && !s->no_anchor[1] && !s->no_anchor[2];
}

static bool match_evidence(const y_state *s, const finding *r)
{
    return !s->repeat_lag && !cross_lag(s) && !r->pairing.suspect;
}

static void local_reason(char *text, y_local_time t, const isp_eval_roi *roi)
{
    if (t.offset)
        (void)snprintf(text, ISP_EVAL_REASON_MAX,
                       "local_cross_arm_temporal_offset:lag=%+d:%s:tiles=%u:samples=%u:grid=%u/%u",
                       t.offset, roi->name, t.tiles, t.support, t.first_x, t.first_y);
    else
        (void)snprintf(text, ISP_EVAL_REASON_MAX,
                       "local_luma_temporal_dependence:arm_%c:lag=%u:%s:tiles=%u:samples=%u:grid=%u/%u",
                       t.arm ? 'b' : 'a', t.lag, roi->name, t.tiles, t.support, t.first_x, t.first_y);
}

static void target_gate(const y_state *s, const finding *r, char *text)
{
    if (s->dup[0] == s->n - 1 || s->dup[1] == s->n - 1)
        roi_reason(text, "frozen_or_quantized_roi_luma", NULL);
    else if (s->repeat_lag)
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "repeated_roi_luma:arm_%c:lag=%u", s->repeat_arm ? 'b' : 'a',
                       s->repeat_lag);
    else if (cross_lag(s)) roi_reason(text, "cross_arm_replay_or_order_mismatch", NULL);
    else if (r->pairing.suspect)
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "cross_arm_temporal_offset:lag=%+d:%s", r->pairing.lag,
                       r->peak_roi->name);
    else if (s->local_repeat_lag && r->flat_history && r->flat_history == s->local_repeat_roi)
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "repeated_roi_luma_local:%s:arm_%c:lag=%u",
            s->local_repeat_roi->name, s->local_repeat_arm ? 'b' : 'a', s->local_repeat_lag);
    else if (r->local_guard_shift)
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "luma_alignment_shift:%s:local_guard@%u/%u",
                       r->local_guard_shift->name, r->shift_x, r->shift_y);
    else if (s->shift_y) roi_reason(text, "luma_alignment_shift", s->first_shift);
    else if (s->shift_uv) roi_reason(text, (s->uv_scope & UV_CROSS) ? "chroma_alignment_shift" :
                                    "chroma_temporal_motion", s->first_uv_shift);
    else if (r->split_guard_shift) roi_reason(text, "luma_alignment_shift", r->split_guard_shift);
    else if (r->flat_small) roi_reason(text, "flat_support_below_64_pixels", NULL);
    else if (r->flat_drift) roi_reason(text, "luma_drift", r->flat_drift);
    else if (r->flat_color) roi_reason(text, "chroma_level_change_or_drift", r->flat_color);
    else if (r->flat_clip) roi_reason(text, "luma_clipping", r->flat_clip);
    else if (r->flat_level) roi_reason(text, "luma_level_or_contrast_change", r->flat_level);
    else if (s->n < Y_MIN_SCORING && r->short_roi)
        roi_reason(text, y_short_reason(r->short_result), r->short_roi);
    else if (r->flat_history) roi_reason(text, "luma_temporal_dependence_or_nonstationarity", r->flat_history);
    else if (r->not_flat) roi_reason(text, "stable_structure_in_flat", r->not_flat);
    else if (r->local_flat_roi) local_reason(text, r->local_flat, r->local_flat_roi);
    else if (!r->pixels) roi_reason(text, "no_eligible_primary_support", NULL);
    else if (r->rms[0] < .20) roi_reason(text, "baseline_temporal_noise_below_floor", NULL);
    else if (r->rms[1] < .15) roi_reason(text, "candidate_temporal_noise_below_verifiable_floor", NULL);
    else if (!geometry_evidence(s))
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "spatial_alignment_evidence_insufficient:a=%u:b=%u:ab=%u",
                       s->no_anchor[0], s->no_anchor[1], s->no_anchor[2]);
    else if (s->n < Y_MIN_SCORING &&
        (r->short_result < Y_SHORT_GAIN || r->short_result != y_short_direction(r->rms[0], r->rms[1])))
        roi_reason(text, "short_sequence:split_or_window_disagreement", NULL);
}

static void guard_gate(const y_state *s, const finding *r, char *text)
{
    if (s->local_repeat_lag)
        (void)snprintf(text, ISP_EVAL_REASON_MAX, "repeated_roi_luma_local:%s:arm_%c:lag=%u",
                       s->local_repeat_roi->name, s->local_repeat_arm ? 'b' : 'a', s->local_repeat_lag);
    else if (r->drift_roi) roi_reason(text, "luma_drift", r->drift_roi);
    else if (r->color_roi) roi_reason(text, "chroma_level_change_or_drift", r->color_roi);
    else if (r->clip_roi) roi_reason(text, "luma_clipping", r->clip_roi);
    else if (r->tone_cost) roi_reason(text, "luma_level_or_contrast_change", r->tone_roi);
    else if (r->guard_history)
        roi_reason(text, "luma_temporal_dependence_or_nonstationarity", r->guard_history);
    else if (r->local_guard_roi) local_reason(text, r->local_guard, r->local_guard_roi);
    else if (r->weak_geometry || r->strong_geometry)
        roi_reason(text, "guard_local_alignment_unverified", r->weak_geometry ? r->weak_geometry : r->strong_geometry);
    else if (r->weak_missing) roi_reason(text, "insufficient_weak_texture", r->weak_missing);
    else if (r->strong_missing) roi_reason(text, "insufficient_optional_strong_texture", r->strong_missing);
}

static void side_effect(isp_eval_module_result *out, const finding *r, const char *gate, bool matching,
                        bool aligned)
{
    const y_detail *good_bad = r->weak.loss || r->weak.artifact ? &r->weak :
        (r->strong.loss || r->strong.artifact ? &r->strong : NULL);
    const y_detail *observed = r->weak_candidate.loss || r->weak_candidate.artifact ? &r->weak_candidate :
        (r->strong_candidate.loss || r->strong_candidate.artifact ? &r->strong_candidate : NULL);
    const y_detail *bad = matching && good_bad ? good_bad : observed;
    bool attribution = matching && good_bad != NULL;
    /* If pooled noise is already worse, that is the target loss. Otherwise
       don't let pooling conceal the attributable local increase. */
    bool local_noise_cost = r->noisy_roi && matching && aligned &&
        !r->not_flat && !r->clip_roi && !r->tone_cost && !r->drift_roi &&
        r->rms[1] - r->rms[0] < fmax(.25, .10 * r->rms[0]);
    bool tone = r->tone_cost && matching;
    bool color_cost = matching && r->uv_cost_roi;
    bool measured = tone || color_cost || r->clip_cost || attribution || local_noise_cost;
    char note[ISP_EVAL_REASON_MAX];
    const char *level = tone ? " y_level_or_contrast_cost;" : "";
    char color[ISP_EVAL_NAME_MAX + 19] = {0};
    if (color_cost) (void)snprintf(color, sizeof(color), " uv_level_cost:%s;", r->uv_cost_roi->name);
    const char *clip = r->clip_cost ? " b_clipping_increase;" : "";
    const char *local = local_noise_cost ? " local_temporal_noise_increase;" : "";
    if (bad) {
        (void)snprintf(note, sizeof(note), "%s:%s@%u,%u:%ux%u:s=%u:%s%s%s%s%s; measured Y ROI window only",
                       attribution ? "measured" : "candidate_unattributed", bad->roi->name,
                       bad->local_x + bad->roi->x, bad->local_y + bad->roi->y, bad->width, bad->height, bad->scale,
                       !attribution ? "detail_difference_not_comparable" :
                           (bad->loss ? "stable_detail_loss" : "stable_detail_or_shape_change"), level, color, clip, local);
    } else if (local_noise_cost)
        (void)snprintf(note, sizeof(note), "measured:local_temporal_noise_increase:%s; Y ROI output only",
                       r->noisy_roi->name);
    else if (tone || color_cost || r->clip_cost)
        (void)snprintf(note, sizeof(note), "measured:%s%s%s Y/UV ROI levels; no physical attribution",
                       level, color, clip);
    else if (*gate)
        (void)snprintf(note, sizeof(note), "not_certified: no attributable guard cost established");
    else
        (void)snprintf(note, sizeof(note),
                       "measured:Y ROI window only, no detected guard cost; scene/history/FPN not proven");
    if (!*gate && r->short_blocks) {
        size_t used = strlen(note);
        (void)snprintf(note + used, sizeof(note) - used, "; short_window:two_folds:min_blocks=%u", r->short_blocks);
    }
    if (r->pairing.valid) {
        size_t used = strlen(note);
        (void)snprintf(note + used, sizeof(note) - used,
                       "; pair:%s zero=%.3f peak=%.3f lag=%+d",
                       r->peak_roi->name, r->pairing.zero, r->pairing.peak, r->pairing.lag);
    }
    isp_eval_module_result_set_side_effect(out, measured ? ISP_EVAL_SIDE_EFFECT_COST :
        (*gate ? ISP_EVAL_SIDE_EFFECT_UNMEASURED : ISP_EVAL_SIDE_EFFECT_CLEAN), note);
}

isp_eval_status isp_eval_eval_luma_nr_multiframe(const isp_eval_eval_input *in, isp_eval_module_result *out,
                                                 isp_eval_error *err)
{
    isp_eval_p0_layout layout;
    isp_eval_p0_reader reader;
    isp_eval_error local;
    isp_eval_status status;
    y_state *s;
    y_phase phase;
    y_metrics m;
    finding r;
    char target_reason[ISP_EVAL_REASON_MAX] = {0};
    char gate[ISP_EVAL_REASON_MAX] = {0};
    unsigned n, warmups = 0;
    bool matching;
    if (!out) return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "luma_multiframe:null_output");
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME);
    if (!in) return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "luma_multiframe:null_input");
    if (!add_metrics(out, &m))
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "luma_multiframe:metric_capacity");
    isp_eval_error_clear(&local);
    status = isp_eval_p0_open(in, ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, &layout, &reader, &local);
    if (status != ISP_EVAL_OK) {
        if (status == ISP_EVAL_ERR_INVALID_ARG || status == ISP_EVAL_ERR_NO_MEMORY || status == ISP_EVAL_ERR_INTERNAL)
            return isp_eval_error_set(err, status, local.message);
        if (strcmp(local.message, "static_scene_not_confirmed") == 0)
            return unverified(out, m, "static_scene_not_confirmed:missing_affirmative_declaration", err);
        return unverified(out, m, local.message, err);
    }
    n = in->manifest->frame_count;
    phase = y_group_phase(n);
    s = open_state(&layout, n);
    if (!s) {
        isp_eval_module_result_set_unverified(out, "luma_multiframe:scratch_unavailable");
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "luma_multiframe:scratch_unavailable");
    }
    for (;;) {
        isp_eval_pair_frame f;
        status = isp_eval_p0_next(&reader, &f, &local);
        if (status != ISP_EVAL_OK) break;
        if (f.is_warmup) ++warmups;
        else if (s->n < n) push(s, &f, phase);
        else {
            status = isp_eval_error_set(&local, ISP_EVAL_ERR_MISMATCH, "excess_scoring_frames");
            break;
        }
    }
    if (status != ISP_EVAL_EOF || s->n != n || warmups != in->manifest->warmup_frames) {
        /* Incomplete selected interval: do not report split scores on unequal or substituted windows. */
        metric(m, M_FRAME_COUNT, s->n, s->n);
        metric(m, M_SCRATCH, (double)s->bytes, (double)s->bytes);
        free_state(s);
        if (status == ISP_EVAL_ERR_INVALID_ARG || status == ISP_EVAL_ERR_NO_MEMORY || status == ISP_EVAL_ERR_INTERNAL)
            return isp_eval_error_set(err, status, local.message);
        return unverified(out, m, status == ISP_EVAL_EOF ? "incomplete_scoring_interval" : local.message, err);
    }
    uv_finish(s);
    r = summarize(s, phase);
    matching = match_evidence(s, &r);
    target_gate(s, &r, target_reason);
    diagnostic(m, &r, s, target_reason, matching);
    if (*target_reason) (void)snprintf(gate, sizeof(gate), "%s", target_reason);
    else guard_gate(s, &r, gate);
    side_effect(out, &r, gate, matching, geometry_evidence(s) && !r.split_guard_shift && !r.local_guard_shift);
    free_state(s);
    if (*gate) isp_eval_module_result_set_unverified(out, gate);
    else {
        double delta = r.rms[0] - r.rms[1];
        double threshold = fmax(.25, .10 * r.rms[0]);
        out->target_outcome = delta >= threshold ? ISP_EVAL_OUTCOME_IMPROVED :
            (delta <= -threshold ? ISP_EVAL_OUTCOME_WORSE : ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    }
    return isp_eval_module_result_finalize(out, err);
}
