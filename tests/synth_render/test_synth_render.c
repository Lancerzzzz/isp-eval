/*
 * Self-contained tests for the v0.4 target-referenced synthetic self-check
 * generator isp_eval_synth_render.
 *
 * These tests do NOT depend on isp_eval_io, isp_eval_core or any evaluator.
 * They:
 *  - generate the full 27-case set twice and require byte-for-byte replay
 *  - strictly parse every generated schema-1 manifest like an independent
 *    manifest reader (unknown keys, duplicates, required keys, relative paths,
 *    exact geometry/ROI/roles, provenance, target references, marker/comments)
 *  - verify exact NV12/PPM file sizes and independently recomputed per-case
 *    pixel metrics with fixed expectations (no evaluator thresholds involved)
 *  - verify target references are analytic, non-degenerate and identical across
 *    variants (independent of the arm outputs), and never copied from A/B
 *  - verify ROI geometry (even bounds, area, non-overlap), unclipped pixels,
 *    no-change A/B byte equality, changed-pixel masks (side-effect degradation
 *    only inside guard), temporal dark/bright and cold->hot progression,
 *    flicker_guard static vs flickering, and warmup frame handling
 *  - verify the generator refuses to overwrite foreign user data
 *  - support --verify <dir> for the CTest CLI round-trip test
 */

#include "synth_render.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_RMDIR(p) _rmdir(p)
#else
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0755)
#define TEST_RMDIR(p) rmdir(p)
#endif

#define TEST_MAX_PATH 512
#define TEST_MAX_FILES 160
#define CASE_W 96u
#define CASE_H 64u
#define Y_BYTES ((size_t)CASE_W * (size_t)CASE_H)
#define FRAME_BYTES (Y_BYTES * 3u / 2u)
#define EXPECTED_CASE_COUNT 27u
#define EXPECTED_FILE_COUNT 111u
#define EXPECTED_MANIFEST_BYTES 36166LL
#define EXPECTED_MEDIA_BYTES 1492992LL
#define EXPECTED_REF_BYTES 553350LL
#define EXPECTED_TOTAL_BYTES 2082508LL
#define T_MAX_ROIS 8u
#define T_MAX_REFS 4u

static int g_checks = 0;
static int g_failures = 0;
static int g_print_keys = 0;

static void check_impl(int ok, const char *file, int line, const char *fmt, ...)
{
    ++g_checks;
    if (!ok) {
        va_list args;
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s:%d: ", file, line);
        va_start(args, fmt);
        (void)vfprintf(stderr, fmt, args);
        va_end(args);
        (void)fprintf(stderr, "\n");
    }
}

#define CHECK(cond, ...) check_impl((cond) ? 1 : 0, __FILE__, __LINE__, __VA_ARGS__)

/* ------------------------------------------------------------------------- */
/* Small numeric helpers (no libm dependency)                                */
/* ------------------------------------------------------------------------- */

static double dabs(double v)
{
    return v < 0.0 ? -v : v;
}

static double sqrt_approx(double v)
{
    double x;
    int i;

    if (v <= 0.0) {
        return 0.0;
    }
    x = v > 1.0 ? v : 1.0;
    for (i = 0; i < 40; ++i) {
        x = 0.5 * (x + v / x);
    }
    return x;
}

static int iabs(int v)
{
    return v < 0 ? -v : v;
}

/* ------------------------------------------------------------------------- */
/* Expected frozen case registry                                             */
/* ------------------------------------------------------------------------- */

enum {
    K_COLOR_TO_GRAY = 0,
    K_HSV,
    K_SATURATION,
    K_CONTRAST_BRIGHTNESS,
    K_GAMMA,
    K_ADAPTIVE_GAMMA,
    K_COLOR_TRANSFORM,
    K_DEHAZE,
    K_TEMPERATURE_COMPENSATION
};

typedef struct expected_roi {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    const char *role;
} expected_roi;

typedef struct expected_ref {
    const char *kind;
    const char *path;
    int is_chart;
    uint32_t cols;
    uint32_t rows;
    uint32_t inset;
} expected_ref;

typedef struct expected_case {
    const char *id;
    const char *module;
    const char *variant_label;
    const char *expected_verdict;
    uint32_t frames;
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    const expected_roi *rois;
    size_t roi_count;
    const expected_ref *refs;
    size_t ref_count;
    int kind;
} expected_case;

static const expected_roi k_rois_color_to_gray[2] = {
    {"color_bars", 8u, 8u, 48u, 48u, "primary"},
    {"gray_steps", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_hsv[2] = {
    {"color_chart", 0u, 0u, 96u, 48u, "primary"},
    {"neutral_guard", 0u, 48u, 96u, 16u, "guard"},
};

static const expected_roi k_rois_saturation[2] = {
    {"color_patches", 0u, 0u, 96u, 48u, "primary"},
    {"neutral_guard", 0u, 48u, 96u, 16u, "guard"},
};

static const expected_roi k_rois_contrast_brightness[2] = {
    {"tone_steps", 8u, 8u, 48u, 48u, "primary"},
    {"detail_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_gamma[2] = {
    {"gray_ramp", 8u, 8u, 48u, 48u, "primary"},
    {"color_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_adaptive_gamma[2] = {
    {"scene_target", 0u, 0u, 64u, 64u, "primary"},
    {"flicker_guard", 64u, 0u, 32u, 64u, "guard"},
};

static const expected_roi k_rois_color_transform[2] = {
    {"color_bars", 8u, 8u, 48u, 48u, "primary"},
    {"range_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_dehaze[2] = {
    {"haze_region", 8u, 8u, 48u, 48u, "primary"},
    {"detail_guard", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_temperature_compensation[2] = {
    {"scene_target", 0u, 0u, 64u, 64u, "primary"},
    {"color_guard", 64u, 0u, 32u, 64u, "guard"},
};

static const expected_ref k_refs_full_color[1] = {
    {"full_color", "media/full_color_ref.ppm", 0, 0u, 0u, 0u},
};

static const expected_ref k_refs_color_chart[1] = {
    {"color_chart", "media/color_chart_ref.ppm", 1, 4u, 4u, 3u},
};

static const expected_ref k_refs_adaptive[2] = {
    {"dark", "media/dark_ref.ppm", 0, 0u, 0u, 0u},
    {"bright", "media/bright_ref.ppm", 0, 0u, 0u, 0u},
};

#define EC(id, mod, var, verdict, frames, start, count, warmup, rois, nrois, refs, nrefs, kind_) \
    {id, mod, var, verdict, frames, start, count, warmup, rois, nrois, refs, nrefs, kind_}

static const expected_case g_expected[EXPECTED_CASE_COUNT] = {
    EC("synthetic_color_to_gray", "color_to_gray", "positive", "improved", 1u, 0u, 1u, 0u,
       k_rois_color_to_gray, 2u, k_refs_full_color, 1u, K_COLOR_TO_GRAY),
    EC("synthetic_color_to_gray_sidefx", "color_to_gray", "side_effect_counterexample", "improved_with_cost", 1u,
       0u, 1u, 0u, k_rois_color_to_gray, 2u, k_refs_full_color, 1u, K_COLOR_TO_GRAY),
    EC("synthetic_color_to_gray_nochange", "color_to_gray", "nochange_counterexample",
       "no_significant_change", 1u, 0u, 1u, 0u, k_rois_color_to_gray, 2u, k_refs_full_color, 1u,
       K_COLOR_TO_GRAY),
    EC("synthetic_hsv", "hsv", "positive", "improved", 1u, 0u, 1u, 0u, k_rois_hsv, 2u,
       k_refs_color_chart, 1u, K_HSV),
    EC("synthetic_hsv_sidefx", "hsv", "side_effect_counterexample", "improved_with_cost", 1u, 0u, 1u, 0u,
       k_rois_hsv, 2u, k_refs_color_chart, 1u, K_HSV),
    EC("synthetic_hsv_nochange", "hsv", "nochange_counterexample", "no_significant_change", 1u, 0u, 1u, 0u,
       k_rois_hsv, 2u, k_refs_color_chart, 1u, K_HSV),
    EC("synthetic_saturation", "saturation", "positive", "improved", 1u, 0u, 1u, 0u,
       k_rois_saturation, 2u, k_refs_color_chart, 1u, K_SATURATION),
    EC("synthetic_saturation_sidefx", "saturation", "side_effect_counterexample", "improved_with_cost", 1u,
       0u, 1u, 0u, k_rois_saturation, 2u, k_refs_color_chart, 1u, K_SATURATION),
    EC("synthetic_saturation_nochange", "saturation", "nochange_counterexample", "no_significant_change",
       1u, 0u, 1u, 0u, k_rois_saturation, 2u, k_refs_color_chart, 1u, K_SATURATION),
    EC("synthetic_contrast_brightness", "contrast_brightness", "positive", "improved", 1u, 0u, 1u, 0u,
       k_rois_contrast_brightness, 2u, k_refs_full_color, 1u, K_CONTRAST_BRIGHTNESS),
    EC("synthetic_contrast_brightness_sidefx", "contrast_brightness", "side_effect_counterexample",
       "improved_with_cost", 1u, 0u, 1u, 0u, k_rois_contrast_brightness, 2u, k_refs_full_color, 1u,
       K_CONTRAST_BRIGHTNESS),
    EC("synthetic_contrast_brightness_nochange", "contrast_brightness", "nochange_counterexample",
       "no_significant_change", 1u, 0u, 1u, 0u, k_rois_contrast_brightness, 2u, k_refs_full_color, 1u,
       K_CONTRAST_BRIGHTNESS),
    EC("synthetic_gamma", "gamma", "positive", "improved", 1u, 0u, 1u, 0u, k_rois_gamma, 2u,
       k_refs_full_color, 1u, K_GAMMA),
    EC("synthetic_gamma_sidefx", "gamma", "side_effect_counterexample", "improved_with_cost", 1u, 0u, 1u, 0u,
       k_rois_gamma, 2u, k_refs_full_color, 1u, K_GAMMA),
    EC("synthetic_gamma_nochange", "gamma", "nochange_counterexample", "no_significant_change", 1u, 0u, 1u,
       0u, k_rois_gamma, 2u, k_refs_full_color, 1u, K_GAMMA),
    EC("synthetic_adaptive_gamma", "adaptive_gamma", "positive", "improved", 10u, 2u, 8u, 2u,
       k_rois_adaptive_gamma, 2u, k_refs_adaptive, 2u, K_ADAPTIVE_GAMMA),
    EC("synthetic_adaptive_gamma_sidefx", "adaptive_gamma", "side_effect_counterexample",
       "improved_with_cost", 10u, 2u, 8u, 2u, k_rois_adaptive_gamma, 2u, k_refs_adaptive, 2u,
       K_ADAPTIVE_GAMMA),
    EC("synthetic_adaptive_gamma_nochange", "adaptive_gamma", "nochange_counterexample",
       "no_significant_change", 10u, 2u, 8u, 2u, k_rois_adaptive_gamma, 2u, k_refs_adaptive, 2u,
       K_ADAPTIVE_GAMMA),
    EC("synthetic_color_transform", "color_transform", "positive", "improved", 1u, 0u, 1u, 0u,
       k_rois_color_transform, 2u, k_refs_full_color, 1u, K_COLOR_TRANSFORM),
    EC("synthetic_color_transform_sidefx", "color_transform", "side_effect_counterexample",
       "improved_with_cost", 1u, 0u, 1u, 0u, k_rois_color_transform, 2u, k_refs_full_color, 1u,
       K_COLOR_TRANSFORM),
    EC("synthetic_color_transform_nochange", "color_transform", "nochange_counterexample",
       "no_significant_change", 1u, 0u, 1u, 0u, k_rois_color_transform, 2u, k_refs_full_color, 1u,
       K_COLOR_TRANSFORM),
    EC("synthetic_dehaze", "dehaze", "positive", "improved", 1u, 0u, 1u, 0u, k_rois_dehaze, 2u,
       k_refs_full_color, 1u, K_DEHAZE),
    EC("synthetic_dehaze_sidefx", "dehaze", "side_effect_counterexample", "improved_with_cost", 1u, 0u,
       1u, 0u, k_rois_dehaze, 2u, k_refs_full_color, 1u, K_DEHAZE),
    EC("synthetic_dehaze_nochange", "dehaze", "nochange_counterexample", "no_significant_change", 1u, 0u,
       1u, 0u, k_rois_dehaze, 2u, k_refs_full_color, 1u, K_DEHAZE),
    EC("synthetic_temperature_compensation", "temperature_compensation", "positive", "improved", 10u,
       2u, 8u, 2u, k_rois_temperature_compensation, 2u, k_refs_full_color, 1u,
       K_TEMPERATURE_COMPENSATION),
    EC("synthetic_temperature_compensation_sidefx", "temperature_compensation",
       "side_effect_counterexample", "improved_with_cost", 10u, 2u, 8u, 2u,
       k_rois_temperature_compensation, 2u, k_refs_full_color, 1u, K_TEMPERATURE_COMPENSATION),
    EC("synthetic_temperature_compensation_nochange", "temperature_compensation",
       "nochange_counterexample", "no_significant_change", 10u, 2u, 8u, 2u,
       k_rois_temperature_compensation, 2u, k_refs_full_color, 1u, K_TEMPERATURE_COMPENSATION),
};

#undef EC

static int case_is_positive(const expected_case *ec)
{
    return strcmp(ec->variant_label, "positive") == 0;
}

static int case_is_nochange(const expected_case *ec)
{
    return strcmp(ec->variant_label, "nochange_counterexample") == 0;
}

static int case_is_sidefx(const expected_case *ec)
{
    return strcmp(ec->variant_label, "side_effect_counterexample") == 0;
}

static int case_is_temporal(const expected_case *ec)
{
    return ec->kind == K_ADAPTIVE_GAMMA || ec->kind == K_TEMPERATURE_COMPENSATION;
}

/* ------------------------------------------------------------------------- */
/* Filesystem and byte helpers                                               */
/* ------------------------------------------------------------------------- */

static int join_path(char *dst, size_t cap, const char *a, const char *b)
{
    size_t la = strlen(a);
    const char *sep = (la > 0 && a[la - 1] != '/' && a[la - 1] != '\\') ? "/" : "";
    int n = snprintf(dst, cap, "%s%s%s", a, sep, b);
    return n > 0 && (size_t)n < cap;
}

static int path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_regular_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int make_dir_simple(const char *path)
{
    struct stat st;
    if (TEST_MKDIR(path) == 0) {
        return 1;
    }
    if (errno == EEXIST && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 1;
    }
    return 0;
}

static int make_dir_tree(const char *path)
{
    char tmp[TEST_MAX_PATH];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        return 0;
    }
    memcpy(tmp, path, len + 1u);
    for (i = 1; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (tmp[i - 1] == ':' || tmp[i - 1] == '/' || tmp[i - 1] == '\\') {
                continue;
            }
            tmp[i] = '\0';
            if (!make_dir_simple(tmp)) {
                return 0;
            }
            tmp[i] = saved;
        }
    }
    return make_dir_simple(tmp);
}

static int write_text_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    size_t len = strlen(text);
    int ok;
    if (file == NULL) {
        return 0;
    }
    ok = fwrite(text, 1, len, file) == len;
    if (fclose(file) != 0) {
        ok = 0;
    }
    return ok;
}

static uint8_t *read_whole_file(const char *path, size_t *size_out)
{
    FILE *file = fopen(path, "rb");
    long sz;
    uint8_t *buf;

    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        (void)fclose(file);
        return NULL;
    }
    sz = ftell(file);
    if (sz < 0) {
        (void)fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        (void)fclose(file);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)sz + 1u);
    if (buf == NULL) {
        (void)fclose(file);
        return NULL;
    }
    if (fread(buf, 1, (size_t)sz, file) != (size_t)sz) {
        free(buf);
        (void)fclose(file);
        return NULL;
    }
    (void)fclose(file);
    buf[sz] = 0;
    *size_out = (size_t)sz;
    return buf;
}

static int files_equal(const char *pa, const char *pb)
{
    size_t sa = 0;
    size_t sb = 0;
    uint8_t *ba = read_whole_file(pa, &sa);
    uint8_t *bb = read_whole_file(pb, &sb);
    int eq = 0;
    if (ba != NULL && bb != NULL && sa == sb && memcmp(ba, bb, sa) == 0) {
        eq = 1;
    }
    free(ba);
    free(bb);
    return eq;
}

static int remove_tree(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return errno == ENOENT;
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(path);
        struct dirent *entry;
        if (dir == NULL) {
            return 0;
        }
        while ((entry = readdir(dir)) != NULL) {
            char child[TEST_MAX_PATH];
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            if (!join_path(child, sizeof(child), path, entry->d_name)) {
                closedir(dir);
                return 0;
            }
            if (!remove_tree(child)) {
                closedir(dir);
                return 0;
            }
        }
        closedir(dir);
        if (TEST_RMDIR(path) != 0) {
            return 0;
        }
        return 1;
    }
    return remove(path) == 0;
}

typedef struct scan_ctx {
    char paths[TEST_MAX_FILES][TEST_MAX_PATH];
    long sizes[TEST_MAX_FILES];
    size_t count;
    int overflow;
    int failed;
} scan_ctx;

static int cmp_strings(const void *a, const void *b)
{
    const char *sa = (const char *)a;
    const char *sb = (const char *)b;
    return strcmp(sa, sb);
}

static void scan_tree_rec(const char *root, const char *rel, scan_ctx *ctx)
{
    char dir_path[TEST_MAX_PATH];
    DIR *dir;
    struct dirent *entry;
    char names[256][256];
    size_t n = 0;
    size_t i;

    if (!join_path(dir_path, sizeof(dir_path), root, rel[0] ? rel : ".")) {
        ctx->failed = 1;
        return;
    }
    dir = opendir(dir_path);
    if (dir == NULL) {
        ctx->failed = 1;
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (n >= 256) {
            ctx->failed = 1;
            break;
        }
        (void)snprintf(names[n], sizeof(names[n]), "%s", entry->d_name);
        ++n;
    }
    closedir(dir);
    qsort(names, n, sizeof(names[0]), cmp_strings);
    for (i = 0; i < n; ++i) {
        char child_rel[TEST_MAX_PATH];
        char child_full[TEST_MAX_PATH];
        struct stat st;
        if (rel[0]) {
            (void)snprintf(child_rel, sizeof(child_rel), "%s/%s", rel, names[i]);
        } else {
            (void)snprintf(child_rel, sizeof(child_rel), "%s", names[i]);
        }
        if (!join_path(child_full, sizeof(child_full), root, child_rel) || stat(child_full, &st) != 0) {
            ctx->failed = 1;
            return;
        }
        if (S_ISDIR(st.st_mode)) {
            scan_tree_rec(root, child_rel, ctx);
        } else if (S_ISREG(st.st_mode)) {
            if (ctx->count >= TEST_MAX_FILES) {
                ctx->overflow = 1;
                return;
            }
            (void)snprintf(ctx->paths[ctx->count], sizeof(ctx->paths[ctx->count]), "%s", child_rel);
            ctx->sizes[ctx->count] = (long)st.st_size;
            ++ctx->count;
        }
    }
}

static int scan_tree(const char *root, scan_ctx *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    scan_tree_rec(root, "", ctx);
    return !ctx->failed && !ctx->overflow;
}

static int compare_scans(const scan_ctx *a, const char *root_a, const scan_ctx *b, const char *root_b)
{
    size_t i;
    if (a->count != b->count) {
        return 0;
    }
    for (i = 0; i < a->count; ++i) {
        char pa[TEST_MAX_PATH];
        char pb[TEST_MAX_PATH];
        if (strcmp(a->paths[i], b->paths[i]) != 0 || a->sizes[i] != b->sizes[i]) {
            return 0;
        }
        if (!join_path(pa, sizeof(pa), root_a, a->paths[i]) || !join_path(pb, sizeof(pb), root_b, b->paths[i])) {
            return 0;
        }
        if (!files_equal(pa, pb)) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Strict independent schema-1 manifest parser                               */
/* ------------------------------------------------------------------------- */

typedef struct t_roi {
    char name[64];
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    char role[16];
    unsigned mask;
} t_roi;

typedef struct t_src {
    char path[1024];
    char format[16];
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t stride_y;
    uint32_t stride_uv;
    char range[16];
    char matrix[16];
    unsigned mask;
} t_src;

typedef struct t_ref {
    int present;
    char kind[32];
    char valid[8];
    char path[1024];
    char format[16];
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
    unsigned mask;
} t_ref;

typedef struct t_manifest {
    char marker_line[256];
    char variant_line[64];
    char expected_line[64];
    int schema;
    char provenance[32];
    char case_id[64];
    char module[64];
    char scene[64];
    char source_id[128];
    char source_frames[128];
    char exposure_group[128];
    char arm_a_config[256];
    char arm_b_config[256];
    char switch_confirmed[16];
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;
    char description[256];
    t_src arm_a;
    t_src arm_b;
    t_ref refs[6];
    size_t ref_count;
    t_roi rois[16];
    size_t roi_count;
    unsigned manifest_mask;
    unsigned case_mask;
} t_manifest;

typedef enum sec_kind {
    SEC_NONE = 0,
    SEC_MANIFEST,
    SEC_CASE,
    SEC_ARM_A,
    SEC_ARM_B,
    SEC_REF,
    SEC_ROI
} sec_kind;

static char *trim_ws(char *s)
{
    size_t len;
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' ||
                       s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static int text_has_control(const char *s)
{
    for (; *s != '\0'; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20u || c == 0x7fu) {
            return 1;
        }
    }
    return 0;
}

static int name_is_safe(const char *s)
{
    size_t i;
    size_t len = strlen(s);
    if (len == 0 || len > 63u) {
        return 0;
    }
    for (i = 0; i < len; ++i) {
        char c = s[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                 c == '-';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

static int copy_text(char *dst, size_t cap, size_t schema_max, const char *val, const char *field, char *err,
                     size_t err_size)
{
    size_t len = strlen(val);
    if (len == 0 || len >= cap || len > schema_max) {
        (void)snprintf(err, err_size, "field '%s' length invalid (%u, max %u)", field, (unsigned)len,
                       (unsigned)schema_max);
        return -1;
    }
    if (text_has_control(val)) {
        (void)snprintf(err, err_size, "field '%s' contains control characters", field);
        return -1;
    }
    memcpy(dst, val, len + 1u);
    return 0;
}

static int parse_u32_value(const char *s, uint32_t *out)
{
    uint64_t v = 0;
    const char *p = s;
    if (*p == '\0') {
        return 0;
    }
    for (; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
        v = v * 10u + (uint64_t)(*p - '0');
        if (v > 4294967295u) {
            return 0;
        }
    }
    *out = (uint32_t)v;
    return 1;
}

static int set_mask_str(char *dst, size_t cap, size_t schema_max, unsigned *mask, unsigned bit, const char *val,
                        const char *field, char *err, size_t err_size)
{
    if ((*mask & bit) != 0u) {
        (void)snprintf(err, err_size, "duplicate key '%s'", field);
        return -1;
    }
    if (copy_text(dst, cap, schema_max, val, field, err, err_size) != 0) {
        return -1;
    }
    *mask |= bit;
    return 0;
}

static int set_mask_u32(uint32_t *dst, unsigned *mask, unsigned bit, const char *val, const char *field, char *err,
                        size_t err_size)
{
    uint32_t v = 0;
    if ((*mask & bit) != 0u) {
        (void)snprintf(err, err_size, "duplicate key '%s'", field);
        return -1;
    }
    if (!parse_u32_value(val, &v)) {
        (void)snprintf(err, err_size, "invalid u32 for key '%s': '%s'", field, val);
        return -1;
    }
    *dst = v;
    *mask |= bit;
    return 0;
}

static int parse_arm_key(t_src *s, const char *key, const char *val, const char *where, char *err, size_t err_size)
{
    if (strcmp(key, "path") == 0) {
        return set_mask_str(s->path, sizeof(s->path), 1023u, &s->mask, 1u << 0, val, key, err, err_size);
    }
    if (strcmp(key, "format") == 0) {
        return set_mask_str(s->format, sizeof(s->format), 15u, &s->mask, 1u << 1, val, key, err, err_size);
    }
    if (strcmp(key, "width") == 0) {
        return set_mask_u32(&s->width, &s->mask, 1u << 2, val, key, err, err_size);
    }
    if (strcmp(key, "height") == 0) {
        return set_mask_u32(&s->height, &s->mask, 1u << 3, val, key, err, err_size);
    }
    if (strcmp(key, "frames") == 0) {
        return set_mask_u32(&s->frames, &s->mask, 1u << 4, val, key, err, err_size);
    }
    if (strcmp(key, "stride_y") == 0) {
        return set_mask_u32(&s->stride_y, &s->mask, 1u << 5, val, key, err, err_size);
    }
    if (strcmp(key, "stride_uv") == 0) {
        return set_mask_u32(&s->stride_uv, &s->mask, 1u << 6, val, key, err, err_size);
    }
    if (strcmp(key, "range") == 0) {
        return set_mask_str(s->range, sizeof(s->range), 15u, &s->mask, 1u << 7, val, key, err, err_size);
    }
    if (strcmp(key, "matrix") == 0) {
        return set_mask_str(s->matrix, sizeof(s->matrix), 15u, &s->mask, 1u << 8, val, key, err, err_size);
    }
    (void)snprintf(err, err_size, "unknown key '%s' in [%s]", key, where);
    return -1;
}

static int parse_ref_key(t_ref *r, const char *key, const char *val, char *err, size_t err_size)
{
    if (strcmp(key, "valid") == 0) {
        return set_mask_str(r->valid, sizeof(r->valid), 7u, &r->mask, 1u << 0, val, key, err, err_size);
    }
    if (strcmp(key, "path") == 0) {
        return set_mask_str(r->path, sizeof(r->path), 1023u, &r->mask, 1u << 1, val, key, err, err_size);
    }
    if (strcmp(key, "format") == 0) {
        return set_mask_str(r->format, sizeof(r->format), 15u, &r->mask, 1u << 2, val, key, err, err_size);
    }
    if (strcmp(key, "width") == 0) {
        return set_mask_u32(&r->width, &r->mask, 1u << 3, val, key, err, err_size);
    }
    if (strcmp(key, "height") == 0) {
        return set_mask_u32(&r->height, &r->mask, 1u << 4, val, key, err, err_size);
    }
    if (strcmp(key, "frames") == 0) {
        return set_mask_u32(&r->frames, &r->mask, 1u << 5, val, key, err, err_size);
    }
    if (strcmp(key, "chart_cols") == 0) {
        return set_mask_u32(&r->chart_cols, &r->mask, 1u << 6, val, key, err, err_size);
    }
    if (strcmp(key, "chart_rows") == 0) {
        return set_mask_u32(&r->chart_rows, &r->mask, 1u << 7, val, key, err, err_size);
    }
    if (strcmp(key, "chart_inset") == 0) {
        return set_mask_u32(&r->chart_inset, &r->mask, 1u << 8, val, key, err, err_size);
    }
    (void)snprintf(err, err_size, "unknown key '%s' in [ref.%s]", key, r->kind);
    return -1;
}

static int parse_roi_key(t_roi *roi, const char *key, const char *val, char *err, size_t err_size)
{
    if (strcmp(key, "x") == 0) {
        return set_mask_u32(&roi->x, &roi->mask, 1u << 0, val, key, err, err_size);
    }
    if (strcmp(key, "y") == 0) {
        return set_mask_u32(&roi->y, &roi->mask, 1u << 1, val, key, err, err_size);
    }
    if (strcmp(key, "width") == 0) {
        return set_mask_u32(&roi->width, &roi->mask, 1u << 2, val, key, err, err_size);
    }
    if (strcmp(key, "height") == 0) {
        return set_mask_u32(&roi->height, &roi->mask, 1u << 3, val, key, err, err_size);
    }
    if (strcmp(key, "role") == 0) {
        return set_mask_str(roi->role, sizeof(roi->role), 15u, &roi->mask, 1u << 4, val, key, err, err_size);
    }
    (void)snprintf(err, err_size, "unknown key '%s' in [roi.%s]", key, roi->name);
    return -1;
}

static int parse_manifest_file(const char *path, t_manifest *m, char *err, size_t err_size)
{
    FILE *file;
    char line[4096];
    sec_kind sec = SEC_NONE;
    int saw_section = 0;
    int have_marker = 0;
    int have_variant = 0;
    int have_expected = 0;
    int lineno = 0;

    memset(m, 0, sizeof(*m));
    file = fopen(path, "rb");
    if (file == NULL) {
        (void)snprintf(err, err_size, "cannot open manifest '%s'", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        char *s;
        size_t len = strlen(line);
        ++lineno;
        if (len >= sizeof(line) - 1u && line[len - 1u] != '\n') {
            (void)snprintf(err, err_size, "%s:%d: line too long", path, lineno);
            (void)fclose(file);
            return -1;
        }
        if (len > 0 && line[len - 1u] == '\n') {
            line[--len] = '\0';
        }
        if (len > 0 && line[len - 1u] == '\r') {
            line[--len] = '\0';
        }
        if (text_has_control(line)) {
            (void)snprintf(err, err_size, "%s:%d: control character", path, lineno);
            (void)fclose(file);
            return -1;
        }
        s = trim_ws(line);
        if (s[0] == '\0') {
            continue;
        }
        if (s[0] == '#') {
            if (saw_section) {
                (void)snprintf(err, err_size, "%s:%d: comment after section start", path, lineno);
                (void)fclose(file);
                return -1;
            }
            if (strncmp(s, ISP_EVAL_SYNTH_RENDER_MARKER, strlen(ISP_EVAL_SYNTH_RENDER_MARKER)) == 0 &&
                !have_marker) {
                (void)snprintf(m->marker_line, sizeof(m->marker_line), "%s", s);
                have_marker = 1;
            } else if (strncmp(s, "# variant:", 10) == 0 && !have_variant) {
                const char *v = trim_ws(s + 10);
                (void)snprintf(m->variant_line, sizeof(m->variant_line), "%s", v);
                have_variant = 1;
            } else if (strncmp(s, "# expected_verdict:", 19) == 0 && !have_expected) {
                const char *v = trim_ws(s + 19);
                (void)snprintf(m->expected_line, sizeof(m->expected_line), "%s", v);
                have_expected = 1;
            } else {
                (void)snprintf(err, err_size, "%s:%d: unexpected comment line", path, lineno);
                (void)fclose(file);
                return -1;
            }
            continue;
        }
        if (s[0] == '[') {
            char *end = strchr(s, ']');
            char name[128];
            size_t nlen;
            if (end == NULL || end[1] != '\0') {
                (void)snprintf(err, err_size, "%s:%d: malformed section header", path, lineno);
                (void)fclose(file);
                return -1;
            }
            *end = '\0';
            nlen = strlen(s + 1);
            if (nlen == 0 || nlen >= sizeof(name)) {
                (void)snprintf(err, err_size, "%s:%d: bad section name", path, lineno);
                (void)fclose(file);
                return -1;
            }
            memcpy(name, s + 1, nlen + 1u);
            saw_section = 1;
            if (strcmp(name, "manifest") == 0) {
                if (m->manifest_mask != 0u) {
                    (void)snprintf(err, err_size, "%s:%d: duplicate [manifest]", path, lineno);
                    (void)fclose(file);
                    return -1;
                }
                sec = SEC_MANIFEST;
            } else if (strcmp(name, "case") == 0) {
                if (m->case_mask != 0u) {
                    (void)snprintf(err, err_size, "%s:%d: duplicate [case]", path, lineno);
                    (void)fclose(file);
                    return -1;
                }
                sec = SEC_CASE;
            } else if (strcmp(name, "arm_a") == 0) {
                if (m->arm_a.mask != 0u) {
                    (void)snprintf(err, err_size, "%s:%d: duplicate [arm_a]", path, lineno);
                    (void)fclose(file);
                    return -1;
                }
                sec = SEC_ARM_A;
            } else if (strcmp(name, "arm_b") == 0) {
                if (m->arm_b.mask != 0u) {
                    (void)snprintf(err, err_size, "%s:%d: duplicate [arm_b]", path, lineno);
                    (void)fclose(file);
                    return -1;
                }
                sec = SEC_ARM_B;
            } else if (strncmp(name, "ref.", 4) == 0) {
                const char *kind = name + 4;
                size_t i;
                int dup = 0;
                t_ref *r;
                if (!((strcmp(kind, "color_chart") == 0) || (strcmp(kind, "full_color") == 0) ||
                      (strcmp(kind, "dark") == 0) || (strcmp(kind, "bright") == 0) ||
                      (strcmp(kind, "motion") == 0) || (strcmp(kind, "texture") == 0))) {
                    (void)snprintf(err, err_size, "%s:%d: invalid ref kind '%s'", path, lineno, kind);
                    (void)fclose(file);
                    return -1;
                }
                for (i = 0; i < m->ref_count; ++i) {
                    if (strcmp(m->refs[i].kind, kind) == 0) {
                        dup = 1;
                    }
                }
                if (dup || m->ref_count >= 6u) {
                    (void)snprintf(err, err_size, "%s:%d: duplicate/too many ref.%s", path, lineno, kind);
                    (void)fclose(file);
                    return -1;
                }
                r = &m->refs[m->ref_count++];
                r->present = 1;
                (void)snprintf(r->kind, sizeof(r->kind), "%s", kind);
                sec = SEC_REF;
            } else if (strncmp(name, "roi.", 4) == 0) {
                const char *rname = name + 4;
                size_t i;
                t_roi *roi;
                if (!name_is_safe(rname)) {
                    (void)snprintf(err, err_size, "%s:%d: invalid roi name '%s'", path, lineno, rname);
                    (void)fclose(file);
                    return -1;
                }
                for (i = 0; i < m->roi_count; ++i) {
                    if (strcmp(m->rois[i].name, rname) == 0) {
                        (void)snprintf(err, err_size, "%s:%d: duplicate roi.%s", path, lineno, rname);
                        (void)fclose(file);
                        return -1;
                    }
                }
                if (m->roi_count >= 16u) {
                    (void)snprintf(err, err_size, "%s:%d: too many ROI sections", path, lineno);
                    (void)fclose(file);
                    return -1;
                }
                roi = &m->rois[m->roi_count++];
                (void)snprintf(roi->name, sizeof(roi->name), "%s", rname);
                sec = SEC_ROI;
            } else {
                (void)snprintf(err, err_size, "%s:%d: unknown section [%s]", path, lineno, name);
                (void)fclose(file);
                return -1;
            }
            continue;
        }
        {
            char *eq = strchr(s, '=');
            char *key;
            char *val;
            if (eq == NULL || sec == SEC_NONE) {
                (void)snprintf(err, err_size, "%s:%d: malformed line or key outside section", path, lineno);
                (void)fclose(file);
                return -1;
            }
            *eq = '\0';
            key = trim_ws(s);
            val = trim_ws(eq + 1);
            if (key[0] == '\0' || val[0] == '\0') {
                (void)snprintf(err, err_size, "%s:%d: empty key or value", path, lineno);
                (void)fclose(file);
                return -1;
            }
            if (sec == SEC_MANIFEST) {
                if (strcmp(key, "schema") == 0) {
                    uint32_t v = 0;
                    if ((m->manifest_mask & 1u) != 0u || !parse_u32_value(val, &v) || v != 1u) {
                        (void)snprintf(err, err_size, "%s:%d: bad schema", path, lineno);
                        (void)fclose(file);
                        return -1;
                    }
                    m->schema = (int)v;
                    m->manifest_mask |= 1u;
                } else if (strcmp(key, "provenance") == 0) {
                    if (set_mask_str(m->provenance, sizeof(m->provenance), 31u, &m->manifest_mask, 1u << 1,
                                     val, key, err, err_size) != 0) {
                        (void)fclose(file);
                        return -1;
                    }
                } else if (strcmp(key, "case_id") == 0) {
                    if (set_mask_str(m->case_id, sizeof(m->case_id), 63u, &m->manifest_mask, 1u << 2, val,
                                     key, err, err_size) != 0) {
                        (void)fclose(file);
                        return -1;
                    }
                } else {
                    (void)snprintf(err, err_size, "%s:%d: unknown manifest key '%s'", path, lineno, key);
                    (void)fclose(file);
                    return -1;
                }
            } else if (sec == SEC_CASE) {
                int rc = 0;
                if (strcmp(key, "module") == 0) {
                    rc = set_mask_str(m->module, sizeof(m->module), 63u, &m->case_mask, 1u << 0, val, key, err,
                                      err_size);
                } else if (strcmp(key, "scene") == 0) {
                    rc = set_mask_str(m->scene, sizeof(m->scene), 63u, &m->case_mask, 1u << 1, val, key, err,
                                      err_size);
                } else if (strcmp(key, "source_id") == 0) {
                    rc = set_mask_str(m->source_id, sizeof(m->source_id), 127u, &m->case_mask, 1u << 2, val,
                                      key, err, err_size);
                } else if (strcmp(key, "source_frames") == 0) {
                    rc = set_mask_str(m->source_frames, sizeof(m->source_frames), 127u, &m->case_mask, 1u << 3,
                                      val, key, err, err_size);
                } else if (strcmp(key, "exposure_group") == 0) {
                    rc = set_mask_str(m->exposure_group, sizeof(m->exposure_group), 127u, &m->case_mask, 1u << 4,
                                      val, key, err, err_size);
                } else if (strcmp(key, "arm_a_config") == 0) {
                    rc = set_mask_str(m->arm_a_config, sizeof(m->arm_a_config), 255u, &m->case_mask, 1u << 5,
                                      val, key, err, err_size);
                } else if (strcmp(key, "arm_b_config") == 0) {
                    rc = set_mask_str(m->arm_b_config, sizeof(m->arm_b_config), 255u, &m->case_mask, 1u << 6,
                                      val, key, err, err_size);
                } else if (strcmp(key, "switch_confirmed") == 0) {
                    rc = set_mask_str(m->switch_confirmed, sizeof(m->switch_confirmed), 7u, &m->case_mask, 1u << 7,
                                      val, key, err, err_size);
                } else if (strcmp(key, "start_frame") == 0) {
                    rc = set_mask_u32(&m->start_frame, &m->case_mask, 1u << 8, val, key, err, err_size);
                } else if (strcmp(key, "frame_count") == 0) {
                    rc = set_mask_u32(&m->frame_count, &m->case_mask, 1u << 9, val, key, err, err_size);
                } else if (strcmp(key, "warmup_frames") == 0) {
                    rc = set_mask_u32(&m->warmup_frames, &m->case_mask, 1u << 10, val, key, err, err_size);
                } else if (strcmp(key, "description") == 0) {
                    rc = set_mask_str(m->description, sizeof(m->description), 255u, &m->case_mask, 1u << 11, val,
                                      key, err, err_size);
                } else {
                    (void)snprintf(err, err_size, "%s:%d: unknown case key '%s'", path, lineno, key);
                    (void)fclose(file);
                    return -1;
                }
                if (rc != 0) {
                    (void)fclose(file);
                    return -1;
                }
            } else if (sec == SEC_ARM_A || sec == SEC_ARM_B) {
                t_src *src = (sec == SEC_ARM_A) ? &m->arm_a : &m->arm_b;
                if (parse_arm_key(src, key, val, (sec == SEC_ARM_A) ? "arm_a" : "arm_b", err, err_size) != 0) {
                    (void)fclose(file);
                    return -1;
                }
            } else if (sec == SEC_REF) {
                if (parse_ref_key(&m->refs[m->ref_count - 1u], key, val, err, err_size) != 0) {
                    (void)fclose(file);
                    return -1;
                }
            } else if (sec == SEC_ROI) {
                if (parse_roi_key(&m->rois[m->roi_count - 1u], key, val, err, err_size) != 0) {
                    (void)fclose(file);
                    return -1;
                }
            }
        }
    }
    (void)fclose(file);

    if (!have_marker || !have_variant || !have_expected) {
        (void)snprintf(err, err_size, "missing generator marker/variant/expected comments");
        return -1;
    }
    if ((m->manifest_mask & 7u) != 7u) {
        (void)snprintf(err, err_size, "missing required [manifest] keys (mask %u)", m->manifest_mask);
        return -1;
    }
    if ((m->case_mask & 0x7ffu) != 0x7ffu) {
        (void)snprintf(err, err_size, "missing required [case] keys (mask %u)", m->case_mask);
        return -1;
    }
    if (m->arm_a.mask != 0x1ffu || m->arm_b.mask != 0x1ffu) {
        (void)snprintf(err, err_size, "incomplete arm source sections");
        return -1;
    }
    {
        size_t i;
        for (i = 0; i < m->ref_count; ++i) {
            t_ref *r = &m->refs[i];
            int is_chart = (strcmp(r->kind, "color_chart") == 0);
            unsigned base = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5);
            unsigned expected = base | (is_chart ? ((1u << 6) | (1u << 7) | (1u << 8)) : 0u);
            if (r->mask != expected) {
                (void)snprintf(err, err_size, "ref.%s incomplete or extra keys (mask %u)", r->kind, r->mask);
                return -1;
            }
        }
        for (i = 0; i < m->roi_count; ++i) {
            if (m->rois[i].mask != 0x1fu) {
                (void)snprintf(err, err_size, "roi.%s incomplete keys (mask %u)", m->rois[i].name,
                               m->rois[i].mask);
                return -1;
            }
        }
    }
    if (m->roi_count == 0 || m->ref_count == 0) {
        (void)snprintf(err, err_size, "missing ROI or reference sections");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* PPM and NV12 readers (independent of generator internals)                 */
/* ------------------------------------------------------------------------- */

typedef struct rgb_img {
    uint32_t width;
    uint32_t height;
    uint8_t *rgb;
} rgb_img;

static int ppm_is_ws(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int ppm_next_token(const uint8_t *data, size_t size, size_t *pos, uint32_t *out)
{
    uint64_t v = 0;
    int digits = 0;
    while (*pos < size) {
        uint8_t c = data[*pos];
        if (ppm_is_ws(c)) {
            ++*pos;
        } else if (c == '#') {
            while (*pos < size && data[*pos] != '\n') {
                ++*pos;
            }
        } else {
            break;
        }
    }
    while (*pos < size) {
        uint8_t c = data[*pos];
        if (c < '0' || c > '9') {
            break;
        }
        v = v * 10u + (uint64_t)(c - '0');
        if (v > 4294967295u) {
            return 0;
        }
        ++digits;
        ++*pos;
    }
    if (digits == 0) {
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static int load_ppm(const char *path, rgb_img *out)
{
    size_t size = 0;
    uint8_t *data = read_whole_file(path, &size);
    size_t pos = 0;
    uint32_t w = 0;
    uint32_t h = 0;
    uint32_t maxval = 0;
    size_t expected;

    memset(out, 0, sizeof(*out));
    if (data == NULL) {
        return 0;
    }
    if (size < 2u || data[0] != 'P' || data[1] != '6') {
        free(data);
        return 0;
    }
    pos = 2u;
    if (!ppm_next_token(data, size, &pos, &w) || !ppm_next_token(data, size, &pos, &h) ||
        !ppm_next_token(data, size, &pos, &maxval)) {
        free(data);
        return 0;
    }
    if (w == 0 || h == 0 || maxval != 255u) {
        free(data);
        return 0;
    }
    if (pos >= size || !ppm_is_ws(data[pos])) {
        free(data);
        return 0;
    }
    ++pos;
    expected = (size_t)w * (size_t)h * 3u;
    if (size - pos != expected) {
        free(data);
        return 0;
    }
    out->rgb = (uint8_t *)malloc(expected);
    if (out->rgb == NULL) {
        free(data);
        return 0;
    }
    memcpy(out->rgb, data + pos, expected);
    out->width = w;
    out->height = h;
    free(data);
    return 1;
}

static void free_rgb(rgb_img *img)
{
    free(img->rgb);
    memset(img, 0, sizeof(*img));
}

typedef struct nv12_seq {
    uint32_t frames;
    uint8_t *data;
    size_t size;
} nv12_seq;

static int load_nv12(const char *path, uint32_t expected_frames, nv12_seq *out)
{
    size_t size = 0;
    uint8_t *data;
    size_t expected;

    memset(out, 0, sizeof(*out));
    data = read_whole_file(path, &size);
    if (data == NULL) {
        return 0;
    }
    expected = (size_t)expected_frames * FRAME_BYTES;
    if (size != expected) {
        free(data);
        return 0;
    }
    out->frames = expected_frames;
    out->data = data;
    out->size = size;
    return 1;
}

static void free_nv12(nv12_seq *seq)
{
    free(seq->data);
    memset(seq, 0, sizeof(*seq));
}

static uint8_t nv12_y(const nv12_seq *seq, uint32_t frame, uint32_t x, uint32_t y)
{
    return seq->data[(size_t)frame * FRAME_BYTES + (size_t)y * CASE_W + x];
}

static uint8_t nv12_u(const nv12_seq *seq, uint32_t frame, uint32_t x, uint32_t y)
{
    size_t off = (size_t)frame * FRAME_BYTES + Y_BYTES + (size_t)(y / 2u) * CASE_W + (size_t)(x / 2u) * 2u;
    return seq->data[off];
}

static uint8_t nv12_v(const nv12_seq *seq, uint32_t frame, uint32_t x, uint32_t y)
{
    size_t off = (size_t)frame * FRAME_BYTES + Y_BYTES + (size_t)(y / 2u) * CASE_W + (size_t)(x / 2u) * 2u;
    return seq->data[off + 1u];
}

static uint8_t clamp_round_u8(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (uint8_t)(v + 0.5);
}

/* Independent implementation of contract §1.3 limited BT.709 conversion. */
static void yuv_limited_bt709_to_rgb(int y_code, int u_code, int v_code, uint8_t rgb_out[3])
{
    const double kr = 0.2126;
    const double kb = 0.0722;
    const double kg = 1.0 - kr - kb;
    const double y = ((double)y_code - 16.0) * (255.0 / 219.0);
    const double cb = ((double)u_code - 128.0) * (255.0 / 224.0);
    const double cr = ((double)v_code - 128.0) * (255.0 / 224.0);
    rgb_out[0] = clamp_round_u8(y + 2.0 * (1.0 - kr) * cr);
    rgb_out[1] = clamp_round_u8(y - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr);
    rgb_out[2] = clamp_round_u8(y + 2.0 * (1.0 - kb) * cb);
}

static uint8_t *nv12_frame_to_rgb(const nv12_seq *seq, uint32_t frame)
{
    uint8_t *rgb = (uint8_t *)malloc(Y_BYTES * 3u);
    uint32_t x;
    uint32_t y;
    if (rgb == NULL) {
        return NULL;
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            uint8_t *dst = rgb + ((size_t)y * CASE_W + x) * 3u;
            yuv_limited_bt709_to_rgb(nv12_y(seq, frame, x, y), nv12_u(seq, frame, x, y),
                                     nv12_v(seq, frame, x, y), dst);
        }
    }
    return rgb;
}

static int rgb_img_clip_count(const rgb_img *img, int *min_channel, int *max_channel)
{
    size_t n = (size_t)img->width * (size_t)img->height * 3u;
    size_t i;
    int clipped = 0;
    int mn = 255;
    int mx = 0;
    for (i = 0; i < n; ++i) {
        int v = img->rgb[i];
        if (v < mn) {
            mn = v;
        }
        if (v > mx) {
            mx = v;
        }
        if (v <= 0 || v >= 255) {
            ++clipped;
        }
    }
    if (min_channel != NULL) {
        *min_channel = mn;
    }
    if (max_channel != NULL) {
        *max_channel = mx;
    }
    return clipped;
}

static int nv12_frame_clip_count(const nv12_seq *seq, uint32_t frame)
{
    uint8_t *rgb = nv12_frame_to_rgb(seq, frame);
    size_t n = Y_BYTES * 3u;
    size_t i;
    int clipped = 0;
    if (rgb == NULL) {
        return (int)n;
    }
    for (i = 0; i < n; ++i) {
        if (rgb[i] <= 0 || rgb[i] >= 255) {
            ++clipped;
        }
    }
    free(rgb);
    return clipped;
}

/* ------------------------------------------------------------------------- */
/* ROI and image statistics                                                  */
/* ------------------------------------------------------------------------- */

static int in_rect_u32(uint32_t x, uint32_t y, const expected_roi *r)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static int in_any_roi(const expected_case *ec, uint32_t x, uint32_t y)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (in_rect_u32(x, y, &ec->rois[i])) {
            return 1;
        }
    }
    return 0;
}

static const expected_roi *roi_by_role(const expected_case *ec, const char *role)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (strcmp(ec->rois[i].role, role) == 0) {
            return &ec->rois[i];
        }
    }
    return NULL;
}

static void rgb_pixel(const uint8_t *rgb, uint32_t x, uint32_t y, uint8_t out[3])
{
    const uint8_t *p = rgb + ((size_t)y * CASE_W + x) * 3u;
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
}

/* Mean absolute per-channel difference over an ROI between two RGB buffers. */
static double rgb_roi_mean_abs_diff(const uint8_t *rgb_a, const uint8_t *rgb_b, const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    size_t n = (size_t)r->w * r->h * 3u;
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            uint8_t pa[3];
            uint8_t pb[3];
            rgb_pixel(rgb_a, x, y, pa);
            rgb_pixel(rgb_b, x, y, pb);
            sum += (double)(iabs(pa[0] - pb[0]) + iabs(pa[1] - pb[1]) + iabs(pa[2] - pb[2]));
        }
    }
    return sum / (double)n;
}

static double rgb_roi_max_abs_diff(const uint8_t *rgb_a, const uint8_t *rgb_b, const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    int mx = 0;
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            uint8_t pa[3];
            uint8_t pb[3];
            int c;
            rgb_pixel(rgb_a, x, y, pa);
            rgb_pixel(rgb_b, x, y, pb);
            for (c = 0; c < 3; ++c) {
                int d = iabs(pa[c] - pb[c]);
                if (d > mx) {
                    mx = d;
                }
            }
        }
    }
    return (double)mx;
}

/* Mean absolute difference over the whole frame (or inverse of mask). */
static double rgb_full_mean_abs_diff(const uint8_t *rgb_a, const uint8_t *rgb_b)
{
    size_t n = Y_BYTES * 3u;
    size_t i;
    double sum = 0.0;
    for (i = 0; i < n; ++i) {
        sum += (double)iabs((int)rgb_a[i] - (int)rgb_b[i]);
    }
    return sum / (double)n;
}

static void rgb_luma_stats(const uint8_t *rgb, const expected_roi *r, double *mean_out, double *std_out,
                           int *min_out, int *max_out)
{
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    double sq = 0.0;
    int mn = 255;
    int mx = 0;
    double n = (double)(r->w * r->h);
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            uint8_t p[3];
            int l;
            rgb_pixel(rgb, x, y, p);
            l = (299 * p[0] + 587 * p[1] + 114 * p[2] + 500) / 1000;
            sum += (double)l;
            sq += (double)l * (double)l;
            if (l < mn) {
                mn = l;
            }
            if (l > mx) {
                mx = l;
            }
        }
    }
    *mean_out = sum / n;
    *std_out = sqrt_approx(sq / n - (*mean_out) * (*mean_out));
    *min_out = mn;
    *max_out = mx;
}

static void nv12_roi_y_stats(const nv12_seq *seq, uint32_t frame, const expected_roi *r, double *mean_out,
                             double *std_out, int *min_out, int *max_out)
{
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    double sq = 0.0;
    int mn = 255;
    int mx = 0;
    double n = (double)(r->w * r->h);
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            int v = nv12_y(seq, frame, x, y);
            sum += (double)v;
            sq += (double)v * (double)v;
            if (v < mn) {
                mn = v;
            }
            if (v > mx) {
                mx = v;
            }
        }
    }
    *mean_out = sum / n;
    *std_out = sqrt_approx(sq / n - (*mean_out) * (*mean_out));
    *min_out = mn;
    *max_out = mx;
}

static void nv12_roi_chroma_stats(const nv12_seq *seq, uint32_t frame, const expected_roi *r, double *u_mean,
                                  double *v_mean, double *abs_offset)
{
    uint32_t cx0 = r->x / 2u;
    uint32_t cy0 = r->y / 2u;
    uint32_t cx1 = (r->x + r->w) / 2u;
    uint32_t cy1 = (r->y + r->h) / 2u;
    uint32_t x;
    uint32_t y;
    double su = 0.0;
    double sv = 0.0;
    double so = 0.0;
    double n = 0.0;
    for (y = cy0; y < cy1; ++y) {
        for (x = cx0; x < cx1; ++x) {
            int u = nv12_u(seq, frame, x * 2u, y * 2u);
            int v = nv12_v(seq, frame, x * 2u, y * 2u);
            su += (double)u;
            sv += (double)v;
            so += (double)(iabs(u - 128) + iabs(v - 128));
            n += 1.0;
        }
    }
    *u_mean = su / n;
    *v_mean = sv / n;
    *abs_offset = so / n;
}

static int nv12_pixel_differs(const nv12_seq *a, uint32_t fa, const nv12_seq *b, uint32_t fb, uint32_t x,
                              uint32_t y)
{
    return nv12_y(a, fa, x, y) != nv12_y(b, fb, x, y) || nv12_u(a, fa, x, y) != nv12_u(b, fb, x, y) ||
           nv12_v(a, fa, x, y) != nv12_v(b, fb, x, y);
}

typedef struct diff_counts {
    size_t primary;
    size_t guard;
    size_t outside;
    size_t total;
} diff_counts;

static diff_counts count_frame_diff(const nv12_seq *a, uint32_t fa, const nv12_seq *b, uint32_t fb,
                                    const expected_case *ec)
{
    diff_counts c;
    uint32_t x;
    uint32_t y;
    memset(&c, 0, sizeof(c));
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            size_t i;
            int primary = 0;
            int guard = 0;
            if (!nv12_pixel_differs(a, fa, b, fb, x, y)) {
                continue;
            }
            ++c.total;
            for (i = 0; i < ec->roi_count; ++i) {
                if (in_rect_u32(x, y, &ec->rois[i])) {
                    if (strcmp(ec->rois[i].role, "primary") == 0) {
                        primary = 1;
                    } else {
                        guard = 1;
                    }
                }
            }
            if (primary) {
                ++c.primary;
            } else if (guard) {
                ++c.guard;
            } else {
                ++c.outside;
            }
        }
    }
    return c;
}

static int frame_region_equal(const nv12_seq *seq, uint32_t fa, uint32_t fb, const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            if (nv12_y(seq, fa, x, y) != nv12_y(seq, fb, x, y) ||
                nv12_u(seq, fa, x, y) != nv12_u(seq, fb, x, y) ||
                nv12_v(seq, fa, x, y) != nv12_v(seq, fb, x, y)) {
                return 0;
            }
        }
    }
    return 1;
}

static int frames_byte_equal(const nv12_seq *seq, uint32_t fa, uint32_t fb)
{
    return memcmp(seq->data + (size_t)fa * FRAME_BYTES, seq->data + (size_t)fb * FRAME_BYTES, FRAME_BYTES) == 0;
}

static int frame_bytes_equal_between(const nv12_seq *a, uint32_t fa, const nv12_seq *b, uint32_t fb)
{
    return memcmp(a->data + (size_t)fa * FRAME_BYTES, b->data + (size_t)fb * FRAME_BYTES, FRAME_BYTES) == 0;
}

static double rgb_outside_roi_mean_abs_diff(const uint8_t *a, const uint8_t *b, const expected_case *ec)
{
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    size_t count = 0;
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            uint8_t pa[3];
            uint8_t pb[3];
            if (in_any_roi(ec, x, y)) {
                continue;
            }
            rgb_pixel(a, x, y, pa);
            rgb_pixel(b, x, y, pb);
            sum += (double)(iabs(pa[0] - pb[0]) + iabs(pa[1] - pb[1]) + iabs(pa[2] - pb[2]));
            ++count;
        }
    }
    if (count == 0) {
        return 0.0;
    }
    return sum / ((double)count * 3.0);
}

static double nv12_roi_mean_abs_grad_x(const nv12_seq *seq, uint32_t frame, const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    size_t count = 0;
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x + 1u < r->x + r->w; ++x) {
            sum += (double)iabs((int)nv12_y(seq, frame, x, y) - (int)nv12_y(seq, frame, x + 1u, y));
            ++count;
        }
    }
    return count > 0 ? sum / (double)count : 0.0;
}

static int nv12_roi_y_distinct(const nv12_seq *seq, uint32_t frame, const expected_roi *r)
{
    int seen[256];
    uint32_t x;
    uint32_t y;
    int i;
    int count = 0;
    memset(seen, 0, sizeof(seen));
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            seen[nv12_y(seq, frame, x, y)] = 1;
        }
    }
    for (i = 0; i < 256; ++i) {
        count += seen[i];
    }
    return count;
}

static void sample_grid_cell_mean(const uint8_t *rgb, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh,
                                  uint32_t cols, uint32_t rows, uint32_t inset, uint32_t col, uint32_t row,
                                  double mean_out[3])
{
    uint32_t x0 = (uint32_t)(((uint64_t)col * rw) / cols);
    uint32_t x1 = (uint32_t)(((uint64_t)(col + 1u) * rw) / cols);
    uint32_t y0 = (uint32_t)(((uint64_t)row * rh) / rows);
    uint32_t y1 = (uint32_t)(((uint64_t)(row + 1u) * rh) / rows);
    uint32_t x;
    uint32_t y;
    double sum[3] = {0.0, 0.0, 0.0};
    double n = 0.0;
    for (y = ry + y0 + inset; y < ry + y1 - inset; ++y) {
        for (x = rx + x0 + inset; x < rx + x1 - inset; ++x) {
            uint8_t p[3];
            rgb_pixel(rgb, x, y, p);
            sum[0] += (double)p[0];
            sum[1] += (double)p[1];
            sum[2] += (double)p[2];
            n += 1.0;
        }
    }
    mean_out[0] = sum[0] / n;
    mean_out[1] = sum[1] / n;
    mean_out[2] = sum[2] / n;
}

static double cell_box_fraction(const uint8_t *rgb, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh,
                                uint32_t cols, uint32_t rows, uint32_t inset, uint32_t col, uint32_t row,
                                int *flat_out)
{
    uint32_t x0 = (uint32_t)(((uint64_t)col * rw) / cols);
    uint32_t x1 = (uint32_t)(((uint64_t)(col + 1u) * rw) / cols);
    uint32_t y0 = (uint32_t)(((uint64_t)row * rh) / rows);
    uint32_t y1 = (uint32_t)(((uint64_t)(row + 1u) * rh) / rows);
    uint32_t x;
    uint32_t y;
    uint8_t first[3];
    int flat = 1;
    size_t count = 0;

    if (x0 + inset >= x1 - inset || y0 + inset >= y1 - inset) {
        *flat_out = 0;
        return 0.0;
    }
    rgb_pixel(rgb, rx + x0 + inset, ry + y0 + inset, first);
    for (y = ry + y0 + inset; y < ry + y1 - inset; ++y) {
        for (x = rx + x0 + inset; x < rx + x1 - inset; ++x) {
            uint8_t p[3];
            rgb_pixel(rgb, x, y, p);
            ++count;
            if (p[0] != first[0] || p[1] != first[1] || p[2] != first[2]) {
                flat = 0;
            }
        }
    }
    *flat_out = flat;
    return (double)count;
}

static void rgb_to_hsv_test(const double rgb[3], double *h_out, double *s_out, double *v_out)
{
    double r = rgb[0] / 255.0;
    double g = rgb[1] / 255.0;
    double b = rgb[2] / 255.0;
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double d = mx - mn;
    double h = 0.0;
    if (d > 0.0) {
        if (mx == r) {
            h = (g - b) / d;
            if (h < 0.0) {
                h += 6.0;
            }
        } else if (mx == g) {
            h = (b - r) / d + 2.0;
        } else {
            h = (r - g) / d + 4.0;
        }
        h *= 60.0;
    }
    *h_out = h;
    *s_out = mx > 0.0 ? d / mx : 0.0;
    *v_out = mx;
}

static double hue_distance_deg(double a, double b)
{
    double d = dabs(a - b);
    while (d > 360.0) {
        d -= 360.0;
    }
    if (d > 180.0) {
        d = 360.0 - d;
    }
    return d;
}

/* ------------------------------------------------------------------------- */
/* Reference loading and manifest/geometry verification                      */
/* ------------------------------------------------------------------------- */

typedef struct case_refs {
    rgb_img full_color;
    rgb_img color_chart;
    rgb_img dark;
    rgb_img bright;
    int has_full_color;
    int has_color_chart;
    int has_dark;
    int has_bright;
} case_refs;

static void free_case_refs(case_refs *r)
{
    if (r->has_full_color) {
        free_rgb(&r->full_color);
    }
    if (r->has_color_chart) {
        free_rgb(&r->color_chart);
    }
    if (r->has_dark) {
        free_rgb(&r->dark);
    }
    if (r->has_bright) {
        free_rgb(&r->bright);
    }
    memset(r, 0, sizeof(*r));
}

static int relative_path_safe(const char *path)
{
    size_t len = strlen(path);
    if (len == 0 || path[0] == '/' || path[0] == '\\') {
        return 0;
    }
    if (len >= 2u && path[1] == ':') {
        return 0;
    }
    if (strstr(path, "..") != NULL) {
        return 0;
    }
    return 1;
}

static const expected_roi *expected_roi_for(const expected_case *ec, const char *name)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (strcmp(ec->rois[i].name, name) == 0) {
            return &ec->rois[i];
        }
    }
    return NULL;
}

static void verify_manifest_against_expected(const t_manifest *m, const expected_case *ec)
{
    char expect_source_id[160];
    size_t i;
    const expected_roi *prim = roi_by_role(ec, "primary");
    const expected_roi *guard = roi_by_role(ec, "guard");

    CHECK(strncmp(m->marker_line, ISP_EVAL_SYNTH_RENDER_MARKER, strlen(ISP_EVAL_SYNTH_RENDER_MARKER)) == 0,
          "%s: missing generator marker line", ec->id);
    CHECK(strstr(m->marker_line, ISP_EVAL_SYNTH_RENDER_VERSION) != NULL, "%s: marker lacks version", ec->id);
    CHECK(strcmp(m->variant_line, ec->variant_label) == 0, "%s: variant comment '%s' != '%s'", ec->id,
          m->variant_line, ec->variant_label);
    CHECK(strcmp(m->expected_line, ec->expected_verdict) == 0, "%s: expected_verdict '%s' != '%s'", ec->id,
          m->expected_line, ec->expected_verdict);
    CHECK(m->schema == 1, "%s: schema != 1", ec->id);
    CHECK(strcmp(m->provenance, "synthetic_selfcheck") == 0, "%s: provenance wrong", ec->id);
    CHECK(strcmp(m->case_id, ec->id) == 0, "%s: case_id mismatch", ec->id);
    CHECK(strcmp(m->module, ec->module) == 0, "%s: module '%s' != '%s'", ec->id, m->module, ec->module);
    CHECK(strlen(m->scene) > 0 && !text_has_control(m->scene), "%s: bad scene", ec->id);
    (void)snprintf(expect_source_id, sizeof(expect_source_id), "isp-eval-synth-render/%s/%s",
                   ISP_EVAL_SYNTH_RENDER_VERSION, ec->id);
    CHECK(strcmp(m->source_id, expect_source_id) == 0, "%s: source_id mismatch", ec->id);
    CHECK(strlen(m->source_frames) > 0, "%s: source_frames empty", ec->id);
    CHECK(strcmp(m->exposure_group, "single") == 0, "%s: exposure_group wrong", ec->id);
    CHECK(strlen(m->arm_a_config) > 0 && strlen(m->arm_b_config) > 0, "%s: arm configs empty", ec->id);
    CHECK(strcmp(m->switch_confirmed, "yes") == 0, "%s: switch_confirmed != yes", ec->id);
    CHECK(m->start_frame == ec->start_frame, "%s: start_frame %u != %u", ec->id, (unsigned)m->start_frame,
          (unsigned)ec->start_frame);
    CHECK(m->frame_count == ec->frame_count, "%s: frame_count %u != %u", ec->id, (unsigned)m->frame_count,
          (unsigned)ec->frame_count);
    CHECK(m->warmup_frames == ec->warmup_frames, "%s: warmup_frames %u != %u", ec->id,
          (unsigned)m->warmup_frames, (unsigned)ec->warmup_frames);
    CHECK(m->frame_count >= 1u && m->warmup_frames <= m->start_frame, "%s: bad sequence bounds", ec->id);
    CHECK((uint64_t)m->start_frame + m->frame_count <= (uint64_t)ec->frames, "%s: sequence beyond media", ec->id);
    CHECK(strlen(m->description) > 0, "%s: description empty", ec->id);
    if (case_is_temporal(ec)) {
        CHECK(m->frame_count >= 8u, "%s: temporal frame_count %u < 8", ec->id, (unsigned)m->frame_count);
        CHECK(m->warmup_frames == 2u && m->start_frame == 2u && ec->frames == 10u,
              "%s: temporal warmup/start/frames not explicit", ec->id);
    } else {
        CHECK(m->frame_count == 1u && m->warmup_frames == 0u && m->start_frame == 0u && ec->frames == 1u,
              "%s: single-frame sequence fields wrong", ec->id);
    }

    CHECK(strcmp(m->arm_a.path, "media/off.nv12") == 0, "%s: arm_a path wrong", ec->id);
    CHECK(strcmp(m->arm_b.path, "media/on.nv12") == 0, "%s: arm_b path wrong", ec->id);
    CHECK(strcmp(m->arm_a.format, "nv12") == 0 && strcmp(m->arm_b.format, "nv12") == 0, "%s: arm format wrong",
          ec->id);
    CHECK(m->arm_a.width == CASE_W && m->arm_a.height == CASE_H && m->arm_b.width == CASE_W &&
              m->arm_b.height == CASE_H,
          "%s: arm dimensions wrong", ec->id);
    CHECK(m->arm_a.frames == ec->frames && m->arm_b.frames == ec->frames, "%s: arm frames wrong", ec->id);
    CHECK(m->arm_a.stride_y == CASE_W && m->arm_b.stride_y == CASE_W && m->arm_a.stride_uv == CASE_W &&
              m->arm_b.stride_uv == CASE_W,
          "%s: arm strides wrong", ec->id);
    CHECK(strcmp(m->arm_a.range, "limited") == 0 && strcmp(m->arm_b.range, "limited") == 0,
          "%s: arm range not limited", ec->id);
    CHECK(strcmp(m->arm_a.matrix, "bt709") == 0 && strcmp(m->arm_b.matrix, "bt709") == 0,
          "%s: arm matrix not bt709", ec->id);
    CHECK(relative_path_safe(m->arm_a.path) && relative_path_safe(m->arm_b.path), "%s: arm path unsafe", ec->id);

    CHECK(m->ref_count == ec->ref_count, "%s: ref count %u != %u", ec->id, (unsigned)m->ref_count,
          (unsigned)ec->ref_count);
    for (i = 0; i < ec->ref_count && i < m->ref_count; ++i) {
        const expected_ref *er = &ec->refs[i];
        const t_ref *mr = NULL;
        size_t j;
        for (j = 0; j < m->ref_count; ++j) {
            if (strcmp(m->refs[j].kind, er->kind) == 0) {
                mr = &m->refs[j];
            }
        }
        CHECK(mr != NULL, "%s: missing ref.%s", ec->id, er->kind);
        if (mr == NULL) {
            continue;
        }
        CHECK(strcmp(mr->valid, "yes") == 0, "%s: ref.%s not valid=yes", ec->id, er->kind);
        CHECK(strcmp(mr->path, er->path) == 0, "%s: ref.%s path '%s' != '%s'", ec->id, er->kind, mr->path,
              er->path);
        CHECK(relative_path_safe(mr->path), "%s: ref.%s path unsafe", ec->id, er->kind);
        CHECK(strcmp(mr->format, "ppm") == 0, "%s: ref.%s not ppm", ec->id, er->kind);
        CHECK(mr->width == CASE_W && mr->height == CASE_H && mr->frames == 1u, "%s: ref.%s dims/frames wrong",
              ec->id, er->kind);
        if (er->is_chart) {
            CHECK(mr->chart_cols == er->cols && mr->chart_rows == er->rows && mr->chart_inset == er->inset,
                  "%s: ref.%s chart grid mismatch", ec->id, er->kind);
            CHECK(mr->width / mr->chart_cols > 2u * mr->chart_inset &&
                      mr->height / mr->chart_rows > 2u * mr->chart_inset,
                  "%s: ref.%s chart sample boxes empty", ec->id, er->kind);
        }
    }

    CHECK(m->roi_count == ec->roi_count, "%s: roi count %u != %u", ec->id, (unsigned)m->roi_count,
          (unsigned)ec->roi_count);
    for (i = 0; i < ec->roi_count && i < m->roi_count; ++i) {
        const expected_roi *er = expected_roi_for(ec, m->rois[i].name);
        CHECK(er != NULL, "%s: unexpected roi name '%s'", ec->id, m->rois[i].name);
        if (er != NULL) {
            CHECK(m->rois[i].x == er->x && m->rois[i].y == er->y && m->rois[i].width == er->w &&
                      m->rois[i].height == er->h && strcmp(m->rois[i].role, er->role) == 0,
                  "%s: roi.%s geometry/role mismatch", ec->id, m->rois[i].name);
        }
    }
    CHECK(prim != NULL && guard != NULL, "%s: expected primary/guard missing", ec->id);
    if (prim != NULL && guard != NULL) {
        CHECK(!(prim->x < guard->x + guard->w && guard->x < prim->x + prim->w && prim->y < guard->y + guard->h &&
                guard->y < prim->y + prim->h),
              "%s: primary and guard overlap", ec->id);
        CHECK((prim->x % 2u) == 0u && (prim->y % 2u) == 0u && (prim->w % 2u) == 0u &&
                  (prim->h % 2u) == 0u,
              "%s: primary ROI bounds not even", ec->id);
        CHECK((guard->x % 2u) == 0u && (guard->y % 2u) == 0u && (guard->w % 2u) == 0u &&
                  (guard->h % 2u) == 0u,
              "%s: guard ROI bounds not even", ec->id);
        CHECK(prim->x + prim->w <= CASE_W && prim->y + prim->h <= CASE_H && guard->x + guard->w <= CASE_W &&
                  guard->y + guard->h <= CASE_H,
              "%s: ROI out of frame", ec->id);
        CHECK((uint64_t)prim->w * prim->h >= 2000u && (uint64_t)guard->w * guard->h >= 1000u,
              "%s: ROI area too small", ec->id);
        CHECK((uint64_t)prim->w * prim->h + (uint64_t)guard->w * guard->h >= 3000u,
              "%s: total ROI area too small", ec->id);
        if (ec->refs[0].is_chart) {
            uint32_t cols = ec->refs[0].cols;
            uint32_t rows = ec->refs[0].rows;
            uint32_t inset = ec->refs[0].inset;
            CHECK(prim->w / cols > 2u * inset && prim->h / rows > 2u * inset,
                  "%s: primary ROI chart sample boxes empty", ec->id);
        }
    }
}

static int load_case_refs(const char *case_dir, const t_manifest *m, case_refs *refs)
{
    size_t i;
    memset(refs, 0, sizeof(*refs));
    for (i = 0; i < m->ref_count; ++i) {
        const t_ref *r = &m->refs[i];
        char full[TEST_MAX_PATH];
        rgb_img *dst = NULL;
        int *flag = NULL;
        if (!join_path(full, sizeof(full), case_dir, r->path)) {
            return 0;
        }
        if (strcmp(r->kind, "full_color") == 0) {
            dst = &refs->full_color;
            flag = &refs->has_full_color;
        } else if (strcmp(r->kind, "color_chart") == 0) {
            dst = &refs->color_chart;
            flag = &refs->has_color_chart;
        } else if (strcmp(r->kind, "dark") == 0) {
            dst = &refs->dark;
            flag = &refs->has_dark;
        } else if (strcmp(r->kind, "bright") == 0) {
            dst = &refs->bright;
            flag = &refs->has_bright;
        } else {
            continue;
        }
        if (!load_ppm(full, dst)) {
            return 0;
        }
        *flag = 1;
    }
    return 1;
}

static void verify_refs_common(const char *root, const char *case_dir, const expected_case *ec,
                               const t_manifest *m, case_refs *refs)
{
    char pos_dir[TEST_MAX_PATH];
    char pos_id[128];
    size_t i;
    (void)snprintf(pos_id, sizeof(pos_id), "synthetic_%s", ec->module);
    CHECK(join_path(pos_dir, sizeof(pos_dir), root, pos_id), "%s: positive dir path failed", ec->id);

    for (i = 0; i < m->ref_count; ++i) {
        const t_ref *r = &m->refs[i];
        char ref_path[TEST_MAX_PATH];
        char pos_ref_path[TEST_MAX_PATH];
        rgb_img *img = NULL;
        int clipped;
        int mn = 255;
        int mx = 0;
        double mean_l;
        double std_l;
        int lmin = 255;
        int lmax = 0;
        const expected_roi *prim = roi_by_role(ec, "primary");
        if (!join_path(ref_path, sizeof(ref_path), case_dir, r->path) || !path_exists(ref_path)) {
            CHECK(0, "%s: ref file missing '%s'", ec->id, r->path);
            continue;
        }
        if (strcmp(r->kind, "full_color") == 0) {
            img = &refs->full_color;
        } else if (strcmp(r->kind, "color_chart") == 0) {
            img = &refs->color_chart;
        } else if (strcmp(r->kind, "dark") == 0) {
            img = &refs->dark;
        } else if (strcmp(r->kind, "bright") == 0) {
            img = &refs->bright;
        }
        CHECK(img != NULL && img->width == CASE_W && img->height == CASE_H, "%s: ref.%s not 96x64 PPM", ec->id,
              r->kind);
        if (img == NULL || img->rgb == NULL) {
            continue;
        }
        clipped = rgb_img_clip_count(img, &mn, &mx);
        CHECK(clipped == 0, "%s: ref.%s has %d clipped channels (range %d..%d)", ec->id, r->kind, clipped, mn,
              mx);
        rgb_luma_stats(img->rgb, prim, &mean_l, &std_l, &lmin, &lmax);
        CHECK(std_l > 8.0, "%s: ref.%s primary degenerate (luma std %.2f)", ec->id, r->kind, std_l);
        CHECK(lmax - lmin > 20, "%s: ref.%s primary luma range too small (%d..%d)", ec->id, r->kind, lmin,
              lmax);
        if (!case_is_positive(ec)) {
            if (!join_path(pos_ref_path, sizeof(pos_ref_path), pos_dir, r->path)) {
                CHECK(0, "%s: positive ref path failed", ec->id);
            } else {
                CHECK(files_equal(ref_path, pos_ref_path),
                      "%s: ref.%s differs from positive variant (target must be variant-independent)", ec->id,
                      r->kind);
            }
        }
    }
    if (refs->has_color_chart) {
        uint32_t cols = 4u;
        uint32_t rows = 4u;
        uint32_t inset = 3u;
        double sat_min = 2.0;
        double sat_max = -1.0;
        double hue_min = 999.0;
        double hue_max = -999.0;
        double cells[12][3];
        int n = 0;
        uint32_t col;
        uint32_t row;
        for (row = 0; row < rows && row < 3u; ++row) {
            for (col = 0; col < cols; ++col) {
                int flat = 0;
                double frac;
                double h, s, v;
                frac = cell_box_fraction(refs->color_chart.rgb, 0u, 0u, CASE_W, CASE_H, cols, rows, inset,
                                         col, row, &flat);
                CHECK(flat && frac > 0.0, "%s: ref chart cell (%u,%u) not flat/nonempty", ec->id,
                      (unsigned)col, (unsigned)row);
                sample_grid_cell_mean(refs->color_chart.rgb, 0u, 0u, CASE_W, CASE_H, cols, rows, inset, col,
                                      row, cells[n]);
                rgb_to_hsv_test(cells[n], &h, &s, &v);
                if (s < sat_min) {
                    sat_min = s;
                }
                if (s > sat_max) {
                    sat_max = s;
                }
                if (h < hue_min) {
                    hue_min = h;
                }
                if (h > hue_max) {
                    hue_max = h;
                }
                ++n;
            }
        }
        CHECK(n == 12, "%s: expected 12 chromatic chart cells", ec->id);
        CHECK(sat_max - sat_min > 0.25, "%s: chart target saturation spread too small (%.3f..%.3f)", ec->id,
              sat_min, sat_max);
        CHECK(hue_max - hue_min > 150.0, "%s: chart target hue spread too small (%.1f..%.1f)", ec->id, hue_min,
              hue_max);
        for (col = 0; col < cols; ++col) {
            double gray[3];
            int flat = 1;
            uint32_t x0 = (uint32_t)(((uint64_t)col * CASE_W) / cols);
            uint32_t x1 = (uint32_t)(((uint64_t)(col + 1u) * CASE_W) / cols);
            uint32_t y0 = (uint32_t)(((uint64_t)3u * CASE_H) / rows);
            uint32_t y1 = (uint32_t)(((uint64_t)4u * CASE_H) / rows);
            uint32_t x;
            uint32_t y;
            double s;
            double h;
            double v;
            sample_grid_cell_mean(refs->color_chart.rgb, 0u, 0u, CASE_W, CASE_H, cols, rows, inset, col, 3u,
                                  gray);
            CHECK(dabs(gray[0] - gray[1]) < 0.01 && dabs(gray[1] - gray[2]) < 0.01,
                  "%s: ref chart neutral row cell %u not neutral", ec->id, (unsigned)col);
            rgb_to_hsv_test(gray, &h, &s, &v);
            CHECK(s < 0.02, "%s: ref chart neutral row cell %u saturated", ec->id, (unsigned)col);
            for (y = y0 + inset; y < y1 - inset; ++y) {
                for (x = x0 + inset; x < x1 - inset; ++x) {
                    uint8_t p[3];
                    uint8_t first[3];
                    rgb_pixel(refs->color_chart.rgb, x0 + inset, y0 + inset, first);
                    rgb_pixel(refs->color_chart.rgb, x, y, p);
                    if (p[0] != first[0] || p[1] != first[1] || p[2] != first[2]) {
                        flat = 0;
                    }
                }
            }
            CHECK(flat, "%s: ref chart neutral cell %u not flat", ec->id, (unsigned)col);
        }
    }
    if (refs->has_dark && refs->has_bright) {
        const expected_roi *prim = roi_by_role(ec, "primary");
        double dm, ds, bm, bs;
        int dmin, dmax, bmin, bmax;
        rgb_luma_stats(refs->dark.rgb, prim, &dm, &ds, &dmin, &dmax);
        rgb_luma_stats(refs->bright.rgb, prim, &bm, &bs, &bmin, &bmax);
        CHECK(ds > 10.0 && bs > 10.0, "%s: dark/bright refs degenerate (std %.2f/%.2f)", ec->id, ds, bs);
        CHECK(bm - dm > 40.0, "%s: ref.dark/ref.bright not distinguishable (mean %.2f vs %.2f)", ec->id, dm, bm);
        CHECK(rgb_full_mean_abs_diff(refs->dark.rgb, refs->bright.rgb) > 20.0,
              "%s: ref.dark and ref.bright too similar", ec->id);
        if (g_print_keys) {
            (void)printf("KEY %s ref.dark_primary_luma=%.2f ref.bright_primary_luma=%.2f ref_rgb_diff=%.2f\n",
                         ec->id, dm, bm, rgb_full_mean_abs_diff(refs->dark.rgb, refs->bright.rgb));
        }
    }
}

static int roi_y_plane_equal(const nv12_seq *a, uint32_t fa, const nv12_seq *b, uint32_t fb,
                             const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    for (y = r->y; y < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            if (nv12_y(a, fa, x, y) != nv12_y(b, fb, x, y)) {
                return 0;
            }
        }
    }
    return 1;
}

static double roi_mean_abs_chroma_diff(const nv12_seq *a, uint32_t fa, const nv12_seq *b, uint32_t fb,
                                       const expected_roi *r)
{
    uint32_t cx0 = r->x / 2u;
    uint32_t cy0 = r->y / 2u;
    uint32_t cx1 = (r->x + r->w) / 2u;
    uint32_t cy1 = (r->y + r->h) / 2u;
    uint32_t x;
    uint32_t y;
    double sum = 0.0;
    double n = 0.0;
    for (y = cy0; y < cy1; ++y) {
        for (x = cx0; x < cx1; ++x) {
            int ua = nv12_u(a, fa, x * 2u, y * 2u);
            int va = nv12_v(a, fa, x * 2u, y * 2u);
            int ub = nv12_u(b, fb, x * 2u, y * 2u);
            int vb = nv12_v(b, fb, x * 2u, y * 2u);
            sum += (double)(iabs(ua - ub) + iabs(va - vb));
            n += 1.0;
        }
    }
    return n > 0.0 ? sum / n : 0.0;
}

static int max_row_to_row_y_diff(const nv12_seq *seq, uint32_t frame, const expected_roi *r)
{
    uint32_t x;
    uint32_t y;
    int mx = 0;
    for (y = r->y; y + 1u < r->y + r->h; ++y) {
        for (x = r->x; x < r->x + r->w; ++x) {
            int d = iabs((int)nv12_y(seq, frame, x, y) - (int)nv12_y(seq, frame, x, y + 1u));
            if (d > mx) {
                mx = d;
            }
        }
    }
    return mx;
}

/* ------------------------------------------------------------------------- */
/* Per-module pixel/target verification                                      */
/* ------------------------------------------------------------------------- */

static void verify_fullframe_style(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                                   const rgb_img *ref, const nv12_seq *off, const nv12_seq *on,
                                   double a_prim_min, double guard_cost_min)
{
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);
    uint8_t *rgb_on = nv12_frame_to_rgb(on, 0u);
    double a_prim;
    double a_guard;
    double a_out;
    double b_prim;
    double b_guard;
    double b_out;
    double b_full;
    double b_max;

    CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
    if (rgb_off == NULL || rgb_on == NULL) {
        free(rgb_off);
        free(rgb_on);
        return;
    }
    a_prim = rgb_roi_mean_abs_diff(rgb_off, ref->rgb, prim);
    a_guard = rgb_roi_mean_abs_diff(rgb_off, ref->rgb, guard);
    a_out = rgb_outside_roi_mean_abs_diff(rgb_off, ref->rgb, ec);
    b_prim = rgb_roi_mean_abs_diff(rgb_on, ref->rgb, prim);
    b_guard = rgb_roi_mean_abs_diff(rgb_on, ref->rgb, guard);
    b_out = rgb_outside_roi_mean_abs_diff(rgb_on, ref->rgb, ec);
    b_full = rgb_full_mean_abs_diff(rgb_on, ref->rgb);
    b_max = rgb_roi_max_abs_diff(rgb_on, ref->rgb, prim);
    if (g_print_keys) {
        (void)printf("KEY %s A_prim_ref=%.3f B_prim_ref=%.3f A_guard_ref=%.3f B_guard_ref=%.3f "
                     "A_out_ref=%.3f B_out_ref=%.3f B_full_ref=%.3f\n",
                     ec->id, a_prim, b_prim, a_guard, b_guard, a_out, b_out, b_full);
    }
    /* A baseline (identical across all three variants): primary defect,
     * guard and outside regions match target. */
    CHECK(a_prim > a_prim_min, "%s: arm A primary problem not significant (%.3f < %.3f)", ec->id, a_prim,
          a_prim_min);
    CHECK(a_guard < 0.05, "%s: arm A guard not clean vs target (%.3f)", ec->id, a_guard);
    CHECK(a_out < 0.05, "%s: arm A outside-ROI not clean vs target (%.3f)", ec->id, a_out);
    if (case_is_positive(ec)) {
        CHECK(b_full < 0.05 && b_max <= 1.0, "%s: positive B does not match full target (mean %.3f max %.0f)",
              ec->id, b_full, b_max);
        CHECK(b_guard < 0.05, "%s: positive B guard deviates from target (%.3f)", ec->id, b_guard);
        CHECK(b_out < 0.05, "%s: positive B outside ROI deviates from target (%.3f)", ec->id, b_out);
    } else if (case_is_sidefx(ec)) {
        CHECK(b_prim < 0.05 && b_max <= 1.0, "%s: sidefx B primary not at target (mean %.3f max %.0f)", ec->id,
              b_prim, b_max);
        CHECK(b_guard > guard_cost_min, "%s: sidefx guard degradation not visible (%.3f <= %.3f)", ec->id,
              b_guard, guard_cost_min);
        CHECK(b_out < 0.05, "%s: sidefx B outside ROI/guard degraded (%.3f)", ec->id, b_out);
    } else {
        CHECK(a_prim > a_prim_min && b_prim > a_prim_min,
              "%s: nochange must keep the same significant target error", ec->id);
        CHECK(a_guard < 0.05 && b_guard < 0.05, "%s: nochange guard must stay clean", ec->id);
    }
    free(rgb_off);
    free(rgb_on);
}

static void verify_color_to_gray(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                                 case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    size_t i;
    int neutral_bad = 0;
    double u_mean, v_mean, abs_off;
    double y_mean, y_std;
    int y_min, y_max;
    double y_span;

    verify_fullframe_style(ec, prim, guard, &refs->full_color, off, on, 20.0, 15.0);
    for (i = 0; i < Y_BYTES; ++i) {
        uint8_t *p = refs->full_color.rgb + i * 3u;
        if (p[0] != p[1] || p[1] != p[2]) {
            ++neutral_bad;
        }
    }
    CHECK(neutral_bad == 0, "%s: target neutral gray reference has %d non-neutral pixels", ec->id, neutral_bad);
    nv12_roi_chroma_stats(off, 0u, guard, &u_mean, &v_mean, &abs_off);
    CHECK(abs_off < 0.5, "%s: A guard chroma not neutral (%.2f)", ec->id, abs_off);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &abs_off);
    if (case_is_sidefx(ec)) {
        CHECK(abs_off > 30.0, "%s: sidefx guard color cast too weak (%.2f)", ec->id, abs_off);
    } else {
        CHECK(abs_off < 0.5, "%s: guard chroma unexpectedly modified (%.2f)", ec->id, abs_off);
    }
    nv12_roi_y_stats(off, 0u, guard, &y_mean, &y_std, &y_min, &y_max);
    y_span = (double)(y_max - y_min);
    nv12_roi_y_stats(on, 0u, guard, &y_mean, &y_std, &y_min, &y_max);
    if (case_is_sidefx(ec)) {
        CHECK((double)(y_max - y_min) < 160.0 && (double)(y_max - y_min) < 0.85 * y_span,
              "%s: sidefx guard luma range not compressed (span %.0f vs %.0f)", ec->id,
              (double)(y_max - y_min), y_span);
    } else {
        CHECK(dabs((double)(y_max - y_min) - y_span) < 0.5, "%s: guard gray steps changed in %s", ec->id,
              ec->variant_label);
    }
    if (g_print_keys) {
        (void)printf("KEY %s gray_steps_target_span=%.0f guard_chroma_abs_offset=%.2f\n", ec->id, y_span,
                     abs_off);
    }
}

static void verify_chart(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                         case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    static const int cols = 4;
    static const int rows = 4;
    static const int inset = 3;
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);
    uint8_t *rgb_on = nv12_frame_to_rgb(on, 0u);
    double ref_cells[16][3];
    double off_cells[16][3];
    double on_cells[16][3];
    double off_hue_sum = 0.0;
    double off_sat_sum = 0.0;
    double on_rgb_sum = 0.0;
    double off_rgb_sum = 0.0;
    double on_sat_sum = 0.0;
    double on_hue_sum = 0.0;
    int cell;
    double a_guard_ref;
    double b_guard_ref;
    double u_mean, v_mean, guard_abs;
    int flat_bad = 0;

    CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
    if (rgb_off == NULL || rgb_on == NULL) {
        free(rgb_off);
        free(rgb_on);
        return;
    }
    for (cell = 0; cell < 16; ++cell) {
        int col = cell % cols;
        int row = cell / cols;
        int flat = 0;
        double frac = cell_box_fraction(refs->color_chart.rgb, 0u, 0u, CASE_W, CASE_H, (uint32_t)cols,
                                        (uint32_t)rows, (uint32_t)inset, (uint32_t)col, (uint32_t)row, &flat);
        if (!flat || frac <= 0.0) {
            ++flat_bad;
        }
        sample_grid_cell_mean(refs->color_chart.rgb, 0u, 0u, CASE_W, CASE_H, (uint32_t)cols, (uint32_t)rows,
                              (uint32_t)inset, (uint32_t)col, (uint32_t)row, ref_cells[cell]);
        flat = 0;
        frac = cell_box_fraction(rgb_off, prim->x, prim->y, prim->w, prim->h, (uint32_t)cols, (uint32_t)rows,
                                 (uint32_t)inset, (uint32_t)col, (uint32_t)row, &flat);
        if (!flat || frac <= 0.0) {
            ++flat_bad;
        }
        sample_grid_cell_mean(rgb_off, prim->x, prim->y, prim->w, prim->h, (uint32_t)cols, (uint32_t)rows,
                              (uint32_t)inset, (uint32_t)col, (uint32_t)row, off_cells[cell]);
        flat = 0;
        frac = cell_box_fraction(rgb_on, prim->x, prim->y, prim->w, prim->h, (uint32_t)cols, (uint32_t)rows,
                                 (uint32_t)inset, (uint32_t)col, (uint32_t)row, &flat);
        if (!flat || frac <= 0.0) {
            ++flat_bad;
        }
        sample_grid_cell_mean(rgb_on, prim->x, prim->y, prim->w, prim->h, (uint32_t)cols, (uint32_t)rows,
                              (uint32_t)inset, (uint32_t)col, (uint32_t)row, on_cells[cell]);
    }
    CHECK(flat_bad == 0, "%s: chart cell sample boxes not flat/nonempty (%d)", ec->id, flat_bad);

    for (cell = 0; cell < 12; ++cell) {
        double rh, rs, rv, oh, os, ov, nh, ns, nv;
        int c;
        rgb_to_hsv_test(ref_cells[cell], &rh, &rs, &rv);
        rgb_to_hsv_test(off_cells[cell], &oh, &os, &ov);
        rgb_to_hsv_test(on_cells[cell], &nh, &ns, &nv);
        off_hue_sum += hue_distance_deg(oh, rh);
        off_sat_sum += dabs(os - rs);
        on_hue_sum += hue_distance_deg(nh, rh);
        on_sat_sum += dabs(ns - rs);
        for (c = 0; c < 3; ++c) {
            off_rgb_sum += dabs(off_cells[cell][c] - ref_cells[cell][c]) / 3.0 / 12.0;
            on_rgb_sum += dabs(on_cells[cell][c] - ref_cells[cell][c]) / 3.0 / 12.0;
        }
    }
    for (cell = 12; cell < 16; ++cell) {
        int c;
        for (c = 0; c < 3; ++c) {
            CHECK(dabs(off_cells[cell][c] - ref_cells[cell][c]) < 0.05,
                  "%s: neutral chart row cell %d changed in arm A", ec->id, cell);
            CHECK(dabs(on_cells[cell][c] - ref_cells[cell][c]) < 0.05,
                  "%s: neutral chart row cell %d changed in arm B", ec->id, cell);
        }
    }
    a_guard_ref = rgb_roi_mean_abs_diff(rgb_off, refs->color_chart.rgb, guard);
    b_guard_ref = rgb_roi_mean_abs_diff(rgb_on, refs->color_chart.rgb, guard);
    nv12_roi_chroma_stats(off, 0u, guard, &u_mean, &v_mean, &guard_abs);
    CHECK(guard_abs < 0.5 && a_guard_ref < 0.05, "%s: A guard not neutral/target", ec->id);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &guard_abs);
    if (ec->kind == K_HSV) {
        CHECK(off_hue_sum / 12.0 > 40.0, "%s: hue problem not significant (mean dH %.2f)", ec->id,
              off_hue_sum / 12.0);
        if (case_is_positive(ec) || case_is_sidefx(ec)) {
            CHECK(on_rgb_sum < 0.05 && on_hue_sum / 12.0 < 1.0,
                  "%s: B chart not at target (rgb %.3f dH %.2f)", ec->id, on_rgb_sum, on_hue_sum / 12.0);
        }
        if (case_is_positive(ec)) {
            CHECK(b_guard_ref < 0.05 && guard_abs < 0.5, "%s: positive guard not clean", ec->id);
        } else if (case_is_sidefx(ec)) {
            CHECK(b_guard_ref > 12.0 && guard_abs > 30.0, "%s: sidefx guard cast not visible (rgb %.2f chroma %.2f)",
                  ec->id, b_guard_ref, guard_abs);
        }
        if (g_print_keys) {
            (void)printf("KEY %s off_mean_hue_err=%.2f on_mean_hue_err=%.2f off_mean_sat_err=%.3f "
                         "guard_A_ref=%.2f guard_B_ref=%.2f guard_chroma_offset=%.2f\n",
                         ec->id, off_hue_sum / 12.0, on_hue_sum / 12.0, off_sat_sum / 12.0, a_guard_ref,
                         b_guard_ref, guard_abs);
        }
    } else {
        CHECK(off_sat_sum / 12.0 > 0.18, "%s: saturation problem not significant (mean dS %.3f)", ec->id,
              off_sat_sum / 12.0);
        if (case_is_positive(ec) || case_is_sidefx(ec)) {
            CHECK(on_rgb_sum < 0.05 && on_sat_sum / 12.0 < 0.01,
                  "%s: B chart not at target (rgb %.3f dS %.3f)", ec->id, on_rgb_sum, on_sat_sum / 12.0);
        }
        if (case_is_positive(ec)) {
            CHECK(b_guard_ref < 0.05 && guard_abs < 0.5, "%s: positive guard not clean", ec->id);
        } else if (case_is_sidefx(ec)) {
            CHECK(b_guard_ref > 12.0 && guard_abs > 30.0, "%s: sidefx guard cast not visible (rgb %.2f chroma %.2f)",
                  ec->id, b_guard_ref, guard_abs);
        }
        if (g_print_keys) {
            (void)printf("KEY %s off_mean_sat_err=%.3f on_mean_sat_err=%.3f off_mean_hue_err=%.2f "
                         "guard_A_ref=%.2f guard_B_ref=%.2f guard_chroma_offset=%.2f\n",
                         ec->id, off_sat_sum / 12.0, on_sat_sum / 12.0, off_hue_sum / 12.0, a_guard_ref,
                         b_guard_ref, guard_abs);
        }
    }
    CHECK(off_rgb_sum > 8.0, "%s: A chart target error too small (%.3f)", ec->id, off_rgb_sum);
    if (case_is_nochange(ec)) {
        CHECK(off_hue_sum / 12.0 > 40.0 || off_sat_sum / 12.0 > 0.18,
              "%s: nochange chart defect not significant", ec->id);
    }
    free(rgb_off);
    free(rgb_on);
}

static void verify_contrast_brightness(const expected_case *ec, const expected_roi *prim,
                                       const expected_roi *guard, case_refs *refs, const nv12_seq *off,
                                       const nv12_seq *on)
{
    double off_mean, off_std, on_mean, on_std;
    int off_min, off_max, on_min, on_max;
    int off_prim_span;
    int on_prim_span;
    double u_mean, v_mean, abs_off;
    double ref_mean, ref_std;
    int ref_min, ref_max;
    double ref_y_span;
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);
    uint8_t *rgb_on = nv12_frame_to_rgb(on, 0u);

    verify_fullframe_style(ec, prim, guard, &refs->full_color, off, on, 25.0, 15.0);
    CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
    if (rgb_off == NULL || rgb_on == NULL) {
        free(rgb_off);
        free(rgb_on);
        return;
    }
    rgb_luma_stats(refs->full_color.rgb, prim, &ref_mean, &ref_std, &ref_min, &ref_max);
    ref_y_span = (double)(ref_max - ref_min);
    rgb_luma_stats(rgb_off, prim, &off_mean, &off_std, &off_min, &off_max);
    nv12_roi_y_stats(off, 0u, prim, &off_mean, &off_std, &off_min, &off_max);
    nv12_roi_y_stats(on, 0u, prim, &on_mean, &on_std, &on_min, &on_max);
    off_prim_span = off_max - off_min;
    on_prim_span = on_max - on_min;
    CHECK(ref_y_span > 150.0, "%s: target tone step span too small (%.0f)", ec->id, ref_y_span);
    CHECK((double)off_prim_span < 0.75 * ref_y_span,
          "%s: A tone step contrast not clearly reduced (%d..%d vs target luma span %.0f)", ec->id, off_min,
          off_max, ref_y_span);
    if (case_is_positive(ec) || case_is_sidefx(ec)) {
        CHECK(on_prim_span > 160, "%s: B tone step span not at target (%d..%d)", ec->id, on_min, on_max);
    } else {
        CHECK(dabs((double)on_prim_span - (double)off_prim_span) < 0.5,
              "%s: nochange B tone span differs from A", ec->id);
    }
    nv12_roi_y_stats(off, 0u, guard, &off_mean, &off_std, &off_min, &off_max);
    nv12_roi_y_stats(on, 0u, guard, &on_mean, &on_std, &on_min, &on_max);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &abs_off);
    if (case_is_sidefx(ec)) {
        CHECK(on_std < 1.0, "%s: sidefx guard detail not flattened (Y std %.2f)", ec->id, on_std);
        CHECK(abs_off > 30.0, "%s: sidefx guard color cast too weak (%.2f)", ec->id, abs_off);
    } else {
        CHECK(off_std > 15.0 && on_std > 15.0, "%s: guard detail missing (std %.2f/%.2f)", ec->id, off_std,
              on_std);
    }
    if (g_print_keys) {
        (void)printf("KEY %s ref_luma_mean=%.2f A_luma_span=%d B_luma_span=%d guard_A_std=%.2f "
                     "guard_B_std=%.2f guard_chroma_offset=%.2f\n",
                     ec->id, ref_mean, off_prim_span, on_prim_span, off_std, on_std, abs_off);
    }
    free(rgb_off);
    free(rgb_on);
}

static void verify_gamma(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                         case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    double off_mean, off_std, on_mean, on_std, ref_mean, ref_std;
    int off_min, off_max, on_min, on_max, ref_min, ref_max;
    double u_mean, v_mean, abs_off;
    int distinct_off;
    int distinct_on;
    int distinct_off_guard;
    int distinct_on_guard;
    int max_jump_off;
    int max_jump_on;
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);

    verify_fullframe_style(ec, prim, guard, &refs->full_color, off, on, 30.0, 12.0);
    CHECK(rgb_off != NULL, "%s: allocation failed", ec->id);
    if (rgb_off == NULL) {
        return;
    }
    rgb_luma_stats(refs->full_color.rgb, prim, &ref_mean, &ref_std, &ref_min, &ref_max);
    nv12_roi_y_stats(off, 0u, prim, &off_mean, &off_std, &off_min, &off_max);
    nv12_roi_y_stats(on, 0u, prim, &on_mean, &on_std, &on_min, &on_max);
    CHECK(ref_max - ref_min > 120, "%s: target ramp range too small", ec->id);
    CHECK(off_max - off_min > 120, "%s: A ramp not a full ramp (%d..%d)", ec->id, off_min, off_max);
    CHECK(ref_mean - off_mean > 25.0, "%s: A wrong gamma not clearly darker than target (%.2f vs %.2f)", ec->id,
          off_mean, ref_mean);
    if (case_is_positive(ec) || case_is_sidefx(ec)) {
        CHECK(dabs(on_mean - ref_mean) < 10.0, "%s: B ramp mean not at target (%.2f vs %.2f)", ec->id, on_mean,
              ref_mean);
    } else {
        CHECK(dabs(on_mean - off_mean) < 0.01, "%s: nochange B ramp mean differs from A", ec->id);
    }
    distinct_off = nv12_roi_y_distinct(off, 0u, prim);
    distinct_on = nv12_roi_y_distinct(on, 0u, prim);
    CHECK(distinct_off == 16 && distinct_on == 16, "%s: ramp steps not 16 distinct (%d/%d)", ec->id,
          distinct_off, distinct_on);
    distinct_off_guard = nv12_roi_y_distinct(off, 0u, guard);
    distinct_on_guard = nv12_roi_y_distinct(on, 0u, guard);
    max_jump_off = max_row_to_row_y_diff(off, 0u, guard);
    max_jump_on = max_row_to_row_y_diff(on, 0u, guard);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &abs_off);
    if (case_is_sidefx(ec)) {
        CHECK(distinct_on_guard <= 4 && max_jump_on >= 30,
              "%s: sidefx guard banding not clearly visible (levels %d jump %d)", ec->id, distinct_on_guard,
              max_jump_on);
        CHECK(abs_off > 30.0, "%s: sidefx guard cast too weak (%.2f)", ec->id, abs_off);
    } else {
        CHECK(distinct_off_guard > 20 && distinct_on_guard > 20,
              "%s: guard gradient banded unexpectedly (%d/%d)", ec->id, distinct_off_guard, distinct_on_guard);
        CHECK(max_jump_off <= 4 && max_jump_on <= 4, "%s: guard gradient not smooth (jump %d/%d)", ec->id,
              max_jump_off, max_jump_on);
    }
    if (g_print_keys) {
        (void)printf("KEY %s ref_ramp_mean=%.2f A_ramp_mean=%.2f B_ramp_mean=%.2f guard_levels_A=%d "
                     "guard_levels_B=%d guard_max_jump_A=%d guard_max_jump_B=%d\n",
                     ec->id, ref_mean, off_mean, on_mean, distinct_off_guard, distinct_on_guard, max_jump_off,
                     max_jump_on);
    }
    free(rgb_off);
}

static void verify_color_transform(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                                   case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    double off_mean, off_std, on_mean, on_std;
    int off_min, off_max, on_min, on_max;
    double u_mean, v_mean, abs_off;
    double off_span;
    double on_span;
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);

    verify_fullframe_style(ec, prim, guard, &refs->full_color, off, on, 25.0, 12.0);
    nv12_roi_y_stats(off, 0u, guard, &off_mean, &off_std, &off_min, &off_max);
    nv12_roi_y_stats(on, 0u, guard, &on_mean, &on_std, &on_min, &on_max);
    off_span = (double)(off_max - off_min);
    on_span = (double)(on_max - on_min);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &abs_off);
    CHECK(off_min <= 25 && off_max >= 223, "%s: A range guard not full range (%d..%d)", ec->id, off_min, off_max);
    if (case_is_sidefx(ec)) {
        CHECK(on_span < 0.75 * off_span, "%s: sidefx guard range not compressed (%.0f vs %.0f)", ec->id, on_span,
              off_span);
        CHECK(abs_off > 30.0, "%s: sidefx guard cast too weak (%.2f)", ec->id, abs_off);
    } else {
        CHECK(dabs(on_span - off_span) < 0.5, "%s: range guard changed unexpectedly in %s", ec->id,
              ec->variant_label);
    }
    if (g_print_keys) {
        (void)printf("KEY %s guard_A_span=%.0f guard_B_span=%.0f guard_chroma_offset=%.2f A_prim_ref=%.2f\n",
                     ec->id, off_span, on_span, abs_off,
                     rgb_off != NULL ? rgb_roi_mean_abs_diff(rgb_off, refs->full_color.rgb, prim) : -1.0);
    }
    free(rgb_off);
}

static void verify_dehaze(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                          case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    uint8_t *rgb_off = nv12_frame_to_rgb(off, 0u);
    uint8_t *rgb_on = nv12_frame_to_rgb(on, 0u);
    double ref_mean, ref_std, off_mean, off_std, on_mean, on_std;
    int ref_min, ref_max, off_min, off_max, on_min, on_max;
    double u_mean, v_mean, abs_off;
    double grad_off;
    double grad_on;

    verify_fullframe_style(ec, prim, guard, &refs->full_color, off, on, 15.0, 15.0);
    CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
    if (rgb_off == NULL || rgb_on == NULL) {
        free(rgb_off);
        free(rgb_on);
        return;
    }
    rgb_luma_stats(refs->full_color.rgb, prim, &ref_mean, &ref_std, &ref_min, &ref_max);
    rgb_luma_stats(rgb_off, prim, &off_mean, &off_std, &off_min, &off_max);
    rgb_luma_stats(rgb_on, prim, &on_mean, &on_std, &on_min, &on_max);
    CHECK(ref_std > 15.0, "%s: target haze-free contrast too low (std %.2f)", ec->id, ref_std);
    CHECK(off_std < 0.65 * ref_std, "%s: A haze contrast not clearly reduced (std %.2f vs %.2f)", ec->id,
          off_std, ref_std);
    grad_off = nv12_roi_mean_abs_grad_x(off, 0u, guard);
    grad_on = nv12_roi_mean_abs_grad_x(on, 0u, guard);
    nv12_roi_chroma_stats(on, 0u, guard, &u_mean, &v_mean, &abs_off);
    if (case_is_sidefx(ec)) {
        CHECK(grad_on > 1.5 * grad_off, "%s: sidefx guard noise/halo not clearly stronger (%.2f vs %.2f)", ec->id,
              grad_on, grad_off);
        CHECK(abs_off > 10.0, "%s: sidefx guard cast too weak (%.2f)", ec->id, abs_off);
    } else {
        CHECK(dabs(grad_on - grad_off) < 0.01, "%s: guard detail changed unexpectedly (%s)", ec->id,
              ec->variant_label);
    }
    if (g_print_keys) {
        (void)printf("KEY %s ref_primary_luma_std=%.2f A_primary_luma_std=%.2f A_primary_ref=%.2f "
                     "guard_grad_A=%.3f guard_grad_B=%.3f\n",
                     ec->id, ref_std, off_std,
                     rgb_roi_mean_abs_diff(rgb_off, refs->full_color.rgb, prim), grad_off, grad_on);
    }
    free(rgb_off);
    free(rgb_on);
}

static void verify_adaptive_gamma(const expected_case *ec, const expected_roi *prim, const expected_roi *guard,
                                  case_refs *refs, const nv12_seq *off, const nv12_seq *on)
{
    double dark_mean, dark_std, bright_mean, bright_std;
    int dark_min, dark_max, bright_min, bright_max;
    double off_err_dark = 0.0;
    double off_err_bright = 0.0;
    double on_err_guard_sum = 0.0;
    double positive_max_err = 0.0;
    double dark_on_luma = 0.0;
    double bright_on_luma = 0.0;
    double dark_off_luma = 0.0;
    double bright_off_luma = 0.0;
    double flicker_amp = 0.0;
    uint32_t k;
    uint32_t f;

    rgb_luma_stats(refs->dark.rgb, prim, &dark_mean, &dark_std, &dark_min, &dark_max);
    rgb_luma_stats(refs->bright.rgb, prim, &bright_mean, &bright_std, &bright_min, &bright_max);
    CHECK(bright_mean - dark_mean > 50.0, "%s: ref.dark/ref.bright mean luma not separated enough", ec->id);
    CHECK(dark_std > 15.0 && bright_std > 15.0, "%s: dark/bright target refs degenerate", ec->id);

    /* Warmup preamble: identical across arms, static across frames 0-1, and
     * clearly distinct from scored dark/bright frames. */
    CHECK(frame_bytes_equal_between(off, 0u, on, 0u) && frame_bytes_equal_between(off, 1u, on, 1u),
          "%s: warmup frames differ between arms", ec->id);
    CHECK(frames_byte_equal(off, 0u, 1u), "%s: warmup preamble frames not stable", ec->id);
    CHECK(!frames_byte_equal(off, 0u, 2u), "%s: warmup frame indistinguishable from scored frames", ec->id);

    for (f = 1u; f < 10u; ++f) {
        CHECK(frame_region_equal(off, 0u, f, guard), "%s: A flicker guard not static (frame %u)", ec->id,
              (unsigned)f);
        if (case_is_positive(ec) || case_is_nochange(ec)) {
            CHECK(frame_region_equal(on, 0u, f, guard), "%s: B flicker guard not static in %s", ec->id,
                  ec->variant_label);
        }
    }
    if (case_is_sidefx(ec)) {
        CHECK(frame_region_equal(on, 0u, 1u, guard), "%s: sidefx warmup guard should stay static", ec->id);
        CHECK(!frame_region_equal(on, 2u, 3u, guard), "%s: sidefx flicker guard does not flicker", ec->id);
        CHECK(frame_region_equal(on, 2u, 4u, guard), "%s: sidefx flicker guard alternation inconsistent", ec->id);
    }

    for (k = 0u; k < 8u; ++k) {
        uint32_t frame = 2u + k;
        int is_dark = (k < 4u);
        const rgb_img *ref = is_dark ? &refs->dark : &refs->bright;
        uint8_t *rgb_off = nv12_frame_to_rgb(off, frame);
        uint8_t *rgb_on = nv12_frame_to_rgb(on, frame);
        double off_err;
        double on_prim_err;
        double on_guard_err;
        double off_guard_err;
        double full_on_err;
        double y_mean, y_std;
        int y_min, y_max;

        CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
        if (rgb_off == NULL || rgb_on == NULL) {
            free(rgb_off);
            free(rgb_on);
            return;
        }
        off_err = rgb_roi_mean_abs_diff(rgb_off, ref->rgb, prim);
        on_prim_err = rgb_roi_mean_abs_diff(rgb_on, ref->rgb, prim);
        on_guard_err = rgb_roi_mean_abs_diff(rgb_on, ref->rgb, guard);
        off_guard_err = rgb_roi_mean_abs_diff(rgb_off, ref->rgb, guard);
        full_on_err = rgb_full_mean_abs_diff(rgb_on, ref->rgb);

        CHECK(off_err > 20.0, "%s: A target error too small on scored frame %u (%.2f)", ec->id, (unsigned)frame,
              off_err);
        CHECK(off_guard_err < 0.05, "%s: A guard deviates from target on frame %u (%.2f)", ec->id,
              (unsigned)frame, off_guard_err);
        if (is_dark) {
            off_err_dark += off_err;
        } else {
            off_err_bright += off_err;
        }
        if (case_is_positive(ec)) {
            if (full_on_err > positive_max_err) {
                positive_max_err = full_on_err;
            }
            CHECK(full_on_err < 0.05 && on_prim_err < 0.05 && on_guard_err < 0.05,
                  "%s: positive B does not match %s target on frame %u", ec->id,
                  is_dark ? "ref.dark" : "ref.bright", (unsigned)frame);
        } else if (case_is_sidefx(ec)) {
            CHECK(on_prim_err < 0.05, "%s: sidefx B primary not at target on frame %u", ec->id,
                  (unsigned)frame);
            CHECK(on_guard_err > 50.0, "%s: sidefx flicker guard deviation too small on frame %u (%.2f)", ec->id,
                  (unsigned)frame, on_guard_err);
            on_err_guard_sum += on_guard_err;
        } else {
            CHECK(on_prim_err > 20.0, "%s: nochange B primary must keep target error on frame %u", ec->id,
                  (unsigned)frame);
            CHECK(on_guard_err < 0.05, "%s: nochange B guard must stay clean on frame %u", ec->id,
                  (unsigned)frame);
        }
        nv12_roi_y_stats(off, frame, prim, &y_mean, &y_std, &y_min, &y_max);
        if (is_dark) {
            dark_off_luma += y_mean;
        } else {
            bright_off_luma += y_mean;
        }
        nv12_roi_y_stats(on, frame, prim, &y_mean, &y_std, &y_min, &y_max);
        if (is_dark) {
            dark_on_luma += y_mean;
        } else {
            bright_on_luma += y_mean;
        }
        nv12_roi_y_stats(on, frame, guard, &y_mean, &y_std, &y_min, &y_max);
        if (case_is_sidefx(ec)) {
            double expect = ((k % 2u) == 0u) ? 64.0 : 192.0;
            CHECK(dabs(y_mean - expect) < 0.5, "%s: sidefx guard flicker luma %.2f != %.1f", ec->id, y_mean,
                  expect);
        } else {
            CHECK(dabs(y_mean - 128.0) < 0.5, "%s: guard luma %.2f not static 128", ec->id, y_mean);
        }
        free(rgb_off);
        free(rgb_on);
    }
    if (case_is_sidefx(ec)) {
        double ym0, ys0, ym1, ys1;
        int mn0, mx0, mn1, mx1;
        nv12_roi_y_stats(on, 2u, guard, &ym0, &ys0, &mn0, &mx0);
        nv12_roi_y_stats(on, 3u, guard, &ym1, &ys1, &mn1, &mx1);
        flicker_amp = dabs(ym1 - ym0);
        CHECK(flicker_amp > 100.0, "%s: flicker amplitude too small (%.2f)", ec->id, flicker_amp);
        CHECK(on_err_guard_sum / 8.0 > 50.0, "%s: sidefx guard average deviation too small (%.2f)", ec->id,
              on_err_guard_sum / 8.0);
    }
    CHECK(off_err_dark / 4.0 > 20.0 && off_err_bright / 4.0 > 20.0,
          "%s: A dark/bright target errors not significant", ec->id);
    CHECK(bright_on_luma / 4.0 - dark_on_luma / 4.0 > 50.0,
          "%s: scored scene not first-half dark / second-half bright in B", ec->id);
    CHECK(bright_off_luma / 4.0 - dark_off_luma / 4.0 > 50.0,
          "%s: scored scene not first-half dark / second-half bright in A", ec->id);
    if (g_print_keys) {
        (void)printf("KEY %s ref_dark_primary_luma=%.2f ref_bright_primary_luma=%.2f "
                     "A_err_dark=%.2f A_err_bright=%.2f B_pos_max_err=%.3f flicker_amp=%.2f\n",
                     ec->id, dark_mean, bright_mean, off_err_dark / 4.0, off_err_bright / 4.0, positive_max_err,
                     flicker_amp);
    }
}

static void verify_temperature_compensation(const expected_case *ec, const expected_roi *prim,
                                            const expected_roi *guard, case_refs *refs, const nv12_seq *off,
                                            const nv12_seq *on)
{
    double ref_mean, ref_std;
    int ref_min, ref_max;
    double first_err = 0.0;
    double prev_err = 0.0;
    double hot_err = 0.0;
    double prev_chroma_drift = -1.0;
    double hot_chroma_drift = 0.0;
    double hot_guard_err = 0.0;
    double positive_max_err = 0.0;
    double off_y_mean0 = 0.0;
    int have_y0 = 0;
    uint32_t k;

    rgb_luma_stats(refs->full_color.rgb, prim, &ref_mean, &ref_std, &ref_min, &ref_max);
    CHECK(ref_std > 10.0, "%s: fixed target reference degenerate (std %.2f)", ec->id, ref_std);

    CHECK(frame_bytes_equal_between(off, 0u, on, 0u) && frame_bytes_equal_between(off, 1u, on, 1u),
          "%s: warmup frames differ between arms", ec->id);
    CHECK(frames_byte_equal(off, 0u, 1u), "%s: warmup preamble frames not stable", ec->id);
    CHECK(!frames_byte_equal(off, 0u, 2u), "%s: warmup frame indistinguishable from scored frames", ec->id);
    for (k = 1u; k < 8u; ++k) {
        CHECK(frame_region_equal(off, 2u, 2u + k, guard), "%s: A color guard not static at scored frame %u",
              ec->id, (unsigned)(2u + k));
        if (case_is_positive(ec) || case_is_nochange(ec)) {
            CHECK(frame_region_equal(on, 2u, 2u + k, guard), "%s: B color guard not static in %s", ec->id,
                  ec->variant_label);
        }
    }

    for (k = 0u; k < 8u; ++k) {
        uint32_t frame = 2u + k;
        uint8_t *rgb_off = nv12_frame_to_rgb(off, frame);
        uint8_t *rgb_on = nv12_frame_to_rgb(on, frame);
        double off_err;
        double on_prim_err;
        double off_guard_err;
        double on_guard_err;
        double full_on_err;
        double chroma_drift;
        double prev_chroma_primary;
        double y_mean, y_std;
        int y_min, y_max;

        CHECK(rgb_off != NULL && rgb_on != NULL, "%s: allocation failed", ec->id);
        if (rgb_off == NULL || rgb_on == NULL) {
            free(rgb_off);
            free(rgb_on);
            return;
        }
        off_err = rgb_roi_mean_abs_diff(rgb_off, refs->full_color.rgb, prim);
        on_prim_err = rgb_roi_mean_abs_diff(rgb_on, refs->full_color.rgb, prim);
        off_guard_err = rgb_roi_mean_abs_diff(rgb_off, refs->full_color.rgb, guard);
        on_guard_err = rgb_roi_mean_abs_diff(rgb_on, refs->full_color.rgb, guard);
        full_on_err = rgb_full_mean_abs_diff(rgb_on, refs->full_color.rgb);
        chroma_drift = roi_mean_abs_chroma_diff(off, frame, on, frame, guard);
        prev_chroma_primary = roi_mean_abs_chroma_diff(off, 2u, off, frame, prim);

        CHECK(roi_y_plane_equal(off, frame, on, frame, guard),
              "%s: color_x drift must be chromatic, guard Y changed at frame %u", ec->id, (unsigned)frame);
        CHECK(off_guard_err < 0.05, "%s: A guard not clean at frame %u (%.2f)", ec->id, (unsigned)frame,
              off_guard_err);
        nv12_roi_y_stats(off, frame, prim, &y_mean, &y_std, &y_min, &y_max);
        if (!have_y0) {
            off_y_mean0 = y_mean;
            have_y0 = 1;
        } else {
            CHECK(dabs(y_mean - off_y_mean0) < 0.01,
                  "%s: A primary drift must be chromatic but Y mean changed at frame %u", ec->id,
                  (unsigned)frame);
        }
        if (k == 0u) {
            first_err = off_err;
            prev_err = off_err;
            CHECK(off_err > 1.0, "%s: cold frame A target error too small (%.3f)", ec->id, off_err);
            CHECK(prev_chroma_primary < 0.01, "%s: cold frame A primary drift not near zero", ec->id);
        } else {
            CHECK(off_err > prev_err + 1.0,
                  "%s: A primary drift with fixed target not increasing cold->hot at frame %u", ec->id,
                  (unsigned)frame);
            prev_err = off_err;
            CHECK(prev_chroma_primary > 3.0 * (double)k - 0.5,
                  "%s: A primary chromatic drift too small at frame %u (%.2f)", ec->id, (unsigned)frame,
                  prev_chroma_primary);
        }
        if (case_is_positive(ec)) {
            if (full_on_err > positive_max_err) {
                positive_max_err = full_on_err;
            }
            CHECK(full_on_err < 0.05 && on_prim_err < 0.05 && on_guard_err < 0.05,
                  "%s: positive B does not match fixed target at frame %u", ec->id, (unsigned)frame);
        } else if (case_is_sidefx(ec)) {
            CHECK(on_prim_err < 0.05, "%s: sidefx B primary not at fixed target at frame %u", ec->id,
                  (unsigned)frame);
            if (k == 0u) {
                CHECK(chroma_drift < 0.01 && on_guard_err < 0.05,
                      "%s: sidefx cold frame guard should match target", ec->id);
            } else {
                CHECK(chroma_drift > prev_chroma_drift + 5.0,
                      "%s: sidefx guard color drift not growing cold->hot at frame %u", ec->id,
                      (unsigned)frame);
                CHECK(on_guard_err > 3.0, "%s: sidefx guard target error too small at frame %u (%.2f)", ec->id,
                      (unsigned)frame, on_guard_err);
            }
            prev_chroma_drift = chroma_drift;
            hot_guard_err = on_guard_err;
        } else {
            CHECK(on_prim_err > 1.0 && on_guard_err < 0.05,
                  "%s: nochange B must keep primary drift with clean guard at frame %u", ec->id,
                  (unsigned)frame);
        }
        if (k == 7u) {
            hot_err = off_err;
            hot_chroma_drift = chroma_drift;
        }
        free(rgb_off);
        free(rgb_on);
    }
    CHECK(hot_err > 20.0 && hot_err > first_err + 15.0,
          "%s: A cold->hot target error growth too small (%.2f -> %.2f)", ec->id, first_err, hot_err);
    if (case_is_sidefx(ec)) {
        CHECK(hot_chroma_drift > 40.0 && hot_guard_err > 20.0,
              "%s: sidefx guard chromatic cost too small (chroma %.2f rgb %.2f)", ec->id, hot_chroma_drift,
              hot_guard_err);
    }
    if (case_is_positive(ec)) {
        CHECK(positive_max_err < 0.05, "%s: positive B target mismatch %.3f", ec->id, positive_max_err);
    }
    if (g_print_keys) {
        (void)printf("KEY %s ref_primary_luma_std=%.2f A_err_cold=%.2f A_err_hot=%.2f "
                     "guard_drift_hot_chroma=%.2f guard_drift_hot_rgb=%.2f B_pos_max_err=%.3f\n",
                     ec->id, ref_std, first_err, hot_err, hot_chroma_drift, hot_guard_err, positive_max_err);
    }
}

/* ------------------------------------------------------------------------- */
/* Full case verification                                                    */
/* ------------------------------------------------------------------------- */

static void verify_case(const char *root, const expected_case *ec)
{
    char case_dir[TEST_MAX_PATH];
    char manifest_path[TEST_MAX_PATH];
    char off_path[TEST_MAX_PATH];
    char on_path[TEST_MAX_PATH];
    char err[256];
    t_manifest m;
    case_refs refs;
    nv12_seq off;
    nv12_seq on;
    const expected_roi *prim = roi_by_role(ec, "primary");
    const expected_roi *guard = roi_by_role(ec, "guard");
    uint32_t f;
    size_t guard_changed_union = 0;
    int parsed;

    CHECK(join_path(case_dir, sizeof(case_dir), root, ec->id), "%s: case path overflow", ec->id);
    CHECK(join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini"), "%s: manifest path overflow",
          ec->id);
    CHECK(join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12"), "%s: off path overflow", ec->id);
    CHECK(join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12"), "%s: on path overflow", ec->id);
    if (!is_directory(case_dir) || !is_regular_file(manifest_path) || !is_regular_file(off_path) ||
        !is_regular_file(on_path)) {
        CHECK(0, "%s: case directory/manifest/media missing", ec->id);
        return;
    }
    err[0] = '\0';
    parsed = parse_manifest_file(manifest_path, &m, err, sizeof(err));
    CHECK(parsed == 0, "%s: manifest parse failed: %s", ec->id, err);
    if (parsed != 0) {
        return;
    }
    verify_manifest_against_expected(&m, ec);
    CHECK(load_case_refs(case_dir, &m, &refs), "%s: failed to load references", ec->id);
    verify_refs_common(root, case_dir, ec, &m, &refs);

    if (ec->refs[0].is_chart) {
        CHECK(refs.has_color_chart, "%s: color_chart ref missing", ec->id);
    } else if (ec->kind == K_ADAPTIVE_GAMMA) {
        CHECK(refs.has_dark && refs.has_bright, "%s: dark/bright refs missing", ec->id);
    } else {
        CHECK(refs.has_full_color, "%s: full_color ref missing", ec->id);
    }

    CHECK(load_nv12(off_path, ec->frames, &off), "%s: failed to load off.nv12 (size %lld expected)",
          ec->id, (long long)((uint64_t)ec->frames * FRAME_BYTES));
    CHECK(load_nv12(on_path, ec->frames, &on), "%s: failed to load on.nv12 (size %lld expected)", ec->id,
          (long long)((uint64_t)ec->frames * FRAME_BYTES));
    if (off.data == NULL || on.data == NULL) {
        free_nv12(&off);
        free_nv12(&on);
        free_case_refs(&refs);
        return;
    }
    if (case_is_nochange(ec)) {
        CHECK(files_equal(off_path, on_path), "%s: nochange A/B media not byte-identical", ec->id);
    }

    /* Every generated arm frame and target reference lies strictly inside
     * 1..254 RGB: no clipped pixels; 100% valid non-clipped area. */
    {
        int clipped_refs = 0;
        int clipped_arms = 0;
        if (refs.has_full_color) {
            clipped_refs += rgb_img_clip_count(&refs.full_color, NULL, NULL);
        }
        if (refs.has_color_chart) {
            clipped_refs += rgb_img_clip_count(&refs.color_chart, NULL, NULL);
        }
        if (refs.has_dark) {
            clipped_refs += rgb_img_clip_count(&refs.dark, NULL, NULL);
        }
        if (refs.has_bright) {
            clipped_refs += rgb_img_clip_count(&refs.bright, NULL, NULL);
        }
        for (f = 0; f < ec->frames; ++f) {
            clipped_arms += nv12_frame_clip_count(&off, f);
            clipped_arms += nv12_frame_clip_count(&on, f);
        }
        CHECK(clipped_refs == 0, "%s: target refs have %d clipped channel values", ec->id, clipped_refs);
        CHECK(clipped_arms == 0, "%s: arm media has %d clipped channel values", ec->id, clipped_arms);
    }

    /* Changed-pixel masks: positive changes only in primary; sidefx changes
     * only in primary+guard with degradation confined to guard; nochange has
     * zero changed pixels; warmup frames are identical across arms. */
    for (f = 0; f < ec->frames; ++f) {
        diff_counts dc = count_frame_diff(&off, f, &on, f, ec);
        if (case_is_nochange(ec)) {
            CHECK(dc.total == 0, "%s: nochange frame %u has %u changed pixels", ec->id, (unsigned)f,
                  (unsigned)dc.total);
            CHECK(frame_bytes_equal_between(&off, f, &on, f),
                  "%s: nochange frame %u not byte-identical across arms", ec->id, (unsigned)f);
        } else if (f < ec->start_frame) {
            CHECK(dc.total == 0 && frame_bytes_equal_between(&off, f, &on, f),
                  "%s: warmup frame %u changed between arms", ec->id, (unsigned)f);
        } else {
            CHECK(dc.outside == 0, "%s: frame %u changed outside ROIs (%u px)", ec->id, (unsigned)f,
                  (unsigned)dc.outside);
            CHECK(dc.primary > 0, "%s: frame %u primary unchanged", ec->id, (unsigned)f);
            if (case_is_positive(ec)) {
                CHECK(dc.guard == 0, "%s: positive frame %u changed in guard (%u px)", ec->id, (unsigned)f,
                      (unsigned)dc.guard);
            } else if (case_is_sidefx(ec)) {
                guard_changed_union += dc.guard;
            }
        }
    }
    if (case_is_sidefx(ec)) {
        CHECK(guard_changed_union > 0, "%s: sidefx has no changed pixels in guard", ec->id);
    }

    switch (ec->kind) {
    case K_COLOR_TO_GRAY:
        verify_color_to_gray(ec, prim, guard, &refs, &off, &on);
        break;
    case K_HSV:
    case K_SATURATION:
        verify_chart(ec, prim, guard, &refs, &off, &on);
        break;
    case K_CONTRAST_BRIGHTNESS:
        verify_contrast_brightness(ec, prim, guard, &refs, &off, &on);
        break;
    case K_GAMMA:
        verify_gamma(ec, prim, guard, &refs, &off, &on);
        break;
    case K_ADAPTIVE_GAMMA:
        verify_adaptive_gamma(ec, prim, guard, &refs, &off, &on);
        break;
    case K_COLOR_TRANSFORM:
        verify_color_transform(ec, prim, guard, &refs, &off, &on);
        break;
    case K_DEHAZE:
        verify_dehaze(ec, prim, guard, &refs, &off, &on);
        break;
    case K_TEMPERATURE_COMPENSATION:
        verify_temperature_compensation(ec, prim, guard, &refs, &off, &on);
        break;
    default:
        CHECK(0, "%s: unknown expected kind", ec->id);
        break;
    }

    free_nv12(&off);
    free_nv12(&on);
    free_case_refs(&refs);
}

static size_t build_expected_files(char expected[][TEST_MAX_PATH], size_t cap)
{
    size_t n = 0;
    size_t i;
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        const expected_case *ec = &g_expected[i];
        size_t j;
        if (n + 3u + ec->ref_count > cap) {
            return 0;
        }
        (void)snprintf(expected[n++], TEST_MAX_PATH, "%s/manifest.ini", ec->id);
        (void)snprintf(expected[n++], TEST_MAX_PATH, "%s/media/off.nv12", ec->id);
        (void)snprintf(expected[n++], TEST_MAX_PATH, "%s/media/on.nv12", ec->id);
        for (j = 0; j < ec->ref_count; ++j) {
            (void)snprintf(expected[n++], TEST_MAX_PATH, "%s/%s", ec->id, ec->refs[j].path);
        }
    }
    qsort(expected, n, TEST_MAX_PATH, cmp_strings);
    return n;
}

static void verify_tree_exact(const char *root)
{
    scan_ctx ctx;
    char expected[TEST_MAX_FILES][TEST_MAX_PATH];
    size_t expected_count;
    size_t i;
    long manifest_bytes = 0;
    long nv12_bytes = 0;
    long ppm_bytes = 0;
    long total_bytes = 0;
    size_t manifest_files = 0;
    size_t nv12_files = 0;
    size_t ppm_files = 0;

    CHECK(scan_tree(root, &ctx), "scan_tree failed for %s", root);
    CHECK(ctx.count == EXPECTED_FILE_COUNT, "%s: file count %u != %u", root, (unsigned)ctx.count,
          (unsigned)EXPECTED_FILE_COUNT);
    expected_count = build_expected_files(expected, TEST_MAX_FILES);
    CHECK(expected_count == EXPECTED_FILE_COUNT, "expected file list count wrong (%u)", (unsigned)expected_count);
    CHECK(ctx.count == expected_count, "%s: generated count %u != expected list %u", root, (unsigned)ctx.count,
          (unsigned)expected_count);
    for (i = 0; i < ctx.count && i < expected_count; ++i) {
        CHECK(strcmp(ctx.paths[i], expected[i]) == 0, "%s: unexpected file '%s' (expected '%s')", root,
              ctx.paths[i], expected[i]);
    }
    for (i = 0; i < ctx.count; ++i) {
        const char *p = ctx.paths[i];
        size_t len = strlen(p);
        total_bytes += ctx.sizes[i];
        if (len >= 12u && strcmp(p + len - 12u, "manifest.ini") == 0) {
            manifest_bytes += ctx.sizes[i];
            ++manifest_files;
        } else if (len >= 5u && strcmp(p + len - 5u, ".nv12") == 0) {
            nv12_bytes += ctx.sizes[i];
            ++nv12_files;
        } else if (len >= 4u && strcmp(p + len - 4u, ".ppm") == 0) {
            ppm_bytes += ctx.sizes[i];
            ++ppm_files;
        } else {
            CHECK(0, "%s: unexpected file extension '%s'", root, p);
        }
    }
    CHECK(manifest_files == 27u && manifest_bytes == EXPECTED_MANIFEST_BYTES,
          "%s: manifest files/bytes %u/%ld != 27/%lld", root, (unsigned)manifest_files, manifest_bytes,
          (long long)EXPECTED_MANIFEST_BYTES);
    CHECK(nv12_files == 54u && nv12_bytes == EXPECTED_MEDIA_BYTES,
          "%s: nv12 files/bytes %u/%ld != 54/%lld", root, (unsigned)nv12_files, nv12_bytes,
          (long long)EXPECTED_MEDIA_BYTES);
    CHECK(ppm_files == 30u && ppm_bytes == EXPECTED_REF_BYTES, "%s: ppm files/bytes %u/%ld != 30/%lld", root,
          (unsigned)ppm_files, ppm_bytes, (long long)EXPECTED_REF_BYTES);
    CHECK(total_bytes == EXPECTED_TOTAL_BYTES, "%s: total bytes %ld != %lld", root, total_bytes,
          (long long)EXPECTED_TOTAL_BYTES);
}

static void verify_cross_variant_consistency(const char *root)
{
    size_t i;
    for (i = 0; i < EXPECTED_CASE_COUNT; i += 3u) {
        const expected_case *pos = &g_expected[i];
        const expected_case *side = &g_expected[i + 1u];
        const expected_case *noch = &g_expected[i + 2u];
        const expected_roi *guard = roi_by_role(pos, "guard");
        char pos_off[TEST_MAX_PATH];
        char pos_on[TEST_MAX_PATH];
        char side_off[TEST_MAX_PATH];
        char side_on[TEST_MAX_PATH];
        char noch_off[TEST_MAX_PATH];
        char noch_on[TEST_MAX_PATH];
        nv12_seq seq_pos_on;
        nv12_seq seq_side_on;
        uint32_t f;
        size_t guard_diff = 0;
        size_t outside_diff = 0;
        size_t primary_diff = 0;

        CHECK(strcmp(pos->module, side->module) == 0 && strcmp(pos->module, noch->module) == 0,
              "registry ordering broken at %u", (unsigned)i);
        (void)snprintf(pos_off, sizeof(pos_off), "%s/%s/media/off.nv12", root, pos->id);
        (void)snprintf(pos_on, sizeof(pos_on), "%s/%s/media/on.nv12", root, pos->id);
        (void)snprintf(side_off, sizeof(side_off), "%s/%s/media/off.nv12", root, side->id);
        (void)snprintf(side_on, sizeof(side_on), "%s/%s/media/on.nv12", root, side->id);
        (void)snprintf(noch_off, sizeof(noch_off), "%s/%s/media/off.nv12", root, noch->id);
        (void)snprintf(noch_on, sizeof(noch_on), "%s/%s/media/on.nv12", root, noch->id);
        CHECK(files_equal(pos_off, side_off) && files_equal(pos_off, noch_off),
              "%s: A baseline media differs across variants", pos->module);
        CHECK(files_equal(noch_off, noch_on), "%s: nochange media not identical", pos->module);
        CHECK(load_nv12(pos_on, pos->frames, &seq_pos_on), "%s: load positive on failed", pos->module);
        CHECK(load_nv12(side_on, side->frames, &seq_side_on), "%s: load sidefx on failed", pos->module);
        if (seq_pos_on.data == NULL || seq_side_on.data == NULL) {
            free_nv12(&seq_pos_on);
            free_nv12(&seq_side_on);
            continue;
        }
        for (f = 0; f < pos->frames; ++f) {
            uint32_t x;
            uint32_t y;
            for (y = 0; y < CASE_H; ++y) {
                for (x = 0; x < CASE_W; ++x) {
                    if (!nv12_pixel_differs(&seq_pos_on, f, &seq_side_on, f, x, y)) {
                        continue;
                    }
                    if (in_rect_u32(x, y, guard)) {
                        ++guard_diff;
                    } else if (in_rect_u32(x, y, roi_by_role(pos, "primary"))) {
                        ++primary_diff;
                    } else {
                        ++outside_diff;
                    }
                }
            }
        }
        CHECK(guard_diff > 0, "%s: positive vs sidefx B do not differ in guard", pos->module);
        CHECK(primary_diff == 0 && outside_diff == 0,
              "%s: positive vs sidefx B differ outside guard (%u/%u px)", pos->module, (unsigned)primary_diff,
              (unsigned)outside_diff);
        free_nv12(&seq_pos_on);
        free_nv12(&seq_side_on);
    }
}

static void verify_all_cases(const char *root)
{
    size_t i;
    verify_tree_exact(root);
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        verify_case(root, &g_expected[i]);
    }
    verify_cross_variant_consistency(root);
}

/* ------------------------------------------------------------------------- */
/* Self-check, replay, ownership guard and CLI tests                         */
/* ------------------------------------------------------------------------- */

static void test_registry(void)
{
    size_t i;
    CHECK(isp_eval_synth_render_case_count() == EXPECTED_CASE_COUNT,
          "generator case count %u != %u", (unsigned)isp_eval_synth_render_case_count(),
          (unsigned)EXPECTED_CASE_COUNT);
    CHECK(strcmp(isp_eval_synth_render_version(), "0.4.0") == 0, "version string mismatch");
    CHECK(isp_eval_synth_render_case_id(EXPECTED_CASE_COUNT) == NULL, "case_id beyond end must be NULL");
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        const char *id = isp_eval_synth_render_case_id(i);
        CHECK(id != NULL && strcmp(id, g_expected[i].id) == 0, "case_id[%u] mismatch", (unsigned)i);
    }
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        size_t j;
        for (j = i + 1u; j < EXPECTED_CASE_COUNT; ++j) {
            CHECK(strcmp(g_expected[i].id, g_expected[j].id) != 0, "duplicate expected case id '%s'",
                  g_expected[i].id);
        }
    }
    for (i = 0; i < EXPECTED_CASE_COUNT; i += 3u) {
        CHECK(case_is_positive(&g_expected[i]) && case_is_sidefx(&g_expected[i + 1u]) &&
                  case_is_nochange(&g_expected[i + 2u]),
              "variant ordering broken for module %s", g_expected[i].module);
        CHECK(strcmp(g_expected[i].expected_verdict, "improved") == 0 &&
                  strcmp(g_expected[i + 1u].expected_verdict, "improved_with_cost") == 0 &&
                  strcmp(g_expected[i + 2u].expected_verdict, "no_significant_change") == 0,
              "expected verdict ordering broken for module %s", g_expected[i].module);
    }
}

static void test_bad_args(void)
{
    char err[256];
    err[0] = 'X';
    CHECK(isp_eval_synth_render_generate(NULL, err, sizeof(err)) != 0, "NULL out_dir must fail");
    CHECK(err[0] != 'X' && err[0] != '\0', "NULL out_dir must report an error");
    err[0] = 'X';
    CHECK(isp_eval_synth_render_generate("", err, sizeof(err)) != 0, "empty out_dir must fail");
    CHECK(err[0] != 'X' && err[0] != '\0', "empty out_dir must report an error");
    CHECK(isp_eval_synth_render_generate(NULL, NULL, 0) != 0, "NULL err buffer with NULL out must fail");
}

static void cleanup_self_dirs(void)
{
    static const char *dirs[] = {
        "sr_self_a",          "sr_self_b",          "sr_self_guard_foreign", "sr_self_guard_nonempty",
        "sr_self_guard_casefile", "sr_self_guard_fake", "sr_self_guard_own",   "sr_self_guard_nested",
        "sr_self_guard_outfile",
    };
    size_t i;
    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        (void)remove_tree(dirs[i]);
    }
}

static void test_generate_and_replay(void)
{
    char err[512];
    scan_ctx a;
    scan_ctx b;
    int rc;

    cleanup_self_dirs();
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_a", err, sizeof(err));
    CHECK(rc == 0 && err[0] == '\0', "generate sr_self_a failed: %s", err);
    if (rc != 0) {
        return;
    }
    verify_all_cases("sr_self_a");

    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_b", err, sizeof(err));
    CHECK(rc == 0 && err[0] == '\0', "generate sr_self_b failed: %s", err);
    CHECK(scan_tree("sr_self_a", &a) && scan_tree("sr_self_b", &b), "scan replay trees failed");
    CHECK(a.count == EXPECTED_FILE_COUNT && a.count == b.count, "replay file counts mismatch");
    CHECK(compare_scans(&a, "sr_self_a", &b, "sr_self_b"),
          "two independent generations are not byte-for-byte identical");

    /* Idempotent overwrite of our own output must reproduce the same bytes. */
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_a", err, sizeof(err));
    CHECK(rc == 0 && err[0] == '\0', "idempotent regenerate failed: %s", err);
    CHECK(scan_tree("sr_self_a", &a), "rescan sr_self_a failed");
    CHECK(compare_scans(&a, "sr_self_a", &b, "sr_self_b"), "regenerated output drifted");

    /* Foreign user data: preflight must reject before writing anything. */
    CHECK(make_dir_tree("sr_self_guard_foreign"), "mkdir guard_foreign failed");
    CHECK(write_text_file("sr_self_guard_foreign/keep_root.txt", "user root data\n"),
          "write keep_root failed");
    {
        char case_dir[TEST_MAX_PATH];
        char manifest_path[TEST_MAX_PATH];
        char keep_case[TEST_MAX_PATH];
        const char *last_id = g_expected[EXPECTED_CASE_COUNT - 1u].id;
        CHECK(join_path(case_dir, sizeof(case_dir), "sr_self_guard_foreign", last_id), "join foreign case");
        CHECK(make_dir_tree(case_dir), "mkdir foreign case");
        CHECK(join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini"), "join foreign manifest");
        CHECK(write_text_file(manifest_path, "[manifest]\nschema = 1\nprovenance = real_device\ncase_id = x\n"),
              "write foreign manifest");
        CHECK(join_path(keep_case, sizeof(keep_case), case_dir, "keep_case.txt"), "join keep case");
        CHECK(write_text_file(keep_case, "foreign case data\n"), "write keep case");
        err[0] = '\0';
        rc = isp_eval_synth_render_generate("sr_self_guard_foreign", err, sizeof(err));
        CHECK(rc != 0 && err[0] != '\0', "foreign case dir was not refused");
        {
            uint8_t *root_data = NULL;
            size_t root_size = 0;
            uint8_t *manifest_data = NULL;
            size_t manifest_size = 0;
            size_t n;
            root_data = read_whole_file("sr_self_guard_foreign/keep_root.txt", &root_size);
            CHECK(root_data != NULL && root_size == strlen("user root data\n") &&
                      memcmp(root_data, "user root data\n", root_size) == 0,
                  "user root file changed after refusal");
            free(root_data);
            manifest_data = read_whole_file(manifest_path, &manifest_size);
            CHECK(manifest_data != NULL &&
                      manifest_size == strlen("[manifest]\nschema = 1\nprovenance = real_device\ncase_id = x\n") &&
                      memcmp(manifest_data, "[manifest]\nschema = 1\nprovenance = real_device\ncase_id = x\n",
                             manifest_size) == 0,
                  "foreign manifest changed after refusal");
            free(manifest_data);
            /* No other case directory may have been created. */
            for (n = 0; n + 1u < EXPECTED_CASE_COUNT; ++n) {
                char other[TEST_MAX_PATH];
                CHECK(join_path(other, sizeof(other), "sr_self_guard_foreign", g_expected[n].id),
                      "join other case");
                CHECK(!path_exists(other), "partial write created '%s' before preflight refusal",
                      g_expected[n].id);
            }
        }
    }

    /* Non-empty directory without manifest is foreign. */
    CHECK(make_dir_tree("sr_self_guard_nonempty/synthetic_hsv"), "mkdir guard_nonempty failed");
    CHECK(write_text_file("sr_self_guard_nonempty/synthetic_hsv/notes.txt", "hello\n"),
          "write nonempty notes failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_nonempty", err, sizeof(err));
    CHECK(rc != 0 && err[0] != '\0', "non-empty unmarked case dir was not refused");
    CHECK(is_regular_file("sr_self_guard_nonempty/synthetic_hsv/notes.txt"),
          "nonempty dir content lost after refusal");
    CHECK(!path_exists("sr_self_guard_nonempty/synthetic_color_to_gray"),
          "partial write into non-empty refusal root");

    /* Case target path exists as regular file. */
    CHECK(make_dir_simple("sr_self_guard_casefile"), "mkdir guard_casefile failed");
    CHECK(write_text_file("sr_self_guard_casefile/synthetic_gamma", "not a directory\n"),
          "write casefile failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_casefile", err, sizeof(err));
    CHECK(rc != 0 && err[0] != '\0', "regular-file case path was not refused");
    CHECK(is_regular_file("sr_self_guard_casefile/synthetic_gamma"), "case file disappeared after refusal");
    CHECK(!path_exists("sr_self_guard_casefile/synthetic_color_to_gray"),
          "partial write during case-file refusal");

    /* Output root exists as regular file. */
    CHECK(write_text_file("sr_self_guard_outfile", "root file\n"), "write outfile failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_outfile", err, sizeof(err));
    CHECK(rc != 0 && err[0] != '\0', "regular-file output root was not refused");
    {
        size_t sz = 0;
        uint8_t *d = read_whole_file("sr_self_guard_outfile", &sz);
        CHECK(d != NULL && sz == strlen("root file\n") && memcmp(d, "root file\n", sz) == 0,
              "root file modified after refusal");
        free(d);
    }

    /* Marker present but wrong source_id must still be refused. */
    CHECK(make_dir_tree("sr_self_guard_fake/synthetic_color_to_gray"), "mkdir fake failed");
    CHECK(write_text_file("sr_self_guard_fake/synthetic_color_to_gray/manifest.ini",
                          "# generated by isp_eval_synth_render 0.4.0\nsource_id = other/1\n"),
          "write fake manifest failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_fake", err, sizeof(err));
    CHECK(rc != 0 && err[0] != '\0', "half-marker manifest was not refused");

    /* Valid reuse: empty case dir + unrelated root file + nested parent creation
     * with trailing slash; overwrite our own corrupted output restores bytes. */
    CHECK(make_dir_tree("sr_self_guard_own/synthetic_dehaze"), "mkdir own empty case failed");
    CHECK(write_text_file("sr_self_guard_own/keep_root.txt", "keep me\n"), "write own keep failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_own/", err, sizeof(err));
    CHECK(rc == 0 && err[0] == '\0', "valid nested/trailing-slash generate failed: %s", err);
    {
        size_t sz = 0;
        uint8_t *d = read_whole_file("sr_self_guard_own/keep_root.txt", &sz);
        CHECK(d != NULL && sz == strlen("keep me\n") && memcmp(d, "keep me\n", sz) == 0,
              "unrelated root file changed during own generation");
        free(d);
    }
    CHECK(scan_tree("sr_self_guard_own", &a), "scan own failed");
    CHECK(scan_tree("sr_self_b", &b), "scan b failed");
    /* Own root has one extra keep_root.txt so compare counts/files manually. */
    CHECK(a.count == EXPECTED_FILE_COUNT + 1u, "own root extra file count %u", (unsigned)a.count);
    {
        size_t i;
        size_t matched = 0;
        for (i = 0; i < a.count; ++i) {
            char pa[TEST_MAX_PATH];
            char pb[TEST_MAX_PATH];
            if (strcmp(a.paths[i], "keep_root.txt") == 0) {
                continue;
            }
            if (!join_path(pa, sizeof(pa), "sr_self_guard_own", a.paths[i]) ||
                !join_path(pb, sizeof(pb), "sr_self_b", a.paths[i])) {
                continue;
            }
            if (files_equal(pa, pb)) {
                ++matched;
            }
        }
        CHECK(matched == EXPECTED_FILE_COUNT, "own root files mismatch expected generation (%u)",
              (unsigned)matched);
    }
    CHECK(make_dir_tree("sr_self_guard_nested"), "mkdir nested root failed");
    CHECK(write_text_file("sr_self_guard_nested/keep_nested.txt", "nested keep\n"),
          "write nested keep failed");
    err[0] = '\0';
    rc = isp_eval_synth_render_generate("sr_self_guard_nested/deep/out/", err, sizeof(err));
    CHECK(rc == 0 && err[0] == '\0', "nested parent create failed: %s", err);
    CHECK(is_regular_file("sr_self_guard_nested/keep_nested.txt"),
          "nested unrelated file lost");
    CHECK(scan_tree("sr_self_guard_nested/deep/out", &a), "scan nested failed");
    CHECK(a.count == EXPECTED_FILE_COUNT, "nested root file count wrong (%u)", (unsigned)a.count);
    cleanup_self_dirs();
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--verify") == 0) {
        g_print_keys = 1;
        verify_all_cases(argv[2]);
        (void)printf("synth_render verify %s: %d checks, %d failures\n", argv[2], g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "Usage: isp_eval_test_synth_render [--verify <dir>]\n");
        return 2;
    }
    test_registry();
    test_bad_args();
    test_generate_and_replay();
    (void)printf("synth_render selfcheck: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
