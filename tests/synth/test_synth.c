/*
 * Self-contained tests for the synthetic self-check generator.
 *
 * These tests do NOT depend on isp_eval_io or any evaluator. They:
 *  - generate the full case set twice and require byte-for-byte replay
 *  - strictly parse every generated schema-1 manifest like an independent
 *    manifest reader (unknown keys, duplicates, forbidden keys, required
 *    ROIs/references, relative paths, exact media sizes and headers)
 *  - verify key pixels, masks, noise/shading/chart/edge expectations
 *  - verify the generator refuses to overwrite foreign user data
 *  - support --verify <dir> for the CTest CLI round-trip test
 */

#include "synth.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define TEST_MKDIR(p) _mkdir(p)
#else
#define TEST_MKDIR(p) mkdir((p), 0755)
#endif

#define TEST_MAX_PATH 512
#define TEST_MAX_FILES 96
#define T_MAX_ROIS 16
#define DNR_Y0 6
#define DNR_Y1 42

static int g_checks = 0;
static int g_failures = 0;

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
/* Filesystem helpers                                                        */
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
    long size;
    uint8_t *buf;

    *size_out = 0;
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        (void)fclose(file);
        return NULL;
    }
    size = ftell(file);
    if (size < 0) {
        (void)fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        (void)fclose(file);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)size + 1u);
    if (buf == NULL) {
        (void)fclose(file);
        return NULL;
    }
    if (fread(buf, 1, (size_t)size, file) != (size_t)size) {
        free(buf);
        (void)fclose(file);
        return NULL;
    }
    (void)fclose(file);
    buf[size] = '\0';
    *size_out = (size_t)size;
    return buf;
}

/* Returns 1 equal, 0 different, -1 read error. */
static int files_equal(const char *pa, const char *pb)
{
    size_t sa = 0;
    size_t sb = 0;
    uint8_t *a = read_whole_file(pa, &sa);
    uint8_t *b;
    int result;

    if (a == NULL) {
        return -1;
    }
    b = read_whole_file(pb, &sb);
    if (b == NULL) {
        free(a);
        return -1;
    }
    result = (sa == sb && memcmp(a, b, sa) == 0) ? 1 : 0;
    free(a);
    free(b);
    return result;
}

typedef struct scan_ctx {
    char entries[TEST_MAX_FILES][TEST_MAX_PATH];
    size_t count;
    char error[256];
} scan_ctx;

static void scan_tree_rec(const char *root, const char *rel, scan_ctx *ctx)
{
    char dir_path[TEST_MAX_PATH * 2];
    DIR *dir;
    struct dirent *entry;

    if (ctx->error[0] != '\0') {
        return;
    }
    if (rel[0] == '\0') {
        (void)snprintf(dir_path, sizeof(dir_path), "%s", root);
    } else {
        (void)snprintf(dir_path, sizeof(dir_path), "%s/%s", root, rel);
    }
    dir = opendir(dir_path);
    if (dir == NULL) {
        (void)snprintf(ctx->error, sizeof(ctx->error), "cannot open directory '%s'", dir_path);
        return;
    }
    while ((entry = readdir(dir)) != NULL && ctx->error[0] == '\0') {
        char child_rel[TEST_MAX_PATH];
        char child_path[TEST_MAX_PATH * 2];
        struct stat st;
        int n;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (rel[0] == '\0') {
            n = snprintf(child_rel, sizeof(child_rel), "%s", entry->d_name);
        } else {
            n = snprintf(child_rel, sizeof(child_rel), "%s/%s", rel, entry->d_name);
        }
        if (n <= 0 || (size_t)n >= sizeof(child_rel)) {
            (void)snprintf(ctx->error, sizeof(ctx->error), "path too long while scanning '%s'", dir_path);
            break;
        }
        (void)snprintf(child_path, sizeof(child_path), "%s/%s", root, child_rel);
        if (stat(child_path, &st) != 0) {
            (void)snprintf(ctx->error, sizeof(ctx->error), "cannot stat '%s'", child_path);
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            scan_tree_rec(root, child_rel, ctx);
        } else if (S_ISREG(st.st_mode)) {
            if (ctx->count >= TEST_MAX_FILES) {
                (void)snprintf(ctx->error, sizeof(ctx->error), "too many files while scanning '%s'", root);
                break;
            }
            memcpy(ctx->entries[ctx->count], child_rel, (size_t)n + 1u);
            ++ctx->count;
        } else {
            (void)snprintf(ctx->error, sizeof(ctx->error), "unsupported file type '%s'", child_path);
            break;
        }
    }
    closedir(dir);
}

static int cmp_strings(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static void scan_tree(const char *root, scan_ctx *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    scan_tree_rec(root, "", ctx);
    if (ctx->error[0] == '\0') {
        qsort(ctx->entries, ctx->count, sizeof(ctx->entries[0]), cmp_strings);
    }
}

static int compare_scans(const scan_ctx *a, const char *root_a, const scan_ctx *b, const char *root_b)
{
    size_t i;
    if (a->error[0] != '\0' || b->error[0] != '\0') {
        return 0;
    }
    if (a->count != b->count) {
        return 0;
    }
    for (i = 0; i < a->count; ++i) {
        char pa[TEST_MAX_PATH * 2];
        char pb[TEST_MAX_PATH * 2];
        if (strcmp(a->entries[i], b->entries[i]) != 0) {
            return 0;
        }
        (void)snprintf(pa, sizeof(pa), "%s/%s", root_a, a->entries[i]);
        (void)snprintf(pb, sizeof(pb), "%s/%s", root_b, b->entries[i]);
        if (files_equal(pa, pb) != 1) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Expected case table                                                       */
/* ------------------------------------------------------------------------- */

typedef enum test_variant {
    TV_POSITIVE = 0,
    TV_SIDE_EFFECT,
    TV_NOCHANGE,
    TV_UNVERIFIED_NEGATIVE
} test_variant;

typedef struct expected_case {
    const char *id;
    const char *module;
    test_variant variant;
    const char *expected_verdict;
} expected_case;

static const expected_case g_expected[] = {
    {"synthetic_3dnr", "3dnr", TV_POSITIVE, "improved"},
    {"synthetic_3dnr_ghost", "3dnr", TV_SIDE_EFFECT, "improved_with_cost"},
    {"synthetic_3dnr_nochange", "3dnr", TV_NOCHANGE, "no_significant_change"},
    {"synthetic_hdr", "hdr", TV_POSITIVE, "improved"},
    {"synthetic_hdr_sidefx", "hdr", TV_SIDE_EFFECT, "improved_with_cost"},
    {"synthetic_hdr_nochange", "hdr", TV_NOCHANGE, "no_significant_change"},
    {"synthetic_wdr", "wdr", TV_POSITIVE, "improved"},
    {"synthetic_wdr_halo", "wdr", TV_SIDE_EFFECT, "improved_with_cost"},
    {"synthetic_wdr_nochange", "wdr", TV_NOCHANGE, "no_significant_change"},
    {"synthetic_alsc", "alsc", TV_POSITIVE, "improved"},
    {"synthetic_alsc_overcorr", "alsc", TV_SIDE_EFFECT, "worse"},
    {"synthetic_alsc_overcorr_saturated", "alsc", TV_UNVERIFIED_NEGATIVE, "unverified"},
    {"synthetic_alsc_nochange", "alsc", TV_NOCHANGE, "no_significant_change"},
    {"synthetic_ccm", "ccm", TV_POSITIVE, "improved"},
    {"synthetic_ccm_neutral_cast", "ccm", TV_SIDE_EFFECT, "improved_with_cost"},
    {"synthetic_ccm_nochange", "ccm", TV_NOCHANGE, "no_significant_change"},
    {"synthetic_demosaic", "demosaic", TV_POSITIVE, "improved"},
    {"synthetic_demosaic_blur", "demosaic", TV_SIDE_EFFECT, "improved_with_cost"},
    {"synthetic_demosaic_nochange", "demosaic", TV_NOCHANGE, "no_significant_change"},
};

#define EXPECTED_CASE_COUNT (sizeof(g_expected) / sizeof(g_expected[0]))

static const expected_case *find_expected(const char *id)
{
    size_t i;
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        if (strcmp(g_expected[i].id, id) == 0) {
            return &g_expected[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* Independent strict manifest parser (schema 1 subset used by generator)    */
/* ------------------------------------------------------------------------- */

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
} t_src;

typedef struct t_ref {
    int present;
    int valid;
    char reason[256];
    t_src src;
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
} t_ref;

typedef struct t_roi {
    char name[64];
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    char role[16];
} t_roi;

typedef struct t_manifest {
    uint32_t schema;
    char provenance[32];
    char case_id[64];
    int has_manifest;
    int has_case;
    int has_arm_a;
    int has_arm_b;

    char module[16];
    char scene[64];
    char source_id[128];
    char source_frames[128];
    char exposure_group[128];
    char arm_a_config[256];
    char arm_b_config[256];
    char switch_confirmed[8];
    char description[256];
    uint32_t start_frame;
    uint32_t frame_count;
    uint32_t warmup_frames;

    t_src arm_a;
    t_src arm_b;
    t_ref refs[6];
    t_roi rois[T_MAX_ROIS];
    size_t roi_count;

    uint32_t seen_manifest;
    uint32_t seen_case;
    uint32_t seen_arm_a;
    uint32_t seen_arm_b;
    uint32_t seen_ref[6];
    uint32_t seen_roi[T_MAX_ROIS];
} t_manifest;

#define BIT(k) (1u << (k))

enum {
    MK_SCHEMA = 0,
    MK_PROVENANCE = 1,
    MK_CASE_ID = 2,

    CK_MODULE = 0,
    CK_SCENE = 1,
    CK_SOURCE_ID = 2,
    CK_SOURCE_FRAMES = 3,
    CK_EXPOSURE_GROUP = 4,
    CK_ARM_A_CONFIG = 5,
    CK_ARM_B_CONFIG = 6,
    CK_SWITCH = 7,
    CK_START = 8,
    CK_COUNT = 9,
    CK_WARMUP = 10,
    CK_DESCRIPTION = 11,

    SK_PATH = 0,
    SK_FORMAT = 1,
    SK_WIDTH = 2,
    SK_HEIGHT = 3,
    SK_FRAMES = 4,
    SK_STRIDE_Y = 5,
    SK_STRIDE_UV = 6,
    SK_RANGE = 7,
    SK_MATRIX = 8,

    RK_VALID = 9,
    RK_REASON = 10,
    RK_CHART_COLS = 11,
    RK_CHART_ROWS = 12,
    RK_CHART_INSET = 13,

    ROIK_X = 0,
    ROIK_Y = 1,
    ROIK_W = 2,
    ROIK_H = 3,
    ROIK_ROLE = 4
};

#define MANIFEST_REQ_MASK (BIT(MK_SCHEMA) | BIT(MK_PROVENANCE) | BIT(MK_CASE_ID))
#define CASE_REQ_MASK                                                                                                 \
    (BIT(CK_MODULE) | BIT(CK_SCENE) | BIT(CK_SOURCE_ID) | BIT(CK_SOURCE_FRAMES) | BIT(CK_EXPOSURE_GROUP) |           \
     BIT(CK_ARM_A_CONFIG) | BIT(CK_ARM_B_CONFIG) | BIT(CK_SWITCH) | BIT(CK_START) | BIT(CK_COUNT) | BIT(CK_WARMUP))
#define SRC_REQ_NV12_MASK                                                                                             \
    (BIT(SK_PATH) | BIT(SK_FORMAT) | BIT(SK_WIDTH) | BIT(SK_HEIGHT) | BIT(SK_FRAMES) | BIT(SK_STRIDE_Y) |            \
     BIT(SK_STRIDE_UV) | BIT(SK_RANGE) | BIT(SK_MATRIX))
#define SRC_REQ_PPM_MASK (BIT(SK_PATH) | BIT(SK_FORMAT) | BIT(SK_WIDTH) | BIT(SK_HEIGHT) | BIT(SK_FRAMES))
#define SRC_FORBIDDEN_PPM_MASK (BIT(SK_STRIDE_Y) | BIT(SK_STRIDE_UV) | BIT(SK_RANGE) | BIT(SK_MATRIX))
#define CHART_KEYS_MASK (BIT(RK_CHART_COLS) | BIT(RK_CHART_ROWS) | BIT(RK_CHART_INSET))
#define REF_SOURCE_ALL_MASK                                                                                           \
    (BIT(SK_PATH) | BIT(SK_FORMAT) | BIT(SK_WIDTH) | BIT(SK_HEIGHT) | BIT(SK_FRAMES) | BIT(SK_STRIDE_Y) |            \
     BIT(SK_STRIDE_UV) | BIT(SK_RANGE) | BIT(SK_MATRIX))
#define ROI_REQ_MASK (BIT(ROIK_X) | BIT(ROIK_Y) | BIT(ROIK_W) | BIT(ROIK_H) | BIT(ROIK_ROLE))

enum {
    ST_NONE = 0,
    ST_MANIFEST,
    ST_CASE,
    ST_ARM_A,
    ST_ARM_B,
    ST_REF,
    ST_ROI
};

static int failf(char *err, size_t cap, int line, const char *fmt, ...)
{
    char message[256];
    va_list args;

    va_start(args, fmt);
    (void)vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    if (line > 0) {
        (void)snprintf(err, cap, "line %d: %s", line, message);
    } else {
        (void)snprintf(err, cap, "%s", message);
    }
    return 0;
}

static void trim_ws(char *s)
{
    size_t len = strlen(s);
    char *p = s;

    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    if (p != s) {
        memmove(s, p, strlen(p) + 1u);
    }
}

static int parse_u32(const char *s, uint32_t *out)
{
    uint64_t value = 0;
    size_t i;

    if (s == NULL || s[0] == '\0') {
        return 0;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        value = value * 10u + (uint64_t)(s[i] - '0');
        if (value > 4294967295ull) {
            return 0;
        }
    }
    *out = (uint32_t)value;
    return 1;
}

static int copy_checked(char *dst, size_t cap, const char *val, size_t min_len, size_t max_len)
{
    size_t len = strlen(val);
    if (len < min_len || len > max_len || len + 1u > cap) {
        return 0;
    }
    memcpy(dst, val, len + 1u);
    return 1;
}

static double dabs(double v)
{
    return v < 0.0 ? -v : v;
}

static int valid_name_token(const char *s, size_t max_len)
{
    size_t i;
    size_t len = strlen(s);
    if (len == 0 || len > max_len) {
        return 0;
    }
    for (i = 0; i < len; ++i) {
        char c = s[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

static int safe_relative_path(const char *path)
{
    const char *p = path;
    const char *seg = path;

    if (path[0] == '\0' || path[0] == '/' || path[0] == '\\') {
        return 0;
    }
    if (strchr(path, ':') != NULL) {
        return 0;
    }
    for (p = path;; ++p) {
        if (*p == '/' || *p == '\\' || *p == '\0') {
            size_t len = (size_t)(p - seg);
            if (len == 0 || (len == 2 && seg[0] == '.' && seg[1] == '.')) {
                return 0;
            }
            if (*p == '\0') {
                break;
            }
            seg = p + 1;
        }
    }
    return 1;
}

static int ref_kind_index(const char *kind)
{
    static const char *const kinds[6] = {"color_chart", "full_color", "dark", "bright", "motion", "texture"};
    int i;
    for (i = 0; i < 6; ++i) {
        if (strcmp(kinds[i], kind) == 0) {
            return i;
        }
    }
    return -1;
}

static int set_bit(uint32_t *mask, uint32_t bit, const char *key, int line, char *err, size_t es)
{
    if ((*mask & bit) != 0u) {
        return failf(err, es, line, "duplicate key '%s'", key);
    }
    *mask |= bit;
    return 1;
}

static int parse_source_kv(t_src *src, uint32_t *seen, const char *key, const char *val, int line, char *err,
                           size_t es)
{
    uint32_t u = 0;

    if (strcmp(key, "path") == 0) {
        if (!set_bit(seen, BIT(SK_PATH), key, line, err, es)) {
            return 0;
        }
        if (!copy_checked(src->path, sizeof(src->path), val, 1, 1023)) {
            return failf(err, es, line, "invalid path length");
        }
    } else if (strcmp(key, "format") == 0) {
        if (!set_bit(seen, BIT(SK_FORMAT), key, line, err, es)) {
            return 0;
        }
        if (strcmp(val, "nv12") != 0 && strcmp(val, "ppm") != 0) {
            return failf(err, es, line, "invalid format token");
        }
        (void)copy_checked(src->format, sizeof(src->format), val, 1, 15);
    } else if (strcmp(key, "width") == 0 || strcmp(key, "height") == 0) {
        uint32_t bit = strcmp(key, "width") == 0 ? BIT(SK_WIDTH) : BIT(SK_HEIGHT);
        if (!set_bit(seen, bit, key, line, err, es)) {
            return 0;
        }
        if (!parse_u32(val, &u) || u < 1u) {
            return failf(err, es, line, "invalid %s", key);
        }
        if (strcmp(key, "width") == 0) {
            src->width = u;
        } else {
            src->height = u;
        }
    } else if (strcmp(key, "frames") == 0) {
        if (!set_bit(seen, BIT(SK_FRAMES), key, line, err, es)) {
            return 0;
        }
        if (!parse_u32(val, &u) || u < 1u) {
            return failf(err, es, line, "invalid frames");
        }
        src->frames = u;
    } else if (strcmp(key, "stride_y") == 0 || strcmp(key, "stride_uv") == 0) {
        uint32_t bit = strcmp(key, "stride_y") == 0 ? BIT(SK_STRIDE_Y) : BIT(SK_STRIDE_UV);
        if (!set_bit(seen, bit, key, line, err, es)) {
            return 0;
        }
        if (!parse_u32(val, &u)) {
            return failf(err, es, line, "invalid %s", key);
        }
        if (strcmp(key, "stride_y") == 0) {
            src->stride_y = u;
        } else {
            src->stride_uv = u;
        }
    } else if (strcmp(key, "range") == 0) {
        if (!set_bit(seen, BIT(SK_RANGE), key, line, err, es)) {
            return 0;
        }
        if (strcmp(val, "limited") != 0 && strcmp(val, "full") != 0) {
            return failf(err, es, line, "invalid range token");
        }
        (void)copy_checked(src->range, sizeof(src->range), val, 1, 15);
    } else if (strcmp(key, "matrix") == 0) {
        if (!set_bit(seen, BIT(SK_MATRIX), key, line, err, es)) {
            return 0;
        }
        if (strcmp(val, "bt601") != 0 && strcmp(val, "bt709") != 0) {
            return failf(err, es, line, "invalid matrix token");
        }
        (void)copy_checked(src->matrix, sizeof(src->matrix), val, 1, 15);
    } else {
        return failf(err, es, line, "unknown source key '%s'", key);
    }
    return 1;
}

static int handle_section(t_manifest *m, int *state, int *cur_ref, int *cur_roi, const char *sec, int line, char *err,
                          size_t es)
{
    if (strcmp(sec, "manifest") == 0) {
        if (m->has_manifest) {
            return failf(err, es, line, "duplicate [manifest] section");
        }
        m->has_manifest = 1;
        m->seen_manifest = 0;
        *state = ST_MANIFEST;
        return 1;
    }
    if (strcmp(sec, "case") == 0) {
        if (m->has_case) {
            return failf(err, es, line, "duplicate [case] section");
        }
        m->has_case = 1;
        m->seen_case = 0;
        *state = ST_CASE;
        return 1;
    }
    if (strcmp(sec, "arm_a") == 0 || strcmp(sec, "arm_b") == 0) {
        int is_a = strcmp(sec, "arm_a") == 0;
        if (is_a ? m->has_arm_a : m->has_arm_b) {
            return failf(err, es, line, "duplicate [%s] section", sec);
        }
        if (is_a) {
            m->has_arm_a = 1;
            m->seen_arm_a = 0;
            *state = ST_ARM_A;
        } else {
            m->has_arm_b = 1;
            m->seen_arm_b = 0;
            *state = ST_ARM_B;
        }
        return 1;
    }
    if (strncmp(sec, "ref.", 4) == 0) {
        int idx = ref_kind_index(sec + 4);
        if (idx < 0) {
            return failf(err, es, line, "unknown reference kind in [%s]", sec);
        }
        if (m->refs[idx].present) {
            return failf(err, es, line, "duplicate [%s] section", sec);
        }
        m->refs[idx].present = 1;
        m->seen_ref[idx] = 0;
        *state = ST_REF;
        *cur_ref = idx;
        return 1;
    }
    if (strncmp(sec, "roi.", 4) == 0) {
        const char *name = sec + 4;
        size_t i;
        t_roi *roi;
        if (!valid_name_token(name, 63)) {
            return failf(err, es, line, "invalid ROI name in [%s]", sec);
        }
        if (m->roi_count >= T_MAX_ROIS) {
            return failf(err, es, line, "too many ROI sections");
        }
        for (i = 0; i < m->roi_count; ++i) {
            if (strcmp(m->rois[i].name, name) == 0) {
                return failf(err, es, line, "duplicate ROI name '%s'", name);
            }
        }
        roi = &m->rois[m->roi_count];
        memset(roi, 0, sizeof(*roi));
        (void)copy_checked(roi->name, sizeof(roi->name), name, 1, 63);
        m->seen_roi[m->roi_count] = 0;
        *cur_roi = (int)m->roi_count;
        ++m->roi_count;
        *state = ST_ROI;
        return 1;
    }
    return failf(err, es, line, "unknown section [%s]", sec);
}

static int handle_kv(t_manifest *m, int state, int cur_ref, int cur_roi, const char *key, const char *val, int line,
                     char *err, size_t es)
{
    uint32_t u = 0;

    switch (state) {
    case ST_MANIFEST:
        if (strcmp(key, "schema") == 0) {
            if (!set_bit(&m->seen_manifest, BIT(MK_SCHEMA), key, line, err, es)) {
                return 0;
            }
            if (!parse_u32(val, &u) || u != 1u) {
                return failf(err, es, line, "schema must be 1");
            }
            m->schema = u;
            return 1;
        }
        if (strcmp(key, "provenance") == 0) {
            if (!set_bit(&m->seen_manifest, BIT(MK_PROVENANCE), key, line, err, es)) {
                return 0;
            }
            if (strcmp(val, "synthetic_selfcheck") != 0) {
                return failf(err, es, line, "generated manifest must be synthetic_selfcheck");
            }
            (void)copy_checked(m->provenance, sizeof(m->provenance), val, 1, 31);
            return 1;
        }
        if (strcmp(key, "case_id") == 0) {
            if (!set_bit(&m->seen_manifest, BIT(MK_CASE_ID), key, line, err, es)) {
                return 0;
            }
            if (!valid_name_token(val, 63)) {
                return failf(err, es, line, "invalid case_id");
            }
            (void)copy_checked(m->case_id, sizeof(m->case_id), val, 1, 63);
            return 1;
        }
        return failf(err, es, line, "unknown key '%s' in [manifest]", key);

    case ST_CASE:
        if (strcmp(key, "module") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_MODULE), key, line, err, es)) {
                return 0;
            }
            if (strcmp(val, "3dnr") != 0 && strcmp(val, "hdr") != 0 && strcmp(val, "wdr") != 0 &&
                strcmp(val, "alsc") != 0 && strcmp(val, "ccm") != 0 && strcmp(val, "demosaic") != 0) {
                return failf(err, es, line, "invalid module token");
            }
            (void)copy_checked(m->module, sizeof(m->module), val, 1, 15);
            return 1;
        }
        if (strcmp(key, "scene") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_SCENE), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(m->scene, sizeof(m->scene), val, 1, 63)) {
                return failf(err, es, line, "invalid scene");
            }
            return 1;
        }
        if (strcmp(key, "source_id") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_SOURCE_ID), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(m->source_id, sizeof(m->source_id), val, 1, 127)) {
                return failf(err, es, line, "invalid source_id");
            }
            return 1;
        }
        if (strcmp(key, "source_frames") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_SOURCE_FRAMES), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(m->source_frames, sizeof(m->source_frames), val, 1, 127)) {
                return failf(err, es, line, "invalid source_frames");
            }
            return 1;
        }
        if (strcmp(key, "exposure_group") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_EXPOSURE_GROUP), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(m->exposure_group, sizeof(m->exposure_group), val, 1, 127)) {
                return failf(err, es, line, "invalid exposure_group");
            }
            return 1;
        }
        if (strcmp(key, "arm_a_config") == 0 || strcmp(key, "arm_b_config") == 0) {
            uint32_t bit = strcmp(key, "arm_a_config") == 0 ? BIT(CK_ARM_A_CONFIG) : BIT(CK_ARM_B_CONFIG);
            if (!set_bit(&m->seen_case, bit, key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(strcmp(key, "arm_a_config") == 0 ? m->arm_a_config : m->arm_b_config,
                              sizeof(m->arm_a_config), val, 1, 255)) {
                return failf(err, es, line, "invalid %s", key);
            }
            return 1;
        }
        if (strcmp(key, "switch_confirmed") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_SWITCH), key, line, err, es)) {
                return 0;
            }
            if (strcmp(val, "yes") != 0 && strcmp(val, "no") != 0) {
                return failf(err, es, line, "invalid switch_confirmed");
            }
            (void)copy_checked(m->switch_confirmed, sizeof(m->switch_confirmed), val, 1, 7);
            return 1;
        }
        if (strcmp(key, "start_frame") == 0 || strcmp(key, "frame_count") == 0 ||
            strcmp(key, "warmup_frames") == 0) {
            uint32_t bit = strcmp(key, "start_frame") == 0
                               ? BIT(CK_START)
                               : (strcmp(key, "frame_count") == 0 ? BIT(CK_COUNT) : BIT(CK_WARMUP));
            if (!set_bit(&m->seen_case, bit, key, line, err, es)) {
                return 0;
            }
            if (!parse_u32(val, &u)) {
                return failf(err, es, line, "invalid %s", key);
            }
            if (strcmp(key, "start_frame") == 0) {
                m->start_frame = u;
            } else if (strcmp(key, "frame_count") == 0) {
                m->frame_count = u;
            } else {
                m->warmup_frames = u;
            }
            return 1;
        }
        if (strcmp(key, "description") == 0) {
            if (!set_bit(&m->seen_case, BIT(CK_DESCRIPTION), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(m->description, sizeof(m->description), val, 0, 255)) {
                return failf(err, es, line, "description too long");
            }
            return 1;
        }
        return failf(err, es, line, "unknown key '%s' in [case]", key);

    case ST_ARM_A:
        return parse_source_kv(&m->arm_a, &m->seen_arm_a, key, val, line, err, es);
    case ST_ARM_B:
        return parse_source_kv(&m->arm_b, &m->seen_arm_b, key, val, line, err, es);

    case ST_REF: {
        t_ref *ref = &m->refs[cur_ref];
        if (strcmp(key, "valid") == 0) {
            if (!set_bit(&m->seen_ref[cur_ref], BIT(RK_VALID), key, line, err, es)) {
                return 0;
            }
            if (strcmp(val, "yes") == 0) {
                ref->valid = 1;
            } else if (strcmp(val, "no") == 0) {
                ref->valid = 0;
            } else {
                return failf(err, es, line, "invalid ref valid token");
            }
            return 1;
        }
        if (strcmp(key, "reason") == 0) {
            if (!set_bit(&m->seen_ref[cur_ref], BIT(RK_REASON), key, line, err, es)) {
                return 0;
            }
            if (!copy_checked(ref->reason, sizeof(ref->reason), val, 1, 255)) {
                return failf(err, es, line, "invalid ref reason");
            }
            return 1;
        }
        if (strcmp(key, "chart_cols") == 0 || strcmp(key, "chart_rows") == 0 || strcmp(key, "chart_inset") == 0) {
            uint32_t bit = strcmp(key, "chart_cols") == 0
                               ? BIT(RK_CHART_COLS)
                               : (strcmp(key, "chart_rows") == 0 ? BIT(RK_CHART_ROWS) : BIT(RK_CHART_INSET));
            if (!set_bit(&m->seen_ref[cur_ref], bit, key, line, err, es)) {
                return 0;
            }
            if (!parse_u32(val, &u)) {
                return failf(err, es, line, "invalid %s", key);
            }
            if (strcmp(key, "chart_cols") == 0) {
                ref->chart_cols = u;
            } else if (strcmp(key, "chart_rows") == 0) {
                ref->chart_rows = u;
            } else {
                ref->chart_inset = u;
            }
            return 1;
        }
        return parse_source_kv(&ref->src, &m->seen_ref[cur_ref], key, val, line, err, es);
    }

    case ST_ROI: {
        t_roi *roi = &m->rois[cur_roi];
        if (strcmp(key, "x") == 0 || strcmp(key, "y") == 0 || strcmp(key, "width") == 0 ||
            strcmp(key, "height") == 0) {
            uint32_t bit = strcmp(key, "x") == 0
                               ? BIT(ROIK_X)
                               : (strcmp(key, "y") == 0 ? BIT(ROIK_Y)
                                                        : (strcmp(key, "width") == 0 ? BIT(ROIK_W) : BIT(ROIK_H)));
            if (!set_bit(&m->seen_roi[cur_roi], bit, key, line, err, es)) {
                return 0;
            }
            if (!parse_u32(val, &u)) {
                return failf(err, es, line, "invalid roi %s", key);
            }
            if (strcmp(key, "x") == 0) {
                roi->x = u;
            } else if (strcmp(key, "y") == 0) {
                roi->y = u;
            } else if (strcmp(key, "width") == 0) {
                roi->width = u;
            } else {
                roi->height = u;
            }
            return 1;
        }
        if (strcmp(key, "role") == 0) {
            if (!set_bit(&m->seen_roi[cur_roi], BIT(ROIK_ROLE), key, line, err, es)) {
                return 0;
            }
            if (strcmp(val, "primary") != 0 && strcmp(val, "guard") != 0) {
                return failf(err, es, line, "invalid roi role");
            }
            (void)copy_checked(roi->role, sizeof(roi->role), val, 1, 15);
            return 1;
        }
        return failf(err, es, line, "unknown key '%s' in [roi.%s]", key, roi->name);
    }

    case ST_NONE:
    default:
        return failf(err, es, line, "key '%s' outside any section", key);
    }
}

static int validate_source_section(const t_src *s, uint32_t seen, const char *label, int must_ppm, char *err,
                                   size_t es)
{
    if (strcmp(s->format, "ppm") == 0) {
        if ((seen & SRC_FORBIDDEN_PPM_MASK) != 0u) {
            return failf(err, es, 0, "%s: ppm source must not contain stride/range/matrix keys", label);
        }
        if ((seen & SRC_REQ_PPM_MASK) != SRC_REQ_PPM_MASK) {
            return failf(err, es, 0, "%s: ppm source missing required keys", label);
        }
        if (s->frames != 1u) {
            return failf(err, es, 0, "%s: ppm frames must be 1", label);
        }
    } else if (strcmp(s->format, "nv12") == 0) {
        if ((seen & SRC_REQ_NV12_MASK) != SRC_REQ_NV12_MASK) {
            return failf(err, es, 0, "%s: nv12 source missing required keys", label);
        }
        if ((s->width % 2u) != 0u || (s->height % 2u) != 0u) {
            return failf(err, es, 0, "%s: nv12 width/height must be even", label);
        }
        if (s->stride_y < s->width) {
            return failf(err, es, 0, "%s: stride_y must be >= width", label);
        }
        if (s->stride_uv < s->width || (s->stride_uv % 2u) != 0u) {
            return failf(err, es, 0, "%s: stride_uv must be >= width and even", label);
        }
    } else {
        return failf(err, es, 0, "%s: invalid source format", label);
    }
    if (must_ppm && strcmp(s->format, "ppm") != 0) {
        return failf(err, es, 0, "%s: reference must be ppm", label);
    }
    if (!safe_relative_path(s->path)) {
        return failf(err, es, 0, "%s: path must be a clean relative path", label);
    }
    return 1;
}

static int parse_manifest_file(const char *path, const char *expected_case_id, t_manifest *m, char *err, size_t es)
{
    FILE *file;
    char line_buf[4096];
    int lineno = 0;
    int state = ST_NONE;
    int cur_ref = -1;
    int cur_roi = -1;
    int ok = 1;

    memset(m, 0, sizeof(*m));
    file = fopen(path, "rb");
    if (file == NULL) {
        return failf(err, es, 0, "cannot open manifest '%s'", path);
    }
    while (fgets(line_buf, sizeof(line_buf), file) != NULL) {
        size_t len;
        char *p;
        ++lineno;
        len = strlen(line_buf);
        if (len == sizeof(line_buf) - 1u && line_buf[len - 1u] != '\n') {
            ok = failf(err, es, lineno, "line too long");
            break;
        }
        while (len > 0 && (line_buf[len - 1u] == '\n' || line_buf[len - 1u] == '\r')) {
            line_buf[--len] = '\0';
        }
        if (lineno == 1) {
            if (strncmp(line_buf, ISP_EVAL_SYNTH_MARKER, strlen(ISP_EVAL_SYNTH_MARKER)) != 0) {
                ok = failf(err, es, lineno, "missing generator marker comment on first line");
                break;
            }
        }
        if (len > 2048u) {
            ok = failf(err, es, lineno, "line exceeds 2048 bytes");
            break;
        }
        p = line_buf;
        trim_ws(p);
        if (p[0] == '\0' || p[0] == '#') {
            continue;
        }
        len = strlen(p);
        if (p[0] == '[') {
            if (len < 3u || p[len - 1u] != ']') {
                ok = failf(err, es, lineno, "malformed section header");
                break;
            }
            p[len - 1u] = '\0';
            if (!handle_section(m, &state, &cur_ref, &cur_roi, p + 1, lineno, err, es)) {
                ok = 0;
                break;
            }
            continue;
        }
        {
            char *eq = strchr(p, '=');
            char *key;
            char *val;
            size_t i;
            if (eq == NULL || eq == p) {
                ok = failf(err, es, lineno, "missing key = value");
                break;
            }
            *eq = '\0';
            key = p;
            val = eq + 1;
            trim_ws(key);
            trim_ws(val);
            if (key[0] == '\0') {
                ok = failf(err, es, lineno, "empty key");
                break;
            }
            for (i = 0; val[i] != '\0'; ++i) {
                unsigned char c = (unsigned char)val[i];
                if (c < 0x20u || c == 0x7fu) {
                    ok = failf(err, es, lineno, "control character in value");
                    break;
                }
            }
            if (!ok) {
                break;
            }
            if (!handle_kv(m, state, cur_ref, cur_roi, key, val, lineno, err, es)) {
                ok = 0;
                break;
            }
        }
    }
    if (ok && ferror(file)) {
        ok = failf(err, es, lineno, "read error");
    }
    (void)fclose(file);
    if (!ok) {
        return 0;
    }

    /* Structural and semantic validation. */
    if (!m->has_manifest || !m->has_case || !m->has_arm_a || !m->has_arm_b) {
        return failf(err, es, 0, "missing required section");
    }
    if (m->seen_manifest != MANIFEST_REQ_MASK) {
        return failf(err, es, 0, "[manifest] missing required key");
    }
    if ((m->seen_case & CASE_REQ_MASK) != CASE_REQ_MASK) {
        return failf(err, es, 0, "[case] missing required key");
    }
    if (strcmp(m->case_id, expected_case_id) != 0) {
        return failf(err, es, 0, "case_id does not match case directory");
    }
    if (strcmp(m->switch_confirmed, "yes") != 0) {
        return failf(err, es, 0, "switch_confirmed must be yes");
    }
    if (m->frame_count < 1u) {
        return failf(err, es, 0, "frame_count must be >= 1");
    }
    if (m->warmup_frames > m->start_frame) {
        return failf(err, es, 0, "warmup_frames must be <= start_frame");
    }
    if (!validate_source_section(&m->arm_a, m->seen_arm_a, "arm_a", 0, err, es) ||
        !validate_source_section(&m->arm_b, m->seen_arm_b, "arm_b", 0, err, es)) {
        return 0;
    }
    if (strcmp(m->arm_a.format, m->arm_b.format) != 0 || m->arm_a.width != m->arm_b.width ||
        m->arm_a.height != m->arm_b.height || m->arm_a.frames != m->arm_b.frames) {
        return failf(err, es, 0, "arm_a and arm_b geometry/format mismatch");
    }
    if (strcmp(m->arm_a.format, "nv12") == 0 &&
        (m->arm_a.stride_y != m->arm_b.stride_y || m->arm_a.stride_uv != m->arm_b.stride_uv ||
         strcmp(m->arm_a.range, m->arm_b.range) != 0 || strcmp(m->arm_a.matrix, m->arm_b.matrix) != 0)) {
        return failf(err, es, 0, "arm_a and arm_b NV12 metadata mismatch");
    }
    if ((uint64_t)m->start_frame + (uint64_t)m->frame_count > (uint64_t)m->arm_a.frames) {
        return failf(err, es, 0, "sequence range exceeds arm frames");
    }
    {
        int k;
        for (k = 0; k < 6; ++k) {
            t_ref *r = &m->refs[k];
            uint32_t seen = m->seen_ref[k];
            char label[64];
            (void)snprintf(label, sizeof(label), "ref.%d", k);
            if (!r->present) {
                continue;
            }
            if ((seen & BIT(RK_VALID)) == 0u) {
                return failf(err, es, 0, "%s missing valid key", label);
            }
            if (r->valid) {
                if ((seen & BIT(RK_REASON)) != 0u) {
                    return failf(err, es, 0, "%s valid=yes must not contain reason", label);
                }
                if (!validate_source_section(&r->src, seen, label, 0, err, es)) {
                    return 0;
                }
                if (k == 0) {
                    if (strcmp(r->src.format, "ppm") != 0 || r->src.frames != 1u) {
                        return failf(err, es, 0, "color_chart must be ppm single frame");
                    }
                    if ((seen & CHART_KEYS_MASK) != CHART_KEYS_MASK) {
                        return failf(err, es, 0, "color_chart missing chart keys");
                    }
                    if (r->chart_cols < 1u || r->chart_rows < 1u) {
                        return failf(err, es, 0, "color_chart cols/rows must be >= 1");
                    }
                    if (r->src.width / r->chart_cols <= 2u * r->chart_inset ||
                        r->src.height / r->chart_rows <= 2u * r->chart_inset) {
                        return failf(err, es, 0, "color_chart sampling box would be empty");
                    }
                } else if (k == 1) {
                    if (strcmp(r->src.format, "ppm") != 0 || r->src.frames != 1u) {
                        return failf(err, es, 0, "full_color must be ppm single frame");
                    }
                    if ((seen & CHART_KEYS_MASK) != 0u) {
                        return failf(err, es, 0, "full_color must not have chart keys");
                    }
                } else if ((seen & CHART_KEYS_MASK) != 0u) {
                    return failf(err, es, 0, "%s must not have chart keys", label);
                }
            } else {
                if ((seen & BIT(RK_REASON)) == 0u || r->reason[0] == '\0') {
                    return failf(err, es, 0, "%s valid=no requires reason", label);
                }
                if ((seen & (REF_SOURCE_ALL_MASK | CHART_KEYS_MASK)) != 0u) {
                    return failf(err, es, 0, "%s valid=no must not contain source/chart keys", label);
                }
            }
        }
    }
    if (m->roi_count == 0) {
        return failf(err, es, 0, "at least one ROI is required");
    }
    {
        size_t i;
        int primary_count = 0;
        for (i = 0; i < m->roi_count; ++i) {
            const t_roi *r = &m->rois[i];
            if (m->seen_roi[i] != ROI_REQ_MASK) {
                return failf(err, es, 0, "roi '%s' missing required keys", r->name);
            }
            if (r->width < 1u || r->height < 1u) {
                return failf(err, es, 0, "roi '%s' has empty size", r->name);
            }
            if ((uint64_t)r->x + (uint64_t)r->width > (uint64_t)m->arm_a.width ||
                (uint64_t)r->y + (uint64_t)r->height > (uint64_t)m->arm_a.height) {
                return failf(err, es, 0, "roi '%s' out of frame bounds", r->name);
            }
            if (strcmp(r->role, "primary") == 0) {
                ++primary_count;
            }
        }
        if (primary_count < 1) {
            return failf(err, es, 0, "at least one primary ROI is required");
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Media loading and statistics                                              */
/* ------------------------------------------------------------------------- */

typedef struct nv12_img {
    uint8_t *data;
    size_t size;
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t stride_y;
    uint32_t stride_uv;
} nv12_img;

static size_t nv12_frame_bytes(const nv12_img *img)
{
    return (size_t)img->stride_y * img->height + (size_t)img->stride_uv * (img->height / 2u);
}

static int load_nv12_checked(const char *path, const t_src *s, nv12_img *out, char *err, size_t es)
{
    size_t size = 0;
    size_t expected = ((size_t)s->stride_y * s->height + (size_t)s->stride_uv * (s->height / 2u)) * s->frames;
    uint8_t *buf;

    memset(out, 0, sizeof(*out));
    buf = read_whole_file(path, &size);
    if (buf == NULL) {
        return failf(err, es, 0, "cannot read '%s'", path);
    }
    if (size != expected) {
        free(buf);
        return failf(err, es, 0, "NV12 size %u != expected %u for '%s'", (unsigned)size, (unsigned)expected, path);
    }
    out->data = buf;
    out->size = size;
    out->width = s->width;
    out->height = s->height;
    out->frames = s->frames;
    out->stride_y = s->stride_y;
    out->stride_uv = s->stride_uv;
    return 1;
}

static int nv12_y(const nv12_img *img, uint32_t frame, uint32_t x, uint32_t y)
{
    return img->data[(size_t)frame * nv12_frame_bytes(img) + (size_t)y * img->stride_y + x];
}

static void nv12_uv(const nv12_img *img, uint32_t frame, uint32_t x, uint32_t y, int *u, int *v)
{
    size_t base = (size_t)frame * nv12_frame_bytes(img) + (size_t)img->stride_y * img->height;
    size_t offset = base + (size_t)(y / 2u) * img->stride_uv + (size_t)(x / 2u) * 2u;
    *u = img->data[offset];
    *v = img->data[offset + 1u];
}

typedef struct ppm_img {
    uint8_t *raw;
    uint8_t *rgb;
    size_t size;
    uint32_t width;
    uint32_t height;
} ppm_img;

static int load_ppm_checked(const char *path, uint32_t width, uint32_t height, ppm_img *out, char *err, size_t es)
{
    char header[64];
    int header_len;
    size_t expected;
    size_t size = 0;
    uint8_t *buf;

    memset(out, 0, sizeof(*out));
    header_len = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    expected = (size_t)header_len + (size_t)width * height * 3u;
    buf = read_whole_file(path, &size);
    if (buf == NULL) {
        return failf(err, es, 0, "cannot read '%s'", path);
    }
    if (size != expected) {
        free(buf);
        return failf(err, es, 0, "PPM size %u != expected %u for '%s'", (unsigned)size, (unsigned)expected, path);
    }
    if (memcmp(buf, header, (size_t)header_len) != 0) {
        free(buf);
        return failf(err, es, 0, "PPM header mismatch for '%s'", path);
    }
    out->raw = buf;
    out->rgb = buf + header_len;
    out->size = size;
    out->width = width;
    out->height = height;
    return 1;
}

static void ppm_pixel(const ppm_img *img, uint32_t x, uint32_t y, int rgb[3])
{
    size_t off = ((size_t)y * img->width + x) * 3u;
    rgb[0] = img->rgb[off];
    rgb[1] = img->rgb[off + 1u];
    rgb[2] = img->rgb[off + 2u];
}

typedef struct y_stats {
    double mean;
    double variance;
    int minv;
    int maxv;
} y_stats;

static void roi_y_stats(const nv12_img *img, uint32_t frame, const t_roi *roi, y_stats *out)
{
    double sum = 0.0;
    double sum2 = 0.0;
    int minv = 255;
    int maxv = 0;
    size_t count = 0;
    uint32_t y;
    uint32_t x;

    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            int v = nv12_y(img, frame, x, y);
            sum += (double)v;
            sum2 += (double)v * (double)v;
            if (v < minv) {
                minv = v;
            }
            if (v > maxv) {
                maxv = v;
            }
            ++count;
        }
    }
    out->mean = sum / (double)count;
    out->variance = sum2 / (double)count - out->mean * out->mean;
    if (out->variance < 0.0) {
        out->variance = 0.0;
    }
    out->minv = minv;
    out->maxv = maxv;
}

/* Frozen limited-range NV12 -> RGB8 conversion from docs/contract.md 1.3. */
static int round_u8_frozen(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 255.0) {
        return 255;
    }
    return (int)(v + 0.5);
}

static void nv12_limited_bt709_rgb(int y_code, int u_code, int v_code, int rgb[3])
{
    double yp = ((double)y_code - 16.0) * (255.0 / 219.0);
    double cb = ((double)u_code - 128.0) * (255.0 / 224.0);
    double cr = ((double)v_code - 128.0) * (255.0 / 224.0);
    const double kr = 0.2126;
    const double kb = 0.0722;
    const double kg = 1.0 - kr - kb;

    rgb[0] = round_u8_frozen(yp + 2.0 * (1.0 - kr) * cr);
    rgb[1] = round_u8_frozen(yp - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr);
    rgb[2] = round_u8_frozen(yp + 2.0 * (1.0 - kb) * cb);
}

static double luma709_code(const int rgb[3])
{
    return 0.2126 * (double)rgb[0] + 0.7152 * (double)rgb[1] + 0.0722 * (double)rgb[2];
}

typedef struct alsc_roi_stats {
    double mean_y;
    double mean_u;
    double mean_v;
    double mean_luma;
    double clip_fraction; /* pixels with max(R,G,B) >= 250, as in docs/alsc.md 2 */
    int max_y;
    int max_rgb;
} alsc_roi_stats;

static void alsc_roi_stats_compute(const nv12_img *img, uint32_t frame, const t_roi *roi, alsc_roi_stats *out)
{
    double sum_y = 0.0;
    double sum_u = 0.0;
    double sum_v = 0.0;
    double sum_luma = 0.0;
    size_t count = 0;
    size_t clipped = 0;
    int max_y = 0;
    int max_rgb = 0;
    uint32_t y;
    uint32_t x;

    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            int yv = nv12_y(img, frame, x, y);
            int u;
            int v;
            int rgb[3];
            int mx;
            double luma;
            nv12_uv(img, frame, x, y, &u, &v);
            nv12_limited_bt709_rgb(yv, u, v, rgb);
            luma = luma709_code(rgb);
            mx = rgb[0];
            if (rgb[1] > mx) {
                mx = rgb[1];
            }
            if (rgb[2] > mx) {
                mx = rgb[2];
            }
            if (mx >= 250) {
                ++clipped;
            }
            if (yv > max_y) {
                max_y = yv;
            }
            if (mx > max_rgb) {
                max_rgb = mx;
            }
            sum_y += (double)yv;
            sum_u += (double)u;
            sum_v += (double)v;
            sum_luma += luma;
            ++count;
        }
    }
    out->mean_y = sum_y / (double)count;
    out->mean_u = sum_u / (double)count;
    out->mean_v = sum_v / (double)count;
    out->mean_luma = sum_luma / (double)count;
    out->clip_fraction = (double)clipped / (double)count;
    out->max_y = max_y;
    out->max_rgb = max_rgb;
}

static double roi_temporal_variance(const nv12_img *img, const t_roi *roi, uint32_t first_frame, uint32_t nframes)
{
    double total = 0.0;
    size_t pixels = 0;
    uint32_t y;
    uint32_t x;

    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            double sum = 0.0;
            double sum2 = 0.0;
            double mean;
            double var;
            uint32_t f;
            for (f = 0; f < nframes; ++f) {
                double v = (double)nv12_y(img, first_frame + f, x, y);
                sum += v;
                sum2 += v * v;
            }
            mean = sum / (double)nframes;
            var = sum2 / (double)nframes - mean * mean;
            if (var < 0.0) {
                var = 0.0;
            }
            total += var;
            ++pixels;
        }
    }
    return total / (double)pixels;
}

static const t_roi *find_roi(const t_manifest *m, const char *name)
{
    size_t i;
    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].name, name) == 0) {
            return &m->rois[i];
        }
    }
    return NULL;
}

static int read_comment_value(const char *path, const char *prefix, char *out, size_t cap)
{
    FILE *file = fopen(path, "rb");
    char line[256];
    int n = 0;
    size_t plen = strlen(prefix);

    if (file == NULL) {
        return 0;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        if (strncmp(line, prefix, plen) == 0) {
            char *p = line + plen;
            size_t len;
            while (*p == ' ') {
                ++p;
            }
            len = strlen(p);
            while (len > 0 && (p[len - 1u] == '\n' || p[len - 1u] == '\r' || p[len - 1u] == ' ')) {
                p[--len] = '\0';
            }
            (void)fclose(file);
            return copy_checked(out, cap, p, 1, cap - 1u);
        }
        if (++n > 6) {
            break;
        }
    }
    (void)fclose(file);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* File-shape checks                                                         */
/* ------------------------------------------------------------------------- */

static int verify_source_file_shape(const char *case_dir, const t_src *s, char *err, size_t es)
{
    char path[TEST_MAX_PATH * 2];
    struct stat st;

    if (!join_path(path, sizeof(path), case_dir, s->path)) {
        return failf(err, es, 0, "path too long");
    }
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return failf(err, es, 0, "media file missing: '%s'", path);
    }
    if (strcmp(s->format, "ppm") == 0) {
        char header[64];
        int header_len = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)s->width, (unsigned)s->height);
        uint64_t expected = (uint64_t)header_len + (uint64_t)s->width * s->height * 3u;
        uint8_t hdr_buf[64];
        FILE *file;
        if ((uint64_t)st.st_size != expected) {
            return failf(err, es, 0, "PPM file size mismatch: '%s'", path);
        }
        file = fopen(path, "rb");
        if (file == NULL) {
            return failf(err, es, 0, "cannot open '%s'", path);
        }
        if (fread(hdr_buf, 1, (size_t)header_len, file) != (size_t)header_len ||
            memcmp(hdr_buf, header, (size_t)header_len) != 0) {
            (void)fclose(file);
            return failf(err, es, 0, "PPM header mismatch: '%s'", path);
        }
        (void)fclose(file);
    } else {
        uint64_t expected =
            ((uint64_t)s->stride_y * s->height + (uint64_t)s->stride_uv * (s->height / 2u)) * s->frames;
        if ((uint64_t)st.st_size != expected) {
            return failf(err, es, 0, "NV12 file size mismatch: '%s'", path);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Pixel / mask checks per module                                            */
/* ------------------------------------------------------------------------- */

static void check_nochange_pair(const char *case_dir, const t_manifest *m, test_variant variant, const char *id)
{
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    int eq;

    if (!join_path(pa, sizeof(pa), case_dir, m->arm_a.path) || !join_path(pb, sizeof(pb), case_dir, m->arm_b.path)) {
        CHECK(0, "%s: arm path too long", id);
        return;
    }
    eq = files_equal(pa, pb);
    if (variant == TV_NOCHANGE) {
        CHECK(eq == 1, "%s: nochange arms must be byte-identical (cmp=%d)", id, eq);
    } else {
        CHECK(eq == 0, "%s: positive/side-effect arms must differ (cmp=%d)", id, eq);
    }
}

static void check_3dnr_case(const char *case_dir, const t_manifest *m, test_variant variant, const char *id)
{
    static const int positions[6] = {0, 6, 12, 18, 12, 6};
    char err[256];
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    nv12_img a;
    nv12_img b;
    const t_roi *wall = find_roi(m, "wall");
    const t_roi *moving = find_roi(m, "moving");
    double var_a;
    double var_b;
    uint32_t f;

    if (wall == NULL || moving == NULL) {
        CHECK(0, "%s: wall/moving ROI missing", id);
        return;
    }
    (void)join_path(pa, sizeof(pa), case_dir, m->arm_a.path);
    (void)join_path(pb, sizeof(pb), case_dir, m->arm_b.path);
    if (!load_nv12_checked(pa, &m->arm_a, &a, err, sizeof(err)) ||
        !load_nv12_checked(pb, &m->arm_b, &b, err, sizeof(err))) {
        CHECK(0, "%s: failed to load NV12: %s", id, err);
        free(a.data);
        free(b.data);
        return;
    }
    CHECK(a.frames == 6u && a.width == 64u && a.height == 48u, "%s: expected 64x48x6 NV12", id);

    var_a = roi_temporal_variance(&a, wall, m->start_frame, m->frame_count);
    var_b = roi_temporal_variance(&b, wall, m->start_frame, m->frame_count);
    CHECK(var_a > 30.0, "%s: arm_a wall temporal variance should be strong (got %.3f)", id, var_a);
    if (variant == TV_NOCHANGE) {
        CHECK(var_b > 30.0, "%s: nochange wall temporal variance should match arm_a (got %.3f)", id, var_b);
    } else {
        CHECK(var_b < 0.5, "%s: denoised wall should be temporally stable (var %.3f)", id, var_b);
    }

    /* Wall ROI must not contain the moving bar; guard must contain it. */
    {
        int wall_max = 0;
        int bar_min = 255;
        uint32_t y;
        uint32_t x;
        for (f = 0; f < m->frame_count; ++f) {
            uint32_t fr = m->start_frame + f;
            for (y = wall->y; y < wall->y + wall->height; ++y) {
                for (x = wall->x; x < wall->x + wall->width; ++x) {
                    int v = nv12_y(&a, fr, x, y);
                    if (v > wall_max) {
                        wall_max = v;
                    }
                    v = nv12_y(&b, fr, x, y);
                    if (v > wall_max) {
                        wall_max = v;
                    }
                }
            }
            for (y = (uint32_t)(DNR_Y0); y < (uint32_t)(DNR_Y1); ++y) {
                for (x = 0; x < 6u; ++x) {
                    int v = nv12_y(&b, fr, moving->x + (uint32_t)positions[fr % 6u] + x, y);
                    if (v < bar_min) {
                        bar_min = v;
                    }
                }
            }
        }
        CHECK(wall_max < 100, "%s: wall ROI unexpectedly bright (max %d)", id, wall_max);
        CHECK(bar_min >= 190, "%s: moving bar not found in guard ROI (min %d)", id, bar_min);
    }

    /* Ghost / trailing check in guard ROI over compared frames. */
    for (f = 0; f < m->frame_count; ++f) {
        uint32_t fr = m->start_frame + f;
        int p_cur = positions[fr % 6u];
        int p_prev = positions[(fr - 1u) % 6u];
        int a_prev_max = 0;
        double b_prev_sum = 0.0;
        size_t b_prev_count = 0;
        uint32_t y;
        uint32_t x;
        for (y = (uint32_t)(DNR_Y0); y < (uint32_t)(DNR_Y1); ++y) {
            for (x = 0; x < 6u; ++x) {
                uint32_t gx = moving->x + (uint32_t)p_prev + x;
                int va = nv12_y(&a, fr, gx, y);
                int vb = nv12_y(&b, fr, gx, y);
                if (va > a_prev_max) {
                    a_prev_max = va;
                }
                b_prev_sum += (double)vb;
                ++b_prev_count;
            }
        }
        (void)p_cur;
        CHECK(a_prev_max < 85, "%s: arm_a must be ghost-free at frame %u (max %d)", id, (unsigned)fr, a_prev_max);
        if (variant == TV_SIDE_EFFECT) {
            CHECK(b_prev_sum / (double)b_prev_count > 110.0,
                  "%s: arm_b ghost trail expected at frame %u (mean %.2f)", id, (unsigned)fr,
                  b_prev_sum / (double)b_prev_count);
        } else {
            CHECK(b_prev_sum / (double)b_prev_count < 80.0,
                  "%s: arm_b must be ghost-free at frame %u (mean %.2f)", id, (unsigned)fr,
                  b_prev_sum / (double)b_prev_count);
        }
    }

    /* Second previous position (stronger trail check where distinct). */
    if (variant == TV_SIDE_EFFECT) {
        uint32_t fr = m->start_frame + 2u; /* absolute frame 3 */
        int p_cur = positions[fr % 6u];
        int p_prev = positions[(fr - 1u) % 6u];
        int p_prev2 = positions[(fr - 2u) % 6u];
        if (p_prev2 != p_cur && p_prev2 != p_prev) {
            double sum = 0.0;
            size_t count = 0;
            uint32_t y;
            uint32_t x;
            for (y = (uint32_t)(DNR_Y0); y < (uint32_t)(DNR_Y1); ++y) {
                for (x = 0; x < 6u; ++x) {
                    sum += (double)nv12_y(&b, fr, moving->x + (uint32_t)p_prev2 + x, y);
                    ++count;
                }
            }
            CHECK(sum / (double)count > 80.0, "%s: expected secondary ghost trail (mean %.2f)", id,
                  sum / (double)count);
        }
    }

    free(a.data);
    free(b.data);
}

static void check_tone_case(const char *case_dir, const t_manifest *m, test_variant variant, const char *id,
                            int is_wdr)
{
    char err[256];
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    nv12_img a;
    nv12_img b;
    const t_roi *bright = find_roi(m, "bright");
    const t_roi *dark = find_roi(m, "dark");
    const t_roi *halo = find_roi(m, "halo");
    y_stats ba;
    y_stats bb;
    y_stats da;
    y_stats db;
    y_stats ha;
    y_stats hb;
    uint32_t frame = m->start_frame;

    (void)is_wdr;
    if (bright == NULL || dark == NULL || halo == NULL) {
        CHECK(0, "%s: required bright/dark/halo ROI missing", id);
        return;
    }
    (void)join_path(pa, sizeof(pa), case_dir, m->arm_a.path);
    (void)join_path(pb, sizeof(pb), case_dir, m->arm_b.path);
    if (!load_nv12_checked(pa, &m->arm_a, &a, err, sizeof(err)) ||
        !load_nv12_checked(pb, &m->arm_b, &b, err, sizeof(err))) {
        CHECK(0, "%s: failed to load NV12: %s", id, err);
        free(a.data);
        free(b.data);
        return;
    }
    roi_y_stats(&a, frame, bright, &ba);
    roi_y_stats(&b, frame, bright, &bb);
    roi_y_stats(&a, frame, dark, &da);
    roi_y_stats(&b, frame, dark, &db);
    roi_y_stats(&a, frame, halo, &ha);
    roi_y_stats(&b, frame, halo, &hb);

    CHECK(ba.minv == 235 && ba.maxv == 235 && ba.variance < 0.01,
          "%s: arm_a bright ROI should be clipped flat at 235", id);
    CHECK(da.minv == 20 && da.maxv == 20 && da.variance < 0.01, "%s: arm_a dark ROI should be crushed flat at 20", id);
    CHECK(ha.maxv < 130 && ha.mean > 85.0 && ha.mean < 110.0, "%s: arm_a halo guard should be clean mid tone", id);

    if (variant == TV_NOCHANGE) {
        CHECK(bb.minv == 235 && bb.maxv == 235, "%s: nochange arm_b bright must match arm_a", id);
        CHECK(db.minv == 20 && db.maxv == 20, "%s: nochange arm_b dark must match arm_a", id);
        CHECK(hb.maxv < 130, "%s: nochange arm_b halo must match arm_a", id);
    } else {
        CHECK(bb.mean > 150.0 && bb.mean < 215.0 && bb.variance > 40.0,
              "%s: arm_b bright texture should be recovered (mean %.2f var %.2f)", id, bb.mean, bb.variance);
        CHECK(bb.maxv <= 230 && bb.minv >= 140, "%s: arm_b bright must not clip (min %d max %d)", id, bb.minv, bb.maxv);
        if (variant == TV_POSITIVE) {
            CHECK(db.mean > 45.0 && db.mean < 85.0 && db.variance > 20.0,
                  "%s: arm_b dark detail should be lifted (mean %.2f var %.2f)", id, db.mean, db.variance);
            CHECK(db.minv >= 30 && db.maxv <= 115, "%s: arm_b dark should stay in range (min %d max %d)", id, db.minv,
                  db.maxv);
            CHECK(hb.maxv < 130 && hb.mean > 85.0 && hb.mean < 110.0,
                  "%s: arm_b positive halo guard should stay clean (mean %.2f max %d)", id, hb.mean, hb.maxv);
        } else {
            CHECK(db.mean > 40.0 && db.mean < 115.0 && db.variance > 80.0,
                  "%s: arm_b side-effect dark should be lifted and noisy (mean %.2f var %.2f)", id, db.mean,
                  db.variance);
            CHECK(hb.maxv >= 230 && hb.mean > 150.0,
                  "%s: arm_b side-effect halo ring should overshoot (mean %.2f max %d)", id, hb.mean, hb.maxv);
        }
    }
    free(a.data);
    free(b.data);
}

static void check_alsc_case(const char *case_dir, const t_manifest *m, test_variant variant, const char *id)
{
    static const char *const corner_names[4] = {"corner_tl", "corner_tr", "corner_bl", "corner_br"};
    char err[256];
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    nv12_img a;
    nv12_img b;
    const t_roi *center = find_roi(m, "center");
    alsc_roi_stats sta_center;
    alsc_roi_stats stb_center;
    alsc_roi_stats sta_corner[4];
    alsc_roi_stats stb_corner[4];
    double a_dark_pct = 0.0;
    double b_over_pct = 0.0;
    double b_dev_pct = 0.0;
    int a_saturated_rois = 0;
    int b_saturated_rois = 0;
    int i;
    uint32_t frame = m->start_frame;

    if (center == NULL) {
        CHECK(0, "%s: center ROI missing", id);
        return;
    }
    for (i = 0; i < 4; ++i) {
        if (find_roi(m, corner_names[i]) == NULL) {
            CHECK(0, "%s: %s ROI missing", id, corner_names[i]);
            return;
        }
    }
    (void)join_path(pa, sizeof(pa), case_dir, m->arm_a.path);
    (void)join_path(pb, sizeof(pb), case_dir, m->arm_b.path);
    if (!load_nv12_checked(pa, &m->arm_a, &a, err, sizeof(err)) ||
        !load_nv12_checked(pb, &m->arm_b, &b, err, sizeof(err))) {
        CHECK(0, "%s: failed to load NV12: %s", id, err);
        free(a.data);
        free(b.data);
        return;
    }
    alsc_roi_stats_compute(&a, frame, center, &sta_center);
    alsc_roi_stats_compute(&b, frame, center, &stb_center);

    /* Common arm_a baseline: neutral center, dark shaded corners, cast present, no saturation. */
    CHECK(dabs(sta_center.mean_y - 150.0) < 3.0, "%s: arm_a center baseline Y (%.2f)", id, sta_center.mean_y);
    CHECK(dabs(sta_center.mean_u - 128.0) <= 1.0 && dabs(sta_center.mean_v - 128.0) <= 1.0,
          "%s: arm_a center neutral chroma", id);
    CHECK(sta_center.clip_fraction == 0.0 && sta_center.max_rgb < 250, "%s: arm_a center must not saturate", id);
    for (i = 0; i < 4; ++i) {
        const t_roi *roi = find_roi(m, corner_names[i]);
        double dark_pct;
        alsc_roi_stats_compute(&a, frame, roi, &sta_corner[i]);
        alsc_roi_stats_compute(&b, frame, roi, &stb_corner[i]);
        CHECK(sta_corner[i].mean_y < sta_center.mean_y - 35.0, "%s: arm_a %s should be shaded (%.2f vs %.2f)", id,
              corner_names[i], sta_corner[i].mean_y, sta_center.mean_y);
        CHECK(dabs(sta_corner[i].mean_u - 128.0) >= 5.0 && dabs(sta_corner[i].mean_v - 128.0) >= 4.0,
              "%s: arm_a %s should have colour shading (u %.2f v %.2f)", id, corner_names[i],
              sta_corner[i].mean_u, sta_corner[i].mean_v);
        CHECK(sta_corner[i].clip_fraction == 0.0 && sta_corner[i].max_rgb < 250,
              "%s: arm_a %s must not saturate (clip %.2f%%, maxRGB %d)", id, corner_names[i],
              100.0 * sta_corner[i].clip_fraction, sta_corner[i].max_rgb);
        dark_pct = (sta_center.mean_luma - sta_corner[i].mean_luma) / sta_center.mean_luma * 100.0;
        if (dark_pct > a_dark_pct) {
            a_dark_pct = dark_pct;
        }
        if (sta_corner[i].clip_fraction >= 0.05 || sta_corner[i].mean_luma >= 245.0) {
            ++a_saturated_rois;
        }
    }
    CHECK(a_saturated_rois == 0, "%s: arm_a must not trigger ALSC saturation guard", id);
    CHECK(a_dark_pct > 35.0, "%s: arm_a worst dark corner deviation should be strong (%.2f%%)", id, a_dark_pct);

    if (variant == TV_NOCHANGE) {
        CHECK(dabs(stb_center.mean_y - sta_center.mean_y) < 0.01, "%s: nochange center must match arm_a", id);
        for (i = 0; i < 4; ++i) {
            CHECK(dabs(stb_corner[i].mean_y - sta_corner[i].mean_y) < 0.01 &&
                      dabs(stb_corner[i].mean_u - sta_corner[i].mean_u) < 0.01 &&
                      dabs(stb_corner[i].mean_v - sta_corner[i].mean_v) < 0.01,
                  "%s: nochange %s must match arm_a", id, corner_names[i]);
            CHECK(stb_corner[i].clip_fraction == 0.0, "%s: nochange %s must stay unsaturated", id, corner_names[i]);
        }
    } else if (variant == TV_POSITIVE) {
        CHECK(dabs(stb_center.mean_y - 150.0) < 3.0, "%s: arm_b center baseline Y (%.2f)", id, stb_center.mean_y);
        CHECK(dabs(stb_center.mean_u - 128.0) <= 1.0 && dabs(stb_center.mean_v - 128.0) <= 1.0,
              "%s: arm_b center neutral chroma", id);
        CHECK(stb_center.clip_fraction == 0.0 && stb_center.max_rgb < 250, "%s: arm_b center must not saturate", id);
        for (i = 0; i < 4; ++i) {
            CHECK(dabs(stb_corner[i].mean_y - stb_center.mean_y) <= 2.0,
                  "%s: arm_b %s should be flat with center (%.2f vs %.2f)", id, corner_names[i],
                  stb_corner[i].mean_y, stb_center.mean_y);
            CHECK(dabs(stb_corner[i].mean_u - 128.0) <= 1.0 && dabs(stb_corner[i].mean_v - 128.0) <= 1.0,
                  "%s: arm_b %s should have neutral chroma (u %.2f v %.2f)", id, corner_names[i],
                  stb_corner[i].mean_u, stb_corner[i].mean_v);
            CHECK(stb_corner[i].clip_fraction == 0.0 && stb_corner[i].max_rgb < 250,
                  "%s: arm_b %s must not saturate", id, corner_names[i]);
        }
    } else if (variant == TV_SIDE_EFFECT) {
        /*
         * Unsaturated reverse luminance overcorrection: corners brighter than
         * center, target deviation larger than arm_a's dark deviation (worse),
         * with zero saturation (no pixel reaches max(R,G,B) >= 250 or mean
         * luma >= 245) and neutral chroma.
         */
        CHECK(dabs(stb_center.mean_y - 150.0) < 3.0, "%s: arm_b center baseline Y (%.2f)", id, stb_center.mean_y);
        CHECK(dabs(stb_center.mean_u - 128.0) <= 1.0 && dabs(stb_center.mean_v - 128.0) <= 1.0,
              "%s: arm_b center neutral chroma", id);
        CHECK(stb_center.clip_fraction == 0.0 && stb_center.max_rgb < 250, "%s: arm_b center must not saturate", id);
        for (i = 0; i < 4; ++i) {
            double over_pct;
            double dev_pct;
            CHECK(stb_corner[i].mean_y > stb_center.mean_y + 50.0,
                  "%s: arm_b %s reverse overcorrection should be clearly brighter (%.2f vs %.2f)", id,
                  corner_names[i], stb_corner[i].mean_y, stb_center.mean_y);
            CHECK(dabs(stb_corner[i].mean_u - 128.0) <= 1.0 && dabs(stb_corner[i].mean_v - 128.0) <= 1.0,
                  "%s: arm_b %s overcorrection should stay neutral chroma (u %.2f v %.2f)", id, corner_names[i],
                  stb_corner[i].mean_u, stb_corner[i].mean_v);
            CHECK(stb_corner[i].clip_fraction == 0.0,
                  "%s: arm_b %s must be unsaturated under the 5%% clip guard (got %.2f%%)", id, corner_names[i],
                  100.0 * stb_corner[i].clip_fraction);
            CHECK(stb_corner[i].max_rgb < 250, "%s: arm_b %s max RGB %d must stay < 250", id, corner_names[i],
                  stb_corner[i].max_rgb);
            CHECK(stb_corner[i].mean_luma < 245.0, "%s: arm_b %s mean luma %.2f must stay < 245", id,
                  corner_names[i], stb_corner[i].mean_luma);
            CHECK(stb_corner[i].max_y < 235, "%s: arm_b %s must not hit limited-range ceiling (max Y %d)", id,
                  corner_names[i], stb_corner[i].max_y);
            if (stb_corner[i].clip_fraction >= 0.05 || stb_corner[i].mean_luma >= 245.0) {
                ++b_saturated_rois;
            }
            over_pct = (stb_corner[i].mean_luma - stb_center.mean_luma) / stb_center.mean_luma * 100.0;
            dev_pct = dabs(stb_corner[i].mean_luma - stb_center.mean_luma) / stb_center.mean_luma * 100.0;
            if (over_pct > b_over_pct) {
                b_over_pct = over_pct;
            }
            if (dev_pct > b_dev_pct) {
                b_dev_pct = dev_pct;
            }
        }
        CHECK(b_saturated_rois == 0, "%s: arm_b must not trigger ALSC saturation guard", id);
        CHECK(b_over_pct >= 40.0, "%s: arm_b reverse overcompensation should be strong (%.2f%%)", id, b_over_pct);
        CHECK(b_over_pct > a_dark_pct + 1.0,
              "%s: arm_b overcompensation %.2f%% must exceed arm_a dark deviation %.2f%% by >1pp", id, b_over_pct,
              a_dark_pct);
        CHECK(b_dev_pct > a_dark_pct + 1.0,
              "%s: arm_b worst corner deviation %.2f%% must exceed arm_a %.2f%% by >1pp", id, b_dev_pct,
              a_dark_pct);
    } else if (variant == TV_UNVERIFIED_NEGATIVE) {
        /*
         * Retained original saturated overcorrection negative self-check:
         * corner pixels hit the limited-range ceiling and W5's saturation
         * guard (clip_fraction >= 5%) must reject the case as unverified,
         * never as an improvement.
         */
        for (i = 0; i < 4; ++i) {
            CHECK(stb_corner[i].mean_y > stb_center.mean_y + 50.0,
                  "%s: arm_b %s saturated overcorrection should be brighter (%.2f vs %.2f)", id,
                  corner_names[i], stb_corner[i].mean_y, stb_center.mean_y);
            CHECK(dabs(stb_corner[i].mean_y - 224.35) < 0.5,
                  "%s: retained saturated arm_b %s Y mean should match original %.2f (got %.2f)", id,
                  corner_names[i], 224.35, stb_corner[i].mean_y);
            CHECK(stb_corner[i].max_y == 235, "%s: retained saturated arm_b %s must hit Y=235 ceiling", id,
                  corner_names[i]);
            CHECK(stb_corner[i].max_rgb == 255, "%s: retained saturated arm_b %s must clip to RGB 255", id,
                  corner_names[i]);
            CHECK(stb_corner[i].clip_fraction >= 0.05,
                  "%s: retained saturated arm_b %s clip fraction %.2f%% must trigger W5 saturation guard", id,
                  corner_names[i], 100.0 * stb_corner[i].clip_fraction);
            CHECK((sta_corner[i].mean_u - 128.0) * (stb_corner[i].mean_u - 128.0) < -25.0 &&
                      (sta_corner[i].mean_v - 128.0) * (stb_corner[i].mean_v - 128.0) < -10.0,
                  "%s: arm_b %s retains original reverse colour cast (ua %.1f ub %.1f va %.1f vb %.1f)", id,
                  corner_names[i], sta_corner[i].mean_u, stb_corner[i].mean_u, sta_corner[i].mean_v,
                  stb_corner[i].mean_v);
            if (stb_corner[i].clip_fraction >= 0.05 || stb_corner[i].mean_luma >= 245.0) {
                ++b_saturated_rois;
            }
        }
        CHECK(b_saturated_rois == 4, "%s: all four corner ROIs should trigger the saturation guard (got %d)", id,
              b_saturated_rois);
    }
    free(a.data);
    free(b.data);
}

static const uint8_t g_expected_palette[24][3] = {
    {115, 82, 68},   {194, 150, 130}, {98, 122, 157}, {87, 108, 67},  {133, 128, 177}, {103, 189, 170},
    {214, 126, 44},  {80, 91, 166},   {193, 90, 99},  {94, 60, 108},  {157, 188, 64},  {224, 163, 46},
    {56, 61, 150},   {70, 148, 73},   {175, 54, 60},  {231, 199, 31}, {187, 86, 149},  {8, 133, 161},
    {242, 242, 242}, {200, 200, 200}, {160, 160, 160}, {122, 122, 122}, {85, 85, 85},    {42, 42, 42},
};

static void ccm_cell_mean(const ppm_img *img, const t_roi *roi, uint32_t cols, uint32_t rows, uint32_t inset,
                          uint32_t col, uint32_t row, double mean[3])
{
    uint32_t cell_w = roi->width / cols;
    uint32_t cell_h = roi->height / rows;
    uint32_t x0 = roi->x + col * cell_w;
    uint32_t y0 = roi->y + row * cell_h;
    uint32_t x1 = roi->x + (col + 1u) * cell_w;
    uint32_t y1 = roi->y + (row + 1u) * cell_h;
    double sum[3] = {0.0, 0.0, 0.0};
    size_t count = 0;
    uint32_t y;
    uint32_t x;

    for (y = y0 + inset; y < y1 - inset; ++y) {
        for (x = x0 + inset; x < x1 - inset; ++x) {
            int rgb[3];
            ppm_pixel(img, x, y, rgb);
            sum[0] += (double)rgb[0];
            sum[1] += (double)rgb[1];
            sum[2] += (double)rgb[2];
            ++count;
        }
    }
    mean[0] = sum[0] / (double)count;
    mean[1] = sum[1] / (double)count;
    mean[2] = sum[2] / (double)count;
}

static void check_ccm_case(const char *case_dir, const t_manifest *m, test_variant variant, const char *id)
{
    char err[256];
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    char pr[TEST_MAX_PATH * 2];
    ppm_img a;
    ppm_img b;
    ppm_img r;
    const t_roi *chart = find_roi(m, "chart");
    const t_ref *ref = &m->refs[0];
    uint32_t cols;
    uint32_t rows;
    uint32_t inset;
    t_roi ref_roi;
    double err_a = 0.0;
    double err_b = 0.0;
    double neutral_spread_a = 0.0;
    double neutral_spread_b = 0.0;
    size_t clip_a = 0;
    size_t clip_b = 0;
    size_t clip0_b = 0;
    uint32_t row;
    uint32_t col;

    if (chart == NULL || !ref->present || !ref->valid) {
        CHECK(0, "%s: chart ROI or color_chart ref missing", id);
        return;
    }
    cols = ref->chart_cols;
    rows = ref->chart_rows;
    inset = ref->chart_inset;
    (void)join_path(pa, sizeof(pa), case_dir, m->arm_a.path);
    (void)join_path(pb, sizeof(pb), case_dir, m->arm_b.path);
    (void)join_path(pr, sizeof(pr), case_dir, ref->src.path);
    if (!load_ppm_checked(pa, m->arm_a.width, m->arm_a.height, &a, err, sizeof(err)) ||
        !load_ppm_checked(pb, m->arm_b.width, m->arm_b.height, &b, err, sizeof(err)) ||
        !load_ppm_checked(pr, ref->src.width, ref->src.height, &r, err, sizeof(err))) {
        CHECK(0, "%s: failed to load PPM: %s", id, err);
        free(a.raw);
        free(b.raw);
        free(r.raw);
        return;
    }
    CHECK(a.width == 96u && a.height == 64u && cols == 6u && rows == 4u && inset == 2u,
          "%s: unexpected chart geometry", id);
    ref_roi.x = 0;
    ref_roi.y = 0;
    ref_roi.width = r.width;
    ref_roi.height = r.height;

    for (row = 0; row < rows; ++row) {
        for (col = 0; col < cols; ++col) {
            double ra[3];
            double rb[3];
            double rr[3];
            int ch;
            t_roi arm_roi = *chart;
            ccm_cell_mean(&r, &ref_roi, cols, rows, inset, col, row, rr);
            ccm_cell_mean(&a, &arm_roi, cols, rows, inset, col, row, ra);
            ccm_cell_mean(&b, &arm_roi, cols, rows, inset, col, row, rb);
            for (ch = 0; ch < 3; ++ch) {
                double expv = (double)g_expected_palette[row * cols + col][ch];
                CHECK(rr[ch] > expv - 0.01 && rr[ch] < expv + 0.01,
                      "%s: chart_ref cell (%u,%u) ch%d %.2f != known %.2f", id, (unsigned)col, (unsigned)row, ch,
                      rr[ch], expv);
                err_a += (ra[ch] > rr[ch] ? ra[ch] - rr[ch] : rr[ch] - ra[ch]);
                err_b += (rb[ch] > rr[ch] ? rb[ch] - rr[ch] : rr[ch] - rb[ch]);
            }
            if (row == rows - 1u) {
                double lo_a = ra[0];
                double hi_a = ra[0];
                double lo_b = rb[0];
                double hi_b = rb[0];
                if (ra[1] < lo_a) {
                    lo_a = ra[1];
                }
                if (ra[1] > hi_a) {
                    hi_a = ra[1];
                }
                if (ra[2] < lo_a) {
                    lo_a = ra[2];
                }
                if (ra[2] > hi_a) {
                    hi_a = ra[2];
                }
                if (rb[1] < lo_b) {
                    lo_b = rb[1];
                }
                if (rb[1] > hi_b) {
                    hi_b = rb[1];
                }
                if (rb[2] < lo_b) {
                    lo_b = rb[2];
                }
                if (rb[2] > hi_b) {
                    hi_b = rb[2];
                }
                neutral_spread_a += hi_a - lo_a;
                neutral_spread_b += hi_b - lo_b;
            }
        }
    }
    err_a /= (double)(cols * rows * 3u);
    err_b /= (double)(cols * rows * 3u);
    neutral_spread_a /= (double)cols;
    neutral_spread_b /= (double)cols;
    CHECK(err_a > 10.0, "%s: arm_a chart error should be large (%.2f)", id, err_a);

    for (row = 0; row < b.height; ++row) {
        for (col = 0; col < b.width; ++col) {
            int rgb[3];
            int ch;
            ppm_pixel(&b, col, row, rgb);
            for (ch = 0; ch < 3; ++ch) {
                if (rgb[ch] == 255) {
                    ++clip_b;
                }
                if (rgb[ch] == 0) {
                    ++clip0_b;
                }
            }
        }
    }
    for (row = 0; row < a.height; ++row) {
        for (col = 0; col < a.width; ++col) {
            int rgb[3];
            int ch;
            ppm_pixel(&a, col, row, rgb);
            for (ch = 0; ch < 3; ++ch) {
                if (rgb[ch] == 255) {
                    ++clip_a;
                }
            }
        }
    }

    if (variant == TV_NOCHANGE) {
        CHECK(err_b > 10.0 && err_b == err_a, "%s: nochange chart error must equal arm_a", id);
        CHECK(neutral_spread_b > 10.0, "%s: nochange neutral cast must match arm_a", id);
    } else if (variant == TV_POSITIVE) {
        CHECK(err_b < 4.0 && err_b < err_a * 0.5, "%s: arm_b chart error should be near reference (%.2f vs %.2f)", id,
              err_b, err_a);
        CHECK(neutral_spread_a > 10.0, "%s: arm_a neutral cast expected (%.2f)", id, neutral_spread_a);
        CHECK(neutral_spread_b <= 1.0, "%s: arm_b neutrals must stay neutral (spread %.2f)", id, neutral_spread_b);
        CHECK(clip_b == 0 && clip0_b == 0, "%s: arm_b positive must not clip (255:%u 0:%u)", id, (unsigned)clip_b,
              (unsigned)clip0_b);
    } else {
        CHECK(err_b < err_a, "%s: arm_b color patches should improve mean error (%.2f vs %.2f)", id, err_b, err_a);
        CHECK(neutral_spread_b > 12.0, "%s: arm_b neutral cast expected (spread %.2f)", id, neutral_spread_b);
        CHECK(clip_b > 0, "%s: arm_b white patch green should clip at 255", id);
    }
    (void)clip_a;
    free(a.raw);
    free(b.raw);
    free(r.raw);
}

static void roi_chroma_stats(const ppm_img *img, const t_roi *roi, double *mean_chroma, int *max_chroma,
                             size_t *strong_count)
{
    double sum = 0.0;
    int maxv = 0;
    size_t strong = 0;
    size_t count = 0;
    uint32_t y;
    uint32_t x;

    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x < roi->x + roi->width; ++x) {
            int rgb[3];
            int rg;
            int gb;
            int c;
            ppm_pixel(img, x, y, rgb);
            rg = rgb[0] - rgb[1];
            if (rg < 0) {
                rg = -rg;
            }
            gb = rgb[1] - rgb[2];
            if (gb < 0) {
                gb = -gb;
            }
            c = rg + gb;
            sum += (double)c;
            if (c > maxv) {
                maxv = c;
            }
            if (c >= 20) {
                ++strong;
            }
            ++count;
        }
    }
    *mean_chroma = sum / (double)count;
    *max_chroma = maxv;
    *strong_count = strong;
}

static double roi_line_energy(const ppm_img *img, const t_roi *roi)
{
    double sum = 0.0;
    size_t count = 0;
    uint32_t y;
    uint32_t x;

    for (y = roi->y; y < roi->y + roi->height; ++y) {
        for (x = roi->x; x + 1u < roi->x + roi->width; ++x) {
            int p0[3];
            int p1[3];
            int diff;
            ppm_pixel(img, x, y, p0);
            ppm_pixel(img, x + 1u, y, p1);
            diff = p1[1] - p0[1];
            if (diff < 0) {
                diff = -diff;
            }
            sum += (double)diff;
            ++count;
        }
    }
    return sum / (double)count;
}

static void check_demosaic_case(const char *case_dir, const t_manifest *m, test_variant variant, const char *id)
{
    char err[256];
    char pa[TEST_MAX_PATH * 2];
    char pb[TEST_MAX_PATH * 2];
    char pr[TEST_MAX_PATH * 2];
    ppm_img a;
    ppm_img b;
    ppm_img r;
    const t_roi *edges = find_roi(m, "edges");
    const t_roi *lines = find_roi(m, "fine_lines");
    const t_ref *ref = &m->refs[1];
    double mean_a;
    double mean_b;
    double mean_r;
    int max_a;
    int max_b;
    int max_r;
    size_t strong_a;
    size_t strong_b;
    size_t strong_r;
    double energy_a;
    double energy_b;
    double energy_r;
    size_t a_edges_diff = 0;
    size_t a_other_diff = 0;
    size_t b_lines_diff = 0;
    size_t b_other_diff = 0;

    if (edges == NULL || lines == NULL || !ref->present || !ref->valid) {
        CHECK(0, "%s: edges/fine_lines ROI or full_color ref missing", id);
        return;
    }
    (void)join_path(pa, sizeof(pa), case_dir, m->arm_a.path);
    (void)join_path(pb, sizeof(pb), case_dir, m->arm_b.path);
    (void)join_path(pr, sizeof(pr), case_dir, ref->src.path);
    if (!load_ppm_checked(pa, m->arm_a.width, m->arm_a.height, &a, err, sizeof(err)) ||
        !load_ppm_checked(pb, m->arm_b.width, m->arm_b.height, &b, err, sizeof(err)) ||
        !load_ppm_checked(pr, ref->src.width, ref->src.height, &r, err, sizeof(err))) {
        CHECK(0, "%s: failed to load PPM: %s", id, err);
        free(a.raw);
        free(b.raw);
        free(r.raw);
        return;
    }
    /* Known full-colour reference pixels in the bottom strip. */
    {
        int rgb[3];
        ppm_pixel(&r, 0, 60, rgb);
        CHECK(rgb[0] == 200 && rgb[1] == 120 && rgb[2] == 90, "%s: full_color reference pixel (0,60)", id);
        ppm_pixel(&r, 16, 60, rgb);
        CHECK(rgb[0] == 70 && rgb[1] == 110 && rgb[2] == 180, "%s: full_color reference pixel (16,60)", id);
        ppm_pixel(&r, 8, 8, rgb);
        CHECK(rgb[0] == 200 && rgb[1] == 200 && rgb[2] == 200, "%s: full_color neutral edge reference pixel", id);
    }
    roi_chroma_stats(&r, edges, &mean_r, &max_r, &strong_r);
    roi_chroma_stats(&a, edges, &mean_a, &max_a, &strong_a);
    roi_chroma_stats(&b, edges, &mean_b, &max_b, &strong_b);
    CHECK(max_r == 0 && strong_r == 0 && mean_r == 0.0, "%s: full_color edges ROI should be neutral", id);
    CHECK(max_a >= 50 && strong_a >= 50 && mean_a > 1.0,
          "%s: arm_a edges should show false colour (mean %.2f max %d strong %u)", id, mean_a, max_a,
          (unsigned)strong_a);
    if (variant == TV_NOCHANGE) {
        CHECK(max_b == max_a && strong_b == strong_a, "%s: nochange edges must match arm_a", id);
    } else {
        CHECK(max_b <= 4 && strong_b == 0, "%s: arm_b edges false colour should be removed (max %d)", id, max_b);
    }

    /*
     * Pixel-domain provenance of arm_a / arm_b relative to the full-color
     * reference: arm_a only adds false color inside `edges`; the positive
     * arm_b is the reference itself (so fine_lines is lossless); the blur
     * counterexample only changes pixels inside `fine_lines`.
     */
    {
        uint32_t y;
        uint32_t x;
        for (y = 0; y < r.height; ++y) {
            for (x = 0; x < r.width; ++x) {
                size_t off = ((size_t)y * r.width + x) * 3u;
                int in_edges = x >= edges->x && x < edges->x + edges->width && y >= edges->y &&
                               y < edges->y + edges->height;
                int in_lines = x >= lines->x && x < lines->x + lines->width && y >= lines->y &&
                               y < lines->y + lines->height;
                int diff_a = memcmp(a.rgb + off, r.rgb + off, 3) != 0;
                int diff_b = memcmp(b.rgb + off, r.rgb + off, 3) != 0;
                if (diff_a) {
                    if (in_edges) {
                        ++a_edges_diff;
                    } else {
                        ++a_other_diff;
                    }
                }
                if (diff_b) {
                    if (in_lines) {
                        ++b_lines_diff;
                    } else {
                        ++b_other_diff;
                    }
                }
            }
        }
    }
    CHECK(a_edges_diff > 0, "%s: arm_a should differ from reference inside edges ROI", id);
    CHECK(a_other_diff == 0, "%s: arm_a must equal reference outside edges ROI (found %u changed pixels)", id,
          (unsigned)a_other_diff);
    if (variant == TV_POSITIVE) {
        CHECK(b_lines_diff == 0 && b_other_diff == 0,
              "%s: positive arm_b must equal full_color reference everywhere (lines diff %u, other diff %u)", id,
              (unsigned)b_lines_diff, (unsigned)b_other_diff);
    } else if (variant == TV_SIDE_EFFECT) {
        CHECK(b_lines_diff > 0, "%s: blur counterexample must differ from reference in fine_lines ROI", id);
        CHECK(b_other_diff == 0, "%s: blur counterexample must keep edges/other pixels equal to reference", id);
    } else {
        CHECK(b_lines_diff == 0 && b_other_diff > 0, "%s: nochange arm_b should show arm_a false color only", id);
    }

    energy_r = roi_line_energy(&r, lines);
    energy_a = roi_line_energy(&a, lines);
    energy_b = roi_line_energy(&b, lines);
    CHECK(energy_r > 70.0, "%s: full_color fine_lines should be sharp (%.2f)", id, energy_r);
    CHECK(energy_a > 70.0, "%s: arm_a fine_lines should be sharp (%.2f)", id, energy_a);
    if (variant == TV_NOCHANGE) {
        CHECK(energy_b > 70.0 && energy_b > energy_a - 1.0 && energy_b < energy_a + 1.0,
              "%s: nochange fine_lines must match arm_a", id);
    } else if (variant == TV_POSITIVE) {
        CHECK(dabs(energy_b - energy_r) < 1e-9 && dabs(energy_a - energy_r) < 1e-9,
              "%s: arm_b positive fine_lines must be lossless and equal to reference (b %.2f a %.2f ref %.2f)", id,
              energy_b, energy_a, energy_r);
    } else {
        CHECK(energy_b <= 0.35 * energy_a, "%s: arm_b blur fine_lines energy should collapse (%.2f vs %.2f)", id,
              energy_b, energy_a);
    }
    free(a.raw);
    free(b.raw);
    free(r.raw);
}

/* ------------------------------------------------------------------------- */
/* Case contract requirements + full tree verification                       */
/* ------------------------------------------------------------------------- */

static void require_roi(const t_manifest *m, const char *name, const char *role, const char *id)
{
    const t_roi *r = find_roi(m, name);
    CHECK(r != NULL, "%s: missing required ROI '%s'", id, name);
    if (r != NULL) {
        CHECK(strcmp(r->role, role) == 0, "%s: ROI '%s' must have role %s (got %s)", id, name, role, r->role);
    }
}

static void check_required_contract(const t_manifest *m, const expected_case *ec)
{
    size_t i;
    size_t j;
    int primary = 0;

    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].role, "primary") == 0) {
            ++primary;
        }
        for (j = i + 1u; j < m->roi_count; ++j) {
            const t_roi *a = &m->rois[i];
            const t_roi *b = &m->rois[j];
            int overlap = (a->x < b->x + b->width) && (b->x < a->x + a->width) && (a->y < b->y + b->height) &&
                          (b->y < a->y + a->height);
            CHECK(!overlap, "%s: ROIs '%s' and '%s' overlap", ec->id, a->name, b->name);
        }
    }
    CHECK(primary >= 1, "%s: at least one primary ROI required", ec->id);

    if (strcmp(ec->module, "3dnr") == 0) {
        require_roi(m, "wall", "primary", ec->id);
        require_roi(m, "moving", "guard", ec->id);
        CHECK(m->frame_count >= 2u, "%s: 3dnr frame_count must be >= 2", ec->id);
    } else if (strcmp(ec->module, "hdr") == 0 || strcmp(ec->module, "wdr") == 0) {
        require_roi(m, "bright", "primary", ec->id);
        require_roi(m, "dark", "primary", ec->id);
        if (find_roi(m, "halo") != NULL) {
            require_roi(m, "halo", "guard", ec->id);
        }
        CHECK(m->arm_a.frames == 1u && m->frame_count == 1u && m->warmup_frames == 0u,
              "%s: single-frame module setup", ec->id);
    } else if (strcmp(ec->module, "alsc") == 0) {
        require_roi(m, "center", "primary", ec->id);
        require_roi(m, "corner_tl", "primary", ec->id);
        require_roi(m, "corner_tr", "primary", ec->id);
        require_roi(m, "corner_bl", "primary", ec->id);
        require_roi(m, "corner_br", "primary", ec->id);
    } else if (strcmp(ec->module, "ccm") == 0) {
        require_roi(m, "chart", "primary", ec->id);
        CHECK(m->refs[0].present && m->refs[0].valid, "%s: color_chart reference must be valid", ec->id);
        CHECK(strcmp(m->refs[0].src.format, "ppm") == 0 && m->refs[0].src.frames == 1u,
              "%s: color_chart must be PPM single frame", ec->id);
    } else if (strcmp(ec->module, "demosaic") == 0) {
        require_roi(m, "edges", "primary", ec->id);
        require_roi(m, "fine_lines", "guard", ec->id);
        CHECK(m->refs[1].present && m->refs[1].valid, "%s: full_color reference must be valid", ec->id);
        CHECK(strcmp(m->refs[1].src.format, "ppm") == 0 && m->refs[1].src.frames == 1u,
              "%s: full_color must be PPM single frame", ec->id);
    }
}

static void verify_case_tree(const char *root, const expected_case *ec)
{
    char case_dir[TEST_MAX_PATH * 2];
    char manifest_path[TEST_MAX_PATH * 2];
    char err[256];
    t_manifest m;
    char verdict[64];
    size_t i;

    if (!join_path(case_dir, sizeof(case_dir), root, ec->id) ||
        !join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini")) {
        CHECK(0, "%s: path too long", ec->id);
        return;
    }
    if (!parse_manifest_file(manifest_path, ec->id, &m, err, sizeof(err))) {
        CHECK(0, "%s: manifest validation failed: %s", ec->id, err);
        return;
    }
    CHECK(strcmp(m.module, ec->module) == 0, "%s: manifest module %s != expected %s", ec->id, m.module, ec->module);
    CHECK(strcmp(m.provenance, "synthetic_selfcheck") == 0, "%s: provenance must be synthetic_selfcheck", ec->id);
    CHECK(strncmp(m.source_id, "isp-eval-synth/", 15) == 0, "%s: source_id must name generator", ec->id);
    CHECK(read_comment_value(manifest_path, "# expected_verdict:", verdict, sizeof(verdict)) &&
              strcmp(verdict, ec->expected_verdict) == 0,
          "%s: manifest expected_verdict comment must be %s", ec->id, ec->expected_verdict);
    CHECK(read_comment_value(manifest_path, "# variant:", verdict, sizeof(verdict)),
          "%s: manifest variant comment missing", ec->id);

    check_required_contract(&m, ec);

    if (!verify_source_file_shape(case_dir, &m.arm_a, err, sizeof(err))) {
        CHECK(0, "%s: arm_a shape error: %s", ec->id, err);
    }
    if (!verify_source_file_shape(case_dir, &m.arm_b, err, sizeof(err))) {
        CHECK(0, "%s: arm_b shape error: %s", ec->id, err);
    }
    for (i = 0; i < 6u; ++i) {
        if (m.refs[i].present && m.refs[i].valid) {
            if (!verify_source_file_shape(case_dir, &m.refs[i].src, err, sizeof(err))) {
                CHECK(0, "%s: ref %u shape error: %s", ec->id, (unsigned)i, err);
            }
        }
    }
    check_nochange_pair(case_dir, &m, ec->variant, ec->id);

    if (strcmp(ec->module, "3dnr") == 0) {
        check_3dnr_case(case_dir, &m, ec->variant, ec->id);
    } else if (strcmp(ec->module, "hdr") == 0) {
        check_tone_case(case_dir, &m, ec->variant, ec->id, 0);
    } else if (strcmp(ec->module, "wdr") == 0) {
        check_tone_case(case_dir, &m, ec->variant, ec->id, 1);
    } else if (strcmp(ec->module, "alsc") == 0) {
        check_alsc_case(case_dir, &m, ec->variant, ec->id);
    } else if (strcmp(ec->module, "ccm") == 0) {
        check_ccm_case(case_dir, &m, ec->variant, ec->id);
    } else if (strcmp(ec->module, "demosaic") == 0) {
        check_demosaic_case(case_dir, &m, ec->variant, ec->id);
    }
}

static size_t build_expected_files(char expected[][TEST_MAX_PATH], size_t cap)
{
    size_t count = 0;
    size_t i;

    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        const char *mod = g_expected[i].module;
        char rel[TEST_MAX_PATH];
        if (count + 4u > cap) {
            break;
        }
        (void)snprintf(rel, sizeof(rel), "%s/manifest.ini", g_expected[i].id);
        memcpy(expected[count++], rel, strlen(rel) + 1u);
        if (strcmp(mod, "ccm") == 0) {
            (void)snprintf(rel, sizeof(rel), "%s/media/off.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
            (void)snprintf(rel, sizeof(rel), "%s/media/on.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
            (void)snprintf(rel, sizeof(rel), "%s/media/chart_ref.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
        } else if (strcmp(mod, "demosaic") == 0) {
            (void)snprintf(rel, sizeof(rel), "%s/media/off.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
            (void)snprintf(rel, sizeof(rel), "%s/media/on.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
            (void)snprintf(rel, sizeof(rel), "%s/media/full_color.ppm", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
        } else {
            (void)snprintf(rel, sizeof(rel), "%s/media/off.nv12", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
            (void)snprintf(rel, sizeof(rel), "%s/media/on.nv12", g_expected[i].id);
            memcpy(expected[count++], rel, strlen(rel) + 1u);
        }
    }
    qsort(expected, count, sizeof(expected[0]), cmp_strings);
    return count;
}

static void verify_tree(const char *root)
{
    static char expected[TEST_MAX_FILES][TEST_MAX_PATH];
    scan_ctx sc;
    size_t expected_count;
    size_t i;
    long long total_bytes = 0;

    scan_tree(root, &sc);
    CHECK(sc.error[0] == '\0', "scan of '%s' failed: %s", root, sc.error);
    if (sc.error[0] != '\0') {
        return;
    }
    expected_count = build_expected_files(expected, TEST_MAX_FILES);
    CHECK(sc.count == expected_count, "%s: expected %u files, found %u", root, (unsigned)expected_count,
          (unsigned)sc.count);
    for (i = 0; i < sc.count && i < expected_count; ++i) {
        CHECK(strcmp(sc.entries[i], expected[i]) == 0, "%s: unexpected file '%s' (expected '%s')", root,
              sc.entries[i], expected[i]);
        {
            char p[TEST_MAX_PATH * 2];
            struct stat st;
            (void)snprintf(p, sizeof(p), "%s/%s", root, sc.entries[i]);
            CHECK(stat(p, &st) == 0, "%s: stat failed for '%s'", root, p);
            if (stat(p, &st) == 0) {
                total_bytes += (long long)st.st_size;
            }
        }
    }
    CHECK(total_bytes > 100000LL && total_bytes <= 4LL * 1024LL * 1024LL,
          "%s: total media/manifest size %lld bytes outside expected small budget", root, total_bytes);

    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        verify_case_tree(root, &g_expected[i]);
    }
}

/* ------------------------------------------------------------------------- */
/* Generator safety tests                                                    */
/* ------------------------------------------------------------------------- */

static void test_registry(void)
{
    size_t count = isp_eval_synth_case_count();
    size_t i;
    size_t j;
    const char *version = isp_eval_synth_version();

    CHECK(count == EXPECTED_CASE_COUNT, "generator reports %u cases, expected %u", (unsigned)count,
          (unsigned)EXPECTED_CASE_COUNT);
    CHECK(version != NULL && strcmp(version, "0.1.0") == 0, "generator version should be 0.1.0");
    CHECK(isp_eval_synth_case_id(99999u) == NULL, "out-of-range case index must return NULL");
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        int found = 0;
        for (j = 0; j < count; ++j) {
            const char *cid = isp_eval_synth_case_id(j);
            if (cid != NULL && strcmp(cid, g_expected[i].id) == 0) {
                found = 1;
            }
        }
        CHECK(found, "expected case '%s' missing from generator registry", g_expected[i].id);
    }
    for (j = 0; j < count; ++j) {
        const char *cid = isp_eval_synth_case_id(j);
        CHECK(cid != NULL && find_expected(cid) != NULL, "unexpected registry case '%s'",
              cid != NULL ? cid : "(null)");
    }
}

static void test_generate_and_replay(void)
{
    char err[512] = "";
    scan_ctx sa;
    scan_ctx sb;
    char nested[TEST_MAX_PATH];
    char nested_manifest[TEST_MAX_PATH * 2];

    CHECK(isp_eval_synth_generate("selfcheck_a", err, sizeof(err)) == 0, "generate selfcheck_a failed: %s", err);
    CHECK(isp_eval_synth_generate("selfcheck_b", err, sizeof(err)) == 0, "generate selfcheck_b failed: %s", err);

    scan_tree("selfcheck_a", &sa);
    scan_tree("selfcheck_b", &sb);
    CHECK(sa.error[0] == '\0' && sb.error[0] == '\0', "scan failed: %s / %s", sa.error, sb.error);
    CHECK(sa.count == 63u, "expected 63 generated files, found %u", (unsigned)sa.count);
    CHECK(compare_scans(&sa, "selfcheck_a", &sb, "selfcheck_b"), "replay generation is not byte-identical");

    verify_tree("selfcheck_a");
    verify_tree("selfcheck_b");

    /* Regenerating over our own output must be deterministic and idempotent. */
    CHECK(isp_eval_synth_generate("selfcheck_a", err, sizeof(err)) == 0, "regenerate selfcheck_a failed: %s", err);
    scan_tree("selfcheck_a", &sa);
    CHECK(sa.error[0] == '\0', "rescan failed: %s", sa.error);
    CHECK(compare_scans(&sa, "selfcheck_a", &sb, "selfcheck_b"), "regeneration changed output bytes");

    /* Nested output path creation (parents created under --out path). */
    (void)snprintf(nested, sizeof(nested), "selfcheck_nested/level2/output");
    CHECK(isp_eval_synth_generate(nested, err, sizeof(err)) == 0, "nested output generation failed: %s", err);
    (void)snprintf(nested_manifest, sizeof(nested_manifest), "%s/synthetic_3dnr/manifest.ini", nested);
    CHECK(path_exists(nested_manifest), "nested output manifest missing");
}

static void test_bad_args(void)
{
    char err[128] = "";

    CHECK(isp_eval_synth_generate(NULL, err, sizeof(err)) != 0, "NULL out dir must fail");
    CHECK(err[0] != '\0', "NULL out dir should set an error message");
    CHECK(isp_eval_synth_generate("", err, sizeof(err)) != 0, "empty out dir must fail");
    CHECK(isp_eval_synth_generate(NULL, NULL, 0) != 0, "NULL/zero error buffer must not crash");
}

static void test_guard_refusal(void)
{
    char case_dir[TEST_MAX_PATH];
    char manifest_path[TEST_MAX_PATH * 2];
    char keep_path[TEST_MAX_PATH * 2];
    char probe[TEST_MAX_PATH * 2];
    char err[512] = "";
    const char *foreign = "# user data copy\n[manifest]\nschema = 1\n";
    size_t size = 0;
    uint8_t *buf;

    CHECK(make_dir_simple("selfcheck_guard_foreign"), "cannot create guard root");
    (void)snprintf(case_dir, sizeof(case_dir), "selfcheck_guard_foreign/synthetic_3dnr");
    CHECK(make_dir_simple(case_dir), "cannot create foreign case dir");
    (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
    (void)snprintf(keep_path, sizeof(keep_path), "%s/keep.txt", case_dir);
    CHECK(write_text_file(manifest_path, foreign), "cannot write foreign manifest");
    CHECK(write_text_file(keep_path, "keep me\n"), "cannot write foreign file");

    CHECK(isp_eval_synth_generate("selfcheck_guard_foreign", err, sizeof(err)) != 0,
          "generator must refuse foreign case directory");
    CHECK(strstr(err, "refus") != NULL, "refusal error should explain guard: '%s'", err);
    buf = read_whole_file(manifest_path, &size);
    CHECK(buf != NULL && size == strlen(foreign) && memcmp(buf, foreign, size) == 0,
          "foreign manifest must be untouched");
    free(buf);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 8u && memcmp(buf, "keep me\n", 8u) == 0, "foreign keep file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "selfcheck_guard_foreign/synthetic_hdr");
    CHECK(!path_exists(probe), "other case dirs must not be created after preflight refusal");

    /* Existing non-empty dir without manifest. */
    CHECK(make_dir_simple("selfcheck_guard_nonmanifest"), "cannot create guard2 root");
    (void)snprintf(case_dir, sizeof(case_dir), "selfcheck_guard_nonmanifest/synthetic_hdr");
    CHECK(make_dir_simple(case_dir), "cannot create guard2 case dir");
    (void)snprintf(keep_path, sizeof(keep_path), "%s/user.bin", case_dir);
    CHECK(write_text_file(keep_path, "precious\n"), "cannot write guard2 user file");
    err[0] = '\0';
    CHECK(isp_eval_synth_generate("selfcheck_guard_nonmanifest", err, sizeof(err)) != 0,
          "generator must refuse non-empty dir without manifest");
    CHECK(strstr(err, "refus") != NULL, "guard2 error should explain refusal: '%s'", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 9u && memcmp(buf, "precious\n", 9u) == 0, "guard2 user file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "selfcheck_guard_nonmanifest/synthetic_3dnr");
    CHECK(!path_exists(probe), "guard2 preflight must not create earlier case dirs");

    /* Output path exists as a regular file. */
    CHECK(write_text_file("selfcheck_guard_file", "not a directory\n"), "cannot write guard file");
    err[0] = '\0';
    CHECK(isp_eval_synth_generate("selfcheck_guard_file", err, sizeof(err)) != 0,
          "generator must refuse existing regular file as out dir");
    buf = read_whole_file("selfcheck_guard_file", &size);
    CHECK(buf != NULL && size == 16u && memcmp(buf, "not a directory\n", 16u) == 0,
          "guard file must be untouched");
    free(buf);
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--verify") == 0) {
        verify_tree(argv[2]);
        (void)printf("synth verify: %d checks, %d failures\n", g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "usage: isp_eval_test_synth [--verify <out_dir>]\n");
        return 2;
    }

    test_registry();
    test_bad_args();
    test_generate_and_replay();
    test_guard_refusal();

    (void)printf("synth selfcheck: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
