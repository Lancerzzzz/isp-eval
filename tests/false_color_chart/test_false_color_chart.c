#include "isp_eval/p0.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { W = 232, H = 104, STRIDE_Y = W+16, STRIDE_UV = W+24 };
enum pattern {
    REMOVE, IDENTITY, GLOBAL, FINE_LOSS, HUE, UV_PHASE, Y_SHIFT, NO_TARGET_LOSS, RESIDUAL_NOISE,
    BASE_NOISE, CAST, LOCAL_DC, NEUTRAL_PHASE, DIM, FINE_UNRESOLVED, WIDE_UNRESOLVED, SWAPPED_WIDE,
    FLAT_MISTAG, LOSS_AND_MISSING, NEW_CHROMA, VERTICAL, DIAGONAL, CHECKER, NEAR_NYQUIST_LOSS, MIXED_TARGET, GLOBAL_ZERO,
    LINE_MISTAG, LONG_FINE, LONG_LOSS, LONG_PHASE, LONG_DIAGONAL, HALF_LOSS, HALF_STABLE, FLAT_TARGET_LOSS,
    OPPOSITE_FINE, WIDE_BRIGHT, RAMP_FINE, MIXED_BAD_TARGET, AXIS_MISMATCH, BANDED_WIDE, FAKE_WIDE, MIXED_WIDE,
    FINE_SPECKLE, MIXED_QUIET_TARGET, AT_BUDGET, OVER_BUDGET, ISOLUMINANT_LOSS, FLAT_AND_WIDE_COST,
    WIDE_LOCAL_LIGHT_MISMATCH, RAMP_TARGET_LOSS, HALF_SMALL_LOSS, SHIFT_AND_FINE_ATTENUATION
};

typedef struct memory_source {
    isp_eval_source source;
    unsigned next, resets, sy, suv;
    isp_eval_yuv_matrix info_matrix, view_matrix;
    isp_eval_yuv_range range;
    bool no_pair, read_fails;
    uint8_t y[H * STRIDE_Y], uv[(H/2) * STRIDE_UV];
    uint8_t warm_y[H * STRIDE_Y], warm_uv[(H/2) * STRIDE_UV];
} memory_source;

static isp_eval_status memory_info(const isp_eval_source *s, isp_eval_source_info *i, isp_eval_error *e)
{
    memory_source *m = s->impl;
    (void)e;
    *i = (isp_eval_source_info){ISP_EVAL_PIX_NV12,W,H,3,m->range,m->info_matrix};
    return ISP_EVAL_OK;
}

static isp_eval_status memory_reset(isp_eval_source *s, isp_eval_error *e)
{
    memory_source *m = s->impl;
    (void)e;
    m->next = 0;
    ++m->resets;
    return ISP_EVAL_OK;
}

static isp_eval_status memory_next(isp_eval_source *s, isp_eval_frame_view *f, isp_eval_error *e)
{
    memory_source *m = s->impl;
    if (m->next == 3 || (m->next == 2 && m->no_pair)) return ISP_EVAL_EOF;
    if (m->next == 2 && m->read_fails) return isp_eval_error_set(e, ISP_EVAL_ERR_IO, "injected_chart_read_error");
    *f = (isp_eval_frame_view){ISP_EVAL_PIX_NV12,W,H,{m->next == 2 ? m->y : m->warm_y,
                                  m->next == 2 ? m->uv : m->warm_uv},{m->sy,m->suv},
                               m->range,m->view_matrix};
    ++m->next;
    return ISP_EVAL_OK;
}

static const isp_eval_source_ops ops = {memory_info, memory_reset, memory_next, NULL};
static memory_source arms[2];
static const double tau = 6.28318530717958647693;

static uint8_t code(double v)
{
    return (uint8_t)floor(v + 0.5);
}

static double noise(unsigned seed, unsigned x, unsigned y, uint32_t channel)
{
    uint32_t v = seed * UINT32_C(40503) ^ (x+1u) * UINT32_C(53833) ^ (y+1u) * UINT32_C(76753) ^ channel;
    v ^= v >> 16;
    v *= UINT32_C(0x7feb352d);
    v ^= v >> 15;
    v *= UINT32_C(0x846ca68b);
    v ^= v >> 16;
    return (double)(v & UINT32_C(65535)) / 32768.0 - 1.0;
}

typedef struct neutral_probe {
    isp_eval_yuv_range range;
    double luma;
    double fine[2][2], flat[2][2]; /* arm, UV offset, before quantization */
} neutral_probe;

static void make_scene_with_cast(isp_eval_manifest *m, enum pattern p, unsigned period, unsigned seed, double magnitude,
                                 bool use_flat, const neutral_probe *cast)
{
    unsigned j, x, y, i;
    const unsigned fine_width = 8u*period;
    const unsigned shift_roi = 2u*(seed%4u);
    const double palette[2][2] = {{39.0,-16.0},{-25.0,36.0}};
    memset(m, 0, sizeof *m);
    m->module = ISP_EVAL_MODULE_FALSE_COLOR_CHART;
    m->switch_confirmed = true;
    m->start_frame = 2;
    m->warmup_frames = 1;
    m->frame_count = 1;
    m->rois[0] = (isp_eval_roi){"neutral_fine",4+shift_roi,4,fine_width,48,ISP_EVAL_ROI_PRIMARY};
    m->rois[1] = (isp_eval_roi){"color_fine",4,64+shift_roi,fine_width,32,ISP_EVAL_ROI_GUARD};
    m->rois[2] = (isp_eval_roi){"color_wide",132,8,24,24,ISP_EVAL_ROI_GUARD};
    m->rois[3] = (isp_eval_roi){"color_fine_9",124+shift_roi,64,fine_width,32,ISP_EVAL_ROI_GUARD};
    m->rois[4] = (isp_eval_roi){"color_wide_9",168,8,24,24,ISP_EVAL_ROI_GUARD};
    if (p == SWAPPED_WIDE) {
        m->rois[2].x = 168;
        m->rois[4].x = 132;
    }
    /* A deliberately false declaration is added below after drawing. */
    m->rois[5] = (isp_eval_roi){"neutral_flat",208,8,24,24,ISP_EVAL_ROI_GUARD};
    m->roi_count = use_flat ? 6u : 5u;
    if (p == MIXED_TARGET || p == MIXED_BAD_TARGET || p == MIXED_QUIET_TARGET)
        m->rois[m->roi_count++] = (isp_eval_roi){"neutral_fine_7",104,28,24,24,ISP_EVAL_ROI_PRIMARY};
    for (j = 0; j < 2; ++j) {
        memory_source *s = &arms[j];
        const unsigned prng = seed+j;
        memset(s, 0, sizeof *s);
        s->source.ops = &ops;
        s->source.impl = s;
        s->info_matrix = ISP_EVAL_MATRIX_BT709;
        s->view_matrix = ISP_EVAL_MATRIX_BT709;
        s->range = cast ? cast->range : ISP_EVAL_RANGE_LIMITED;
        s->sy = STRIDE_Y-j*8u;
        s->suv = STRIDE_UV-j*8u;
        memset(s->y, j ? 231 : 27, sizeof s->y);
        memset(s->uv, j ? 201 : 47, sizeof s->uv);
        memset(s->warm_y, j ? 201 : 47, sizeof s->warm_y);
        memset(s->warm_uv, j ? 221 : 71, sizeof s->warm_uv);
        for (i = 0; i < m->roi_count; ++i) {
            const isp_eval_roi r = m->rois[i];
            const bool fine = i == 1 || i == 3;
            const bool wide = i == 2 || i == 4;
            const bool banded = wide && (p == BANDED_WIDE || p == FAKE_WIDE || p == MIXED_WIDE);
            const bool primary = r.role == ISP_EVAL_ROI_PRIMARY;
            const unsigned group = i >= 3 ? 1 : 0;
            const unsigned color = (wide && p == SWAPPED_WIDE) ? 1u-group : group;
            for (y = 0; y < r.height; ++y)
                for (x = 0; x < r.width; ++x) {
                    const double t = (p == VERTICAL || (p == AXIS_MISMATCH && fine) ? y : x) +
                                     (p == Y_SHIFT && j && i == 0 ? 0.23 : 0.0);
                    const bool half = (p != HALF_LOSS && p != HALF_STABLE && p != HALF_SMALL_LOSS) || y < r.height/2u;
                    const bool blind = ((p == FLAT_TARGET_LOSS || p == RAMP_TARGET_LOSS) && i == 0) ||
                                       (p == MIXED_BAD_TARGET && i == 6);
                    const double ya = primary ? (blind ? 0.0 : 33.0) : (fine && half && p != ISOLUMINANT_LOSS ? 8.0 : 0.0);
                    const double d = seed ? 0.47*noise(prng,x,y,31u) : 0.0;
                    const bool painted = p == FAKE_WIDE ? (x/2u)%2u != 0 : x >= 6 && x < r.width-6u;
                    const double bright = (p == WIDE_BRIGHT && wide) ? 53.0 :
                                          (p == WIDE_LOCAL_LIGHT_MISMATCH && fine && x >= r.width/4u) ? 30.0 :
                                          (banded && !painted ? -36.0 : 0.0);
                    const double level = p == RAMP_TARGET_LOSS && i == 0 ? 78.0 + 3.0*x :
                                         (cast && (primary || i == 5) ? cast->luma : 122.37);
                    s->y[(r.y+y)*s->sy + r.x+x] = code(level + bright + ya*cos(tau*t/8.0) + d);
                }
            for (y = 0; y < r.height / 2u; ++y) {
                for (x = 0; x < r.width / 2u; ++x) {
                    const size_t index = (r.y/2u+y) * s->suv+r.x+2u*x;
                    const double t = (p == VERTICAL ? y : x) + (p == DIAGONAL ? (double)y/2.0 : 0.0);
                    const double phi = 0.27 + 0.11*(seed%17u) + (p == NEUTRAL_PHASE && j ? 0.25*tau : 0.0);
                    const double wave = p == CHECKER ? ((x+y)%2 ? -1.0 : 1.0) :
                                        cos(tau*t/(i == 6 ? 4u : period)+phi);
                    double u = 0.0, v = 0.0;
                    if (primary) {
                        const bool has_base = p != NO_TARGET_LOSS && p != NEW_CHROMA && p != FLAT_AND_WIDE_COST;
                        const bool has_b = p == IDENTITY || p == NEUTRAL_PHASE || p == NEW_CHROMA;
                        double strength = (j ? has_b : has_base) ? magnitude : 0.0;
                        double signal = wave;
                        if (p == DIM) strength = 1.2;
                        if (i != 0 && p == MIXED_TARGET) strength = j ? 16.0 : 0.0;
                        if (i != 0 && p == MIXED_BAD_TARGET) strength = j ? 24.0 : 0.0;
                        if (i != 0 && p == MIXED_QUIET_TARGET) strength = 0.0;
                        if ((p == BASE_NOISE && !j) || (p == RESIDUAL_NOISE && j)) {
                            signal = noise(prng,x,y,51u);
                            strength = p == RESIDUAL_NOISE ? 8.0 : magnitude;
                        }
                        u = strength*signal;
                        v = -0.75*u;
                        if (p == AT_BUDGET || p == OVER_BUDGET) {
                            u = j ? 0.0 : ((x+y)%2u ? -1.0 : 1.0)*(p == AT_BUDGET ? 2.0 : 3.0);
                            v = -u;
                        }
                        if (p == LOCAL_DC && j) { u += 12.0; v -= 9.0; }
                        if (p == LINE_MISTAG && !j) { u += 14.0; v -= 10.0; }
                    }
                    if (p == CAST && (i == 0 || i == 5)) { u += 7.0; v -= 5.0; }
                    if (cast && (primary || i == 5)) {
                        const double *c = primary ? cast->fine[j] : cast->flat[j];
                        u += c[0]; v += c[1];
                    }
                    if (p == FLAT_MISTAG && i == 5) { u += 12.0*wave; v -= 9.0*wave; }
                    if (p == FLAT_AND_WIDE_COST && j && i == 5) { u += 6.0; v -= 8.0; }
                    if (fine || wide) {
                        const bool long_period = p >= LONG_FINE && p <= HALF_STABLE;
                        const double shift = p == UV_PHASE && j && group == 1 ? 0.5 :
                                             (p == SHIFT_AND_FINE_ATTENUATION && j && group == 1) ? 0.8 :
                                             (p == LONG_PHASE && j && group == 1 ? 1.0 : 0.0);
                        const double strike = p == LONG_DIAGONAL ? y/2.0 : 0.0;
                        const double angle = tau*((p == VERTICAL ? y : x)+shift+strike)/(long_period ? 19u : period) +
                                             0.2 + 0.07*(seed%13u);
                        double mix = fine ? 0.55+0.45*cos(angle) : 1.0;
                        if (fine && j && group == 1 && p == SHIFT_AND_FINE_ATTENUATION)
                            mix = 0.55+0.21*cos(angle);
                        if (fine && p == HALF_SMALL_LOSS)
                            mix = 0.55+((y < r.height/4u && !(j && group == 1)) ? 0.115*cos(angle) : 0.0);
                        if (fine && (p == FINE_UNRESOLVED ||
                            (j && group == 1 && (p == FINE_LOSS || p == NO_TARGET_LOSS || p == Y_SHIFT ||
                                                 p == LOSS_AND_MISSING || p == NEAR_NYQUIST_LOSS || p == LONG_LOSS ||
                                                 p == HALF_LOSS || p == FLAT_TARGET_LOSS || p == ISOLUMINANT_LOSS ||
                                                 p == RAMP_TARGET_LOSS))))
                            mix = 0.55;
                        if (fine && (p == HALF_LOSS || p == HALF_STABLE) && y >= r.height/4u) mix = 0.55;
                        if (fine && p == OPPOSITE_FINE) mix = cos(angle);
                        if (fine && p == RAMP_FINE) mix = 0.15+0.80*x/(r.width/2.0-1.0);
                        if (fine && p == FINE_SPECKLE) mix = 0.58+0.41*noise(seed,x,y,169u);
                        if (fine && p == WIDE_LOCAL_LIGHT_MISMATCH && x < r.width/8u+2u) mix = 0.0;
                        if (wide && group == 0 && (p == WIDE_UNRESOLVED || p == LOSS_AND_MISSING)) mix = 0.0;
                        if (j && p == GLOBAL) mix *= 0.25;
                        if (j && p == GLOBAL_ZERO) mix = 0.0;
                        u = palette[color][0]*mix;
                        v = palette[color][1]*mix;
                        if (banded && !(p == FAKE_WIDE ? x%2u != 0 : x >= 3 && x < r.width/2u-3u)) {
                            u = p == MIXED_WIDE ? 45.0 : 0.0;
                            v = p == MIXED_WIDE ? 47.0 : 0.0;
                        }
                        if (j && group == 1 && (p == HUE || (p == FLAT_AND_WIDE_COST && wide))) {
                            const double tmp = u;
                            u = -v;
                            v = tmp;
                        }
                    }
                    s->uv[index] = code(128.0 + u + (seed ? 0.29+0.47*noise(prng,x,y,71u) : 0.0));
                    s->uv[index+1] = code(128.0 + v + (seed ? -0.33+0.47*noise(prng,x,y,93u) : 0.0));
                }
            }
        }
    }
}

static void make_scene(isp_eval_manifest *m, enum pattern p, unsigned period, unsigned seed, double magnitude,
                       bool use_flat)
{
    make_scene_with_cast(m,p,period,seed,magnitude,use_flat,NULL);
}

static const isp_eval_metric_result *metric(const isp_eval_module_result *r, const char *id)
{
    size_t i;
    for (i = 0; i < r->metric_count; ++i)
        if (strcmp(r->metrics[i].id,id) == 0) return &r->metrics[i];
    return NULL;
}

static unsigned checks, errors;
static const char *name;

static void check(bool ok, const char *what, const isp_eval_module_result *r)
{
    ++checks;
    if (ok) return;
    ++errors;
    fprintf(stderr,"%s: %s", name, what);
    if (r) fprintf(stderr," (verdict=%s; %s; %s)", isp_eval_verdict_name(r->verdict),r->verdict_reason,r->side_effect_note);
    fputc('\n',stderr);
}

static void run(isp_eval_manifest *m, isp_eval_module_result *r)
{
    const isp_eval_eval_input in = {m,&arms[0].source,&arms[1].source,{0}};
    isp_eval_error e;
    size_t i;
    check(isp_eval_eval_false_color_chart(&in,r,&e) == ISP_EVAL_OK,"evaluation must return OK",NULL);
    check(e.status == ISP_EVAL_OK,"OK must clear error",NULL);
    check(r->module == ISP_EVAL_MODULE_FALSE_COLOR_CHART && r->metric_count >= 5 &&
          r->metric_count <= ISP_EVAL_MAX_METRICS,"module and report limits",r);
    for (i = 0; i < r->metric_count; ++i) {
        const isp_eval_metric_result q = r->metrics[i];
        check(q.valid ? fabs(q.a_value) <= DBL_MAX && fabs(q.b_value) <= DBL_MAX &&
                        fabs(isp_eval_metric_delta(&q)) <= DBL_MAX :
                         q.invalid_reason[0] != '\0',"finite metric or explicit invalid reason",r);
    }
}

static void special_checks(enum pattern p, const isp_eval_module_result *r)
{
    const isp_eval_metric_result *f = metric(r,"color_fine_detail");
    const isp_eval_metric_result *w = metric(r,"color_wide_chroma");
    const isp_eval_metric_result *phase = metric(r,"color_fine_phase_change");
    const isp_eval_metric_result *h = metric(r,"color_wide_hue_angle");
    if (p == GLOBAL) check(w && w->valid && w->b_value < 0.30*w->a_value && f && f->b_value < 0.30*f->a_value,
                           "global attenuation needs two independent measurements",r);
    if (p == GLOBAL_ZERO) check(w && w->valid && w->b_value == 0.0 && h && !h->valid &&
                               strstr(h->invalid_reason,"wide_hue_not_resolved"),
                               "zero-radius candidate has no defined hue but retains measured radial loss",r);
    if (p == FINE_LOSS || p == UV_PHASE || p == HUE) {
        check(w && w->valid && fabs(w->b_value-w->a_value) < 1.0,"wide radius retained",r);
        if (p == FINE_LOSS) check(f && f->valid && f->a_value-f->b_value > 3.0,"one group loses real detail",r);
        else check(f && f->valid && fabs(f->a_value-f->b_value) < 1.0,"fine amplitude retained",r);
    }
    if (p == UV_PHASE) check(phase && phase->valid && phase->b_value > 3.0,"phase cue above budget",r);
    if (p == UV_PHASE) check(!strstr(r->side_effect_note,"fine_loss") && !strstr(r->side_effect_note,"fine_ac_drop"),
                            "amplitude-preserving phase must not be labelled as amplitude decline",r);
    if (p == SHIFT_AND_FINE_ATTENUATION)
        check(strstr(r->side_effect_note,"fine_phase:color_fine_9") &&
              strstr(r->side_effect_note,"fine_ac_drop:color_fine_9") && !strstr(r->side_effect_note,"wide_loss"),
              "report simultaneous phase and measured drop without calling it global desaturation",r);
    if (p == HUE) check(h && h->valid && fabs(h->b_value-90.0) < 2.0,"wide UV angle preserved as diagnostic",r);
    if (p == NO_TARGET_LOSS) {
        const isp_eval_metric_result *t = metric(r,"neutral_false_chroma");
        const isp_eval_metric_result *raw = metric(r,"neutral_observed_chroma");
        check(t && !t->valid && strstr(t->invalid_reason,"no_baseline_false_color_evidence") &&
              raw && raw->valid && fabs(raw->a_value-raw->b_value) < 1.0,
              "raw neutral measurement survives in a non-target row; absent baseline makes target invalid",r);
    }
    if (p == MIXED_TARGET) {
        const isp_eval_metric_result *t = metric(r,"neutral_false_chroma");
        check(t && t->valid && t->a_value - t->b_value > 4.0,"raw pooled score improves despite local harm",r);
    }
    if (p == FLAT_TARGET_LOSS || p == RAMP_TARGET_LOSS || p == MIXED_BAD_TARGET || p == LINE_MISTAG) {
        const isp_eval_metric_result *t = metric(r,"neutral_false_chroma");
        const char *why = p == LINE_MISTAG ? "neutral_baseline_offset" : "neutral_y_not_resolved";
        check(t && !t->valid && strstr(t->invalid_reason,why),"ineligible neutral evidence is not a valid target",r);
    }
    if (p == MIXED_QUIET_TARGET) {
        const isp_eval_metric_result *t = metric(r,"neutral_false_chroma");
        const isp_eval_metric_result *raw = metric(r,"neutral_observed_chroma");
        check(t && t->valid && raw && raw->valid && t->a_value > raw->a_value + 0.5,
              "second neutral but quiet ROI retained only in raw data",r);
    }
    if (p == AT_BUDGET || p == OVER_BUDGET) {
        const isp_eval_metric_result *t = metric(r,"neutral_false_chroma");
        const isp_eval_metric_result *raw = metric(r,"neutral_observed_chroma");
        check(t && raw && raw->valid && t->valid == (p == OVER_BUDGET) &&
              fabs(raw->a_value - (p == AT_BUDGET ? 2.0 : 3.0)*sqrt(2.0)) < 1e-9,
              "strict native-code budget on exact checker amplitude",r);
    }
    if (p == FLAT_AND_WIDE_COST)
        check(strstr(r->side_effect_note,"neutral_cast:neutral_flat") &&
              strstr(r->side_effect_note,"wide_hue:color_wide_9") && !metric(r,"neutral_false_chroma")->valid,
              "both independently measured guard costs survive invalid target",r);
}

static bool write_synthetic_arm(const char *id, char arm, const memory_source *s)
{
    char path[ISP_EVAL_NAME_MAX+20];
    size_t i;
    bool ok = true;
    FILE *f;
    (void)snprintf(path,sizeof path,"%s_%c.nv12",id,arm);
    f = fopen(path,"wb");
    if (!f) return false;
    for (i = 0; i < 3; ++i)
        ok = ok && fwrite(i == 2 ? s->y : s->warm_y,1,s->sy*H,f) == s->sy*H &&
                   fwrite(i == 2 ? s->uv : s->warm_uv,1,s->suv*(H/2),f) == s->suv*(H/2);
    return fclose(f) == 0 && ok;
}

/* Optional fixture output for CLI/HTML round trips; CTest itself neither
 * reads nor writes files. Run in a dedicated writable output directory. */
static bool write_synthetic_case(const isp_eval_manifest *m, const char *id)
{
    char path[ISP_EVAL_NAME_MAX+20];
    FILE *f;
    unsigned j;
    size_t i;
    bool ok;
    if (!write_synthetic_arm(id,'a',&arms[0]) || !write_synthetic_arm(id,'b',&arms[1])) return false;
    (void)snprintf(path,sizeof path,"%s.ini",id);
    f = fopen(path,"wb");
    if (!f) return false;
    (void)fprintf(f,"[manifest]\nschema=1\nprovenance=synthetic_selfcheck\ncase_id=%s\n"
        "[case]\nmodule=false_color_chart\nscene=generated_chart\nsource_id=original_module_regression\n"
        "source_frames=indices_0_to_2\nexposure_group=fixed_generated\n"
        "arm_a_config=baseline\narm_b_config=candidate\nswitch_confirmed=yes\n"
        "start_frame=2\nwarmup_frames=1\nframe_count=1\n",id);
    for (j = 0; j < 2; ++j) {
        const char arm = j ? 'b' : 'a';
        (void)fprintf(f,"[arm_%c]\npath=%s_%c.nv12\nformat=nv12\nwidth=%u\nheight=%u\nframes=3\n"
                      "stride_y=%u\nstride_uv=%u\nrange=%s\nmatrix=bt709\n",
                      arm,id,arm,(unsigned)W,(unsigned)H,arms[j].sy,arms[j].suv,isp_eval_range_name(arms[j].range));
    }
    for (i = 0; i < m->roi_count; ++i) {
        const isp_eval_roi r = m->rois[i];
        (void)fprintf(f,"[roi.%s]\nx=%lu\ny=%lu\nwidth=%lu\nheight=%lu\nrole=%s\n",
                      r.name,(unsigned long)r.x,(unsigned long)r.y,(unsigned long)r.width,(unsigned long)r.height,
                      r.role == ISP_EVAL_ROI_PRIMARY ? "primary" : "guard");
    }
    ok = !ferror(f);
    return fclose(f) == 0 && ok;
}

/* A signed amplitude denotes a balanced diagonal UV checker; the optional
 * noise mode has the same code bounds but no shared spatial template. */
static void set_neutral_ac(const isp_eval_roi *roi, unsigned arm, int amplitude, bool random)
{
    memory_source *s = &arms[arm];
    unsigned x, y;
    for (y = 0; y < roi->height/2u; ++y) {
        for (x = 0; x < roi->width/2u; ++x) {
            const size_t index = (size_t)(roi->y/2u+y)*s->suv + roi->x + 2u*x;
            const int value = random ? (int)round(amplitude*noise(731u+arm,x,y,19u)) :
                              ((x+y)%2u ? -amplitude : amplitude);
            s->uv[index] = (uint8_t)(128 + value);
            s->uv[index+1u] = (uint8_t)(128 - value);
        }
    }
}

/* Independent two-pass centered calculation on the generated bytes; do not
 * infer A's reported zero/low level from the fixture labels or verdict. */
static double reference_ac(const isp_eval_roi *r, const memory_source *s)
{
    const double n = (double)(r->width/2u)*(r->height/2u);
    double mean_u = 0.0, mean_v = 0.0, variance = 0.0;
    uint32_t y, x;
    for (y = r->y/2u; y < (r->y+r->height)/2u; ++y)
        for (x = r->x; x < r->x+r->width; x += 2u) {
            mean_u += s->uv[(size_t)y*s->suv+x];
            mean_v += s->uv[(size_t)y*s->suv+x+1u];
        }
    mean_u /= n;
    mean_v /= n;
    for (y = r->y/2u; y < (r->y+r->height)/2u; ++y)
        for (x = r->x; x < r->x+r->width; x += 2u) {
            const double du = s->uv[(size_t)y*s->suv+x]-mean_u;
            const double dv = s->uv[(size_t)y*s->suv+x+1u]-mean_v;
            variance += du*du+dv*dv;
        }
    return sqrt(variance/n);
}

static void exchange_sources(void)
{
    static memory_source saved;
    saved = arms[0];
    arms[0] = arms[1];
    arms[1] = saved;
    arms[0].source.impl = &arms[0];
    arms[1].source.impl = &arms[1];
}

static void paint_optional(const isp_eval_roi *r, unsigned arm, bool cast, bool textured)
{
    memory_source *s=&arms[arm];
    unsigned x,y;
    for (y=0; y<r->height; ++y)
        for (x=0; x<r->width; ++x)
            s->y[(r->y+y)*s->sy+r->x+x]=(uint8_t)(textured && x%2u ? 153 : 110);
    for (y=0; y<r->height/2u; ++y)
        for (x=0; x<r->width/2u; ++x) {
            size_t i=(r->y/2u+y)*s->suv+r->x+2u*x;
            s->uv[i]=(uint8_t)(cast ? 138 : 128);
            s->uv[i+1u]=128;
        }
}

static void sparse_neutral(const isp_eval_roi *r, unsigned arm, bool art, bool vertical_y, bool vertical_uv,
                           bool detached, bool dither)
{
    memory_source *s=&arms[arm];
    unsigned x,y;
    const unsigned edge1=5u, edge2=vertical_y ? 19u : 23u;
    for(y=0;y<r->height;++y)
        for(x=0;x<r->width;++x) {
            const unsigned k=vertical_y ? y/2u : x/2u;
            const int dy=dither ? (int)round(noise(81u+arm,x,y,19u)) : 0;
            s->y[(r->y+y)*s->sy+r->x+x]=(uint8_t)((k>=edge1 && k<edge2 ? 158 : 83)+dy);
        }
    for(y=0;y<r->height/2u;++y)
        for(x=0;x<r->width/2u;++x) {
            const size_t i=(r->y/2u+y)*s->suv+r->x+2u*x;
            const unsigned k=(vertical_uv ? y : x)+(detached ? 4u : 0u);
            int u=0;
            if(art && (k==edge1-1u || k==edge2-1u)) u=18;
            if(art && (k==edge1 || k==edge2)) u=-18;
            s->uv[i]=(uint8_t)(128+u+(dither ? (int)round(noise(41u+arm,x,y,17u)) : 0));
            s->uv[i+1u]=(uint8_t)(128-u+(dither ? (int)round(noise(93u+arm,x,y,21u)) : 0));
        }
}

/* Translate the decolorization-free colored pattern out of an existing ROI.
 * A wider world is represented by uniform neutral background off its crop. */
static void shift_color(const isp_eval_roi *r, unsigned pixels, bool shift_y)
{
    memory_source *s=&arms[1];
    unsigned y,x;
    for(y=0;shift_y && y<r->height;++y) {
        uint8_t *p=s->y+(r->y+y)*s->sy+r->x;
        for(x=r->width;x-- > 0;) p[x]=x>=pixels ? p[x-pixels] : 96;
    }
    for(y=0;y<r->height/2u;++y) {
        uint8_t *p=s->uv+(r->y/2u+y)*s->suv+r->x;
        for(x=r->width;x-- > 0;) p[x]=x>=pixels ? p[x-pixels] : 128;
    }
}

static void heterogeneous_wide(const isp_eval_roi *r)
{
    unsigned arm,x,y;
    /* Two broad areas of the same direction but very different strengths.
     * An apparently flat interior must not replace the declared material
     * population. There is no geometry change or loss in this ROI. */
    for(arm=0;arm<2;++arm) {
        memory_source *s=&arms[arm];
        for(y=0;y<r->height/2u;++y)
            for(x=0;x<r->width/2u;++x) {
                const size_t i=(r->y/2u+y)*s->suv+r->x+2u*x;
                const int u=x<r->width/4u ? 39 : 17, v=x<r->width/4u ? -16 : -7;
                s->uv[i]=(uint8_t)(128+u);
                s->uv[i+1u]=(uint8_t)(128+v);
            }
    }
}

static bool optional_cases(FILE *expected)
{
    enum patch { NONE, SMALL, TWO_SMALL, MINIMUM, MATCHED_PLUS_SMALL, SMALL_PLUS_SUPPORTED,
                 TWO_UNMATCHED, BAD_TEXTURE, BAD_SMALL_CAST, BAD_LARGE_CAST };
    enum change { REGULAR, SPARSE, SPARSE_REVERSE, NOT_AT_EDGE, Y_ROTATION, SPARSE_VERTICAL, SPARSE_DITHER,
                  MOVE_FINE, MOVE_WIDE_AND_LOSS, MOVE_WIDE_UV_ONLY, HETEROGENEOUS_WIDE };
    static const struct {
        const char *id;
        enum pattern p;
        enum patch patch;
        enum change change;
        isp_eval_verdict v;
        isp_eval_side_effect_status side;
        const char *token;
        bool target, flat;
    } cases[] = {
        {"aux_absent",REMOVE,NONE,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,false},
        {"aux_undersupported",REMOVE,SMALL,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,false},
        {"aux_two_small",REMOVE,TWO_SMALL,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,false},
        {"aux_exact_8x8_uv",REMOVE,MINIMUM,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_good_and_small",REMOVE,MATCHED_PLUS_SMALL,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_small_match_with_unique_supported",REMOVE,SMALL_PLUS_SUPPORTED,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_two_unmatched",REMOVE,TWO_UNMATCHED,REGULAR,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_subsample_does_not_mask_missing_base",NO_TARGET_LOSS,SMALL,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"no_baseline_false_color_evidence",false,false},
        {"aux_subsample_does_not_mask_missing_guard",FINE_UNRESOLVED,SMALL,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"fine_detail_not_resolved",true,false},
        {"aux_subsample_does_not_mask_noise",BASE_NOISE,SMALL,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_chroma_lacks_repeat_evidence",false,false},
        {"aux_nonflat_contradiction",REMOVE,BAD_TEXTURE,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_flat_not_flat",false,true},
        {"aux_tiny_but_strong_cast",REMOVE,BAD_SMALL_CAST,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_flat_offset",false,false},
        {"aux_unmatched_cast_contradicts",REMOVE,BAD_LARGE_CAST,REGULAR,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_flat_offset",false,true},
        {"aux_sparse_known_line",REMOVE,SMALL,SPARSE,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,false},
        {"aux_sparse_reverse",REMOVE,MINIMUM,SPARSE_REVERSE,ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_outcome_worse",true,true},
        {"aux_sparse_rotated_both_arms",REMOVE,MINIMUM,SPARSE_VERTICAL,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_sparse_with_quantization_noise",REMOVE,MINIMUM,SPARSE_DITHER,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",true,true},
        {"aux_sparse_detached_from_edges",REMOVE,SMALL,NOT_AT_EDGE,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_chroma_lacks_repeat_evidence",false,false},
        {"aux_y_rotation_keeps_guard_loss",FINE_LOSS,SMALL,Y_ROTATION,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_y_changed",false,false},
        {"aux_translated_fine_not_desaturation",REMOVE,SMALL,MOVE_FINE,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"color_y_changed:color_fine_9",true,false},
        {"aux_translated_wide_independent_fine_loss",FINE_LOSS,SMALL,MOVE_WIDE_AND_LOSS,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"color_y_changed:color_wide",true,false},
        {"aux_uv_only_displaced_wide_band",BANDED_WIDE,SMALL,MOVE_WIDE_UV_ONLY,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"wide_uv_position_uncertain:color_wide",true,false},
        {"aux_small_flat_and_heterogeneous_wide",REMOVE,SMALL,HETEROGENEOUS_WIDE,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"wide_not_flat:color_wide",true,false},
        {"aux_heterogeneous_wide_keeps_independent_loss",FINE_LOSS,SMALL,HETEROGENEOUS_WIDE,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"wide_not_flat:color_wide",true,false}
    };
    size_t i;
    for(i=0;i<sizeof cases/sizeof cases[0];++i) {
        isp_eval_manifest m;
        isp_eval_module_result r;
        const isp_eval_metric_result *t,*flat;
        const enum patch p=cases[i].patch;
        const enum change c=cases[i].change;
        unsigned arm;
        name=cases[i].id;
        make_scene(&m,cases[i].p,8,cases[i].p==BASE_NOISE ? 709u : 0u,18.0,false);
        if(p!=NONE) {
            const bool small=p==SMALL || p==TWO_SMALL || p==SMALL_PLUS_SUPPORTED || p==BAD_SMALL_CAST;
            const bool two=p==TWO_SMALL || p==MATCHED_PLUS_SMALL || p==SMALL_PLUS_SUPPORTED ||
                           p==TWO_UNMATCHED || p==BAD_LARGE_CAST;
            m.rois[m.roi_count++]=(isp_eval_roi){"neutral_flat",208,8,
                                     small ? 8u : p==MINIMUM ? 16u : 24u,small ? 8u : 24u,ISP_EVAL_ROI_GUARD};
            if(p==TWO_UNMATCHED) (void)strcpy(m.rois[5].name,"neutral_flat_2");
            if(two)
                m.rois[m.roi_count++]=(isp_eval_roi){"neutral_flat_3",176,36,
                     p==TWO_SMALL || p==MATCHED_PLUS_SMALL ? 8u : 24u,24,ISP_EVAL_ROI_GUARD};
            for(arm=0;arm<2;++arm) {
                paint_optional(&m.rois[5],arm,p==BAD_SMALL_CAST,p==BAD_TEXTURE);
                if(two) paint_optional(&m.rois[6],arm,p==BAD_LARGE_CAST,false);
            }
        }
        if(c==SPARSE || c==SPARSE_REVERSE || c==NOT_AT_EDGE || c==Y_ROTATION || c==SPARSE_VERTICAL || c==SPARSE_DITHER) {
            sparse_neutral(&m.rois[0],0,c!=SPARSE_REVERSE,c==SPARSE_VERTICAL,c==SPARSE_VERTICAL,c==NOT_AT_EDGE,c==SPARSE_DITHER);
            sparse_neutral(&m.rois[0],1,c==SPARSE_REVERSE,c==Y_ROTATION || c==SPARSE_VERTICAL,c==SPARSE_VERTICAL,false,c==SPARSE_DITHER);
        }
        if(c==MOVE_FINE) shift_color(&m.rois[3],62,true);
        if(c==MOVE_WIDE_AND_LOSS) shift_color(&m.rois[2],12,true);
        if(c==MOVE_WIDE_UV_ONLY) shift_color(&m.rois[2],2,false);
        if(c==HETEROGENEOUS_WIDE) heterogeneous_wide(&m.rois[2]);
        if(expected) {
            if(!write_synthetic_case(&m,name)) return false;
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(cases[i].v),
                          isp_eval_side_effect_name(cases[i].side),cases[i].token);
            continue;
        }
        run(&m,&r);
        t=metric(&r,"neutral_false_chroma");flat=metric(&r,"neutral_flat_chroma");
        check(t && t->valid==cases[i].target && flat && flat->valid==cases[i].flat,
              "independent primary/optional metric validity",&r);
        if (!cases[i].flat)
            check(flat && strcmp(flat->invalid_reason,p==NONE ? "optional_flat_absent" : "optional_flat_undersupported")==0,
                  "optional geometry distinguished from no declaration",&r);
        check(r.verdict==cases[i].v && r.side_effect_status==cases[i].side && strstr(r.verdict_reason,cases[i].token),
              "specific outcome, measured costs and reason",&r);
        if(c==MOVE_FINE)
            check(!strstr(r.side_effect_note,"fine_loss:color_fine_9"),"shift alone is not measured attenuation",&r);
        if(c==MOVE_WIDE_AND_LOSS)
            check(strstr(r.side_effect_note,"fine_loss:color_fine_9") && !strstr(r.side_effect_note,"wide_loss:color_wide"),
                  "location confound does not mask independent fine loss or imply wide desaturation",&r);
        if(c==MOVE_WIDE_UV_ONLY)
            check(strstr(r.side_effect_note,"wide_uv:color_wide") && !strstr(r.side_effect_note,"wide_loss"),
                  "unchanged-color one-cell spatial alternative vetoes desaturation attribution",&r);
        if(c==HETEROGENEOUS_WIDE) {
            const isp_eval_metric_result *raw=metric(&r,"neutral_observed_chroma"), *wide=metric(&r,"color_wide_chroma");
            check(raw && raw->valid && raw->a_value>raw->b_value+5.0 && wide && wide->valid &&
                  fabs(wide->b_value-wide->a_value)<1e-9,
                  "valid primary observation and wide raw level are not wide retention eligibility",&r);
            if(cases[i].p==FINE_LOSS)
                check(strstr(r.side_effect_note,"fine_loss:color_fine_9") && strstr(r.side_effect_note,"guard:color_wide"),
                      "wide contradiction does not erase the other color group's cost",&r);
        }
        if(c==Y_ROTATION || cases[i].p==NO_TARGET_LOSS)
            check(strstr(r.side_effect_note,"fine_loss:color_fine_9")!=NULL,"keep independently measured loss",&r);
    }
    return true;
}

enum compact_pattern { C_U,C_V,C_DIAGONAL,Y_HORIZONTAL,Y_VERTICAL,Y_DIAGONAL,OUTLIERS,NEAR_BUDGET,DITHER };

/* All crop variants of a pattern get the same frame bytes. The left half
 * contains the test structure; the right half is a true neutral control. */
static void paint_compact_flat(enum compact_pattern p, unsigned active_arms)
{
    unsigned arm,x,y;
    for(arm=0;arm<2;++arm) {
        memory_source *m=&arms[arm];
        bool active=(active_arms&(1u<<arm))!=0u;
        for(y=0;y<24;++y) {
            for(x=0;x<32;++x) {
                int value=116;
                if(active && x<16) {
                    if(p==Y_HORIZONTAL && x%2u) value+=32;
                    if(p==Y_VERTICAL && y%2u) value+=32;
                    if(p==Y_DIAGONAL && x>=(y+1u)/2u+3u) value+=32;
                    if(p==OUTLIERS && ((x==2u && y==4u) || (x==5u && y==6u))) value+=65;
                    if(p==NEAR_BUDGET) value+=x%2u ? 2 : 0;
                    if(p==DITHER) value+=(int)round(noise(91u+arm,x,y,29u));
                }
                m->y[(y+8u)*m->sy+80u+x]=(uint8_t)value;
            }
        }
        for(y=0;y<12;++y) {
            for(x=0;x<16;++x) {
                const size_t i=(size_t)(y+4u)*m->suv+80u+2u*x;
                int u=0,v=0;
                if(active && x<8) {
                    if(p==C_U) u=(x==1u && y==1u) ? 0 : 11;
                    if(p==C_V) v=(x==1u && y==1u) ? 0 : -10;
                    if(p==C_DIAGONAL) {
                        u=(x==1u && y==1u) ? 127 : -7;
                        v=(x==1u && y==1u) ? -128 : 8;
                    }
                    if(p==OUTLIERS && ((x==1u && y==1u) || (x==0 && y==0))) {u=52;v=-60;}
                    if(p==NEAR_BUDGET) {u=2;v=2;}
                    if(p==DITHER) {
                        u=(int)round(noise(86u+arm,x,y,19u));
                        v=(int)round(noise(37u+arm,x,y,23u));
                    }
                }
                m->uv[i]=(uint8_t)(128+u);m->uv[i+1u]=(uint8_t)(128+v);
            }
        }
    }
}

static bool compact_cases(FILE *expected)
{
    enum crop { ALL, MIN_LEGAL, NARROW, SHORT, CUT_CLEAN, ABSENT, UNSELECTED };
    static const struct {
        const char *id;
        enum compact_pattern pattern;
        unsigned arms_on;
        enum crop crop;
        bool guard_loss;
        const char *fault;
    } cases[] = {
        {"compact_u_both_full",C_U,3,ALL,false,"neutral_flat_not_flat:neutral_flat"},
        {"compact_u_both_one_exception",C_U,3,MIN_LEGAL,false,"neutral_baseline_flat_offset:neutral_flat"},
        {"compact_u_both_clean_crop",C_U,3,CUT_CLEAN,false,NULL},
        {"compact_u_both_not_declared",C_U,3,ABSENT,false,NULL},
        {"compact_v_candidate_narrow",C_V,2,NARROW,false,"neutral_candidate_flat_offset:neutral_flat"},
        {"compact_v_candidate_short",C_V,2,SHORT,false,"neutral_candidate_flat_offset:neutral_flat"},
        {"compact_v_candidate_clean_crop",C_V,2,CUT_CLEAN,false,NULL},
        {"compact_diagonal_baseline_outlier",C_DIAGONAL,1,MIN_LEGAL,false,"neutral_baseline_flat_offset:neutral_flat"},
        {"compact_diagonal_unselected_keeps_loss",C_DIAGONAL,1,UNSELECTED,true,"neutral_baseline_flat_offset:neutral_flat_9"},
        {"compact_y_x_both_full",Y_HORIZONTAL,3,ALL,false,"neutral_flat_not_flat:neutral_flat"},
        {"compact_y_x_both_narrow",Y_HORIZONTAL,3,NARROW,false,"neutral_flat_not_flat:neutral_flat"},
        {"compact_y_x_both_clean_crop",Y_HORIZONTAL,3,CUT_CLEAN,false,NULL},
        {"compact_y_y_baseline_short",Y_VERTICAL,1,SHORT,false,"neutral_flat_not_flat:neutral_flat"},
        {"compact_y_y_candidate_minimum",Y_VERTICAL,2,MIN_LEGAL,false,"neutral_candidate_flat_not_flat:neutral_flat"},
        {"compact_y_y_candidate_unselected_loss",Y_VERTICAL,2,UNSELECTED,true,"neutral_candidate_flat_not_flat:neutral_flat_9"},
        {"compact_y_diagonal_baseline_narrow",Y_DIAGONAL,1,NARROW,false,"neutral_flat_not_flat:neutral_flat"},
        {"compact_y_diagonal_candidate_clean_crop",Y_DIAGONAL,2,CUT_CLEAN,false,NULL},
        {"compact_two_isolated_minimum",OUTLIERS,3,MIN_LEGAL,false,NULL},
        {"compact_two_isolated_narrow",OUTLIERS,3,NARROW,false,NULL},
        {"compact_budget_minimum",NEAR_BUDGET,3,MIN_LEGAL,false,NULL},
        {"compact_dither_short",DITHER,3,SHORT,false,NULL}
    };
    size_t i;
    for(i=0;i<sizeof cases/sizeof cases[0];++i) {
        isp_eval_manifest m;
        isp_eval_module_result r;
        const isp_eval_metric_result *t,*flat,*raw;
        const enum crop c=cases[i].crop;
        const isp_eval_verdict v=cases[i].fault ? ISP_EVAL_VERDICT_UNVERIFIED : ISP_EVAL_VERDICT_IMPROVED;
        const isp_eval_side_effect_status side=cases[i].guard_loss ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_CLEAN;
        const bool quantify=c==ALL || c==UNSELECTED;
        name=cases[i].id;
        make_scene(&m,cases[i].guard_loss ? FINE_LOSS : REMOVE,4,0,18.0,c==UNSELECTED);
        paint_compact_flat(cases[i].pattern,cases[i].arms_on);
        if(c!=ABSENT) {
            isp_eval_roi *f=&m.rois[m.roi_count++];
            *f=(isp_eval_roi){"neutral_flat",80,8,32,24,ISP_EVAL_ROI_GUARD};
            if(c==MIN_LEGAL) {f->width=4;f->height=4;}
            if(c==NARROW || c==UNSELECTED) f->width=12;
            if(c==SHORT) {f->width=20;f->height=10;} /* Keep 39/50 tinted cells in the V crop. */
            if(c==CUT_CLEAN) {f->x+=16;f->width=12;}
            if(c==UNSELECTED) (void)strcpy(f->name,"neutral_flat_9");
        }
        if(expected) {
            if(!write_synthetic_case(&m,name)) return false;
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(v),isp_eval_side_effect_name(side),
                          cases[i].fault ? cases[i].fault : "target_improved");
            continue;
        }
        run(&m,&r);
        t=metric(&r,"neutral_false_chroma");flat=metric(&r,"neutral_flat_chroma");raw=metric(&r,"neutral_observed_chroma");
        check(r.verdict==v && r.side_effect_status==side,"compact flat counterevidence versus fallback",&r);
        check(t && t->valid==!cases[i].fault && (!cases[i].fault ||
              (strcmp(t->invalid_reason,cases[i].fault)==0 && strcmp(r.verdict_reason,cases[i].fault)==0)),
              "precise arm and ROI for unqualified target",&r);
        check(flat && flat->valid==quantify && (quantify ||
              strcmp(flat->invalid_reason,c==ABSENT ? "optional_flat_absent" : "optional_flat_undersupported")==0),
              "short window supplies no quantitative flat data",&r);
        check(raw && raw->valid && fabs(raw->a_value-reference_ac(&m.rois[0],&arms[0]))<1e-9 &&
              fabs(raw->b_value-reference_ac(&m.rois[0],&arms[1]))<1e-9,
              "unchanged measured neutral observation despite counterevidence",&r);
        if(cases[i].guard_loss) check(strstr(r.side_effect_note,"fine_loss:color_fine_9")!=NULL,
                                    "unselected flat does not erase measured true-color damage",&r);
    }
    return true;
}

/* Move the rendered A scene into B unchanged; for mixed cases change only
 * the requested region, leaving B's independently rendered guards intact. */
static void move_chart(const isp_eval_roi *r, int dx, int dy)
{
    const memory_source *a = &arms[0];
    memory_source *b = &arms[1];
    unsigned x, y;
    for (y = r->y; y < r->y+r->height; ++y)
        for (x = r->x; x < r->x+r->width; ++x) {
            const int i = (int)x-dx, j = (int)y-dy;
            b->y[y*b->sy+x] = i>=0 && i<W && j>=0 && j<H ? a->y[(unsigned)j*a->sy+(unsigned)i] : 96;
        }
    for (y = r->y/2u; y < (r->y+r->height)/2u; ++y)
        for (x = r->x; x < r->x+r->width; x+=2u) {
            const int i = (int)x-dx, j = (int)y-dy/2;
            const size_t k = y*b->suv+x;
            const bool inside = i>=0 && i<W && j>=0 && j<H/2;
            b->uv[k] = inside ? a->uv[(unsigned)j*a->suv+(unsigned)i] : 128;
            b->uv[k+1u] = inside ? a->uv[(unsigned)j*a->suv+(unsigned)i+1u] : 128;
        }
}

static void chart_y_attenuation(const isp_eval_roi *r)
{
    memory_source *b = &arms[1];
    unsigned x, y;
    for (y = r->y; y < r->y+r->height; ++y)
        for (x = r->x; x < r->x+r->width; ++x) {
            const size_t i = y*b->sy+x;
            b->y[i] = code(122.0+0.55*(b->y[i]-122.0));
        }
}

/* The second group's Y structure is invariant along x. An x displacement
 * of the entire group is indistinguishable from a UV-only x displacement. */
static void chart_tangent_motion(const isp_eval_roi *r)
{
    unsigned x, y;
    for (y = r->y; y < r->y+r->height; ++y)
        for (x = r->x; x < r->x+r->width; ++x) {
            const uint8_t v = code(122.0+8.0*cos(tau*y/8.0));
            arms[0].y[y*arms[0].sy+x] = v;
            arms[1].y[y*arms[1].sy+x] = v;
        }
    for (y = r->y/2u; y < (r->y+r->height)/2u; ++y)
        for (x = 0; x < r->width; ++x) {
            const size_t from = y*arms[0].suv+r->x+(x+r->width-2u)%r->width;
            arms[1].uv[y*arms[1].suv+r->x+x] = arms[0].uv[from];
        }
}

static bool geometry_cases(FILE *expected)
{
    enum geometry { WHOLE, FIRST_GROUP, BOTH_FINE_GUARDS, STATIC };
    static const struct {
        const char *id;
        enum geometry geometry;
        enum pattern base;
        int dx, dy;
        bool attenuate_y, tangent;
        const char *cost;
        const char *forbidden;
    } cases[] = {
        {"geo_full_translation_x",WHOLE,BANDED_WIDE,2,0,false,false,NULL,NULL},
        {"geo_full_translation_xy",WHOLE,BANDED_WIDE,-4,2,false,false,NULL,NULL},
        {"geo_full_translation_y",WHOLE,VERTICAL,0,-2,false,false,NULL,NULL},
        {"geo_partial_geometry_preserves_fine_loss",FIRST_GROUP,FINE_LOSS,2,0,false,false,"fine_loss:color_fine_9","fine_phase:"},
        {"geo_partial_geometry_preserves_relative_phase",FIRST_GROUP,UV_PHASE,2,0,false,false,"fine_phase:color_fine_9","fine_phase:color_fine;"},
        {"geo_partial_geometry_preserves_anchored_y",FIRST_GROUP,REMOVE,-2,2,true,false,"y_delta:color_fine_9","y_delta:neutral_fine"},
        {"geo_partial_geometry_tangent_phase_unattributed",FIRST_GROUP,REMOVE,2,0,false,true,NULL,NULL},
        {"geo_both_guards_moved_target_independently_measured",BOTH_FINE_GUARDS,REMOVE,2,0,false,false,NULL,NULL},
        {"geo_static_luma_loss",STATIC,REMOVE,0,0,true,false,"y_delta:color_fine_9",NULL},
        {"geo_static_relative_phase",STATIC,UV_PHASE,0,0,false,false,"fine_phase:color_fine_9","y_delta:"},
        {"geo_static_quantization_noise",STATIC,REMOVE,0,0,false,false,NULL,NULL}
    };
    size_t i;
    for (i=0;i<sizeof cases/sizeof cases[0];++i) {
        const bool moved = cases[i].geometry != STATIC;
        const bool target_moved = moved && cases[i].geometry != BOTH_FINE_GUARDS;
        const char *cost = cases[i].cost;
        const isp_eval_verdict v = moved || cases[i].attenuate_y ? ISP_EVAL_VERDICT_UNVERIFIED :
            cost ? ISP_EVAL_VERDICT_IMPROVED_WITH_COST : ISP_EVAL_VERDICT_IMPROVED;
        const isp_eval_side_effect_status side = cost ? ISP_EVAL_SIDE_EFFECT_COST :
            moved ? ISP_EVAL_SIDE_EFFECT_UNMEASURED : ISP_EVAL_SIDE_EFFECT_CLEAN;
        const char *reason = target_moved ? "neutral_y_changed:neutral_fine" :
            moved ? "chart_y_geometry_uncertain:color_fine" :
            cases[i].attenuate_y ? "color_y_changed:color_fine_9" :
            cost ? "target_improved_with_side_effect_cost" : "target_improved";
        isp_eval_manifest m;
        isp_eval_module_result r;
        const isp_eval_metric_result *luma, *phase, *raw, *target;
        name=cases[i].id;
        make_scene(&m,cases[i].base,4,cases[i].base==REMOVE && !moved && !cost ? 99u : 0u,18.0,false);
        if (cases[i].geometry == WHOLE) {
            const isp_eval_roi frame = {"",0,0,W,H,ISP_EVAL_ROI_GUARD};
            move_chart(&frame,cases[i].dx,cases[i].dy);
        } else if (cases[i].geometry == FIRST_GROUP) {
            size_t j;
            for (j=0;j<3;++j) move_chart(&m.rois[j],cases[i].dx,cases[i].dy);
        } else if (moved) {
            move_chart(&m.rois[1],cases[i].dx,cases[i].dy);
            move_chart(&m.rois[3],cases[i].dx,cases[i].dy);
        }
        if (cases[i].attenuate_y) chart_y_attenuation(&m.rois[3]);
        if (cases[i].tangent) chart_tangent_motion(&m.rois[3]);
        if (expected) {
            if (!write_synthetic_case(&m,name)) return false;
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(v),
                          isp_eval_side_effect_name(side),reason);
            continue;
        }
        run(&m,&r);
        luma=metric(&r,"chart_luma_change"); phase=metric(&r,"color_fine_phase_change");
        raw=metric(&r,"neutral_observed_chroma"); target=metric(&r,"neutral_false_chroma");
        check(r.verdict==v && r.side_effect_status==side && strcmp(r.verdict_reason,reason)==0,
              "geometry cannot substitute for an attributable cost or restore clean",&r);
        check(!cost || (strstr(r.side_effect_note,cost) &&
              (!cases[i].forbidden || !strstr(r.side_effect_note,cases[i].forbidden))),
              "only independent attributable damage is retained",&r);
        if (moved)
            check(strstr(r.side_effect_note,"chart_y_geometry_uncertain")!=NULL &&
                  target && target->valid==!target_moved && raw && raw->valid &&
                  luma && luma->valid && luma->b_value>2.0,
                  "give chart geometry reason while retaining raw fixed-position values",&r);
        if (cases[i].tangent || (cost && strstr(cost,"fine_phase")))
            check(phase && phase->valid && phase->b_value>3.0,"keep descriptive phase cue even when attribution fails",&r);
    }
    return true;
}

enum wide_scene { WIDE_ANCHORED, WIDE_NO_ANCHOR, WIDE_ALIASED, WIDE_JOINT, WIDE_ATTENUATED };

static int wide_anchor_cell(enum wide_scene scene, int x, int y)
{
    if (scene==WIDE_NO_ANCHOR) return 0;
    if (scene==WIDE_ALIASED) return (x+y)%2 ? 17 : 5;
    /* An off-center step and separate island. Neither is periodic; the
     * sign alternates within each cell, so the material's mean Y is 122. */
    if (x>=3 && x<8 && y>=2 && y<9) return 18;
    if (x>=8 && x<11 && y>=6 && y<10) return 9;
    return 0;
}

static void paint_wide_position(const isp_eval_roi *r, enum wide_scene scene, int dx)
{
    unsigned arm,x,y;
    for (arm=0;arm<2;++arm) {
        memory_source *m=&arms[arm];
        for (y=0;y<r->height;++y)
            for (x=0;x<r->width;++x) {
                const int cx=(int)(x/2u)-(arm && scene==WIDE_JOINT ? dx : 0);
                const int amp=wide_anchor_cell(scene,cx,(int)(y/2u));
                m->y[(r->y+y)*m->sy+r->x+x]=(uint8_t)(122+(x%2u ? amp : -amp));
            }
        for (y=0;y<r->height/2u;++y)
            for (x=0;x<r->width/2u;++x) {
                const size_t i=(r->y/2u+y)*m->suv+r->x+2u*x;
                const int cx=(int)x-(arm && scene!=WIDE_ATTENUATED ? dx : 0);
                const bool paint=cx>=3 && cx<9;
                m->uv[i]=(uint8_t)(128-(paint ? (arm && scene==WIDE_ATTENUATED ? 10 : 25) : 0));
                m->uv[i+1u]=(uint8_t)(128+(paint ? (arm && scene==WIDE_ATTENUATED ? 14 : 36) : 0));
            }
    }
}

/* Independent native-coordinate RMS oracle. Shift notation uses signed
 * Y pixels and examines either the full ROI or common one-cell interior. */
static double wide_reference_rms(const isp_eval_roi *r, bool uv, bool interior, int dx, int dy)
{
    const int margin=interior ? 2 : 0, step=uv ? 2 : 1;
    const unsigned pitch_a=uv ? arms[0].suv : arms[0].sy, pitch_b=uv ? arms[1].suv : arms[1].sy;
    const uint8_t *a=uv ? arms[0].uv : arms[0].y, *b=uv ? arms[1].uv : arms[1].y;
    const int origin_y=(int)r->y, origin_x=(int)r->x;
    const int right=(int)r->width-margin, bottom=(int)r->height-margin;
    double sq=0.0;
    int x,y;
    for (y=margin;y<bottom;y+=step)
        for (x=margin;x<right;x+=step) {
            const size_t ai=(size_t)((origin_y+y+dy)/step)*pitch_a+(size_t)(origin_x+x+dx);
            const size_t bi=(size_t)((origin_y+y)/step)*pitch_b+(size_t)(origin_x+x);
            const int difference=(int)a[ai]-(int)b[bi];
            sq+=difference*difference;
            if (uv) {
                const int v=(int)a[ai+1u]-(int)b[bi+1u];
                sq+=v*v;
            }
        }
    return sqrt(sq/((right-margin)*(bottom-margin)/(step*step)));
}

static bool wide_geometry_cases(FILE *expected)
{
    enum other_pose { ALIGNED, TARGET_ONLY, TARGET_AND_GUARD, GUARDS_ONLY };
    static const struct {
        const char *id;
        enum wide_scene scene;
        enum other_pose pose;
        int dx;
        bool luma_loss;
        const char *cost;
    } cases[] = {
        {"wgeo_anchor_right_aligned",WIDE_ANCHORED,ALIGNED,1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_right_one_other",WIDE_ANCHORED,TARGET_ONLY,1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_right_cross",WIDE_ANCHORED,TARGET_AND_GUARD,1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_right_guards_only",WIDE_ANCHORED,GUARDS_ONLY,1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_left_aligned",WIDE_ANCHORED,ALIGNED,-1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_left_cross",WIDE_ANCHORED,TARGET_AND_GUARD,-1,false,"wide_uv:color_wide_9"},
        {"wgeo_anchor_with_independent_luma",WIDE_ANCHORED,TARGET_AND_GUARD,1,true,"wide_uv:color_wide_9"},
        {"wgeo_joint_position_cross",WIDE_JOINT,TARGET_AND_GUARD,1,false,NULL},
        {"wgeo_flat_y_cross",WIDE_NO_ANCHOR,TARGET_AND_GUARD,1,false,NULL},
        {"wgeo_repeated_y_cross",WIDE_ALIASED,TARGET_AND_GUARD,1,false,NULL},
        {"wgeo_wide_attenuation_cross",WIDE_ATTENUATED,TARGET_AND_GUARD,0,false,"wide_loss:color_wide_9"}
    };
    size_t i;
    for (i=0;i<sizeof cases/sizeof cases[0];++i) {
        isp_eval_manifest m;
        isp_eval_module_result r;
        const isp_eval_metric_result *uv,*target,*hue;
        const enum other_pose pose=cases[i].pose;
        const enum wide_scene scene=cases[i].scene;
        const char *cost=cases[i].cost;
        const char *reason=pose==ALIGNED ? "wide_uv_position_uncertain:color_wide_9" :
            pose==GUARDS_ONLY ? "chart_y_geometry_uncertain:color_fine" : "neutral_y_changed:neutral_fine";
        const bool cross=pose==TARGET_AND_GUARD || pose==GUARDS_ONLY;
        const isp_eval_side_effect_status side=cost ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        const double chroma_budget=2.0*sqrt(2.0);
        double uv_same;
        unsigned uv_only=0, common=0;
        int dx,dy;
        name=cases[i].id;
        make_scene(&m,REMOVE,4,0,18.0,false);
        paint_wide_position(&m.rois[4],scene,cases[i].dx);
        if (pose==TARGET_ONLY || pose==TARGET_AND_GUARD) move_chart(&m.rois[0],2,0);
        if (cross) move_chart(&m.rois[1],2,0);
        if (pose==GUARDS_ONLY) move_chart(&m.rois[3],2,0);
        if (cases[i].luma_loss) chart_y_attenuation(&m.rois[3]);
        if (expected) {
            if (!write_synthetic_case(&m,name)) return false;
            (void)fprintf(expected,"%s,unverified,%s,%s\n",name,isp_eval_side_effect_name(side),reason);
            continue;
        }
        uv_same=wide_reference_rms(&m.rois[4],true,true,0,0);
        for (dy=-2;dy<=2;dy+=2)
            for (dx=-2;dx<=2;dx+=2)
                if (dx || dy) {
                    const double uv_alt=wide_reference_rms(&m.rois[4],true,true,dx,dy);
                    if (uv_alt<=chroma_budget && uv_same-uv_alt>chroma_budget) {
                        if (wide_reference_rms(&m.rois[4],false,true,dx,dy)<=2.0) ++common;
                        else ++uv_only;
                    }
                }
        check((scene==WIDE_ANCHORED && uv_only>0 && common==0) ||
              ((scene==WIDE_NO_ANCHOR || scene==WIDE_JOINT) && common>0) ||
              (scene==WIDE_ALIASED && common>0 && uv_only>0) ||
              (scene==WIDE_ATTENUATED && common==0 && uv_only==0),
              "independent RMS oracle distinguishes UV-only, joint and aliased alternatives",NULL);
        check(scene==WIDE_JOINT || wide_reference_rms(&m.rois[4],false,false,0,0)==0.0,
              "wide Y is byte-identical between both arms except the joint movement control",NULL);
        run(&m,&r);
        uv=metric(&r,"color_wide_uv_change"); target=metric(&r,"neutral_false_chroma");
        hue=metric(&r,"color_wide_hue_angle");
        check(r.verdict==ISP_EVAL_VERDICT_UNVERIFIED && r.side_effect_status==side &&
              strcmp(r.verdict_reason,reason)==0 && target &&
              target->valid==(pose==ALIGNED || pose==GUARDS_ONLY),
              "wide cost and target validity are separate from chart comparability",&r);
        check((!cost || strstr(r.side_effect_note,cost)) && !strstr(r.side_effect_note,"wide_hue:") &&
              (scene==WIDE_ATTENUATED ? !strstr(r.side_effect_note,"wide_uv:") :
               !strstr(r.side_effect_note,"wide_loss:")),
              "keep only attributable wide change without recasting it as hue or saturation loss",&r);
        check(uv && uv->valid && fabs(uv->b_value-wide_reference_rms(&m.rois[4],true,false,0,0))<1e-9 &&
              hue && (hue->valid || scene==WIDE_JOINT),
              "wide pair RMS is from the original coordinates and stays valid",&r);
        check(!cross || strstr(r.side_effect_note,"chart_y_geometry_uncertain")!=NULL,
              "cross-region refusal still reported after retaining any wide cost",&r);
        if(cases[i].luma_loss)
            check(strstr(r.side_effect_note,"y_delta:color_fine_9") && !strstr(r.side_effect_note,"y_delta:neutral_fine"),
                  "unrelated anchored luma loss remains attributable beside the wide cost",&r);
    }
    return true;
}

static bool directional_cases(FILE *expected)
{
    static const struct {
        const char *id;
        enum pattern guards;
        int a, b;
        bool flat, noise_a, noise_b, swap, valid;
        isp_eval_verdict verdict;
        isp_eval_side_effect_status side;
        const char *reason, *cost;
    } cases[] = {
        {"direction_forward_exact_pair",REMOVE,12,0,true,false,false,false,true,
         ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_improved",NULL},
        {"direction_reverse_exact_pair",REMOVE,12,0,true,false,false,true,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_outcome_worse","target_worse:neutral_fine"},
        {"direction_quiet_pair",REMOVE,1,2,true,false,false,false,false,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"no_baseline_false_color_evidence",NULL},
        {"direction_b_structured_at_delta_bound",REMOVE,1,3,true,false,false,false,false,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"no_baseline_false_color_evidence",NULL},
        {"direction_b_structured_above_delta_bound",REMOVE,1,4,true,false,false,false,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_outcome_worse",NULL},
        {"direction_resolved_above_a_low_noise",REMOVE,1,4,true,true,false,false,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_outcome_worse",NULL},
        {"direction_b_noise_no_attribution",REMOVE,0,7,true,false,true,false,false,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_chroma_lacks_repeat_evidence",NULL},
        {"direction_no_optional_reference",REMOVE,0,12,false,false,false,false,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_outcome_worse",NULL},
        {"direction_keeps_real_fine_loss",FINE_LOSS,0,12,true,false,false,false,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_COST,"target_outcome_worse","fine_loss:color_fine_9"},
        {"direction_y_mismatch_keeps_real_fine_loss",Y_SHIFT,0,12,true,false,false,false,false,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_y_changed","fine_loss:color_fine_9"},
        {"direction_guard_missing_content",FINE_UNRESOLVED,0,12,true,false,false,false,true,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"fine_detail_not_resolved",NULL},
        {"direction_bad_reference_content",FLAT_MISTAG,0,12,true,false,false,false,false,
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_flat_not_flat",NULL},
        {"direction_same_amplitude_phase_only",REMOVE,12,-12,true,false,false,false,true,
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_COST,"side_effect_cost_without_target_improvement","neutral_uv:neutral_fine"}
    };
    size_t i;
    for (i = 0; i < sizeof cases/sizeof cases[0]; ++i) {
        isp_eval_manifest m;
        isp_eval_module_result r;
        const isp_eval_metric_result *t, *raw;
        double a, b;
        name = cases[i].id;
        make_scene(&m,cases[i].guards,4,0,0.0,cases[i].flat);
        set_neutral_ac(&m.rois[0],0,cases[i].a,cases[i].noise_a);
        set_neutral_ac(&m.rois[0],1,cases[i].b,cases[i].noise_b);
        if (cases[i].swap) exchange_sources();
        if (expected) {
            if (!write_synthetic_case(&m,name)) return false;
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(cases[i].verdict),
                          isp_eval_side_effect_name(cases[i].side),cases[i].reason);
            continue;
        }
        a = reference_ac(&m.rois[0],&arms[0]);
        b = reference_ac(&m.rois[0],&arms[1]);
        run(&m,&r);
        t = metric(&r,"neutral_false_chroma");
        raw = metric(&r,"neutral_observed_chroma");
        check(r.verdict == cases[i].verdict && r.side_effect_status == cases[i].side &&
              strstr(r.verdict_reason,cases[i].reason),"directional verdict and reason",&r);
        check(raw && raw->valid && fabs(raw->a_value-a)<1e-9 && fabs(raw->b_value-b)<1e-9,
              "raw paired values agree with independent centered statistic",&r);
        check(t && t->valid == cases[i].valid &&
              (cases[i].valid ? fabs(t->a_value-a)<1e-9 && fabs(t->b_value-b)<1e-9 &&
                                fabs(isp_eval_metric_delta(t)-(b-a))<1e-9 :
                                strstr(t->invalid_reason,cases[i].reason) != NULL),
              "target carries measured pair or specific missing evidence",&r);
        if (!cases[i].flat) {
            const isp_eval_metric_result *flat = metric(&r,"neutral_flat_chroma");
            check(flat && !flat->valid && strstr(flat->invalid_reason,"optional_flat"),
                  "optional flat remains absent, not a measured zero",&r);
        }
        if (cases[i].cost)
            check(strstr(r.side_effect_note,cases[i].cost) != NULL,"localized change or independent cost",&r);
    }
    return true;
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        enum pattern p;
        unsigned period, seed;
        double magnitude;
        bool flat;
        isp_eval_verdict verdict;
        isp_eval_side_effect_status side;
        const char *token;
    } cases[] = {
        {"period3_weak",REMOVE,3,0,6.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"period5_no_flat",REMOVE,5,192,12.0,false,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"period7_quantized",REMOVE,7,951,18.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"period12_large",REMOVE,12,711,25.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"vertical",VERTICAL,4,133,13.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"oblique",DIAGONAL,6,281,16.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"checker",CHECKER,4,331,9.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"A_equals_A",IDENTITY,4,0,16.0,true,ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"global",GLOBAL,6,53,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"wide_loss:"},
        {"global_zero_chroma",GLOBAL_ZERO,4,0,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"wide_loss:"},
        {"fine_only_second_group",FINE_LOSS,5,199,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"rotate_second_group",HUE,4,0,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"wide_hue:color_wide_9"},
        {"phase_second_group",UV_PHASE,4,101,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_phase:color_fine_9"},
        {"y_shift_with_damage",Y_SHIFT,4,35,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"no_artifact_but_damage",NO_TARGET_LOSS,4,93,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"baseline_spatial_color_noise",BASE_NOISE,4,709,22.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_chroma_lacks_repeat"},
        {"replace_periodic_with_noise",RESIDUAL_NOISE,4,463,18.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_candidate_residual"},
        {"common_cast",CAST,4,3,11.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset"},
        {"local_cast_cost",LOCAL_DC,4,5,11.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"neutral_cast:neutral_fine"},
        {"only_neutral_phase",NEUTRAL_PHASE,4,0,16.0,true,ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_COST,"neutral_uv:neutral_fine"},
        {"sub_budget",DIM,4,2,3.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"no_baseline_false_color"},
        {"fine_not_resolved",FINE_UNRESOLVED,4,93,12.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"fine_detail_not_resolved"},
        {"wide_not_colored",WIDE_UNRESOLVED,4,17,12.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"wide_color_not_resolved"},
        {"swapped_color_declaration",SWAPPED_WIDE,4,25,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"color_group_not_supported"},
        {"flat_mislabeled",FLAT_MISTAG,4,143,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_flat_not_flat"},
        {"line_mislabeled_with_local_dc",LINE_MISTAG,4,101,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_offset"},
        {"missing_evidence_and_cost",LOSS_AND_MISSING,4,711,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"reverse_without_baseline",NEW_CHROMA,4,51,16.0,true,ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_worse:neutral_fine"},
        {"nyquist_loss_cannot_imply_global",NEAR_NYQUIST_LOSS,2,53,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"large_benefit_must_not_hide_local_target_worse",MIXED_TARGET,7,129,22.0,true,ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,"target_worse:neutral_fine_7"},
        {"short_coverage_clear_color",LONG_FINE,8,551,16.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"short_coverage_fine_loss_only",LONG_LOSS,10,771,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"short_coverage_phase",LONG_PHASE,12,12,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_phase:color_fine_9"},
        {"short_coverage_oblique",LONG_DIAGONAL,8,7,16.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"only_half_observed_loss",HALF_LOSS,10,32,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"only_half_observed_unchanged",HALF_STABLE,10,33,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"no_luma_edges_but_color_loss",FLAT_TARGET_LOSS,6,616,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"opposite_color_cancellation",OPPOSITE_FINE,4,42,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"same_chroma_wrong_wide_brightness",WIDE_BRIGHT,4,101,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"unidirectional_color_ramp_not_fine_structure",RAMP_FINE,8,71,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"ineligible_region_cannot_enter_pool",MIXED_BAD_TARGET,7,129,22.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_y_not_resolved:neutral_fine_7"},
        {"different_axis_luma_and_chroma",AXIS_MISMATCH,4,169,15.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"wide_true_color_in_neutral_background",BANDED_WIDE,5,336,16.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"thin_repeated_stripes_are_not_wide",FAKE_WIDE,5,336,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"wide_group_has_unrelated_color",MIXED_WIDE,5,336,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,NULL},
        {"color_speckles_are_not_fine_detail",FINE_SPECKLE,5,574,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"fine_detail_not_resolved"},
        {"quiet_neutral_not_in_target_pool",MIXED_QUIET_TARGET,7,129,22.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"at_code_budget",AT_BUDGET,4,0,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"no_baseline_false_color"},
        {"above_code_budget",OVER_BUDGET,4,0,16.0,true,ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL},
        {"isoluminant_chroma_loss_without_clean_evidence",ISOLUMINANT_LOSS,5,63,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"wide_hue_and_flat_cast_without_target",FLAT_AND_WIDE_COST,5,70,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"wide_hue:color_wide_9"},
        {"same_luma_only_in_distant_neutral_part",WIDE_LOCAL_LIGHT_MISMATCH,8,71,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_UNMEASURED,"wide_luma_outside_fine_color_support"},
        {"linear_luma_ramp_is_not_a_neutral_edge",RAMP_TARGET_LOSS,6,23,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"local_loss_exceeds_budget_not_pooled_loss",HALF_SMALL_LOSS,5,37,16.0,true,ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"fine_loss:color_fine_9"},
        {"shift_and_attenuation_report_separately",SHIFT_AND_FINE_ATTENUATION,4,13,16.0,true,ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,"fine_ac_drop:color_fine_9"}
    };
    static const struct {
        const char *name;
        enum pattern p;
        unsigned seed;
        bool flat;
        neutral_probe cast;
        isp_eval_verdict verdict;
        isp_eval_side_effect_status side;
        const char *reason, *cost;
    } cast_cases[] = {
        {"limited_dark_common_u",REMOVE,19,true,
         {ISP_EVAL_RANGE_LIMITED,55.37,{{8,0},{8,0}},{{8,0},{8,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset",NULL},
        {"full_bright_common_negative_v",REMOVE,79,true,
         {ISP_EVAL_RANGE_FULL,215.37,{{0,-9},{0,-9}},{{0,-9},{0,-9}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset",NULL},
        {"limited_bright_common_color_changes",REMOVE,43,true,
         {ISP_EVAL_RANGE_LIMITED,197.37,{{-8,6},{1,0}},{{-7,6},{1,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset",NULL},
        {"full_dark_common_a_with_color_loss",FINE_LOSS,361,true,
         {ISP_EVAL_RANGE_FULL,38.37,{{-6,-7},{0,0}},{{-6,-7},{0,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_baseline_common_offset","fine_loss:color_fine_9"},
        {"limited_b_common_plus_fine_loss",FINE_LOSS,17,true,
         {ISP_EVAL_RANGE_LIMITED,61.37,{{0,0},{6,8}},{{0,0},{6,8}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_candidate_common_offset","fine_loss:color_fine_9"},
        {"full_b_common_not_a_clean_target",REMOVE,12,true,
         {ISP_EVAL_RANGE_FULL,202.37,{{0,0},{-8,-6}},{{0,0},{-8,-6}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_candidate_common_offset","neutral_cast:neutral_flat"},
        {"limited_b_only_flat_offset",REMOVE,3,true,
         {ISP_EVAL_RANGE_LIMITED,127.37,{{0,0},{0,0}},{{0,0},{0,8}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_candidate_flat_offset","neutral_cast:neutral_flat"},
        {"full_baseline_flat_is_not_nominal",REMOVE,8,true,
         {ISP_EVAL_RANGE_FULL,126.37,{{0,0},{0,0}},{{8,0},{8,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_flat_offset",NULL},
        {"opposite_small_axis_offsets_are_not_common",REMOVE,0,true,
         {ISP_EVAL_RANGE_FULL,198,{{3,0},{0,0}},{{0,3},{0,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_flat_offset",NULL},
        {"cast_when_no_control_cannot_localize",REMOVE,33,false,
         {ISP_EVAL_RANGE_LIMITED,118.37,{{0,0},{8,6}},{{0,0},{0,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_candidate_offset_unresolved","neutral_cast:neutral_fine"},
        {"stable_nominal_control_local_defect",REMOVE,33,true,
         {ISP_EVAL_RANGE_LIMITED,118.37,{{0,0},{8,6}},{{0,0},{0,0}}},
         ISP_EVAL_VERDICT_IMPROVED_WITH_COST,ISP_EVAL_SIDE_EFFECT_COST,NULL,"neutral_cast:neutral_fine"},
        {"limited_dither_at_nominal_center",REMOVE,88,true,
         {ISP_EVAL_RANGE_LIMITED,56.37,{{0,0},{0,0}},{{0,0},{0,0}}},
         ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL,NULL},
        {"full_subcode_and_small_chroma",REMOVE,41,true,
         {ISP_EVAL_RANGE_FULL,192.37,{{-0.8,1.1},{0.6,-0.2}},{{-0.8,1.1},{0.6,-0.2}}},
         ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL,NULL},
        {"full_a_b_change_resolved_common_hue",REMOVE,0,true,
         {ISP_EVAL_RANGE_FULL,67,{{6,8},{-8,6}},{{6,8},{-8,6}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_baseline_common_offset","neutral_cast:neutral_flat"},
        {"limited_weak_common_at_budget",REMOVE,0,true,
         {ISP_EVAL_RANGE_LIMITED,182,{{2,2},{2,2}},{{2,2},{2,2}}},
         ISP_EVAL_VERDICT_IMPROVED,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL,NULL},
        {"limited_common_just_above_budget",REMOVE,0,true,
         {ISP_EVAL_RANGE_LIMITED,182,{{3,0},{3,0}},{{3,0},{3,0}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset",NULL},
        {"full_mild_cast_reverse",NEW_CHROMA,71,true,
         {ISP_EVAL_RANGE_FULL,42.37,{{0,1},{0,1}},{{0,1},{0,1}}},
         ISP_EVAL_VERDICT_WORSE,ISP_EVAL_SIDE_EFFECT_CLEAN,NULL,NULL},
        {"full_reverse_with_common_baseline_color",NEW_CHROMA,71,true,
         {ISP_EVAL_RANGE_FULL,42.37,{{8,-6},{8,-6}},{{8,-6},{8,-6}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_CLEAN,"neutral_baseline_common_offset",NULL},
        {"limited_reverse_with_common_candidate_color",NEW_CHROMA,93,true,
         {ISP_EVAL_RANGE_LIMITED,166.37,{{0,0},{-6,8}},{{0,0},{-6,8}}},
         ISP_EVAL_VERDICT_UNVERIFIED,ISP_EVAL_SIDE_EFFECT_COST,"neutral_candidate_common_offset","neutral_cast:neutral_flat"}
    };
    isp_eval_manifest m;
    isp_eval_module_result r;
    size_t i;
    const bool emit = argc == 2 && strcmp(argv[1],"--emit") == 0;
    FILE *expected = emit ? fopen("expected.csv","wb") : NULL;
    if (argc != 1 && (!emit || !expected)) return 2;
    if (emit) (void)fputs("case,verdict,side_effect,token\n",expected);
    for (i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        name = cases[i].name;
        make_scene(&m,cases[i].p,cases[i].period,cases[i].seed,cases[i].magnitude,cases[i].flat);
        if (emit) {
            if (!write_synthetic_case(&m,name)) {
                (void)fclose(expected);
                return 2;
            }
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(cases[i].verdict),
                          isp_eval_side_effect_name(cases[i].side),cases[i].token ? cases[i].token : "");
            continue;
        }
        run(&m,&r);
        check(r.verdict == cases[i].verdict && r.side_effect_status == cases[i].side,"verdict and side effect",&r);
        if (cases[i].token) check(strstr(r.side_effect_note,cases[i].token) || strstr(r.verdict_reason,cases[i].token),
                                 "diagnostic token",&r);
        check(arms[0].next == 3 && arms[1].next == 3 && arms[0].resets == 1 && arms[1].resets == 1,
              "one scoring pair, no warmup substitution",&r);
        special_checks(cases[i].p,&r);
    }
    for (i = 0; i < sizeof cast_cases / sizeof cast_cases[0]; ++i) {
        const isp_eval_metric_result *t, *raw;
        name = cast_cases[i].name;
        make_scene_with_cast(&m,cast_cases[i].p,4,cast_cases[i].seed,18.0,cast_cases[i].flat,&cast_cases[i].cast);
        if (emit) {
            if (!write_synthetic_case(&m,name)) {
                (void)fclose(expected);
                return 2;
            }
            (void)fprintf(expected,"%s,%s,%s,%s\n",name,isp_eval_verdict_name(cast_cases[i].verdict),
                          isp_eval_side_effect_name(cast_cases[i].side),
                          cast_cases[i].reason ? cast_cases[i].reason : cast_cases[i].cost ? cast_cases[i].cost : "");
            continue;
        }
        run(&m,&r);
        t = metric(&r,"neutral_false_chroma");
        raw = metric(&r,"neutral_observed_chroma");
        check(r.verdict == cast_cases[i].verdict && r.side_effect_status == cast_cases[i].side,"cast cohort verdict",&r);
        check(t && t->valid == (cast_cases[i].reason == NULL) &&
              (!cast_cases[i].reason || (strstr(t->invalid_reason,cast_cases[i].reason) &&
                                         strstr(r.verdict_reason,cast_cases[i].reason))),
              "target eligibility and precise invalid reason",&r);
        check(raw && raw->valid && (cast_cases[i].p == NEW_CHROMA ?
              raw->b_value > raw->a_value + 5.0 : raw->a_value > raw->b_value + 5.0),
              "raw neutral AC direction remains observable",&r);
        if (cast_cases[i].cost)
            check(strstr(r.side_effect_note,cast_cases[i].cost) != NULL,"independent measured cost",&r);
        if (cast_cases[i].reason && strstr(cast_cases[i].reason,"common_offset")) {
            const isp_eval_metric_result *fd = metric(&r,"neutral_flat_chroma");
            const isp_eval_metric_result *ld = metric(&r,"neutral_local_dc");
            const bool candidate = strstr(cast_cases[i].reason,"candidate") != NULL;
            check(fd && fd->valid && ld && ld->valid &&
                  (candidate ? fd->b_value : fd->a_value) > 2.0*sqrt(2.0) &&
                  (candidate ? ld->b_value : ld->a_value) <= 4.0*sqrt(2.0),
                  "a near-zero relative DC cannot erase absolute cast evidence",&r);
        }
        if (cast_cases[i].reason && strcmp(cast_cases[i].reason,"neutral_candidate_flat_offset") == 0)
            check(strstr(r.side_effect_note,"neutral_cast:neutral_fine") == NULL,
                  "movement of an untrusted flat is not a line-side cost",&r);
    }
    if (!directional_cases(expected) || !optional_cases(expected) || !compact_cases(expected) ||
        !geometry_cases(expected) || !wide_geometry_cases(expected)) {
        if (emit) (void)fclose(expected);
        return 2;
    }
    if (emit) {
        const bool written = !ferror(expected);
        return fclose(expected) == 0 && written ? 0 : 2;
    }
    name = "odd"; make_scene(&m,REMOVE,4,1,16.0,true); ++m.rois[0].x; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && strstr(r.verdict_reason,"requires_even"),"odd cannot be rounded",&r);
    name = "border"; make_scene(&m,REMOVE,4,1,16.0,true); m.rois[5].x += 2; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED,"out-of-bounds cannot be cropped",&r);
    name = "small"; make_scene(&m,REMOVE,4,1,16.0,true); m.rois[4].width = 14; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && r.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED,
          "geometrically valid yet insufficient UV guard",&r);
    name = "metadata"; make_scene(&m,REMOVE,4,1,16.0,true); arms[1].info_matrix = ISP_EVAL_MATRIX_BT601; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && strstr(r.verdict_reason,"matrix"),"A/B metadata mismatch",&r);
    name = "view"; make_scene(&m,REMOVE,4,1,16.0,true); arms[1].view_matrix = ISP_EVAL_MATRIX_BT601; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && strstr(r.verdict_reason,"frame_metadata_mismatch"),"lying view",&r);
    name = "premature_eof"; make_scene(&m,REMOVE,4,1,16.0,true); arms[1].no_pair = true; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && !r.metrics[0].valid,"warmup is not data",&r);
    name = "read_fault"; make_scene(&m,REMOVE,4,1,16.0,true); arms[1].read_fails = true; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && strstr(r.verdict_reason,"injected_chart_read_error"),
          "read failure preserved",&r);
    name = "natural_no_optin"; make_scene(&m,REMOVE,4,1,16.0,true); m.module = ISP_EVAL_MODULE_FALSE_COLOR; run(&m,&r);
    check(r.verdict == ISP_EVAL_VERDICT_UNVERIFIED && strstr(r.verdict_reason,"wrong_evaluator_module"),
          "natural mode cannot dispatch to chart",&r);
    name = "api"; check(isp_eval_eval_false_color_chart(NULL,&r,NULL) == ISP_EVAL_ERR_INVALID_ARG,"null input misuse",NULL);
    if (errors) return 1;
    printf("false_color_chart: %lu checks passed\n",(unsigned long)checks);
    return 0;
}
