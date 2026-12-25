/*
 * W7 demosaic evaluator tests: pure C11, in-memory sources only.
 * Covers improvement, equality, reversal, color wash/blur side effects,
 * invalid/missing/misaligned references, manifest failures and boundaries.
 */

#include "isp_eval/analysis.h"

#include "isp_eval/error.h"
#include "isp_eval/frame.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_W 64u
#define TEST_H 48u
#define TEST_BYTES ((size_t)TEST_W * (size_t)TEST_H * 3u)

static int g_checks = 0;
static int g_failures = 0;
static int g_case_fail_start = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                                  \
    } while (0)

/* ---------------- in-memory source ---------------- */

typedef struct mem_source {
    isp_eval_source base;
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t index;
    uint8_t *plane0;
    uint8_t *plane1;
    uint32_t stride0;
    uint32_t stride1;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    bool fail_next;
    bool fail_reset;
} mem_source;

static isp_eval_status mem_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const mem_source *ms = (const mem_source *)source->impl;
    (void)err;
    out_info->format = ms->format;
    out_info->width = ms->width;
    out_info->height = ms->height;
    out_info->frame_count = ms->frames;
    out_info->range = ms->range;
    out_info->matrix = ms->matrix;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_reset(isp_eval_source *source, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;
    if (ms->fail_reset) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_reset_failure");
    }
    ms->index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status mem_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    mem_source *ms = (mem_source *)source->impl;
    if (ms->fail_next) {
        ms->fail_next = false;
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "mem_read_failure");
    }
    if (ms->index >= ms->frames) {
        return ISP_EVAL_EOF;
    }
    out_frame->format = ms->format;
    out_frame->width = ms->width;
    out_frame->height = ms->height;
    out_frame->data[0] = ms->plane0;
    out_frame->data[1] = ms->plane1;
    out_frame->stride[0] = ms->stride0;
    out_frame->stride[1] = ms->stride1;
    out_frame->range = ms->range;
    out_frame->matrix = ms->matrix;
    ++ms->index;
    return ISP_EVAL_OK;
}

static void mem_close(isp_eval_source *source)
{
    (void)source;
}

static const isp_eval_source_ops mem_ops = {mem_info, mem_reset, mem_next, mem_close};

static void mem_source_init_rgb24(mem_source *ms, uint8_t *data, uint32_t width, uint32_t height, uint32_t frames)
{
    memset(ms, 0, sizeof(*ms));
    ms->base.ops = &mem_ops;
    ms->base.impl = ms;
    ms->format = ISP_EVAL_PIX_RGB24;
    ms->width = width;
    ms->height = height;
    ms->frames = frames;
    ms->plane0 = data;
    ms->plane1 = NULL;
    ms->stride0 = width * 3u;
    ms->stride1 = 0u;
    ms->range = ISP_EVAL_RANGE_FULL;
    ms->matrix = ISP_EVAL_MATRIX_RGB;
}

static void mem_source_init_nv12(mem_source *ms, uint32_t width, uint32_t height, uint32_t frames)
{
    memset(ms, 0, sizeof(*ms));
    ms->base.ops = &mem_ops;
    ms->base.impl = ms;
    ms->format = ISP_EVAL_PIX_NV12;
    ms->width = width;
    ms->height = height;
    ms->frames = frames;
    ms->plane0 = NULL;
    ms->plane1 = NULL;
    ms->stride0 = width;
    ms->stride1 = width;
    ms->range = ISP_EVAL_RANGE_FULL;
    ms->matrix = ISP_EVAL_MATRIX_BT601;
}

/* ---------------- test images ---------------- */

static uint8_t clamp_u8(double v)
{
    if (v <= 0.0) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (uint8_t)(v + 0.5);
}

static uint8_t *img_alloc(uint32_t width, uint32_t height)
{
    return (uint8_t *)calloc((size_t)width * (size_t)height * 3u, 1u);
}

static void img_free(uint8_t *img)
{
    free(img);
}

static void put_rgb(uint8_t *img, uint32_t width, uint32_t x, uint32_t y, double r, double g, double b)
{
    size_t off = ((size_t)y * (size_t)width + (size_t)x) * 3u;
    img[off + 0u] = clamp_u8(r);
    img[off + 1u] = clamp_u8(g);
    img[off + 2u] = clamp_u8(b);
}

static void get_rgb(const uint8_t *img, uint32_t width, uint32_t x, uint32_t y, double rgb[3])
{
    size_t off = ((size_t)y * (size_t)width + (size_t)x) * 3u;
    rgb[0] = (double)img[off + 0u];
    rgb[1] = (double)img[off + 1u];
    rgb[2] = (double)img[off + 2u];
}

/* Neutral diagonal stripes in x<32 (primary), neutral fine lines in x>=32 (guard). */
static void fill_ref_neutral(uint8_t *img, uint32_t width, uint32_t height)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            int v;
            if (x < 32u) {
                int s = (int)(((x + y) / 4u) % 2u);
                v = s ? 200 : 60;
            } else {
                v = ((x % 4u) < 2u) ? 190 : 70;
            }
            put_rgb(img, width, x, y, (double)v, (double)v, (double)v);
        }
    }
}

/* Neutral x<16, colorful diagonal edges 16<=x<32, colorful fine lines x>=32. */
static void fill_ref_mixed(uint8_t *img, uint32_t width, uint32_t height)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            if (x < 16u) {
                int s = (int)(((x + y) / 4u) % 2u);
                int v = s ? 200 : 60;
                put_rgb(img, width, x, y, (double)v, (double)v, (double)v);
            } else if (x < 32u) {
                int s = (int)(((x + y) / 4u) % 2u);
                if (s) {
                    put_rgb(img, width, x, y, 210.0, 50.0, 50.0);
                } else {
                    put_rgb(img, width, x, y, 40.0, 190.0, 70.0);
                }
            } else {
                if ((x % 4u) < 2u) {
                    put_rgb(img, width, x, y, 200.0, 60.0, 60.0);
                } else {
                    put_rgb(img, width, x, y, 60.0, 200.0, 60.0);
                }
            }
        }
    }
}

/* Adds opposite R/B chroma error to neutral gray pixels in [x0, x1). */
static void apply_false_color(uint8_t *img, uint32_t width, uint32_t height, uint32_t x0, uint32_t x1, double amp)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = x0; x < x1; ++x) {
            double rgb[3];
            get_rgb(img, width, x, y, rgb);
            put_rgb(img, width, x, y, rgb[0] + amp, rgb[1], rgb[2] - amp);
        }
    }
}

/* Writes 3-tap horizontal blur of src's guard region into dst's guard region; primary untouched. */
static void blur_guard_from_source(uint8_t *dst, const uint8_t *src, uint32_t width, uint32_t height)
{
    uint32_t x;
    uint32_t y;
    uint32_t c;
    for (y = 0u; y < height; ++y) {
        for (x = 32u; x < width; ++x) {
            uint32_t xm = x > 32u ? x - 1u : 32u;
            uint32_t xp = x + 1u < width ? x + 1u : width - 1u;
            for (c = 0u; c < 3u; ++c) {
                size_t off_m = ((size_t)y * (size_t)width + (size_t)xm) * 3u + (size_t)c;
                size_t off_c = ((size_t)y * (size_t)width + (size_t)x) * 3u + (size_t)c;
                size_t off_p = ((size_t)y * (size_t)width + (size_t)xp) * 3u + (size_t)c;
                double avg = ((double)src[off_m] + (double)src[off_c] + (double)src[off_p]) / 3.0;
                dst[off_c] = clamp_u8(avg);
            }
        }
    }
}

/* Replaces pixels in [x0, x1) by their rounded luma (color wash / desaturation). */
static void desaturate_region(uint8_t *img, uint32_t width, uint32_t height, uint32_t x0, uint32_t x1)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = x0; x < x1; ++x) {
            double rgb[3];
            get_rgb(img, width, x, y, rgb);
            double yv = 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2];
            put_rgb(img, width, x, y, yv, yv, yv);
        }
    }
}

static void shift_left_horizontal(uint8_t *dst, const uint8_t *src, uint32_t width, uint32_t height)
{
    uint32_t x;
    uint32_t y;
    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            uint32_t sx = x + 1u < width ? x + 1u : width - 1u;
            size_t so = ((size_t)y * (size_t)width + (size_t)sx) * 3u;
            size_t doff = ((size_t)y * (size_t)width + (size_t)x) * 3u;
            memcpy(dst + doff, src + so, 3u);
        }
    }
}

/* ---------------- manifest / input helpers ---------------- */

static void set_source_spec(isp_eval_source_spec *spec, uint32_t width, uint32_t height, uint32_t frames)
{
    memset(spec, 0, sizeof(*spec));
    (void)snprintf(spec->path, sizeof(spec->path), "%s", "memory");
    spec->format = ISP_EVAL_PIX_RGB24;
    spec->width = width;
    spec->height = height;
    spec->frames = frames;
    spec->stride_y = width * 3u;
    spec->stride_uv = 0u;
    spec->range = ISP_EVAL_RANGE_FULL;
    spec->matrix = ISP_EVAL_MATRIX_RGB;
}

static void init_manifest(isp_eval_manifest *m, uint32_t width, uint32_t height)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "%s", "demosaic_mem_test");
    m->module = ISP_EVAL_MODULE_DEMOSAIC;
    set_source_spec(&m->arm_a, width, height, 1u);
    set_source_spec(&m->arm_b, width, height, 1u);
    m->refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    m->refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
    set_source_spec(&m->refs[ISP_EVAL_REF_FULL_COLOR].source, width, height, 1u);
    m->switch_confirmed = true;
    m->start_frame = 0u;
    m->frame_count = 1u;
    m->warmup_frames = 0u;
    m->roi_count = 0u;
}

static void add_roi(isp_eval_manifest *m, const char *name, uint32_t x, uint32_t y, uint32_t width,
                    uint32_t height, isp_eval_roi_role role)
{
    isp_eval_roi *roi;
    if (m->roi_count >= ISP_EVAL_MAX_ROIS) {
        return;
    }
    roi = &m->rois[m->roi_count];
    memset(roi, 0, sizeof(*roi));
    (void)snprintf(roi->name, sizeof(roi->name), "%s", name);
    roi->x = x;
    roi->y = y;
    roi->width = width;
    roi->height = height;
    roi->role = role;
    ++m->roi_count;
}

static void add_default_rois(isp_eval_manifest *m)
{
    add_roi(m, "edges", 0u, 0u, 32u, 48u, ISP_EVAL_ROI_PRIMARY);
    add_roi(m, "fine_lines", 32u, 0u, 32u, 48u, ISP_EVAL_ROI_GUARD);
}

typedef struct test_env {
    isp_eval_manifest manifest;
    mem_source arm_a;
    mem_source arm_b;
    mem_source ref;
    isp_eval_eval_input input;
    isp_eval_module_result result;
    isp_eval_error err;
} test_env;

static void env_init(test_env *env, uint8_t *a_img, uint8_t *b_img, uint8_t *ref_img, uint32_t width,
                     uint32_t height)
{
    memset(env, 0, sizeof(*env));
    init_manifest(&env->manifest, width, height);
    mem_source_init_rgb24(&env->arm_a, a_img, width, height, 1u);
    mem_source_init_rgb24(&env->arm_b, b_img, width, height, 1u);
    mem_source_init_rgb24(&env->ref, ref_img, width, height, 1u);
    env->input.manifest = &env->manifest;
    env->input.arm_a = &env->arm_a.base;
    env->input.arm_b = &env->arm_b.base;
    env->input.refs[ISP_EVAL_REF_FULL_COLOR] = &env->ref.base;
}

/* ---------------- assertions ---------------- */

static bool value_finite(double v)
{
    return v == v && v <= DBL_MAX && v >= -DBL_MAX;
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

static void check_close(double actual, double expected, double tol)
{
    double diff = actual - expected;
    ++g_checks;
    if (diff < 0.0) {
        diff = -diff;
    }
    if (!(diff <= tol)) {
        ++g_failures;
        fprintf(stderr, "  FAIL close: actual=%.12g expected=%.12g tol=%.12g\n", actual, expected, tol);
    }
}

static void check_reason_exact(const isp_eval_module_result *r, const char *expected)
{
    ++g_checks;
    if (strcmp(r->verdict_reason, expected) != 0) {
        ++g_failures;
        fprintf(stderr, "  FAIL reason: expected '%s', got '%s'\n", expected, r->verdict_reason);
    }
}

static void check_reason_contains(const isp_eval_module_result *r, const char *needle)
{
    ++g_checks;
    if (strstr(r->verdict_reason, needle) == NULL) {
        ++g_failures;
        fprintf(stderr, "  FAIL reason: '%s' does not contain '%s'\n", r->verdict_reason, needle);
    }
}

static void check_str_exact(const char *actual, const char *expected)
{
    ++g_checks;
    if (strcmp(actual, expected) != 0) {
        ++g_failures;
        fprintf(stderr, "  FAIL string: expected '%s', got '%s'\n", expected, actual);
    }
}

static void validate_result_common(const isp_eval_module_result *r)
{
    size_t i;
    size_t j;

    CHECK(r->module == ISP_EVAL_MODULE_DEMOSAIC);
    CHECK(r->metric_count <= ISP_EVAL_MAX_METRICS);
    CHECK(r->side_effect_note[0] != '\0');
    CHECK(r->verdict_reason[0] != '\0');
    for (i = 0u; i < r->metric_count; ++i) {
        const isp_eval_metric_result *m = &r->metrics[i];
        CHECK(m->id[0] != '\0');
        CHECK(m->label[0] != '\0');
        CHECK(m->unit[0] != '\0');
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET || m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER || m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER ||
              m->direction == ISP_EVAL_DIR_NONE);
        if (m->valid) {
            CHECK(value_finite(m->a_value));
            CHECK(value_finite(m->b_value));
            CHECK(m->invalid_reason[0] == '\0');
        } else {
            CHECK(m->invalid_reason[0] != '\0');
        }
        for (j = 0u; j < i; ++j) {
            CHECK(strcmp(m->id, r->metrics[j].id) != 0);
        }
    }
}

static void run_eval(test_env *env)
{
    isp_eval_status st;
    isp_eval_error_clear(&env->err);
    st = isp_eval_eval_demosaic(&env->input, &env->result, &env->err);
    CHECK(st == ISP_EVAL_OK);
    if (st != ISP_EVAL_OK) {
        fprintf(stderr, "  evaluator status=%d message=%s\n", (int)st, env->err.message);
        return;
    }
    validate_result_common(&env->result);
}

static void check_unverified_result(test_env *env, const char *reason_prefix, const char *context)
{
    const isp_eval_metric_result *m;
    run_eval(env);
    CHECK(env->result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(env->result.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(env->result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    ++g_checks;
    if (strncmp(env->result.verdict_reason, reason_prefix, strlen(reason_prefix)) != 0) {
        ++g_failures;
        fprintf(stderr, "  FAIL %s: expected reason prefix '%s', got '%s'\n", context, reason_prefix,
                env->result.verdict_reason);
    }
    m = find_metric(&env->result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        ++g_checks;
        if (strncmp(m->invalid_reason, reason_prefix, strlen(reason_prefix)) != 0) {
            ++g_failures;
            fprintf(stderr, "  FAIL %s: metric reason '%s' lacks prefix '%s'\n", context, m->invalid_reason,
                    reason_prefix);
        }
    }
}

static void begin_case(const char *name)
{
    g_case_fail_start = g_failures;
    printf("[case] %s\n", name);
}

static void end_case(const char *name)
{
    printf("  %s: %s\n", name, g_failures == g_case_fail_start ? "ok" : "FAILED");
}

/* ---------------- test cases ---------------- */

static void test_improved_neutral(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("improved_neutral");
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    CHECK(env.result.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_reason_exact(&env.result, "target_improved");

    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 12.50048, 1e-6);
        CHECK(m->b_value == 0.0);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        check_str_exact(m->unit, "code8");
    }
    m = find_metric(&env.result, "neutral_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 40.0 / 3.0, 1e-6);
        CHECK(m->b_value == 0.0);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
    }
    CHECK(find_metric(&env.result, "color_edge_error") == NULL);

    m = find_metric(&env.result, "guard_sharpness");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
        CHECK(m->a_value > 0.0);
        check_close(m->a_value, m->b_value, 1e-9);
    }
    m = find_metric(&env.result, "guard_zipper");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == 0.0);
        CHECK(m->b_value == 0.0);
    }
    m = find_metric(&env.result, "guard_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == 0.0);
        CHECK(m->b_value == 0.0);
    }
    m = find_metric(&env.result, "guard_color_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        check_str_exact(m->invalid_reason, "no_real_color_pixels_in_guard_roi");
    }

    img_free(ref);
    img_free(a);
    img_free(b);
    end_case("improved_neutral");
}

static void test_same_input(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("same_input");
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, a, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    CHECK(env.result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_reason_exact(&env.result, "target_no_significant_change");
    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == m->b_value);
        check_close(m->a_value, 12.50048, 1e-6);
    }
    m = find_metric(&env.result, "guard_sharpness");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == m->b_value);
    }

    /* A == B == reference: all zero deltas, still no improvement. */
    memcpy(a, ref, TEST_BYTES);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == 0.0);
        CHECK(m->b_value == 0.0);
    }

    img_free(ref);
    img_free(a);
    img_free(b);
    end_case("same_input");
}

static void test_reverse_worse(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("reverse_worse");
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    apply_false_color(b, TEST_W, TEST_H, 0u, 32u, 40.0);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    CHECK(env.result.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_reason_exact(&env.result, "target_outcome_worse");
    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 12.50048, 1e-6);
        check_close(m->b_value, 25.00096, 1e-6);
        CHECK(m->b_value > m->a_value);
    }
    m = find_metric(&env.result, "neutral_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 40.0 / 3.0, 1e-6);
        check_close(m->b_value, 80.0 / 3.0, 1e-6);
    }

    img_free(ref);
    img_free(a);
    img_free(b);
    end_case("reverse_worse");
}

static void test_blur_costs(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("blur_improved_with_cost");
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    blur_guard_from_source(b, ref, TEST_W, TEST_H);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    CHECK(env.result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    check_reason_exact(&env.result, "target_improved_with_side_effect_cost");
    ++g_checks;
    if (strstr(env.result.side_effect_note, "guard_sharpness_drop") == NULL) {
        ++g_failures;
        fprintf(stderr, "  FAIL side_effect_note: %s\n", env.result.side_effect_note);
    }
    m = find_metric(&env.result, "guard_sharpness");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value > m->b_value);
    }
    m = find_metric(&env.result, "guard_zipper");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value);
    }
    m = find_metric(&env.result, "guard_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value);
    }
    end_case("blur_improved_with_cost");

    begin_case("blur_no_target_change_worse");
    memcpy(b, a, TEST_BYTES);
    blur_guard_from_source(b, ref, TEST_W, TEST_H);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_WORSE);
    check_reason_exact(&env.result, "side_effect_cost_without_target_improvement");
    end_case("blur_no_target_change_worse");

    img_free(ref);
    img_free(a);
    img_free(b);
}

static void test_color_wash(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("color_wash_primary");
    fill_ref_mixed(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 16u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    desaturate_region(b, TEST_W, TEST_H, 16u, 32u);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 12.50048, 1e-6);
        CHECK(m->b_value == 0.0);
    }
    m = find_metric(&env.result, "color_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        check_close(m->a_value, 0.0, 1e-9);
        CHECK(m->b_value > 1.0);
        CHECK(m->b_value > m->a_value);
    }
    m = find_metric(&env.result, "guard_color_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 0.0, 1e-9);
        check_close(m->b_value, 0.0, 1e-9);
    }
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_WORSE);
    check_reason_exact(&env.result, "target_outcome_worse");
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    end_case("color_wash_primary");

    begin_case("color_wash_guard_cost");
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 16u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    desaturate_region(b, TEST_W, TEST_H, 32u, TEST_W);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);

    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 12.50048, 1e-6);
        CHECK(m->b_value == 0.0);
    }
    m = find_metric(&env.result, "color_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        check_close(m->a_value, 0.0, 1e-9);
        check_close(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&env.result, "guard_color_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->a_value == 0.0);
        CHECK(m->b_value > 1.0);
    }
    m = find_metric(&env.result, "guard_edge_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value);
    }
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    check_reason_exact(&env.result, "target_improved_with_side_effect_cost");
    ++g_checks;
    if (strstr(env.result.side_effect_note, "guard_color_error_increase") == NULL) {
        ++g_failures;
        fprintf(stderr, "  FAIL side_effect_note: %s\n", env.result.side_effect_note);
    }
    end_case("color_wash_guard_cost");

    img_free(ref);
    img_free(a);
    img_free(b);
}

static void test_invalid_reference(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    uint8_t *ref_small = img_alloc(32u, 24u);
    test_env env;

    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);

    begin_case("invalid_reference");
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = false;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "missing_reference:full_color", "missing_reference");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    (void)snprintf(env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason,
                   sizeof(env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason), "%s", "bad reference capture");
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "invalid_reference:full_color:bad reference capture", "invalid_reference");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.input.refs[ISP_EVAL_REF_FULL_COLOR] = NULL;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "reference_not_opened:full_color", "reference_not_opened");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    mem_source_init_nv12(&env.ref, TEST_W, TEST_H, 1u);
    memset(&env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source, 0,
           sizeof(env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source));
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.format = ISP_EVAL_PIX_NV12;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.width = TEST_W;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.height = TEST_H;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.frames = 1u;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.stride_y = TEST_W;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.stride_uv = TEST_W;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.range = ISP_EVAL_RANGE_FULL;
    env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source.matrix = ISP_EVAL_MATRIX_BT601;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "unsupported_format: full_color reference", "reference_wrong_format");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.ref.fail_next = true;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "reference_read_failed:", "reference_read_failure");
    check_reason_contains(&env.result, "mem_read_failure");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.ref.fail_reset = true;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "reference_reset_failed:", "reference_reset_failure");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    memset(ref_small, 128, (size_t)32u * (size_t)24u * 3u);
    mem_source_init_rgb24(&env.ref, ref_small, 32u, 24u, 1u);
    set_source_spec(&env.manifest.refs[ISP_EVAL_REF_FULL_COLOR].source, 32u, 24u, 1u);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "ab_mismatch: reference dimensions", "reference_dimension_mismatch");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    mem_source_init_rgb24(&env.ref, ref, TEST_W, TEST_H, 2u);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "unsupported_format: full_color reference", "reference_multi_frame");

    end_case("invalid_reference");
    img_free(ref);
    img_free(a);
    img_free(b);
    img_free(ref_small);
}

static void test_misalignment_and_controls(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    uint8_t *b_small = img_alloc(63u, TEST_H);
    uint8_t *ref_shifted = img_alloc(TEST_W, TEST_H);
    test_env env;

    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);

    begin_case("misalignment_and_controls");
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.manifest.switch_confirmed = false;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "switch_not_confirmed", "switch_not_confirmed");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_roi(&env.manifest, "fine_lines", 32u, 0u, 32u, 48u, ISP_EVAL_ROI_GUARD);
    check_unverified_result(&env, "missing_primary_roi", "missing_primary_roi");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_roi(&env.manifest, "edges", 60u, 0u, 8u, 48u, ISP_EVAL_ROI_PRIMARY);
    check_unverified_result(&env, "invalid_roi:", "roi_out_of_bounds");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    mem_source_init_rgb24(&env.arm_b, b_small, 63u, TEST_H, 1u);
    set_source_spec(&env.manifest.arm_b, 63u, TEST_H, 1u);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "ab_mismatch: dimensions", "ab_dimension_mismatch");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    mem_source_init_nv12(&env.arm_b, TEST_W, TEST_H, 1u);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "ab_mismatch: format", "ab_format_mismatch");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    mem_source_init_nv12(&env.arm_a, TEST_W, TEST_H, 1u);
    mem_source_init_nv12(&env.arm_b, TEST_W, TEST_H, 1u);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "unsupported_format: demosaic requires ppm/rgb24 arms", "nv12_arms");

    env_init(&env, a, b, ref, TEST_W, TEST_H);
    env.arm_a.frames = 2u;
    env.arm_b.frames = 2u;
    env.manifest.frame_count = 2u;
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "unsupported_sequence: demosaic requires frame_count=1", "multi_frame");

    /* Same-size content shift of the reference cannot be corrected by the
     * evaluator; equal arms yield no improvement rather than a false pass. */
    shift_left_horizontal(ref_shifted, ref, TEST_W, TEST_H);
    env_init(&env, ref, ref, ref_shifted, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);

    end_case("misalignment_and_controls");
    img_free(ref);
    img_free(a);
    img_free(b);
    img_free(b_small);
    img_free(ref_shifted);
}

static void test_no_edges_and_boundaries(void)
{
    uint8_t *ref = img_alloc(TEST_W, TEST_H);
    uint8_t *a = img_alloc(TEST_W, TEST_H);
    uint8_t *b = img_alloc(TEST_W, TEST_H);
    test_env env;
    const isp_eval_metric_result *m;

    begin_case("no_edges_and_boundaries");
    /* Flat reference -> no valid edges. */
    memset(ref, 128, TEST_BYTES);
    memcpy(a, ref, TEST_BYTES);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "no_valid_edge_pixels", "flat_reference");
    check_str_exact(env.result.side_effect_note, "no_valid_guard_edge_pixels");
    m = find_metric(&env.result, "guard_sharpness");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        check_str_exact(m->invalid_reason, "no_valid_guard_edge_pixels");
    }
    m = find_metric(&env.result, "guard_color_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        check_str_exact(m->invalid_reason, "no_real_color_pixels_in_guard_roi");
    }

    /* Only 4 reference edge pixels -> below the minimum sample count. */
    memset(ref, 100, TEST_BYTES);
    put_rgb(ref, TEST_W, 10u, 10u, 200.0, 200.0, 200.0);
    memcpy(a, ref, TEST_BYTES);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    check_unverified_result(&env, "insufficient_edge_pixels", "insufficient_edges");

    /* Primary valid/improved but no guard ROI -> side effect unmeasured. */
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_roi(&env.manifest, "edges", 0u, 0u, 32u, 48u, ISP_EVAL_ROI_PRIMARY);
    run_eval(&env);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    check_reason_exact(&env.result, "side_effect_not_measured");
    check_str_exact(env.result.side_effect_note, "missing_guard_roi");
    m = find_metric(&env.result, "guard_sharpness");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        check_str_exact(m->invalid_reason, "missing_guard_roi");
    }

    /* Guard ROI present but flat -> no guard edges -> side effect unmeasured. */
    fill_ref_neutral(ref, TEST_W, TEST_H);
    {
        uint32_t x;
        uint32_t y;
        for (y = 0u; y < TEST_H; ++y) {
            for (x = 32u; x < TEST_W; ++x) {
                put_rgb(ref, TEST_W, x, y, 128.0, 128.0, 128.0);
            }
        }
    }
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_default_rois(&env.manifest);
    run_eval(&env);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    check_reason_exact(&env.result, "side_effect_not_measured");
    check_str_exact(env.result.side_effect_note, "no_valid_guard_edge_pixels");

    /* Single-pixel primary ROI: ROI-local gradients are 0 -> no valid edges,
     * while the guard ROI is still measured independently. */
    fill_ref_neutral(ref, TEST_W, TEST_H);
    memcpy(a, ref, TEST_BYTES);
    apply_false_color(a, TEST_W, TEST_H, 0u, 32u, 20.0);
    memcpy(b, ref, TEST_BYTES);
    env_init(&env, a, b, ref, TEST_W, TEST_H);
    add_roi(&env.manifest, "edges", 10u, 10u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&env.manifest, "fine_lines", 32u, 0u, 32u, 48u, ISP_EVAL_ROI_GUARD);
    run_eval(&env);
    CHECK(env.result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE);
    CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    check_reason_exact(&env.result, "no_valid_edge_pixels");
    m = find_metric(&env.result, "neutral_false_color");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        check_str_exact(m->invalid_reason, "no_valid_edge_pixels");
    }
    end_case("no_edges_and_boundaries");

    /* Full-frame ROI includes frame-border pixels (one-sided gradients). */
    begin_case("boundary_full_frame_and_minimal");
    {
        uint8_t *ref16 = img_alloc(16u, 16u);
        uint8_t *a16 = img_alloc(16u, 16u);
        uint8_t *b16 = img_alloc(16u, 16u);
        uint32_t x;
        uint32_t y;
        for (y = 0u; y < 16u; ++y) {
            for (x = 0u; x < 16u; ++x) {
                int s = (int)(((x + y) / 4u) % 2u);
                int v = s ? 200 : 60;
                put_rgb(ref16, 16u, x, y, (double)v, (double)v, (double)v);
            }
        }
        memcpy(a16, ref16, (size_t)16u * 16u * 3u);
        apply_false_color(a16, 16u, 16u, 0u, 16u, 20.0);
        memcpy(b16, ref16, (size_t)16u * 16u * 3u);
        env_init(&env, a16, b16, ref16, 16u, 16u);
        add_roi(&env.manifest, "edges", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_PRIMARY);
        add_roi(&env.manifest, "fine_lines", 0u, 0u, 16u, 16u, ISP_EVAL_ROI_GUARD);
        run_eval(&env);
        CHECK(env.result.verdict == ISP_EVAL_VERDICT_IMPROVED);
        CHECK(env.result.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
        CHECK(env.result.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
        check_reason_exact(&env.result, "target_improved");
        m = find_metric(&env.result, "neutral_false_color");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->valid);
            check_close(m->a_value, 12.50048, 1e-6);
            CHECK(m->b_value == 0.0);
        }
        m = find_metric(&env.result, "guard_sharpness");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->valid);
            CHECK(m->a_value > 0.0);
            check_close(m->a_value, m->b_value, 1e-9);
        }
        img_free(ref16);
        img_free(a16);
        img_free(b16);
    }

    /* Minimal 1x1 frame and 1x1 ROI: no edges, no out-of-bounds access. */
    {
        uint8_t *ref1 = img_alloc(1u, 1u);
        uint8_t *a1 = img_alloc(1u, 1u);
        uint8_t *b1 = img_alloc(1u, 1u);
        put_rgb(ref1, 1u, 0u, 0u, 128.0, 128.0, 128.0);
        memcpy(a1, ref1, 3u);
        memcpy(b1, ref1, 3u);
        env_init(&env, a1, b1, ref1, 1u, 1u);
        add_roi(&env.manifest, "edges", 0u, 0u, 1u, 1u, ISP_EVAL_ROI_PRIMARY);
        add_roi(&env.manifest, "fine_lines", 0u, 0u, 1u, 1u, ISP_EVAL_ROI_GUARD);
        check_unverified_result(&env, "no_valid_edge_pixels", "minimal_1x1");
        img_free(ref1);
        img_free(a1);
        img_free(b1);
    }
    end_case("boundary_full_frame_and_minimal");

    img_free(ref);
    img_free(a);
    img_free(b);
}

int main(void)
{
    test_improved_neutral();
    test_same_input();
    test_reverse_worse();
    test_blur_costs();
    test_color_wash();
    test_invalid_reference();
    test_misalignment_and_controls();
    test_no_edges_and_boundaries();

    printf("demosaic test: %d checks, %d failures\n", g_checks, g_failures);
    if (g_failures != 0) {
        return 1;
    }
    printf("demosaic test: all checks passed\n");
    return 0;
}
