/*
 * adaptive_gamma evaluator tests (pure C11, in-memory NV12/PPM-like sources).
 *
 * Suites:
 *   positive - target-directed improvement, dark/bright floor split, warmup
 *              skipped, preset step excluded from flicker, metadata
 *   guards   - no change, zero baseline, regression, flicker cost, overshoot
 *              cost, clipping cost, state-tradeoff anti-misjudgment
 *   evidence - missing/invalid/unopened/wrong/indistinguishable references,
 *              missing/odd frame counts, scene not triggered, ROI checks
 *   stream   - bad frame views, source EOF/read failure, A/B mismatch,
 *              switch unconfirmed, non-NV12, API misuse
 *   boundary - padded/different strides, sentinel padding, bottom-right ROI,
 *              1x1 guard, extra ignored ROI, compact-vs-padded equality
 */
#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CHECK_STR_CONTAINS(actual, needle)                                                           \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strstr((actual), (needle)) == NULL) {                                                    \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" does not contain \"%s\"\n", __FILE__, __LINE__,      \
                    (actual), (needle));                                                             \
        }                                                                                            \
    } while (0)

static double t_abs(double v)
{
    return v < 0.0 ? -v : v;
}

#define CHECK_NEAR(actual, expected, tol)                                                            \
    do {                                                                                             \
        double a_ = (double)(actual);                                                                \
        double e_ = (double)(expected);                                                              \
        double t_ = (double)(tol);                                                                   \
        ++g_checks;                                                                                  \
        if (!(t_abs(a_ - e_) <= t_)) {                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s = %.9f, expected %.9f +/- %.9f\n", __FILE__, __LINE__,   \
                    #actual, a_, e_, t_);                                                            \
        }                                                                                            \
    } while (0)

/* ---------------------------------------------------------------------- */
/* In-memory sources                                                       */
/* ---------------------------------------------------------------------- */

#define T_W 16u
#define T_H 12u

typedef struct t_src {
    isp_eval_source base;
    isp_eval_source_info info;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t actual_frames;
    uint32_t index;
    size_t frame_bytes;
    uint8_t *data;
    bool fail_next_at;
    uint32_t fail_next_index;
    bool fail_reset;
    bool view_override;
    uint32_t override_at;
    uint32_t override_width;
    uint32_t override_height;
    bool override_use_range;
    isp_eval_yuv_range override_range;
} t_src;

static isp_eval_status t_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const t_src *s = (const t_src *)source->impl;

    (void)err;
    *out_info = s->info;
    return ISP_EVAL_OK;
}

static isp_eval_status t_reset(isp_eval_source *source, isp_eval_error *err)
{
    t_src *s = (t_src *)source->impl;

    if (s->fail_reset) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_reset_failure");
    }
    s->index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status t_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    t_src *s = (t_src *)source->impl;
    uint32_t idx;

    if (s->fail_next_at && s->index == s->fail_next_index) {
        s->fail_next_at = false;
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_next_failure");
    }
    if (s->index >= s->actual_frames) {
        return ISP_EVAL_EOF;
    }
    idx = s->index;
    memset(out_frame, 0, sizeof(*out_frame));
    if (s->info.format == ISP_EVAL_PIX_RGB24) {
        out_frame->format = ISP_EVAL_PIX_RGB24;
        out_frame->width = s->info.width;
        out_frame->height = s->info.height;
        out_frame->data[0] = s->data + (size_t)idx * s->frame_bytes;
        out_frame->data[1] = NULL;
        out_frame->stride[0] = s->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        uint8_t *base = s->data + (size_t)idx * s->frame_bytes;
        out_frame->format = ISP_EVAL_PIX_NV12;
        out_frame->width = s->info.width;
        out_frame->height = s->info.height;
        out_frame->data[0] = base;
        out_frame->data[1] = base + (size_t)s->stride_y * (size_t)s->info.height;
        out_frame->stride[0] = s->stride_y;
        out_frame->stride[1] = s->stride_uv;
        out_frame->range = s->info.range;
        out_frame->matrix = s->info.matrix;
    }
    if (s->view_override && idx == s->override_at) {
        if (s->override_width != 0u) {
            out_frame->width = s->override_width;
        }
        if (s->override_height != 0u) {
            out_frame->height = s->override_height;
        }
        if (s->override_use_range) {
            out_frame->range = s->override_range;
        }
    }
    ++s->index;
    return ISP_EVAL_OK;
}

static void t_close(isp_eval_source *source)
{
    (void)source;
}

static const isp_eval_source_ops t_ops = { t_info, t_reset, t_next, t_close };

static bool src_init_nv12(t_src *s, uint32_t width, uint32_t height, uint32_t frames, uint32_t stride_y,
                          uint32_t stride_uv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    size_t frame_bytes;

    memset(s, 0, sizeof(*s));
    if (width < 2u || height < 2u || (width % 2u) != 0u || (height % 2u) != 0u || stride_y < width ||
        stride_uv < width || (stride_uv % 2u) != 0u || frames < 1u) {
        return false;
    }
    frame_bytes = (size_t)stride_y * (size_t)height + (size_t)stride_uv * (size_t)(height / 2u);
    s->data = (uint8_t *)malloc(frame_bytes * (size_t)frames);
    if (s->data == NULL) {
        return false;
    }
    memset(s->data, 0xA5, frame_bytes * (size_t)frames);
    s->base.ops = &t_ops;
    s->base.impl = s;
    s->info.format = ISP_EVAL_PIX_NV12;
    s->info.width = width;
    s->info.height = height;
    s->info.frame_count = frames;
    s->info.range = range;
    s->info.matrix = matrix;
    s->stride_y = stride_y;
    s->stride_uv = stride_uv;
    s->actual_frames = frames;
    s->frame_bytes = frame_bytes;
    return true;
}

static bool src_init_rgb(t_src *s, uint32_t width, uint32_t height, uint32_t frames)
{
    size_t frame_bytes;

    memset(s, 0, sizeof(*s));
    if (width < 1u || height < 1u || frames < 1u) {
        return false;
    }
    frame_bytes = (size_t)width * 3u * (size_t)height;
    s->data = (uint8_t *)malloc(frame_bytes * (size_t)frames);
    if (s->data == NULL) {
        return false;
    }
    memset(s->data, 0x5A, frame_bytes * (size_t)frames);
    s->base.ops = &t_ops;
    s->base.impl = s;
    s->info.format = ISP_EVAL_PIX_RGB24;
    s->info.width = width;
    s->info.height = height;
    s->info.frame_count = frames;
    s->info.range = ISP_EVAL_RANGE_FULL;
    s->info.matrix = ISP_EVAL_MATRIX_RGB;
    s->stride_y = width * 3u;
    s->stride_uv = 0u;
    s->actual_frames = frames;
    s->frame_bytes = frame_bytes;
    return true;
}

static void src_free(t_src *s)
{
    free(s->data);
    s->data = NULL;
}

/* ---------------------------------------------------------------------- */
/* Frame and target helpers                                                */
/* ---------------------------------------------------------------------- */

static uint8_t *frame_base(t_src *s, uint32_t frame)
{
    return s->data + (size_t)frame * s->frame_bytes;
}

static void frame_put_y(t_src *s, uint32_t frame, uint32_t x, uint32_t y, uint8_t v)
{
    uint8_t *base = frame_base(s, frame);
    base[(size_t)y * (size_t)s->stride_y + (size_t)x] = v;
}

static void frame_fill_y(t_src *s, uint32_t frame, uint8_t v)
{
    uint32_t y;
    uint32_t x;
    uint8_t *base = frame_base(s, frame);

    for (y = 0u; y < s->info.height; ++y) {
        for (x = 0u; x < s->info.width; ++x) {
            base[(size_t)y * (size_t)s->stride_y + (size_t)x] = v;
        }
    }
}

static void frame_fill_uv_neutral(t_src *s, uint32_t frame)
{
    uint32_t row;
    uint8_t *uv = frame_base(s, frame) + (size_t)s->stride_y * (size_t)s->info.height;

    for (row = 0u; row < s->info.height / 2u; ++row) {
        memset(uv + (size_t)row * (size_t)s->stride_uv, 128, (size_t)s->info.width);
    }
}

static void frame_begin(t_src *s, uint32_t frame, uint8_t bg)
{
    frame_fill_y(s, frame, bg);
    frame_fill_uv_neutral(s, frame);
}

static void frame_fill_rect(t_src *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t v)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            frame_put_y(s, frame, x0 + x, y0 + y, v);
        }
    }
}

static void frame_fill_scene_pattern(t_src *s, uint32_t frame, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                                     uint8_t even_v, uint8_t odd_v)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            frame_put_y(s, frame, x0 + x, y0 + y, ((x % 2u) == 0u) ? even_v : odd_v);
        }
    }
}

static uint8_t *ref_pixel(t_src *ref, uint32_t x, uint32_t y)
{
    return ref->data + ((size_t)y * (size_t)ref->info.width + (size_t)x) * 3u;
}

static void ref_fill_solid(t_src *ref, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t y;
    uint32_t x;
    size_t frames;
    size_t f;

    frames = ref->actual_frames > 0u ? ref->actual_frames : 1u;
    for (f = 0u; f < frames; ++f) {
        for (y = 0u; y < ref->info.height; ++y) {
            for (x = 0u; x < ref->info.width; ++x) {
                uint8_t *p = ref->data + f * ref->frame_bytes +
                             ((size_t)y * (size_t)ref->info.width + (size_t)x) * 3u;
                p[0] = r;
                p[1] = g;
                p[2] = b;
            }
        }
    }
}

static void ref_fill_scene_pattern(t_src *ref, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t even_v,
                                   uint8_t odd_v)
{
    uint32_t y;
    uint32_t x;
    uint8_t *p;

    ref_fill_solid(ref, 128u, 128u, 128u);
    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            uint8_t v = ((x % 2u) == 0u) ? even_v : odd_v;
            p = ref_pixel(ref, x0 + x, y0 + y);
            p[0] = v;
            p[1] = v;
            p[2] = v;
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Case setup                                                              */
/* ---------------------------------------------------------------------- */

#define MAX_EXTRA_ROIS 4u

typedef struct t_case {
    t_src a;
    t_src b;
    t_src dark_ref;
    t_src bright_ref;
    bool has_dark;
    bool has_bright;
    isp_eval_manifest manifest;
} t_case;

static void manifest_setup(isp_eval_manifest *m, uint32_t start, uint32_t warmup, uint32_t count)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "test_adaptive_gamma");
    m->module = ISP_EVAL_MODULE_ADAPTIVE_GAMMA;
    (void)snprintf(m->scene, sizeof(m->scene), "synthetic_adaptive_scene");
    (void)snprintf(m->source_id, sizeof(m->source_id), "mem-adaptive");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "frames");
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "adaptive_gamma=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "adaptive_gamma=on");
    m->switch_confirmed = true;
    m->start_frame = start;
    m->warmup_frames = warmup;
    m->frame_count = count;
}

static void add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    isp_eval_roi_role role)
{
    isp_eval_roi *r;

    if (m->roi_count >= ISP_EVAL_MAX_ROIS) {
        return;
    }
    r = &m->rois[m->roi_count];
    memset(r, 0, sizeof(*r));
    (void)snprintf(r->name, sizeof(r->name), "%s", name);
    r->x = x;
    r->y = y;
    r->width = w;
    r->height = h;
    r->role = role;
    ++m->roi_count;
}

static void set_default_rois(isp_eval_manifest *m)
{
    add_roi(m, "scene_target", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(m, "flicker_guard", 8u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD);
}

static void set_refs_valid(isp_eval_manifest *m)
{
    m->refs[ISP_EVAL_REF_DARK].present = true;
    m->refs[ISP_EVAL_REF_DARK].valid = true;
    m->refs[ISP_EVAL_REF_BRIGHT].present = true;
    m->refs[ISP_EVAL_REF_BRIGHT].valid = true;
}

static bool case_init(t_case *c, uint32_t total_frames, uint32_t start, uint32_t warmup, uint32_t count,
                      uint32_t stride_y_a, uint32_t stride_uv_a, uint32_t stride_y_b, uint32_t stride_uv_b)
{
    memset(c, 0, sizeof(*c));
    if (stride_y_a == 0u) {
        stride_y_a = T_W;
    }
    if (stride_uv_a == 0u) {
        stride_uv_a = T_W;
    }
    if (stride_y_b == 0u) {
        stride_y_b = T_W;
    }
    if (stride_uv_b == 0u) {
        stride_uv_b = T_W;
    }
    if (!src_init_nv12(&c->a, T_W, T_H, total_frames, stride_y_a, stride_uv_a, ISP_EVAL_RANGE_FULL,
                       ISP_EVAL_MATRIX_BT601)) {
        return false;
    }
    if (!src_init_nv12(&c->b, T_W, T_H, total_frames, stride_y_b, stride_uv_b, ISP_EVAL_RANGE_FULL,
                       ISP_EVAL_MATRIX_BT601)) {
        src_free(&c->a);
        return false;
    }
    if (!src_init_rgb(&c->dark_ref, T_W, T_H, 1u)) {
        src_free(&c->a);
        src_free(&c->b);
        return false;
    }
    if (!src_init_rgb(&c->bright_ref, T_W, T_H, 1u)) {
        src_free(&c->a);
        src_free(&c->b);
        src_free(&c->dark_ref);
        return false;
    }
    manifest_setup(&c->manifest, start, warmup, count);
    set_default_rois(&c->manifest);
    set_refs_valid(&c->manifest);
    c->has_dark = true;
    c->has_bright = true;
    ref_fill_scene_pattern(&c->dark_ref, 0u, 0u, 8u, 8u, 40u, 80u);
    ref_fill_scene_pattern(&c->bright_ref, 0u, 0u, 8u, 8u, 160u, 220u);
    return true;
}

static void case_free(t_case *c)
{
    src_free(&c->a);
    src_free(&c->b);
    src_free(&c->dark_ref);
    src_free(&c->bright_ref);
}

static isp_eval_status run_case(t_case *c, isp_eval_module_result *res, isp_eval_error *err)
{
    isp_eval_eval_input in;

    memset(&in, 0, sizeof(in));
    in.manifest = &c->manifest;
    in.arm_a = &c->a.base;
    in.arm_b = &c->b.base;
    in.refs[ISP_EVAL_REF_DARK] = c->has_dark ? &c->dark_ref.base : NULL;
    in.refs[ISP_EVAL_REF_BRIGHT] = c->has_bright ? &c->bright_ref.base : NULL;
    isp_eval_error_clear(err);
    return isp_eval_eval_adaptive_gamma(&in, res, err);
}

static const isp_eval_metric_result *find_metric(const isp_eval_module_result *r, const char *id)
{
    size_t i;

    for (i = 0u; i < r->metric_count; ++i) {
        if (strcmp(r->metrics[i].id, id) == 0) {
            return &r->metrics[i];
        }
    }
    return NULL;
}

/* Builds A (degraded) and B (target-matching) frames for scene ROI (0,0,8,8)
 * and guard ROI (8,0,8,8) with constant guard luma. Scoring split is floor(N/2)
 * dark frames then bright frames. */
static void fill_positive_sequence(t_case *c, uint32_t total_frames, uint32_t score_start)
{
    uint32_t f;
    uint32_t dark_count = c->manifest.frame_count / 2u;

    for (f = 0u; f < total_frames; ++f) {
        frame_begin(&c->a, f, 90u);
        frame_begin(&c->b, f, 90u);
        if (f < score_start) {
            frame_fill_scene_pattern(&c->a, f, 0u, 0u, 8u, 8u, 250u, 250u);
            frame_fill_scene_pattern(&c->b, f, 0u, 0u, 8u, 8u, 250u, 250u);
            frame_fill_rect(&c->a, f, 8u, 0u, 8u, 8u, 250u);
            frame_fill_rect(&c->b, f, 8u, 0u, 8u, 8u, 250u);
            continue;
        }
        {
            uint32_t s = f - score_start;
            if (s < dark_count) {
                frame_fill_scene_pattern(&c->a, f, 0u, 0u, 8u, 8u, 60u, 100u);
                frame_fill_scene_pattern(&c->b, f, 0u, 0u, 8u, 8u, 40u, 80u);
            } else {
                frame_fill_scene_pattern(&c->a, f, 0u, 0u, 8u, 8u, 120u, 180u);
                frame_fill_scene_pattern(&c->b, f, 0u, 0u, 8u, 8u, 160u, 220u);
            }
            frame_fill_rect(&c->a, f, 8u, 0u, 8u, 8u, 100u);
            frame_fill_rect(&c->b, f, 8u, 0u, 8u, 8u, 100u);
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Positive / negative / guard tests                                       */
/* ---------------------------------------------------------------------- */

static void test_positive_improved(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status status;
    const isp_eval_metric_result *m;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    status = run_case(&c, &res, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_ADAPTIVE_GAMMA);
    CHECK(res.metric_count == 8u);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_CONTAINS(res.verdict_reason, "target_improved");
    CHECK_STR_CONTAINS(res.side_effect_note, "flicker_guard_stable");

    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m->unit, "ratio") == 0);
        CHECK_NEAR(m->a_value, 0.2954545454545, 1e-6);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_dark_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.375, 1e-9);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_bright_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, (40.0 / 160.0 + 40.0 / 220.0) / 2.0, 1e-9);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_scene_step_luma");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 70.0, 1e-9);
        CHECK_NEAR(m->b_value, 130.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_flicker_guard_temporal_delta");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m->unit, "Y code") == 0);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 0.0, 1e-12);
    }
    m = find_metric(&res, "adaptive_gamma_target_luma_mae");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK_NEAR(m->a_value, (20.0 + 20.0 + 40.0 + 40.0) / 4.0, 1e-9);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_target_overshoot_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 50.0, 1e-9);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_target_clip_excess_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 0.0, 1e-12);
    }
    case_free(&c);
}

static void test_no_change_identical(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 60u, 100u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 60u, 100u);
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 120u, 180u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 120u, 180u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    {
        const isp_eval_metric_result *m = find_metric(&res, "adaptive_gamma_target_rel_error");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->valid);
            CHECK_NEAR(m->a_value, m->b_value, 1e-12);
        }
    }
    case_free(&c);
}

static void test_no_change_zero_baseline(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 40u, 80u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 40u, 80u);
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 160u, 220u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 160u, 220u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    /* A is already at target (zero baseline); identical B must not be improved. */
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    case_free(&c);
}

static void test_worse_regression(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 60u, 100u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 10u, 30u);
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 120u, 180u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 90u, 130u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    case_free(&c);
}

static void test_flicker_cost_and_preset_step(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *m;
    uint32_t f;

    /* Flicker inside each stable state triggers side-effect cost. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    /* Overwrite guard in B with alternating 100/110 inside each half. */
    for (f = 0u; f < 4u; ++f) {
        uint8_t g = ((f % 2u) == 0u) ? 100u : 110u;
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, g);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_flicker_guard_temporal_delta");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 10.0, 1e-9);
    }
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "flicker_guard_temporal_delta");
    case_free(&c);

    /* Preset dark->bright step in guard must NOT count as flicker. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    for (f = 0u; f < 4u; ++f) {
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, f < 2u ? 100u : 140u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_flicker_guard_temporal_delta");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->b_value, 0.0, 1e-12);
    }
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    case_free(&c);
}

static void test_overshoot_cost(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *m;
    uint32_t f;
    uint32_t y;
    uint32_t x;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 20u, 60u);
            for (y = 0u; y < 8u; ++y) {
                for (x = 0u; x < 8u; ++x) {
                    uint8_t base = (x % 2u == 0u) ? 40u : 80u;
                    frame_put_y(&c.b, f, x, y, (uint8_t)((y % 2u == 0u) ? base : base + 12u));
                }
            }
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 120u, 180u);
            for (y = 0u; y < 8u; ++y) {
                for (x = 0u; x < 8u; ++x) {
                    uint8_t base = (x % 2u == 0u) ? 160u : 220u;
                    frame_put_y(&c.b, f, x, y, (uint8_t)((y % 2u == 0u) ? base : base + 12u));
                }
            }
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_target_overshoot_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 50.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value < m->a_value);
    }
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "target_overshoot");
    case_free(&c);
}

static void test_clip_cost(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *m;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 40u, 80u);
    ref_fill_scene_pattern(&c.bright_ref, 0u, 0u, 8u, 8u, 160u, 247u);
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 60u, 100u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 40u, 80u);
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 120u, 207u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 160u, 255u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_target_clip_excess_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 25.0, 1e-9);
    }
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "target_clip_excess");
    case_free(&c);
}

static void test_state_tradeoff_anti_misjudgment(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *m;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 20u, 40u);
    ref_fill_scene_pattern(&c.bright_ref, 0u, 0u, 8u, 8u, 150u, 180u);
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            /* A: dark too bright (+20); B: dark exact. */
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 40u, 60u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 20u, 40u);
        } else {
            /* A: bright exact; B: bright overshoots (+30). */
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 150u, 180u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 180u, 210u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        /* Overall relative error improves, but the bright state regresses. */
        CHECK(m->b_value < m->a_value);
    }
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "anti_misjudgment:state_tradeoff");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    case_free(&c);
}

/* ---------------------------------------------------------------------- */
/* Evidence / scene / split / warmup tests                                 */
/* ---------------------------------------------------------------------- */

static void test_scene_not_triggered(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t f;
    const isp_eval_metric_result *m;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 60u, 100u);
        frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 40u, 80u);
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "scene_not_triggered");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        CHECK_STR_CONTAINS(m->invalid_reason, "scene_not_triggered");
    }
    case_free(&c);
}

static void test_insufficient_frames(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    const isp_eval_metric_result *m;

    /* frame_count = 1. */
    CHECK(case_init(&c, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 1u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "insufficient_frames:frame_count=1");
    case_free(&c);

    /* frame_count = 2: one frame per state -> target valid, flicker unmeasured. */
    CHECK(case_init(&c, 2u, 0u, 0u, 2u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 2u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "insufficient_frames:scoring_frames=2");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "adaptive_gamma_flicker_guard_temporal_delta");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        CHECK_STR_CONTAINS(m->invalid_reason, "insufficient_stable_pairs");
    }
    case_free(&c);

    /* frame_count = 3: dark half has one frame -> still insufficient. */
    CHECK(case_init(&c, 3u, 0u, 0u, 3u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 3u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "insufficient_frames:scoring_frames=3");
    case_free(&c);
}

static void test_warmup_skipped(void)
{
    t_case c0;
    t_case c1;
    isp_eval_module_result r0;
    isp_eval_module_result r1;
    isp_eval_error err;
    uint32_t i;

    CHECK(case_init(&c0, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c0, 4u, 0u);
    CHECK(run_case(&c0, &r0, &err) == ISP_EVAL_OK);
    CHECK(r0.verdict == ISP_EVAL_VERDICT_IMPROVED);

    /* One extreme warmup frame before the same four scoring frames. */
    CHECK(case_init(&c1, 5u, 1u, 1u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c1, 5u, 1u);
    /* Make warmup extreme in case anything counts it. */
    frame_fill_scene_pattern(&c1.a, 0u, 0u, 0u, 8u, 8u, 255u, 255u);
    frame_fill_scene_pattern(&c1.b, 0u, 0u, 0u, 8u, 8u, 0u, 0u);
    frame_fill_rect(&c1.a, 0u, 8u, 0u, 8u, 8u, 255u);
    frame_fill_rect(&c1.b, 0u, 8u, 0u, 8u, 8u, 0u);
    CHECK(run_case(&c1, &r1, &err) == ISP_EVAL_OK);
    CHECK(r1.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(r1.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(r1.metric_count == r0.metric_count);
    for (i = 0u; i < r0.metric_count && i < r1.metric_count; ++i) {
        CHECK(r0.metrics[i].valid == r1.metrics[i].valid);
        if (r0.metrics[i].valid && r1.metrics[i].valid) {
            CHECK_NEAR(r0.metrics[i].a_value, r1.metrics[i].a_value, 1e-9);
            CHECK_NEAR(r0.metrics[i].b_value, r1.metrics[i].b_value, 1e-9);
        }
    }
    case_free(&c0);
    case_free(&c1);
}

static void test_floor_split_odd_frames(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint32_t f;
    const isp_eval_metric_result *m;

    /* N=5 -> 2 dark scoring frames (0,1), 3 bright scoring frames (2,3,4). */
    CHECK(case_init(&c, 5u, 0u, 0u, 5u, 0u, 0u, 0u, 0u));
    for (f = 0u; f < 5u; ++f) {
        frame_begin(&c.a, f, 90u);
        frame_begin(&c.b, f, 90u);
        if (f < 2u) {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 60u, 100u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 40u, 80u);
        } else {
            frame_fill_scene_pattern(&c.a, f, 0u, 0u, 8u, 8u, 120u, 180u);
            frame_fill_scene_pattern(&c.b, f, 0u, 0u, 8u, 8u, 160u, 220u);
        }
        frame_fill_rect(&c.a, f, 8u, 0u, 8u, 8u, 100u);
        frame_fill_rect(&c.b, f, 8u, 0u, 8u, 8u, 100u);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "adaptive_gamma_target_rel_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        /* B matches its bright target on frame index 2 only under floor split. */
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
        CHECK_NEAR(m->a_value, (2.0 * 0.375 + 3.0 * (40.0 / 160.0 + 40.0 / 220.0) / 2.0) / 5.0, 1e-6);
    }
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    case_free(&c);
}

/* ---------------------------------------------------------------------- */
/* Reference and ROI error tests                                           */
/* ---------------------------------------------------------------------- */

static void test_reference_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;

    /* Missing ref.dark and missing ref.bright. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.refs[ISP_EVAL_REF_DARK].present = false;
    c.has_dark = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_reference:dark");
    case_free(&c);

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.refs[ISP_EVAL_REF_BRIGHT].present = false;
    c.has_bright = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_reference:bright");
    case_free(&c);

    /* Invalid reference (valid = no with reason). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.refs[ISP_EVAL_REF_DARK].valid = false;
    (void)snprintf(c.manifest.refs[ISP_EVAL_REF_DARK].invalid_reason,
                   sizeof(c.manifest.refs[ISP_EVAL_REF_DARK].invalid_reason), "bad_target");
    c.has_dark = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "invalid_reference:dark:bad_target");
    case_free(&c);

    /* Present+valid but not opened. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.has_dark = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_not_opened:dark");
    case_free(&c);

    /* Wrong reference format (NV12 instead of PPM/RGB24). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    src_free(&c.dark_ref);
    CHECK(src_init_nv12(&c.dark_ref, T_W, T_H, 1u, T_W, T_W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601));
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_format_invalid:dark");
    case_free(&c);

    /* Reference with frames != 1. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    src_free(&c.bright_ref);
    CHECK(src_init_rgb(&c.bright_ref, T_W, T_H, 2u));
    ref_fill_scene_pattern(&c.bright_ref, 0u, 0u, 8u, 8u, 160u, 220u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_sequence_invalid:bright");
    case_free(&c);

    /* Reference dimension mismatch. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    src_free(&c.dark_ref);
    CHECK(src_init_rgb(&c.dark_ref, 8u, 8u, 1u));
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 40u, 80u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_dimension_mismatch:dark");
    case_free(&c);

    /* Flat (constant) reference image is degenerate. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    ref_fill_solid(&c.dark_ref, 128u, 128u, 128u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "degenerate_reference:dark:flat_target");
    case_free(&c);

    /* Numerically clipped reference (range >= 2 but mean >= 253). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 252u, 255u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "degenerate_reference:dark:clipped_target");
    case_free(&c);

    /* Dark/bright targets too similar. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 60u, 80u);
    ref_fill_scene_pattern(&c.bright_ref, 0u, 0u, 8u, 8u, 70u, 90u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "references_not_distinguishable");
    case_free(&c);

    /* Reversed targets (bright target actually darker). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    ref_fill_scene_pattern(&c.dark_ref, 0u, 0u, 8u, 8u, 160u, 220u);
    ref_fill_scene_pattern(&c.bright_ref, 0u, 0u, 8u, 8u, 40u, 80u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "references_not_distinguishable");
    case_free(&c);

    /* Reference reset / next failures. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.dark_ref.fail_reset = true;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_reset_failed:dark");
    case_free(&c);

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.bright_ref.fail_next_at = true;
    c.bright_ref.fail_next_index = 0u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_read_failed:bright:mem_next_failure");
    case_free(&c);

    /* Source reported frames=4 but data truncated after 2 frames. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.a.actual_frames = 2u;
    c.b.actual_frames = 2u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "source_eof_before_expected_frame");
    case_free(&c);
}

static void test_roi_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;

    /* Missing scene_target (another primary keeps pair_reader_open happy). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.roi_count = 0u;
    add_roi(&c.manifest, "other_primary", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&c.manifest, "flicker_guard", 8u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_roi:scene_target");
    case_free(&c);

    /* scene_target present but wrong role. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.rois[0].role = ISP_EVAL_ROI_GUARD;
    add_roi(&c.manifest, "other_primary", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "roi_role_invalid:scene_target");
    case_free(&c);

    /* Missing flicker_guard. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.roi_count = 1u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_roi:flicker_guard");
    case_free(&c);

    /* flicker_guard present but wrong role. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "roi_role_invalid:flicker_guard");
    case_free(&c);
}

/* ---------------------------------------------------------------------- */
/* Stream / bad frame / API tests                                          */
/* ---------------------------------------------------------------------- */

static void test_stream_and_api_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_eval_input in;

    /* Bad scoring frame view dimensions. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.a.view_override = true;
    c.a.override_at = 1u;
    c.a.override_width = 10u;
    c.a.override_height = 8u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "frame_view_mismatch");
    case_free(&c);

    /* Bad scoring frame view range metadata. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.b.view_override = true;
    c.b.override_at = 2u;
    c.b.override_use_range = true;
    c.b.override_range = ISP_EVAL_RANGE_LIMITED;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "frame_view_mismatch");
    case_free(&c);

    /* Source read failure mid-stream. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.a.fail_next_at = true;
    c.a.fail_next_index = 1u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "mem_next_failure");
    case_free(&c);

    /* A/B frame_count mismatch. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.b.info.frame_count = 5u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "ab_mismatch: frame_count");
    case_free(&c);

    /* Switch not confirmed. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.manifest.switch_confirmed = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "switch_not_confirmed");
    case_free(&c);

    /* Non-NV12 arms. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    fill_positive_sequence(&c, 4u, 0u);
    c.a.info.format = ISP_EVAL_PIX_RGB24;
    c.a.info.range = ISP_EVAL_RANGE_FULL;
    c.a.info.matrix = ISP_EVAL_MATRIX_RGB;
    c.b.info.format = ISP_EVAL_PIX_RGB24;
    c.b.info.range = ISP_EVAL_RANGE_FULL;
    c.b.info.matrix = ISP_EVAL_MATRIX_RGB;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "unsupported_format:expected_nv12");
    case_free(&c);

    /* API misuse: null out / input. */
    memset(&in, 0, sizeof(in));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_adaptive_gamma(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_adaptive_gamma(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&res, 0, sizeof(res));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_adaptive_gamma(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_manifest");
}

/* ---------------------------------------------------------------------- */
/* Boundary / stride tests                                                 */
/* ---------------------------------------------------------------------- */

typedef struct t_metrics_snapshot {
    size_t count;
    bool valid[16];
    double a[16];
    double b[16];
} t_metrics_snapshot;

static void snapshot_metrics(const isp_eval_module_result *r, t_metrics_snapshot *s)
{
    size_t i;

    memset(s, 0, sizeof(*s));
    s->count = r->metric_count;
    for (i = 0u; i < r->metric_count && i < 16u; ++i) {
        s->valid[i] = r->metrics[i].valid;
        s->a[i] = r->metrics[i].a_value;
        s->b[i] = r->metrics[i].b_value;
    }
}

static bool setup_boundary_case(t_case *c, uint32_t stride_a_y, uint32_t stride_a_uv, uint32_t stride_b_y,
                                uint32_t stride_b_uv, bool extra_roi)
{
    uint32_t f;

    if (!case_init(c, 4u, 0u, 0u, 4u, stride_a_y, stride_a_uv, stride_b_y, stride_b_uv)) {
        return false;
    }
    c->manifest.roi_count = 0u;
    add_roi(&c->manifest, "scene_target", 14u, 11u, 2u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&c->manifest, "flicker_guard", 0u, 0u, 1u, 1u, ISP_EVAL_ROI_GUARD);
    if (extra_roi) {
        add_roi(&c->manifest, "ignored_primary", 0u, 0u, 16u, 12u, ISP_EVAL_ROI_PRIMARY);
        add_roi(&c->manifest, "ignored_guard", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_GUARD);
    }
    ref_fill_solid(&c->dark_ref, 128u, 128u, 128u);
    ref_fill_solid(&c->bright_ref, 128u, 128u, 128u);
    {
        uint8_t *p = ref_pixel(&c->dark_ref, 14u, 11u);
        p[0] = 40u;
        p[1] = 40u;
        p[2] = 40u;
        p = ref_pixel(&c->dark_ref, 15u, 11u);
        p[0] = 80u;
        p[1] = 80u;
        p[2] = 80u;
        p = ref_pixel(&c->bright_ref, 14u, 11u);
        p[0] = 160u;
        p[1] = 160u;
        p[2] = 160u;
        p = ref_pixel(&c->bright_ref, 15u, 11u);
        p[0] = 220u;
        p[1] = 220u;
        p[2] = 220u;
    }
    for (f = 0u; f < 4u; ++f) {
        frame_begin(&c->a, f, 90u);
        frame_begin(&c->b, f, 90u);
        if (f < 2u) {
            frame_put_y(&c->a, f, 14u, 11u, 60u);
            frame_put_y(&c->a, f, 15u, 11u, 100u);
            frame_put_y(&c->b, f, 14u, 11u, 40u);
            frame_put_y(&c->b, f, 15u, 11u, 80u);
        } else {
            frame_put_y(&c->a, f, 14u, 11u, 120u);
            frame_put_y(&c->a, f, 15u, 11u, 180u);
            frame_put_y(&c->b, f, 14u, 11u, 160u);
            frame_put_y(&c->b, f, 15u, 11u, 220u);
        }
        frame_put_y(&c->a, f, 0u, 0u, 100u);
        frame_put_y(&c->b, f, 0u, 0u, 100u);
    }
    return true;
}

static void test_boundary_strides_and_extra_roi(void)
{
    t_case compact;
    t_case padded;
    t_case extra;
    isp_eval_module_result rc;
    isp_eval_module_result rp;
    isp_eval_module_result re;
    isp_eval_error err;
    t_metrics_snapshot sc;
    t_metrics_snapshot sp;
    size_t i;
    uint32_t row;
    uint32_t frame;
    bool padding_intact = true;

    CHECK(setup_boundary_case(&compact, T_W, T_W, T_W, T_W, false));
    CHECK(run_case(&compact, &rc, &err) == ISP_EVAL_OK);
    CHECK(rc.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(rc.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    CHECK(setup_boundary_case(&padded, 20u, 24u, 18u, 20u, false));
    CHECK(run_case(&padded, &rp, &err) == ISP_EVAL_OK);
    CHECK(rp.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(rp.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    snapshot_metrics(&rc, &sc);
    snapshot_metrics(&rp, &sp);
    CHECK(sc.count == sp.count);
    for (i = 0u; i < sc.count && i < sp.count; ++i) {
        CHECK(sc.valid[i] == sp.valid[i]);
        if (sc.valid[i] && sp.valid[i]) {
            CHECK_NEAR(sc.a[i], sp.a[i], 1e-9);
            CHECK_NEAR(sc.b[i], sp.b[i], 1e-9);
        }
    }

    /* Sentinel padding bytes must not have been modified or consumed. */
    for (frame = 0u; frame < 4u && padding_intact; ++frame) {
        uint8_t *base = frame_base(&padded.a, frame);
        for (row = 0u; row < T_H; ++row) {
            uint32_t x;
            for (x = T_W; x < 20u; ++x) {
                if (base[(size_t)row * 20u + x] != 0xA5u) {
                    padding_intact = false;
                }
            }
        }
        {
            uint8_t *uv = base + (size_t)20u * (size_t)T_H;
            for (row = 0u; row < T_H / 2u; ++row) {
                uint32_t x;
                for (x = T_W; x < 24u; ++x) {
                    if (uv[(size_t)row * 24u + x] != 0xA5u) {
                        padding_intact = false;
                    }
                }
            }
        }
    }
    CHECK(padding_intact);

    /* Extra unnamed/ignored ROIs do not change results. */
    CHECK(setup_boundary_case(&extra, T_W, T_W, T_W, T_W, true));
    CHECK(run_case(&extra, &re, &err) == ISP_EVAL_OK);
    CHECK(re.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(re.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    {
        t_metrics_snapshot se;
        snapshot_metrics(&re, &se);
        for (i = 0u; i < sc.count && i < se.count; ++i) {
            CHECK(sc.valid[i] == se.valid[i]);
            if (sc.valid[i] && se.valid[i]) {
                CHECK_NEAR(sc.a[i], se.a[i], 1e-12);
                CHECK_NEAR(sc.b[i], se.b[i], 1e-12);
            }
        }
    }

    case_free(&compact);
    case_free(&padded);
    case_free(&extra);
}

int main(void)
{
    test_positive_improved();
    test_no_change_identical();
    test_no_change_zero_baseline();
    test_worse_regression();
    test_flicker_cost_and_preset_step();
    test_overshoot_cost();
    test_clip_cost();
    test_state_tradeoff_anti_misjudgment();
    test_scene_not_triggered();
    test_insufficient_frames();
    test_warmup_skipped();
    test_floor_split_odd_frames();
    test_reference_errors();
    test_roi_errors();
    test_stream_and_api_errors();
    test_boundary_strides_and_extra_roi();

    if (g_failures != 0) {
        fprintf(stderr, "adaptive_gamma test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("adaptive_gamma test: %d checks passed\n", g_checks);
    return 0;
}
