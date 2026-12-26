/*
 * temperature_compensation evaluator tests (pure C11, in-memory NV12/RGB24
 * sources; RGB scenes are encoded to full-range BT.601 NV12).
 *
 * Suites:
 *   positive - cold->hot drift compensation toward stable target, N=2 minimum,
 *              odd-N floor split, warmup skipped, trace metadata ignored
 *   guards   - no change, regression, guard color cast, desaturation/chroma,
 *              clipping, detail loss, guard cold->hot drift costs
 *   evidence - missing/invalid/unopened/wrong/degenerate reference, no
 *              measurable drift, missing/odd frame counts, ROI checks
 *   stream   - bad frame views, source EOF/read failure, A/B mismatch,
 *              switch unconfirmed, non-NV12, API misuse
 *   boundary - padded/different strides, sentinel padding, bottom-right ROIs,
 *              1x1 guard, extra ignored ROIs, compact-vs-padded equality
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
#define IMG_BYTES ((size_t)T_W * (size_t)T_H * 3u)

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
/* Image helpers: target generation, RGB->NV12 encoding, modifications     */
/* ---------------------------------------------------------------------- */

static const uint8_t k_guard_palette[6][3] = {
    { 180u, 90u, 60u },  { 70u, 150u, 190u }, { 200u, 170u, 70u },
    { 90u, 110u, 160u }, { 160u, 80u, 140u }, { 80u, 180u, 120u }
};

static uint8_t clamp_u8(int v)
{
    if (v <= 0) {
        return 0u;
    }
    if (255 <= v) {
        return 255u;
    }
    return (uint8_t)v;
}

static uint8_t round_u8(double v)
{
    if (v <= 0.0) {
        return 0u;
    }
    if (v >= 255.0) {
        return 255u;
    }
    return (uint8_t)(v + 0.5);
}

static void make_target_image(uint8_t *img, const isp_eval_roi *scene, const isp_eval_roi *guard)
{
    uint32_t x;
    uint32_t y;
    size_t total = IMG_BYTES;
    size_t i;

    for (i = 0u; i < total; i += 3u) {
        img[i + 0u] = 128u;
        img[i + 1u] = 128u;
        img[i + 2u] = 128u;
    }
    for (y = 0u; y < scene->height; ++y) {
        for (x = 0u; x < scene->width; ++x) {
            uint32_t gx = scene->x + x;
            uint32_t gy = scene->y + y;
            uint8_t v = (uint8_t)(80u + ((x * 11u + y * 17u) % 80u));
            uint8_t *p = img + ((size_t)gy * (size_t)T_W + (size_t)gx) * 3u;
            p[0] = v;
            p[1] = v;
            p[2] = v;
        }
    }
    for (y = 0u; y < guard->height; ++y) {
        for (x = 0u; x < guard->width; ++x) {
            uint32_t gx = guard->x + x;
            uint32_t gy = guard->y + y;
            uint32_t block = ((x / 2u) + (y / 2u) * 4u) % 6u;
            uint8_t *p = img + ((size_t)gy * (size_t)T_W + (size_t)gx) * 3u;
            p[0] = k_guard_palette[block][0];
            p[1] = k_guard_palette[block][1];
            p[2] = k_guard_palette[block][2];
        }
    }
}

static void adjust_rect(uint8_t *img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, int dr, int dg, int db)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            uint32_t gx = x0 + x;
            uint32_t gy = y0 + y;
            uint8_t *p = img + ((size_t)gy * (size_t)T_W + (size_t)gx) * 3u;
            p[0] = clamp_u8((int)p[0] + dr);
            p[1] = clamp_u8((int)p[1] + dg);
            p[2] = clamp_u8((int)p[2] + db);
        }
    }
}

static void desaturate_rect(uint8_t *img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            uint8_t *p = img + ((size_t)(y0 + y) * (size_t)T_W + (size_t)(x0 + x)) * 3u;
            double luma = 0.299 * (double)p[0] + 0.587 * (double)p[1] + 0.114 * (double)p[2];
            uint8_t g = round_u8(luma);
            p[0] = g;
            p[1] = g;
            p[2] = g;
        }
    }
}

static void blur_rect(uint8_t *img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h)
{
    uint8_t *tmp = (uint8_t *)malloc((size_t)w * (size_t)h * 3u);
    uint32_t y;
    uint32_t x;

    if (tmp == NULL) {
        return;
    }
    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            const uint8_t *src = img + ((size_t)(y0 + y) * (size_t)T_W + (size_t)(x0 + x)) * 3u;
            size_t off = ((size_t)y * (size_t)w + (size_t)x) * 3u;
            tmp[off + 0u] = src[0];
            tmp[off + 1u] = src[1];
            tmp[off + 2u] = src[2];
        }
    }
    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            int r = 0;
            int g = 0;
            int b = 0;
            int count = 0;
            int dy;
            int dx;
            uint8_t *dst = img + ((size_t)(y0 + y) * (size_t)T_W + (size_t)(x0 + x)) * 3u;

            for (dy = -1; dy <= 1; ++dy) {
                for (dx = -1; dx <= 1; ++dx) {
                    int nx = (int)x + dx;
                    int ny = (int)y + dy;
                    if (nx >= 0 && ny >= 0 && nx < (int)w && ny < (int)h) {
                        const uint8_t *src = tmp + ((size_t)ny * (size_t)w + (size_t)nx) * 3u;
                        r += (int)src[0];
                        g += (int)src[1];
                        b += (int)src[2];
                        ++count;
                    }
                }
            }
            dst[0] = (uint8_t)((r + count / 2) / count);
            dst[1] = (uint8_t)((g + count / 2) / count);
            dst[2] = (uint8_t)((b + count / 2) / count);
        }
    }
    free(tmp);
}

static void white_checker_rect(uint8_t *img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h)
{
    uint32_t y;
    uint32_t x;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            /* Whole 2x2 chroma blocks so NV12 chroma subsampling stays
             * neutral and decoded luma reaches full white. */
            if ((((x / 2u) + (y / 2u)) % 2u) == 0u) {
                uint8_t *p = img + ((size_t)(y0 + y) * (size_t)T_W + (size_t)(x0 + x)) * 3u;
                p[0] = 255u;
                p[1] = 255u;
                p[2] = 255u;
            }
        }
    }
}

static void encode_nv12(t_src *s, uint32_t frame, const uint8_t *rgb)
{
    uint32_t w = s->info.width;
    uint32_t h = s->info.height;
    uint8_t *base = s->data + (size_t)frame * s->frame_bytes;
    uint8_t *uv = base + (size_t)s->stride_y * (size_t)h;
    uint32_t x;
    uint32_t y;
    uint32_t cy;
    uint32_t cx;

    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            const uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            double yv = 0.299 * (double)p[0] + 0.587 * (double)p[1] + 0.114 * (double)p[2];
            base[(size_t)y * (size_t)s->stride_y + (size_t)x] = round_u8(yv);
        }
    }
    for (cy = 0u; cy < h / 2u; ++cy) {
        for (cx = 0u; cx < w / 2u; ++cx) {
            double rsum = 0.0;
            double gsum = 0.0;
            double bsum = 0.0;
            double cb;
            double cr;
            uint32_t dy;
            uint32_t dx;
            uint8_t *dst;

            for (dy = 0u; dy < 2u; ++dy) {
                for (dx = 0u; dx < 2u; ++dx) {
                    const uint8_t *p =
                        rgb + ((size_t)(cy * 2u + dy) * (size_t)w + (size_t)(cx * 2u + dx)) * 3u;
                    rsum += (double)p[0];
                    gsum += (double)p[1];
                    bsum += (double)p[2];
                }
            }
            rsum /= 4.0;
            gsum /= 4.0;
            bsum /= 4.0;
            cb = 128.0 - 0.168736 * rsum - 0.331264 * gsum + 0.5 * bsum;
            cr = 128.0 + 0.5 * rsum - 0.418688 * gsum - 0.081312 * bsum;
            dst = uv + (size_t)cy * (size_t)s->stride_uv + (size_t)cx * 2u;
            dst[0] = round_u8(cb);
            dst[1] = round_u8(cr);
        }
    }
}

static void encode_target_plain(t_src *s, uint32_t frame, const uint8_t *target)
{
    encode_nv12(s, frame, target);
}

static void encode_target_rect_adjust(t_src *s, uint32_t frame, const uint8_t *target, const isp_eval_roi *scene,
                                      const isp_eval_roi *guard, int dr, int dg, int db)
{
    uint8_t *img = (uint8_t *)malloc(IMG_BYTES);

    if (img == NULL) {
        return;
    }
    memcpy(img, target, IMG_BYTES);
    adjust_rect(img, scene->x, scene->y, scene->width, scene->height, dr, dg, db);
    if (guard->width != 0u && guard->height != 0u) {
        adjust_rect(img, guard->x, guard->y, guard->width, guard->height, dr, dg, db);
    }
    encode_nv12(s, frame, img);
    free(img);
}

/* ---------------------------------------------------------------------- */
/* Case setup                                                              */
/* ---------------------------------------------------------------------- */

typedef struct t_case {
    t_src a;
    t_src b;
    t_src full_ref;
    bool has_full;
    isp_eval_manifest manifest;
} t_case;

static void manifest_setup(isp_eval_manifest *m, uint32_t start, uint32_t warmup, uint32_t count)
{
    memset(m, 0, sizeof(*m));
    m->schema_version = 1u;
    m->provenance = ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK;
    (void)snprintf(m->case_id, sizeof(m->case_id), "test_temperature_compensation");
    m->module = ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION;
    (void)snprintf(m->scene, sizeof(m->scene), "synthetic_temperature_scene");
    (void)snprintf(m->source_id, sizeof(m->source_id), "mem-temperature");
    (void)snprintf(m->source_frames, sizeof(m->source_frames), "cold_to_hot_frames");
    (void)snprintf(m->exposure_group, sizeof(m->exposure_group), "single");
    (void)snprintf(m->arm_a_config, sizeof(m->arm_a_config), "temperature_compensation=off");
    (void)snprintf(m->arm_b_config, sizeof(m->arm_b_config), "temperature_compensation=on");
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
    add_roi(m, "color_guard", 8u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD);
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
    if (!src_init_rgb(&c->full_ref, T_W, T_H, 1u)) {
        src_free(&c->a);
        src_free(&c->b);
        return false;
    }
    manifest_setup(&c->manifest, start, warmup, count);
    set_default_rois(&c->manifest);
    c->manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = true;
    c->manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = true;
    c->has_full = true;
    return true;
}

static void case_free(t_case *c)
{
    src_free(&c->a);
    src_free(&c->b);
    src_free(&c->full_ref);
}

static isp_eval_status run_case(t_case *c, isp_eval_module_result *res, isp_eval_error *err)
{
    isp_eval_eval_input in;

    memset(&in, 0, sizeof(in));
    in.manifest = &c->manifest;
    in.arm_a = &c->a.base;
    in.arm_b = &c->b.base;
    in.refs[ISP_EVAL_REF_FULL_COLOR] = c->has_full ? &c->full_ref.base : NULL;
    isp_eval_error_clear(err);
    return isp_eval_eval_temperature_compensation(&in, res, err);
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

/* Standard positive scene: target cold, A drifts hot by (+15,+2,-12), B stays
 * on target for both cold and hot halves. Warmup frames are filled with white
 * in both arms so that counting them would change metrics. */
static void build_positive_sequence(t_case *c, const uint8_t *target, uint32_t total_frames, uint32_t score_start)
{
    uint32_t f;
    uint32_t dark_count = c->manifest.frame_count / 2u;

    for (f = 0u; f < total_frames; ++f) {
        if (f < score_start) {
            uint8_t *white = (uint8_t *)malloc(IMG_BYTES);
            if (white != NULL) {
                memset(white, 255, IMG_BYTES);
                encode_nv12(&c->a, f, white);
                encode_nv12(&c->b, f, white);
                free(white);
            }
            continue;
        }
        {
            uint32_t s = f - score_start;
            if (s < dark_count) {
                encode_target_plain(&c->a, f, target);
            } else {
                encode_target_rect_adjust(&c->a, f, target, &c->manifest.rois[0], &c->manifest.rois[1], 15, 2, -12);
            }
            encode_target_plain(&c->b, f, target);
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
    uint8_t *target;
    const isp_eval_metric_result *m;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.module == ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION);
    CHECK(res.metric_count == 8u);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK_STR_CONTAINS(res.verdict_reason, "target_improved");
    CHECK_STR_CONTAINS(res.side_effect_note, "color_guard_clean");

    m = find_metric(&res, "temperature_target_rgb_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
        CHECK(strcmp(m->unit, "RGB code") == 0);
        CHECK_NEAR(m->a_value, 9.6666667 / 2.0, 0.35);
        CHECK_NEAR(m->b_value, 0.0, 0.25);
        CHECK(m->b_value < m->a_value);
    }
    m = find_metric(&res, "temperature_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
        CHECK_NEAR(m->a_value, 9.6666667, 0.35);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "color_guard_color_cast");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(strcmp(m->unit, "RGB code") == 0);
        CHECK(m->b_value < m->a_value);
    }
    m = find_metric(&res, "color_guard_chroma_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value < m->a_value);
    }
    m = find_metric(&res, "color_guard_luma_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value < m->a_value);
    }
    m = find_metric(&res, "color_guard_clip_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 0.0, 1e-12);
    }
    m = find_metric(&res, "color_guard_detail_gradient");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT);
        CHECK(m->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER);
        CHECK(m->a_value > 10.0);
        CHECK(m->b_value > 10.0);
    }
    m = find_metric(&res, "color_guard_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
        CHECK_NEAR(m->a_value, 9.6666667, 0.35);
    }
    free(target);
    case_free(&c);
}

static void test_no_change_identical(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    for (f = 0u; f < 4u; ++f) {
        if (f < 2u) {
            encode_target_plain(&c.a, f, target);
            encode_target_plain(&c.b, f, target);
        } else {
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
            encode_target_rect_adjust(&c.b, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
        }
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    {
        const isp_eval_metric_result *m = find_metric(&res, "temperature_target_rgb_error");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->valid);
            CHECK_NEAR(m->a_value, m->b_value, 1e-12);
        }
    }
    free(target);
    case_free(&c);
}

static void test_worse_regression(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint32_t f;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    for (f = 0u; f < 4u; ++f) {
        if (f < 2u) {
            encode_target_plain(&c.a, f, target);
            encode_target_plain(&c.b, f, target);
        } else {
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
            encode_target_rect_adjust(&c.b, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 30, 4, -24);
        }
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_WORSE);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_WORSE);
    {
        const isp_eval_metric_result *m = find_metric(&res, "temperature_target_rgb_error");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(m->valid);
            CHECK(m->b_value > m->a_value);
        }
    }
    free(target);
    case_free(&c);
}

static void test_guard_cost_cases(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint8_t *img;
    uint32_t f;
    const isp_eval_metric_result *m;

    /* -------- guard color cast / guard cold->hot drift cost -------- */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    img = (uint8_t *)malloc(IMG_BYTES);
    CHECK(img != NULL);
    for (f = 0u; f < 4u; ++f) {
        encode_target_plain(&c.b, f, target);
        if (f < 2u) {
            encode_target_plain(&c.a, f, target);
        } else {
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
        }
    }
    /* Rebuild B: scene_target stays compensated (target) but color_guard
     * carries a strong blue cast in the hot half. */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        if (f >= 2u) {
            adjust_rect(img, c.manifest.rois[1].x, c.manifest.rois[1].y, c.manifest.rois[1].width,
                        c.manifest.rois[1].height, -10, 0, 30);
        }
        encode_nv12(&c.b, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "color_guard_color_cast");
    CHECK_STR_CONTAINS(res.side_effect_note, "guard_cold_hot_drift");
    m = find_metric(&res, "color_guard_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value);
    }
    /* -------- guard desaturation / chroma cost -------- */
    /* Re-encode B as grayscale in color_guard for all frames. */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        desaturate_rect(img, c.manifest.rois[1].x, c.manifest.rois[1].y, c.manifest.rois[1].width,
                        c.manifest.rois[1].height);
        encode_nv12(&c.b, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "color_guard_chroma_error");
    m = find_metric(&res, "color_guard_chroma_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value + 5.0);
    }
    /* -------- guard clipping cost -------- */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        white_checker_rect(img, c.manifest.rois[1].x, c.manifest.rois[1].y, c.manifest.rois[1].width,
                           c.manifest.rois[1].height);
        encode_nv12(&c.b, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "guard_clip");
    m = find_metric(&res, "color_guard_clip_pct");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK(m->b_value >= 45.0);
    }
    /* -------- guard detail loss cost -------- */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        blur_rect(img, c.manifest.rois[1].x, c.manifest.rois[1].y, c.manifest.rois[1].width,
                  c.manifest.rois[1].height);
        encode_nv12(&c.b, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "guard_detail_loss");
    m = find_metric(&res, "color_guard_detail_gradient");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value < m->a_value * 0.85);
    }
    /* -------- guard luma / black-level error cost -------- */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        adjust_rect(img, c.manifest.rois[1].x, c.manifest.rois[1].y, c.manifest.rois[1].width,
                    c.manifest.rois[1].height, 30, 30, 30);
        encode_nv12(&c.b, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.target_outcome == ISP_EVAL_OUTCOME_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_COST);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED_WITH_COST);
    CHECK_STR_CONTAINS(res.side_effect_note, "color_guard_luma_error");
    m = find_metric(&res, "color_guard_luma_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value > m->a_value + 10.0);
    }

    free(img);
    free(target);
    case_free(&c);
}

static void test_conflicting_target_metrics(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint32_t f;
    const isp_eval_metric_result *merr;
    const isp_eval_metric_result *mdrift;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    for (f = 0u; f < 4u; ++f) {
        if (f < 2u) {
            /* Both arms carry a static offset; B has a smaller offset. */
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 20, 20, 20);
            encode_target_rect_adjust(&c.b, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 10, 10, 10);
        } else {
            /* B has a smaller overall target error but double the drift. */
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 35, 22, 8);
            encode_target_rect_adjust(&c.b, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 40, 14, -14);
        }
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    merr = find_metric(&res, "temperature_target_rgb_error");
    mdrift = find_metric(&res, "temperature_cold_hot_drift");
    CHECK(merr != NULL);
    CHECK(mdrift != NULL);
    if (merr != NULL && mdrift != NULL) {
        CHECK(merr->valid);
        CHECK(mdrift->valid);
        CHECK(merr->b_value < merr->a_value);
        CHECK(mdrift->b_value > mdrift->a_value);
    }
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "conflicting_target_metrics");
    free(target);
    case_free(&c);
}

static void test_scene_not_triggered_no_drift(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint8_t *white;
    uint32_t f;
    const isp_eval_metric_result *m;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    for (f = 0u; f < 4u; ++f) {
        encode_target_plain(&c.a, f, target);
        encode_target_plain(&c.b, f, target);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "no_measurable_drift");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    m = find_metric(&res, "temperature_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(!m->valid);
        CHECK_STR_CONTAINS(m->invalid_reason, "no_measurable_drift");
    }
    /* Even a wildly different B cannot turn "no drift in A" into a pass. */
    white = (uint8_t *)malloc(IMG_BYTES);
    CHECK(white != NULL);
    if (white != NULL) {
        for (f = 0u; f < 4u; ++f) {
            memcpy(white, target, IMG_BYTES);
            adjust_rect(white, c.manifest.rois[0].x, c.manifest.rois[0].y, c.manifest.rois[0].width,
                        c.manifest.rois[0].height, 20, 0, 0);
            encode_nv12(&c.b, f, white);
        }
        free(white);
        CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
        CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
        CHECK_STR_CONTAINS(res.verdict_reason, "no_measurable_drift");
    }
    free(target);
    case_free(&c);
}

static void test_insufficient_frames_and_minimum(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    const isp_eval_metric_result *m;

    /* frame_count = 1 -> unverified. */
    CHECK(case_init(&c, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    encode_target_plain(&c.a, 0u, target);
    encode_target_plain(&c.b, 0u, target);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "insufficient_frames:frame_count=1");
    free(target);
    case_free(&c);

    /* frame_count = 2 (cold=1, hot=1) is the frozen minimum temporal input
     * and can be an honest improvement when drift and target error shrink. */
    CHECK(case_init(&c, 2u, 0u, 0u, 2u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    encode_target_plain(&c.a, 0u, target);
    encode_target_rect_adjust(&c.a, 1u, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
    encode_target_plain(&c.b, 0u, target);
    encode_target_plain(&c.b, 1u, target);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    m = find_metric(&res, "temperature_target_rgb_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK(m->b_value < m->a_value);
    }
    m = find_metric(&res, "temperature_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 9.6666667, 0.35);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    free(target);
    case_free(&c);
}

static void test_floor_split_odd_frames(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint8_t *img;
    uint32_t f;
    const isp_eval_metric_result *m;

    /* N=5 -> cold scoring frames (0,1), hot scoring frames (2,3,4).
     * A hot drift appears on frames 2 and 3 only, so the floor-split hot
     * mean carries 2/3 of the full drift: (2/3)*9.6667 = 6.4444 RGB code. */
    CHECK(case_init(&c, 5u, 0u, 0u, 5u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    img = (uint8_t *)malloc(IMG_BYTES);
    CHECK(img != NULL);
    for (f = 0u; f < 5u; ++f) {
        encode_target_plain(&c.b, f, target);
        if (f == 2u || f == 3u) {
            encode_target_rect_adjust(&c.a, f, target, &c.manifest.rois[0], &c.manifest.rois[1], 15, 2, -12);
        } else {
            encode_target_plain(&c.a, f, target);
        }
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    m = find_metric(&res, "temperature_cold_hot_drift");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, (2.0 / 3.0) * 9.6666667, 0.35);
        CHECK_NEAR(m->b_value, 0.0, 1e-9);
    }
    m = find_metric(&res, "temperature_target_rgb_error");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, (2.0 / 5.0) * 9.6666667, 0.35);
        CHECK_NEAR(m->b_value, 0.0, 0.25);
    }
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    free(img);
    free(target);
    case_free(&c);
}

static void test_warmup_skipped(void)
{
    t_case c0;
    t_case c1;
    isp_eval_module_result r0;
    isp_eval_module_result r1;
    isp_eval_error err;
    uint8_t *target;
    uint32_t i;

    CHECK(case_init(&c0, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c0);
        return;
    }
    make_target_image(target, &c0.manifest.rois[0], &c0.manifest.rois[1]);
    memcpy(c0.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c0, target, 4u, 0u);
    CHECK(run_case(&c0, &r0, &err) == ISP_EVAL_OK);
    CHECK(r0.verdict == ISP_EVAL_VERDICT_IMPROVED);

    CHECK(case_init(&c1, 5u, 1u, 1u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c1.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c1, target, 5u, 1u);
    /* Warmup frame 0 is white in both arms; must not affect any metric. */
    CHECK(run_case(&c1, &r1, &err) == ISP_EVAL_OK);
    CHECK(r1.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(r1.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    for (i = 0u; i < r0.metric_count && i < r1.metric_count; ++i) {
        CHECK(r0.metrics[i].valid == r1.metrics[i].valid);
        if (r0.metrics[i].valid && r1.metrics[i].valid) {
            CHECK_NEAR(r0.metrics[i].a_value, r1.metrics[i].a_value, 1e-9);
            CHECK_NEAR(r0.metrics[i].b_value, r1.metrics[i].b_value, 1e-9);
        }
    }
    free(target);
    case_free(&c0);
    case_free(&c1);
}

static void test_trace_metadata_ignored(void)
{
    t_case c0;
    t_case c1;
    isp_eval_module_result r0;
    isp_eval_module_result r1;
    isp_eval_error err;
    uint8_t *target;
    uint32_t i;

    CHECK(case_init(&c0, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c0);
        return;
    }
    make_target_image(target, &c0.manifest.rois[0], &c0.manifest.rois[1]);
    memcpy(c0.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c0, target, 4u, 0u);
    CHECK(run_case(&c0, &r0, &err) == ISP_EVAL_OK);

    /* Arbitrary trace strings that look like temperature codes must never be
     * parsed as measurements or change any metric/verdict. */
    CHECK(case_init(&c1, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c1.full_ref.data, target, IMG_BYTES);
    (void)snprintf(c1.manifest.source_frames, sizeof(c1.manifest.source_frames), "temp_code=999C");
    (void)snprintf(c1.manifest.exposure_group, sizeof(c1.manifest.exposure_group), "temperature_codes_only_trace");
    (void)snprintf(c1.manifest.arm_a_config, sizeof(c1.manifest.arm_a_config), "sensor_temp=25C_trace_only");
    (void)snprintf(c1.manifest.arm_b_config, sizeof(c1.manifest.arm_b_config), "sensor_temp=85C_trace_only");
    build_positive_sequence(&c1, target, 4u, 0u);
    CHECK(run_case(&c1, &r1, &err) == ISP_EVAL_OK);
    CHECK(r1.verdict == ISP_EVAL_VERDICT_IMPROVED);
    for (i = 0u; i < r0.metric_count && i < r1.metric_count; ++i) {
        CHECK(r0.metrics[i].valid == r1.metrics[i].valid);
        if (r0.metrics[i].valid && r1.metrics[i].valid) {
            CHECK_NEAR(r0.metrics[i].a_value, r1.metrics[i].a_value, 1e-12);
            CHECK_NEAR(r0.metrics[i].b_value, r1.metrics[i].b_value, 1e-12);
        }
    }
    free(target);
    case_free(&c0);
    case_free(&c1);
}

/* ---------------------------------------------------------------------- */
/* Reference and ROI error tests                                           */
/* ---------------------------------------------------------------------- */

static void test_reference_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);

    /* Missing reference. */
    c.manifest.refs[ISP_EVAL_REF_FULL_COLOR].present = false;
    c.has_full = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_reference:full_color");
    case_free(&c);

    /* Invalid reference. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.manifest.refs[ISP_EVAL_REF_FULL_COLOR].valid = false;
    (void)snprintf(c.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason,
                   sizeof(c.manifest.refs[ISP_EVAL_REF_FULL_COLOR].invalid_reason), "bad_target");
    c.has_full = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "invalid_reference:full_color:bad_target");
    case_free(&c);

    /* Present+valid but not opened. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.has_full = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_not_opened:full_color");
    case_free(&c);

    /* Wrong reference format (NV12). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    src_free(&c.full_ref);
    CHECK(src_init_nv12(&c.full_ref, T_W, T_H, 1u, T_W, T_W, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601));
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_format_invalid:full_color");
    case_free(&c);

    /* Reference with frames != 1. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    src_free(&c.full_ref);
    CHECK(src_init_rgb(&c.full_ref, T_W, T_H, 2u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_sequence_invalid:full_color");
    case_free(&c);

    /* Reference dimension mismatch. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    src_free(&c.full_ref);
    CHECK(src_init_rgb(&c.full_ref, 8u, 8u, 1u));
    memset(c.full_ref.data, 128, (size_t)8u * 8u * 3u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_dimension_mismatch:full_color");
    case_free(&c);

    /* Flat constant reference (degenerate). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memset(c.full_ref.data, 128, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "degenerate_reference:full_color:flat_target");
    case_free(&c);

    /* Clipped reference: channel range >= 2 but mean luma >= 253. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memset(c.full_ref.data, 252, IMG_BYTES);
    {
        uint32_t y;
        uint32_t x;
        for (y = 0u; y < 8u; ++y) {
            for (x = 0u; x < 8u; ++x) {
                uint8_t v = ((x % 2u) == 0u) ? 252u : 255u;
                uint8_t *p = c.full_ref.data + ((size_t)y * (size_t)T_W + (size_t)x) * 3u;
                p[0] = v;
                p[1] = v;
                p[2] = v;
            }
        }
    }
    build_positive_sequence(&c, target, 4u, 0u);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "degenerate_reference:full_color:clipped_target");
    c.has_full = true;
    /* Restore valid reference for reuse before reset/next failure tests. */
    memcpy(c.full_ref.data, target, IMG_BYTES);
    /* Reference reset failure. */
    c.full_ref.fail_reset = true;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_reset_failed:full_color");
    c.full_ref.fail_reset = false;
    /* Reference next failure. */
    c.full_ref.fail_next_at = true;
    c.full_ref.fail_next_index = 0u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_read_failed:full_color:mem_next_failure");
    case_free(&c);

    /* Truncated source (declared 4 frames, only 2 readable). */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.a.actual_frames = 2u;
    c.b.actual_frames = 2u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "source_eof_before_expected_frame");
    case_free(&c);

    free(target);
}

static void test_roi_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);

    /* Missing scene_target (other primary keeps pair_reader_open passing). */
    c.manifest.roi_count = 0u;
    add_roi(&c.manifest, "other_primary", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&c.manifest, "color_guard", 8u, 0u, 8u, 8u, ISP_EVAL_ROI_GUARD);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_roi:scene_target");
    case_free(&c);

    /* scene_target wrong role. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.manifest.rois[0].role = ISP_EVAL_ROI_GUARD;
    add_roi(&c.manifest, "other_primary", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_PRIMARY);
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "roi_role_invalid:scene_target");
    case_free(&c);

    /* Missing color_guard. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.manifest.roi_count = 1u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_roi:color_guard");
    case_free(&c);

    /* color_guard wrong role. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.manifest.rois[1].role = ISP_EVAL_ROI_PRIMARY;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "roi_role_invalid:color_guard");
    case_free(&c);

    free(target);
}

/* ---------------------------------------------------------------------- */
/* Stream / bad frame / API tests                                          */
/* ---------------------------------------------------------------------- */

static void test_stream_and_api_errors(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    isp_eval_eval_input in;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);

    /* Bad scoring frame view dimensions. */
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
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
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
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.a.fail_next_at = true;
    c.a.fail_next_index = 1u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "mem_next_failure");
    case_free(&c);

    /* A/B mismatch. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.b.info.frame_count = 5u;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "ab_mismatch: frame_count");
    case_free(&c);

    /* Switch not confirmed. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
    c.manifest.switch_confirmed = false;
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "switch_not_confirmed");
    case_free(&c);

    /* Non-NV12 arms. */
    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    memcpy(c.full_ref.data, target, IMG_BYTES);
    build_positive_sequence(&c, target, 4u, 0u);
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
    CHECK(isp_eval_eval_temperature_compensation(&in, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_eval_temperature_compensation(NULL, &res, &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(&res, 0, sizeof(res));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_eval_temperature_compensation(&in, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "missing_manifest");

    free(target);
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
    uint8_t *target;
    uint32_t f;

    if (!case_init(c, 4u, 0u, 0u, 4u, stride_a_y, stride_a_uv, stride_b_y, stride_b_uv)) {
        return false;
    }
    c->manifest.roi_count = 0u;
    add_roi(&c->manifest, "scene_target", 0u, 4u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&c->manifest, "color_guard", 8u, 4u, 8u, 8u, ISP_EVAL_ROI_GUARD);
    if (extra_roi) {
        add_roi(&c->manifest, "ignored_primary", 0u, 0u, 16u, 12u, ISP_EVAL_ROI_PRIMARY);
        add_roi(&c->manifest, "ignored_guard", 0u, 0u, 4u, 4u, ISP_EVAL_ROI_GUARD);
    }
    target = (uint8_t *)malloc(IMG_BYTES);
    if (target == NULL) {
        return false;
    }
    make_target_image(target, &c->manifest.rois[0], &c->manifest.rois[1]);
    memcpy(c->full_ref.data, target, IMG_BYTES);
    for (f = 0u; f < 4u; ++f) {
        if (f < 2u) {
            encode_target_plain(&c->a, f, target);
        } else {
            encode_target_rect_adjust(&c->a, f, target, &c->manifest.rois[0], &c->manifest.rois[1], 15, 2, -12);
        }
        encode_target_plain(&c->b, f, target);
    }
    free(target);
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

    for (frame = 0u; frame < 4u && padding_intact; ++frame) {
        uint8_t *base = padded.a.data + (size_t)frame * padded.a.frame_bytes;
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

static void test_boundary_1x1_guard(void)
{
    t_case c;
    isp_eval_module_result res;
    isp_eval_error err;
    uint8_t *target;
    uint8_t *img;
    uint32_t f;
    const isp_eval_metric_result *m;

    CHECK(case_init(&c, 4u, 0u, 0u, 4u, 0u, 0u, 0u, 0u));
    c.manifest.roi_count = 0u;
    add_roi(&c.manifest, "scene_target", 0u, 0u, 8u, 8u, ISP_EVAL_ROI_PRIMARY);
    add_roi(&c.manifest, "color_guard", 15u, 11u, 1u, 1u, ISP_EVAL_ROI_GUARD);
    target = (uint8_t *)malloc(IMG_BYTES);
    CHECK(target != NULL);
    if (target == NULL) {
        case_free(&c);
        return;
    }
    make_target_image(target, &c.manifest.rois[0], &c.manifest.rois[1]);
    /* Keep the 1x1 bottom-right guard pixel neutral gray so NV12 chroma
     * subsampling with the gray neighbours stays exact. */
    {
        uint8_t *p = target + ((size_t)11u * (size_t)T_W + (size_t)15u) * 3u;
        p[0] = 140u;
        p[1] = 140u;
        p[2] = 140u;
    }
    memcpy(c.full_ref.data, target, IMG_BYTES);
    img = (uint8_t *)malloc(IMG_BYTES);
    CHECK(img != NULL);
    for (f = 0u; f < 4u; ++f) {
        encode_target_plain(&c.b, f, target);
        memcpy(img, target, IMG_BYTES);
        if (f >= 2u) {
            adjust_rect(img, c.manifest.rois[0].x, c.manifest.rois[0].y, c.manifest.rois[0].width,
                        c.manifest.rois[0].height, 15, 2, -12);
            /* Full 2x2 chroma block around the 1x1 guard pixel gets the drift. */
            adjust_rect(img, 14u, 10u, 2u, 2u, 15, 2, -12);
        }
        encode_nv12(&c.a, f, img);
    }
    /* Original fixture has A cold frame 0 pixel-identical to target:
     * conservative self-reference check must return unverified. */
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK_STR_CONTAINS(res.verdict_reason, "reference_equals_input:full_color:frame=0");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    {
        size_t mi;
        for (mi = 0u; mi < res.metric_count; ++mi) {
            CHECK(!res.metrics[mi].valid);
        }
    }
    /* Rebuild improved case with independent target: cold frames carry a
     * meaningful but smaller primary-scene offset (+6/0/-4); hot frames keep
     * the larger drift; B matches target; guard 1x1 remains clean. */
    for (f = 0u; f < 4u; ++f) {
        memcpy(img, target, IMG_BYTES);
        if (f < 2u) {
            adjust_rect(img, c.manifest.rois[0].x, c.manifest.rois[0].y, c.manifest.rois[0].width,
                        c.manifest.rois[0].height, 6, 0, -4);
        } else {
            adjust_rect(img, c.manifest.rois[0].x, c.manifest.rois[0].y, c.manifest.rois[0].width,
                        c.manifest.rois[0].height, 15, 2, -12);
            adjust_rect(img, 14u, 10u, 2u, 2u, 15, 2, -12);
        }
        encode_nv12(&c.a, f, img);
    }
    CHECK(run_case(&c, &res, &err) == ISP_EVAL_OK);
    CHECK(res.verdict == ISP_EVAL_VERDICT_IMPROVED);
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_CLEAN);
    m = find_metric(&res, "color_guard_detail_gradient");
    CHECK(m != NULL);
    if (m != NULL) {
        CHECK(m->valid);
        CHECK_NEAR(m->a_value, 0.0, 1e-12);
        CHECK_NEAR(m->b_value, 0.0, 1e-12);
    }
    free(img);
    free(target);
    case_free(&c);
}

int main(void)
{
    test_positive_improved();
    test_no_change_identical();
    test_worse_regression();
    test_guard_cost_cases();
    test_conflicting_target_metrics();
    test_scene_not_triggered_no_drift();
    test_insufficient_frames_and_minimum();
    test_floor_split_odd_frames();
    test_warmup_skipped();
    test_trace_metadata_ignored();
    test_reference_errors();
    test_roi_errors();
    test_stream_and_api_errors();
    test_boundary_strides_and_extra_roi();
    test_boundary_1x1_guard();

    if (g_failures != 0) {
        fprintf(stderr, "temperature_compensation test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("temperature_compensation test: %d checks passed\n", g_checks);
    return 0;
}
