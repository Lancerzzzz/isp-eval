/*
 * Self-contained tests for the v0.3 optics-module synthetic self-check
 * generator isp_eval_synth_optics.
 *
 * These tests do NOT depend on isp_eval_io or any evaluator. They:
 *  - generate the full 16-case set twice and require byte-for-byte replay
 *  - strictly parse every generated schema-1 manifest like an independent
 *    manifest reader (unknown keys, duplicates, required keys, relative paths,
 *    exact geometry/ROI/roles, provenance, generator marker and comments)
 *  - verify exact NV12 file sizes and independently recomputed per-case key
 *    pixel metrics with fixed expectations (no evaluator thresholds involved)
 *  - verify ROI suitability (even alignment, enough area, non-overlap, steady
 *    reference anchors) and no-change A/B byte equality
 *  - verify the generator refuses to overwrite foreign user data
 *  - support --verify <dir> for the CTest CLI round-trip test
 */

#include "synth_optics.h"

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
#define TEST_MAX_FILES 96
#define CASE_W 96u
#define CASE_H 64u
#define Y_BYTES ((size_t)CASE_W * (size_t)CASE_H)
#define FRAME_BYTES (Y_BYTES * 3u / 2u)
#define EXPECTED_CASE_COUNT 16u
#define T_MAX_ROIS 8u
#define EXPECTED_TOTAL_BYTES 314276LL
#define EXPECTED_MEDIA_BYTES 294912LL
#define EXPECTED_MANIFEST_BYTES 19364LL
#define TEST_LONG_PATH 2200u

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

static int near_d(double a, double b, double tol)
{
    return dabs(a - b) <= tol;
}

static int iabs(int v)
{
    return v < 0 ? -v : v;
}

/* ------------------------------------------------------------------------- */
/* Expected frozen case registry                                             */
/* ------------------------------------------------------------------------- */

typedef struct expected_roi {
    const char *name;
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    const char *role;
} expected_roi;

typedef struct expected_case {
    const char *id;
    const char *module;
    const char *variant_label;
    const char *expected_verdict;
    const expected_roi *rois;
    size_t roi_count;
} expected_case;

static const expected_roi k_rois_obc[2] = {
    {"black", 8u, 8u, 40u, 48u, "primary"},
    {"shadows", 56u, 8u, 32u, 48u, "guard"},
};

static const expected_roi k_rois_lsc[5] = {
    {"center", 40u, 26u, 16u, 12u, "primary"},
    {"corner_tl", 4u, 4u, 16u, 12u, "primary"},
    {"corner_tr", 76u, 4u, 16u, 12u, "primary"},
    {"corner_bl", 4u, 48u, 16u, 12u, "primary"},
    {"corner_br", 76u, 48u, 16u, 12u, "primary"},
};

static const expected_roi k_rois_crosstalk[2] = {
    {"maze", 8u, 8u, 48u, 48u, "primary"},
    {"texture", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_false_color[2] = {
    {"neutral_edges", 8u, 8u, 48u, 48u, "primary"},
    {"color_detail", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_roi k_rois_pfc[2] = {
    {"fringe", 8u, 8u, 48u, 48u, "primary"},
    {"purple", 64u, 8u, 24u, 48u, "guard"},
};

static const expected_case g_expected[EXPECTED_CASE_COUNT] = {
    {"synthetic_obc", "obc", "positive", "improved", k_rois_obc, 2u},
    {"synthetic_obc_sidefx", "obc", "side_effect_counterexample", "improved_with_cost", k_rois_obc, 2u},
    {"synthetic_obc_nochange", "obc", "nochange_counterexample", "no_significant_change", k_rois_obc, 2u},
    {"synthetic_lsc", "lsc", "positive", "improved", k_rois_lsc, 5u},
    {"synthetic_lsc_sidefx", "lsc", "side_effect_counterexample", "improved_with_cost", k_rois_lsc, 5u},
    {"synthetic_lsc_nochange", "lsc", "nochange_counterexample", "no_significant_change", k_rois_lsc, 5u},
    {"synthetic_crosstalk", "crosstalk", "positive", "improved", k_rois_crosstalk, 2u},
    {"synthetic_crosstalk_sidefx", "crosstalk", "side_effect_counterexample", "improved_with_cost", k_rois_crosstalk,
     2u},
    {"synthetic_crosstalk_nochange", "crosstalk", "nochange_counterexample", "no_significant_change",
     k_rois_crosstalk, 2u},
    {"synthetic_false_color", "false_color", "positive", "improved", k_rois_false_color, 2u},
    {"synthetic_false_color_sidefx", "false_color", "side_effect_counterexample", "improved_with_cost",
     k_rois_false_color, 2u},
    {"synthetic_false_color_nochange", "false_color", "nochange_counterexample", "no_significant_change",
     k_rois_false_color, 2u},
    {"synthetic_pfc", "pfc", "positive", "improved", k_rois_pfc, 2u},
    {"synthetic_pfc_sidefx", "pfc", "side_effect_counterexample", "improved_with_cost", k_rois_pfc, 2u},
    {"synthetic_pfc_nochange", "pfc", "nochange_counterexample", "no_significant_change", k_rois_pfc, 2u},
    {"synthetic_obc_crushed", "obc", "side_effect_counterexample", "worse", k_rois_obc, 2u},
};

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

static const expected_roi *find_expected_roi(const expected_case *ec, const char *name)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (strcmp(ec->rois[i].name, name) == 0) {
            return &ec->rois[i];
        }
    }
    return NULL;
}

static int case_is_nochange(const expected_case *ec)
{
    return strcmp(ec->variant_label, "nochange_counterexample") == 0;
}

static int case_is_positive(const expected_case *ec)
{
    return strcmp(ec->variant_label, "positive") == 0;
}

static int case_is_sidefx(const expected_case *ec)
{
    return strcmp(ec->variant_label, "side_effect_counterexample") == 0;
}

static int case_is_crushed(const expected_case *ec)
{
    return strcmp(ec->id, "synthetic_obc_crushed") == 0;
}

static int case_is_lsc(const expected_case *ec)
{
    return strcmp(ec->module, "lsc") == 0;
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

static int remove_tree(const char *path)
{
    struct stat st;

    if (stat(path, &st) != 0) {
        return 1;
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(path);
        struct dirent *entry;
        if (dir != NULL) {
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
        }
        return TEST_RMDIR(path) == 0;
    }
    return remove(path) == 0;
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

typedef struct t_manifest {
    char marker[128];
    char variant[64];
    char expected_verdict[64];
    unsigned manifest_mask;
    unsigned case_mask;
    int seen_manifest;
    int seen_case;
    int seen_arm_a;
    int seen_arm_b;
    uint32_t schema;
    char provenance[32];
    char case_id[64];
    char module[32];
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
    t_roi rois[T_MAX_ROIS];
    size_t roi_count;
} t_manifest;

typedef enum sec_kind {
    SEC_NONE = 0,
    SEC_MANIFEST,
    SEC_CASE,
    SEC_ARM_A,
    SEC_ARM_B,
    SEC_ROI
} sec_kind;

static char *trim_ws(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t')) {
        --end;
    }
    *end = '\0';
    return s;
}

static int text_has_control(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p != '\0') {
        if (*p < 0x20u || *p == 0x7fu) {
            return 1;
        }
        ++p;
    }
    return 0;
}

static int name_is_safe(const char *s)
{
    size_t i;
    size_t len = strlen(s);
    if (len == 0 || len > 63) {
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

static int copy_text(char *dst, size_t cap, size_t schema_max, const char *val, const char *field, char *err,
                     size_t err_size)
{
    size_t len = strlen(val);
    if (len == 0 || len > schema_max || len >= cap) {
        (void)snprintf(err, err_size, "%s value length %u out of range 1..%u", field, (unsigned)len,
                       (unsigned)schema_max);
        return 0;
    }
    memcpy(dst, val, len + 1u);
    return 1;
}

static int parse_u32_value(const char *s, uint32_t *out)
{
    uint64_t acc = 0;
    size_t i;
    if (s[0] == '\0') {
        return 0;
    }
    for (i = 0; s[i] != '\0'; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        acc = acc * 10u + (uint64_t)(s[i] - '0');
        if (acc > 0xffffffffULL) {
            return 0;
        }
    }
    *out = (uint32_t)acc;
    return 1;
}

static int set_mask_str(char *dst, size_t cap, size_t schema_max, unsigned *mask, unsigned bit, const char *val,
                        const char *field, const char *where, char *err, size_t err_size)
{
    if ((*mask & bit) != 0u) {
        (void)snprintf(err, err_size, "%s: duplicate key '%s'", where, field);
        return 0;
    }
    *mask |= bit;
    if (!copy_text(dst, cap, schema_max, val, field, err, err_size)) {
        return 0;
    }
    return 1;
}

static int set_mask_u32(uint32_t *dst, unsigned *mask, unsigned bit, const char *val, const char *field,
                        const char *where, char *err, size_t err_size)
{
    if ((*mask & bit) != 0u) {
        (void)snprintf(err, err_size, "%s: duplicate key '%s'", where, field);
        return 0;
    }
    *mask |= bit;
    if (!parse_u32_value(val, dst)) {
        (void)snprintf(err, err_size, "%s: invalid u32 for '%s': '%s'", where, field, val);
        return 0;
    }
    return 1;
}

static int parse_arm_key(t_src *s, const char *key, const char *val, const char *where, char *err, size_t err_size)
{
    if (strcmp(key, "path") == 0) {
        return set_mask_str(s->path, sizeof(s->path), 1023u, &s->mask, 1u << 0, val, "path", where, err, err_size);
    }
    if (strcmp(key, "format") == 0) {
        return set_mask_str(s->format, sizeof(s->format), 15u, &s->mask, 1u << 1, val, "format", where, err,
                            err_size);
    }
    if (strcmp(key, "width") == 0) {
        return set_mask_u32(&s->width, &s->mask, 1u << 2, val, "width", where, err, err_size);
    }
    if (strcmp(key, "height") == 0) {
        return set_mask_u32(&s->height, &s->mask, 1u << 3, val, "height", where, err, err_size);
    }
    if (strcmp(key, "frames") == 0) {
        return set_mask_u32(&s->frames, &s->mask, 1u << 4, val, "frames", where, err, err_size);
    }
    if (strcmp(key, "stride_y") == 0) {
        return set_mask_u32(&s->stride_y, &s->mask, 1u << 5, val, "stride_y", where, err, err_size);
    }
    if (strcmp(key, "stride_uv") == 0) {
        return set_mask_u32(&s->stride_uv, &s->mask, 1u << 6, val, "stride_uv", where, err, err_size);
    }
    if (strcmp(key, "range") == 0) {
        return set_mask_str(s->range, sizeof(s->range), 15u, &s->mask, 1u << 7, val, "range", where, err, err_size);
    }
    if (strcmp(key, "matrix") == 0) {
        return set_mask_str(s->matrix, sizeof(s->matrix), 15u, &s->mask, 1u << 8, val, "matrix", where, err,
                            err_size);
    }
    (void)snprintf(err, err_size, "%s: unknown key '%s'", where, key);
    return 0;
}

static int parse_roi_key(t_roi *roi, const char *key, const char *val, const char *where, char *err, size_t err_size)
{
    if (strcmp(key, "x") == 0) {
        return set_mask_u32(&roi->x, &roi->mask, 1u << 0, val, "x", where, err, err_size);
    }
    if (strcmp(key, "y") == 0) {
        return set_mask_u32(&roi->y, &roi->mask, 1u << 1, val, "y", where, err, err_size);
    }
    if (strcmp(key, "width") == 0) {
        return set_mask_u32(&roi->width, &roi->mask, 1u << 2, val, "width", where, err, err_size);
    }
    if (strcmp(key, "height") == 0) {
        return set_mask_u32(&roi->height, &roi->mask, 1u << 3, val, "height", where, err, err_size);
    }
    if (strcmp(key, "role") == 0) {
        return set_mask_str(roi->role, sizeof(roi->role), 15u, &roi->mask, 1u << 4, val, "role", where, err,
                            err_size);
    }
    (void)snprintf(err, err_size, "%s: unknown ROI key '%s'", where, key);
    return 0;
}

static int parse_manifest_file(const char *path, t_manifest *m, char *err, size_t err_size)
{
    FILE *file = fopen(path, "rb");
    char line[4096];
    int line_no = 0;
    sec_kind sec = SEC_NONE;
    t_roi *cur_roi = NULL;
    size_t i;

    memset(m, 0, sizeof(*m));
    if (file == NULL) {
        (void)snprintf(err, err_size, "cannot open manifest '%s'", path);
        return 0;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        size_t len;
        char *p;
        char *eq;
        char where[64];

        ++line_no;
        len = strlen(line);
        if (len == 0 || (len > 2048u && line[len - 1] == '\n')) {
            (void)snprintf(err, err_size, "line %d exceeds 2048 bytes", line_no);
            (void)fclose(file);
            return 0;
        }
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        p = trim_ws(line);
        if (*p == '\0') {
            continue;
        }
        if (*p == '#') {
            if (strstr(p, "# generated by isp_eval_synth_optics 0.3.0") != NULL) {
                (void)snprintf(m->marker, sizeof(m->marker), "%s", p);
            } else if (strncmp(p, "# variant:", 10) == 0) {
                char *v = trim_ws(p + 10);
                (void)snprintf(m->variant, sizeof(m->variant), "%s", v);
            } else if (strncmp(p, "# expected_verdict:", 19) == 0) {
                char *v = trim_ws(p + 19);
                (void)snprintf(m->expected_verdict, sizeof(m->expected_verdict), "%s", v);
            }
            continue;
        }
        if (*p == '[') {
            size_t slen = strlen(p);
            if (slen < 3u || p[slen - 1] != ']') {
                (void)snprintf(err, err_size, "line %d: malformed section header", line_no);
                (void)fclose(file);
                return 0;
            }
            p[slen - 1] = '\0';
            ++p;
            if (strcmp(p, "manifest") == 0) {
                if (m->seen_manifest) {
                    (void)snprintf(err, err_size, "line %d: duplicate section [manifest]", line_no);
                    (void)fclose(file);
                    return 0;
                }
                m->seen_manifest = 1;
                sec = SEC_MANIFEST;
            } else if (strcmp(p, "case") == 0) {
                if (m->seen_case) {
                    (void)snprintf(err, err_size, "line %d: duplicate section [case]", line_no);
                    (void)fclose(file);
                    return 0;
                }
                m->seen_case = 1;
                sec = SEC_CASE;
            } else if (strcmp(p, "arm_a") == 0) {
                if (m->seen_arm_a) {
                    (void)snprintf(err, err_size, "line %d: duplicate section [arm_a]", line_no);
                    (void)fclose(file);
                    return 0;
                }
                m->seen_arm_a = 1;
                sec = SEC_ARM_A;
            } else if (strcmp(p, "arm_b") == 0) {
                if (m->seen_arm_b) {
                    (void)snprintf(err, err_size, "line %d: duplicate section [arm_b]", line_no);
                    (void)fclose(file);
                    return 0;
                }
                m->seen_arm_b = 1;
                sec = SEC_ARM_B;
            } else if (strncmp(p, "roi.", 4) == 0) {
                const char *rname = p + 4;
                if (!name_is_safe(rname)) {
                    (void)snprintf(err, err_size, "line %d: invalid ROI name '%s'", line_no, rname);
                    (void)fclose(file);
                    return 0;
                }
                for (i = 0; i < m->roi_count; ++i) {
                    if (strcmp(m->rois[i].name, rname) == 0) {
                        (void)snprintf(err, err_size, "line %d: duplicate ROI '%s'", line_no, rname);
                        (void)fclose(file);
                        return 0;
                    }
                }
                if (m->roi_count >= T_MAX_ROIS) {
                    (void)snprintf(err, err_size, "line %d: too many ROI sections", line_no);
                    (void)fclose(file);
                    return 0;
                }
                cur_roi = &m->rois[m->roi_count++];
                memset(cur_roi, 0, sizeof(*cur_roi));
                (void)snprintf(cur_roi->name, sizeof(cur_roi->name), "%s", rname);
                sec = SEC_ROI;
            } else {
                (void)snprintf(err, err_size, "line %d: unknown section '[%s]'", line_no, p);
                (void)fclose(file);
                return 0;
            }
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL) {
            (void)snprintf(err, err_size, "line %d: expected key = value", line_no);
            (void)fclose(file);
            return 0;
        }
        *eq = '\0';
        {
            char *key = trim_ws(p);
            char *val = trim_ws(eq + 1);
            if (key[0] == '\0' || val[0] == '\0') {
                (void)snprintf(err, err_size, "line %d: empty key or value", line_no);
                (void)fclose(file);
                return 0;
            }
            if (text_has_control(key) || text_has_control(val)) {
                (void)snprintf(err, err_size, "line %d: control character in key/value", line_no);
                (void)fclose(file);
                return 0;
            }
            (void)snprintf(where, sizeof(where), "line %d", line_no);
            if (sec == SEC_NONE) {
                (void)snprintf(err, err_size, "line %d: key outside section", line_no);
                (void)fclose(file);
                return 0;
            }
            if (sec == SEC_MANIFEST) {
                int ok = 1;
                if (strcmp(key, "schema") == 0) {
                    ok = set_mask_u32(&m->schema, &m->manifest_mask, 1u << 0, val, "schema", where, err, err_size);
                } else if (strcmp(key, "provenance") == 0) {
                    ok = set_mask_str(m->provenance, sizeof(m->provenance), 31u, &m->manifest_mask, 1u << 1, val,
                                      "provenance", where, err, err_size);
                } else if (strcmp(key, "case_id") == 0) {
                    ok = set_mask_str(m->case_id, sizeof(m->case_id), 63u, &m->manifest_mask, 1u << 2, val, "case_id",
                                      where, err, err_size);
                } else {
                    (void)snprintf(err, err_size, "%s: unknown key '%s' in [manifest]", where, key);
                    ok = 0;
                }
                if (!ok) {
                    (void)fclose(file);
                    return 0;
                }
            } else if (sec == SEC_CASE) {
                int ok = 1;
                unsigned bit = 0;
                if (strcmp(key, "module") == 0) {
                    bit = 1u << 0;
                    ok = set_mask_str(m->module, sizeof(m->module), 31u, &m->case_mask, bit, val, "module", where, err,
                                      err_size);
                } else if (strcmp(key, "scene") == 0) {
                    bit = 1u << 1;
                    ok = set_mask_str(m->scene, sizeof(m->scene), 63u, &m->case_mask, bit, val, "scene", where, err,
                                      err_size);
                } else if (strcmp(key, "source_id") == 0) {
                    bit = 1u << 2;
                    ok = set_mask_str(m->source_id, sizeof(m->source_id), 127u, &m->case_mask, bit, val, "source_id",
                                      where, err, err_size);
                } else if (strcmp(key, "source_frames") == 0) {
                    bit = 1u << 3;
                    ok = set_mask_str(m->source_frames, sizeof(m->source_frames), 127u, &m->case_mask, bit, val,
                                      "source_frames", where, err, err_size);
                } else if (strcmp(key, "exposure_group") == 0) {
                    bit = 1u << 4;
                    ok = set_mask_str(m->exposure_group, sizeof(m->exposure_group), 127u, &m->case_mask, bit, val,
                                      "exposure_group", where, err, err_size);
                } else if (strcmp(key, "arm_a_config") == 0) {
                    bit = 1u << 5;
                    ok = set_mask_str(m->arm_a_config, sizeof(m->arm_a_config), 255u, &m->case_mask, bit, val,
                                      "arm_a_config", where, err, err_size);
                } else if (strcmp(key, "arm_b_config") == 0) {
                    bit = 1u << 6;
                    ok = set_mask_str(m->arm_b_config, sizeof(m->arm_b_config), 255u, &m->case_mask, bit, val,
                                      "arm_b_config", where, err, err_size);
                } else if (strcmp(key, "switch_confirmed") == 0) {
                    bit = 1u << 7;
                    ok = set_mask_str(m->switch_confirmed, sizeof(m->switch_confirmed), 15u, &m->case_mask, bit, val,
                                      "switch_confirmed", where, err, err_size);
                } else if (strcmp(key, "start_frame") == 0) {
                    bit = 1u << 8;
                    ok = set_mask_u32(&m->start_frame, &m->case_mask, bit, val, "start_frame", where, err, err_size);
                } else if (strcmp(key, "frame_count") == 0) {
                    bit = 1u << 9;
                    ok = set_mask_u32(&m->frame_count, &m->case_mask, bit, val, "frame_count", where, err, err_size);
                } else if (strcmp(key, "warmup_frames") == 0) {
                    bit = 1u << 10;
                    ok = set_mask_u32(&m->warmup_frames, &m->case_mask, bit, val, "warmup_frames", where, err,
                                      err_size);
                } else if (strcmp(key, "description") == 0) {
                    bit = 1u << 11;
                    ok = set_mask_str(m->description, sizeof(m->description), 255u, &m->case_mask, bit, val,
                                      "description", where, err, err_size);
                } else {
                    (void)snprintf(err, err_size, "%s: unknown key '%s' in [case]", where, key);
                    ok = 0;
                }
                (void)bit;
                if (!ok) {
                    (void)fclose(file);
                    return 0;
                }
            } else if (sec == SEC_ARM_A || sec == SEC_ARM_B) {
                if (!parse_arm_key(sec == SEC_ARM_A ? &m->arm_a : &m->arm_b, key, val, where, err, err_size)) {
                    (void)fclose(file);
                    return 0;
                }
            } else if (sec == SEC_ROI) {
                if (!parse_roi_key(cur_roi, key, val, where, err, err_size)) {
                    (void)fclose(file);
                    return 0;
                }
            }
        }
    }
    if (ferror(file)) {
        (void)snprintf(err, err_size, "read error on '%s'", path);
        (void)fclose(file);
        return 0;
    }
    (void)fclose(file);
    if (!m->seen_manifest || !m->seen_case || !m->seen_arm_a || !m->seen_arm_b || m->roi_count == 0) {
        (void)snprintf(err, err_size, "missing required section(s)");
        return 0;
    }
    if (m->marker[0] == '\0') {
        (void)snprintf(err, err_size, "missing generator marker comment");
        return 0;
    }
    if (m->variant[0] == '\0' || m->expected_verdict[0] == '\0') {
        (void)snprintf(err, err_size, "missing variant/expected_verdict comment");
        return 0;
    }
    if (m->manifest_mask != 7u || m->case_mask != ((1u << 12) - 1u) || m->arm_a.mask != 0x1ffu ||
        m->arm_b.mask != 0x1ffu) {
        (void)snprintf(err, err_size, "missing required key(s)");
        return 0;
    }
    for (i = 0; i < m->roi_count; ++i) {
        if (m->rois[i].mask != 0x1fu) {
            (void)snprintf(err, err_size, "ROI '%s' missing required key(s)", m->rois[i].name);
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* NV12 image views and independent metric helpers                           */
/* ------------------------------------------------------------------------- */

typedef struct nv12_img {
    uint8_t *buf;
    size_t size;
} nv12_img;

typedef struct t_rect {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} t_rect;

static t_rect rect_of(const expected_roi *r)
{
    t_rect out;
    out.x = r->x;
    out.y = r->y;
    out.w = r->w;
    out.h = r->h;
    return out;
}

static int load_nv12(const char *path, nv12_img *out)
{
    out->buf = read_whole_file(path, &out->size);
    if (out->buf == NULL) {
        return 0;
    }
    if (out->size != FRAME_BYTES) {
        free(out->buf);
        out->buf = NULL;
        return 0;
    }
    return 1;
}

static void free_nv12(nv12_img *img)
{
    free(img->buf);
    img->buf = NULL;
    img->size = 0;
}

static uint8_t img_y(const nv12_img *im, uint32_t x, uint32_t y)
{
    return im->buf[(size_t)y * CASE_W + x];
}

static uint8_t img_u(const nv12_img *im, uint32_t x, uint32_t y)
{
    return im->buf[Y_BYTES + (size_t)(y / 2u) * CASE_W + (size_t)(x / 2u) * 2u];
}

static uint8_t img_v(const nv12_img *im, uint32_t x, uint32_t y)
{
    return im->buf[Y_BYTES + (size_t)(y / 2u) * CASE_W + (size_t)(x / 2u) * 2u + 1u];
}

static int in_rect_u32(uint32_t x, uint32_t y, t_rect r)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static int in_any_roi(const expected_case *ec, uint32_t x, uint32_t y)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (in_rect_u32(x, y, rect_of(&ec->rois[i]))) {
            return 1;
        }
    }
    return 0;
}

static int in_role_roi(const expected_case *ec, uint32_t x, uint32_t y, const char *role)
{
    size_t i;
    for (i = 0; i < ec->roi_count; ++i) {
        if (strcmp(ec->rois[i].role, role) == 0 && in_rect_u32(x, y, rect_of(&ec->rois[i]))) {
            return 1;
        }
    }
    return 0;
}

static double rect_mean_y(const nv12_img *im, t_rect r)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            sum += (double)img_y(im, x, y);
        }
    }
    return sum / (double)(r.w * r.h);
}

static double rect_var_y(const nv12_img *im, t_rect r, double mean)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            double d = (double)img_y(im, x, y) - mean;
            sum += d * d;
        }
    }
    return sum / (double)(r.w * r.h);
}

static void rect_minmax_y(const nv12_img *im, t_rect r, int *mn, int *mx)
{
    int lo = 255;
    int hi = 0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            int v = (int)img_y(im, x, y);
            if (v < lo) {
                lo = v;
            }
            if (v > hi) {
                hi = v;
            }
        }
    }
    *mn = lo;
    *mx = hi;
}

static int rect_distinct_y(const nv12_img *im, t_rect r)
{
    uint8_t seen[256];
    int count = 0;
    uint32_t x;
    uint32_t y;
    memset(seen, 0, sizeof(seen));
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            seen[img_y(im, x, y)] = 1;
        }
    }
    for (x = 0; x < 256u; ++x) {
        if (seen[x]) {
            ++count;
        }
    }
    return count;
}

static double rect_mean_abs_grad_x_y(const nv12_img *im, t_rect r)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x + 1u < r.x + r.w; ++x) {
            sum += (double)iabs((int)img_y(im, x + 1u, y) - (int)img_y(im, x, y));
        }
    }
    return sum / (double)(r.h * (r.w - 1u));
}

static double rect_mean_abs_grad_y_y(const nv12_img *im, t_rect r)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y + 1u < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            sum += (double)iabs((int)img_y(im, x, y + 1u) - (int)img_y(im, x, y));
        }
    }
    return sum / (double)((r.h - 1u) * r.w);
}

static double rect_mean_abs_diff_y(const nv12_img *off, const nv12_img *on, t_rect r)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            sum += (double)iabs((int)img_y(off, x, y) - (int)img_y(on, x, y));
        }
    }
    return sum / (double)(r.w * r.h);
}

typedef struct chroma_stats {
    double mean_l1;
    int max_l1;
    double mean_u;
    double mean_v;
    int min_u;
    int max_u;
    int min_v;
    int max_v;
    uint32_t nonneutral;
    uint32_t total;
} chroma_stats;

static void compute_chroma_stats(const nv12_img *im, t_rect r, chroma_stats *out)
{
    double sum_l1 = 0.0;
    double sum_u = 0.0;
    double sum_v = 0.0;
    uint32_t cx;
    uint32_t cy;
    memset(out, 0, sizeof(*out));
    out->min_u = 255;
    out->min_v = 255;
    out->max_l1 = 0;
    for (cy = r.y / 2u; cy < (r.y + r.h) / 2u; ++cy) {
        for (cx = r.x / 2u; cx < (r.x + r.w) / 2u; ++cx) {
            int u = (int)im->buf[Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u];
            int v = (int)im->buf[Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u + 1u];
            int l1 = iabs(u - 128) + iabs(v - 128);
            sum_l1 += (double)l1;
            sum_u += (double)u;
            sum_v += (double)v;
            if (l1 > out->max_l1) {
                out->max_l1 = l1;
            }
            if (u < out->min_u) {
                out->min_u = u;
            }
            if (u > out->max_u) {
                out->max_u = u;
            }
            if (v < out->min_v) {
                out->min_v = v;
            }
            if (v > out->max_v) {
                out->max_v = v;
            }
            if (u != 128 || v != 128) {
                ++out->nonneutral;
            }
            ++out->total;
        }
    }
    out->mean_l1 = sum_l1 / (double)out->total;
    out->mean_u = sum_u / (double)out->total;
    out->mean_v = sum_v / (double)out->total;
}

static void yuv_limited_bt709_to_rgb(int y, int u, int v, int rgb[3])
{
    const double kr = 0.2126;
    const double kb = 0.0722;
    const double kg = 0.7152;
    double yp = ((double)y - 16.0) * 255.0 / 219.0;
    double cb = ((double)u - 128.0) * 255.0 / 224.0;
    double cr = ((double)v - 128.0) * 255.0 / 224.0;
    double r = yp + 2.0 * (1.0 - kr) * cr;
    double b = yp + 2.0 * (1.0 - kb) * cb;
    double g = yp - (2.0 * kb * (1.0 - kb) / kg) * cb - (2.0 * kr * (1.0 - kr) / kg) * cr;
    double ch[3];
    int i;

    ch[0] = r;
    ch[1] = g;
    ch[2] = b;
    for (i = 0; i < 3; ++i) {
        int out;
        if (ch[i] <= 0.0) {
            out = 0;
        } else if (ch[i] >= 255.0) {
            out = 255;
        } else {
            out = (int)(ch[i] + 0.5);
        }
        rgb[i] = out;
    }
}

typedef struct rgb_roi_stats {
    int max_channel;
    uint32_t clip_count;
    uint32_t total;
} rgb_roi_stats;

static void compute_roi_rgb_stats(const nv12_img *im, t_rect r, rgb_roi_stats *out)
{
    uint32_t x;
    uint32_t y;
    out->max_channel = 0;
    out->clip_count = 0;
    out->total = 0;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            int rgb[3];
            int m;
            yuv_limited_bt709_to_rgb((int)img_y(im, x, y), (int)img_u(im, x, y), (int)img_v(im, x, y), rgb);
            m = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
            if (rgb[2] > m) {
                m = rgb[2];
            }
            if (m > out->max_channel) {
                out->max_channel = m;
            }
            if (m >= 250) {
                ++out->clip_count;
            }
            ++out->total;
        }
    }
}

static int rgb_spread(const int rgb[3])
{
    int lo = rgb[0] < rgb[1] ? rgb[0] : rgb[1];
    int hi = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
    if (rgb[2] < lo) {
        lo = rgb[2];
    }
    if (rgb[2] > hi) {
        hi = rgb[2];
    }
    return hi - lo;
}

static int check_all_uv_neutral(const nv12_img *im, const char *label, const expected_case *ec)
{
    size_t i;
    for (i = Y_BYTES; i < FRAME_BYTES; ++i) {
        if (im->buf[i] != 128u) {
            CHECK(0, "%s: %s UV plane must be neutral 128 (first bad at byte %u=%u)", ec->id, label,
                  (unsigned)i, (unsigned)im->buf[i]);
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Per-module independent pixel checks                                       */
/* ------------------------------------------------------------------------- */

static double rect_shadow_detail_rms(const nv12_img *im, t_rect r)
{
    double sq_sum = 0.0;
    double edge_count = 0.0;
    uint32_t x;
    uint32_t y;

    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            int v = (int)img_y(im, x, y);
            if (x + 1u < r.x + r.w) {
                double d = (double)(v - (int)img_y(im, x + 1u, y));
                sq_sum += d * d;
                edge_count += 1.0;
            }
            if (y + 1u < r.y + r.h) {
                double d = (double)(v - (int)img_y(im, x, y + 1u));
                sq_sum += d * d;
                edge_count += 1.0;
            }
        }
    }
    return edge_count > 0.0 ? sqrt_approx(sq_sum / edge_count) : 0.0;
}

static double rect_shadow_clip_pct_limited(const nv12_img *im, t_rect r)
{
    uint32_t x;
    uint32_t y;
    uint32_t clipped = 0;
    uint32_t total = 0;

    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            if (img_y(im, x, y) <= 16u) {
                ++clipped;
            }
            ++total;
        }
    }
    return (double)clipped / (double)total * 100.0;
}

static void check_obc(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    const expected_roi *pr_e = find_expected_roi(ec, "black");
    const expected_roi *gr_e = find_expected_roi(ec, "shadows");
    t_rect pr;
    t_rect gr;
    double off_black;
    double on_black;
    double off_shadow;
    double on_shadow;
    int off_min;
    int off_max;
    int on_min;
    int on_max;
    int distinct_off;
    int distinct_on;
    int band_ok_off = 1;
    int band_ok_on = 1;
    int changed_guard = 0;
    int expected_on_band;
    double guard_absdiff;
    double off_detail;
    double on_detail;
    double off_clip;
    double on_clip;
    double detail_loss_abs;
    double detail_loss_rel;
    uint32_t x;
    uint32_t y;
    int outside_bad = 0;
    int uv_bad = 0;
    static const int band_vals[4] = {20, 24, 28, 32};

    if (pr_e == NULL || gr_e == NULL) {
        CHECK(0, "%s: missing expected OBC ROI names", ec->id);
        return;
    }
    pr = rect_of(pr_e);
    gr = rect_of(gr_e);
    uv_bad += !check_all_uv_neutral(off, "off", ec);
    uv_bad += !check_all_uv_neutral(on, "on", ec);
    CHECK(uv_bad == 0, "%s: OBC chroma must stay neutral 128 in both arms", ec->id);

    off_black = rect_mean_y(off, pr);
    on_black = rect_mean_y(on, pr);
    rect_minmax_y(off, pr, &off_min, &off_max);
    rect_minmax_y(on, pr, &on_min, &on_max);
    CHECK(near_d(off_black, 40.0, 0.001) && off_min == 40 && off_max == 40,
          "%s: off primary black must be flat 40 (mean=%.3f range=[%d,%d])", ec->id, off_black, off_min, off_max);
    if (case_is_nochange(ec)) {
        CHECK(near_d(on_black, 40.0, 0.001) && on_min == 40 && on_max == 40,
              "%s: nochange black must stay 40 (mean=%.3f range=[%d,%d])", ec->id, on_black, on_min, on_max);
    } else {
        CHECK(near_d(on_black, 18.0, 0.001) && on_min == 18 && on_max == 18,
              "%s: on primary black must be flat 18 near nominal 16 (mean=%.3f range=[%d,%d])", ec->id, on_black,
              on_min, on_max);
        CHECK(off_black - on_black >= 16.0 && dabs(on_black - 16.0) <= 4.0,
              "%s: black lift must improve toward nominal black 16 (off=%.3f on=%.3f)", ec->id, off_black, on_black);
    }

    off_shadow = rect_mean_y(off, gr);
    on_shadow = rect_mean_y(on, gr);
    rect_minmax_y(off, gr, &off_min, &off_max);
    rect_minmax_y(on, gr, &on_min, &on_max);
    distinct_off = rect_distinct_y(off, gr);
    distinct_on = rect_distinct_y(on, gr);
    CHECK(near_d(off_shadow, 26.0, 0.001) && off_min == 20 && off_max == 32 && distinct_off == 4,
          "%s: off guard shadows must have 4 levels 20/24/28/32 (mean=%.3f range=[%d,%d] distinct=%d)", ec->id,
          off_shadow, off_min, off_max, distinct_off);
    off_detail = rect_shadow_detail_rms(off, gr);
    off_clip = rect_shadow_clip_pct_limited(off, gr);
    CHECK(near_d(off_detail, 0.877527, 0.0001) && near_d(off_clip, 0.0, 0.001),
          "%s: off shadow detail RMS %.6f / clip %.2f%% expected 0.877527 / 0%%", ec->id, off_detail, off_clip);
    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            int idx = (int)((x - gr.x) / 8u);
            int expected = band_vals[idx];
            int off_v = (int)img_y(off, x, y);
            int on_v = (int)img_y(on, x, y);
            if (off_v != expected) {
                band_ok_off = 0;
            }
            if (case_is_crushed(ec)) {
                expected_on_band = 16;
            } else if (case_is_sidefx(ec)) {
                expected_on_band = (idx == 0) ? 22 : band_vals[idx];
            } else {
                expected_on_band = expected;
            }
            if (on_v != expected_on_band) {
                band_ok_on = 0;
            }
            if (on_v != off_v) {
                ++changed_guard;
            }
        }
    }
    CHECK(band_ok_off, "%s: off shadow guard must be 8px vertical bands 20/24/28/32", ec->id);
    CHECK(band_ok_on, "%s: on shadow guard band pattern mismatch", ec->id);

    on_detail = rect_shadow_detail_rms(on, gr);
    on_clip = rect_shadow_clip_pct_limited(on, gr);
    guard_absdiff = rect_mean_abs_diff_y(off, on, gr);
    detail_loss_abs = off_detail - on_detail;
    detail_loss_rel = off_detail > 0.0 ? detail_loss_abs / off_detail : 0.0;

    if (case_is_crushed(ec)) {
        /* Original severe over-aggressive sidefx data retained as 16th case. */
        CHECK(near_d(on_shadow, 16.0, 0.001) && on_min == 16 && on_max == 16 && distinct_on == 1,
              "%s: crushed shadow guard must be clipped to flat black 16 (mean=%.3f range=[%d,%d] distinct=%d)",
              ec->id, on_shadow, on_min, on_max, distinct_on);
        CHECK(near_d(on_clip, 100.0, 0.001) && near_d(on_detail, 0.0, 0.001),
              "%s: crushed case must reproduce 100%% clip and zero gradient (clip=%.2f%% detail=%.6f)", ec->id,
              on_clip, on_detail);
        CHECK(near_d(off_clip, 0.0, 0.001) && on_clip - off_clip >= 3.0 &&
                  detail_loss_abs >= 0.15 && detail_loss_rel >= 0.20,
              "%s: crushed severity must exceed the severe guard thresholds (clip +%.2fpp detail loss %.2f%%)",
              ec->id, on_clip - off_clip, detail_loss_rel * 100.0);
        CHECK(changed_guard == 1536 && near_d(guard_absdiff, 10.0, 0.001),
              "%s: crushed must change all 1536 shadow pixels with mean |off-on| 10.0 (changed=%d diff=%.3f)",
              ec->id, changed_guard, guard_absdiff);
    } else if (case_is_sidefx(ec)) {
        /* Physically meaningful local dark-step loss: only the darkest 8px
         * step (20) is compressed to 22 (384 pixels); the other three steps
         * remain, no pixel is clipped to black, and black level still improves. */
        CHECK(near_d(on_shadow, 26.5, 0.001) && on_min == 22 && on_max == 32 && distinct_on == 4,
              "%s: sidefx shadows must keep 4 levels 22/24/28/32 (mean=%.3f range=[%d,%d] distinct=%d)", ec->id,
              on_shadow, on_min, on_max, distinct_on);
        CHECK(on_min > 16 && near_d(on_clip, 0.0, 0.001) && on_clip - off_clip < 3.0,
              "%s: sidefx must avoid black clipping (min=%d clip=%.2f%%)", ec->id, on_min, on_clip);
        CHECK(changed_guard == 384 && near_d(guard_absdiff, 0.5, 0.001),
              "%s: sidefx must change only the 384-pixel darkest band (changed=%d diff=%.3f)", ec->id,
              changed_guard, guard_absdiff);
        CHECK(near_d(on_detail, 0.759961, 0.0001) && near_d(detail_loss_abs, 0.117566, 0.0002) &&
                  near_d(detail_loss_rel, 0.133975, 0.0002),
              "%s: sidefx detail RMS %.6f loss %.6f (%.3f%%) expected 0.759961 / 0.117566 / 13.3975%%", ec->id,
              on_detail, detail_loss_abs, detail_loss_rel * 100.0);
        CHECK(detail_loss_abs >= 0.10 && detail_loss_rel >= 0.10,
              "%s: sidefx must trigger the detail-loss cost thresholds (abs=%.3f rel=%.3f)", ec->id,
              detail_loss_abs, detail_loss_rel);
        CHECK(!(detail_loss_abs >= 0.15 && detail_loss_rel >= 0.20),
              "%s: sidefx must stay below the severe detail-loss worse guard (abs=%.3f rel=%.3f)", ec->id,
              detail_loss_abs, detail_loss_rel);
        CHECK(on_shadow >= off_shadow,
              "%s: sidefx shadow mean must not darken below off (off=%.3f on=%.3f)", ec->id, off_shadow,
              on_shadow);
    } else {
        CHECK(near_d(on_shadow, 26.0, 0.001) && on_min == 20 && on_max == 32 && distinct_on == 4,
              "%s: on guard shadows must preserve 4 levels (mean=%.3f range=[%d,%d] distinct=%d)", ec->id,
              on_shadow, on_min, on_max, distinct_on);
        CHECK(near_d(guard_absdiff, 0.0, 0.001), "%s: shadow guard must be unchanged (diff=%.3f)", ec->id,
              guard_absdiff);
        CHECK(near_d(on_detail, off_detail, 0.0001) && near_d(on_clip, 0.0, 0.001) && changed_guard == 0,
              "%s: shadow detail/clip must match off (detail=%.6f clip=%.2f%% changed=%d)", ec->id, on_detail,
              on_clip, changed_guard);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            if (in_rect_u32(x, y, pr) || in_rect_u32(x, y, gr)) {
                continue;
            }
            if (img_y(off, x, y) != 16u || img_y(on, x, y) != 16u) {
                ++outside_bad;
            }
        }
    }
    CHECK(outside_bad == 0, "%s: off-ROI nominal black reference 16 must stay steady (bad=%d)", ec->id,
          outside_bad);

    if (g_print_keys) {
        (void)printf("KEY %s: black off=%.3f on=%.3f; shadows off=%.3f on=%.3f distinct_off=%d distinct_on=%d; "
                     "clip %.2f%%->%.2f%%; detail_rms %.6f->%.6f loss_rel=%.4f; guard_absdiff=%.3f changed_px=%d\n",
                     ec->id, off_black, on_black, off_shadow, on_shadow, distinct_off, distinct_on, off_clip,
                     on_clip, off_detail, on_detail, detail_loss_rel, guard_absdiff, changed_guard);
    }
}

static void check_lsc(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    static const char *corner_names[4] = {"corner_tl", "corner_tr", "corner_bl", "corner_br"};
    const expected_roi *center_e = find_expected_roi(ec, "center");
    t_rect center;
    chroma_stats center_chroma_off;
    chroma_stats center_chroma_on;
    double corner_mean_off[4];
    double corner_mean_on[4];
    double worst_dev_off = 0.0;
    double worst_dev_on = 0.0;
    double corner_cast_on = 0.0;
    int center_diff = 0;
    int corner_uniform_bad = 0;
    int outside_bad = 0;
    uint32_t x;
    uint32_t y;
    size_t i;
    rgb_roi_stats rgb_on;

    if (center_e == NULL) {
        CHECK(0, "%s: missing expected LSC center ROI", ec->id);
        return;
    }
    center = rect_of(center_e);
    compute_chroma_stats(off, center, &center_chroma_off);
    compute_chroma_stats(on, center, &center_chroma_on);
    CHECK(near_d(rect_mean_y(off, center), 150.0, 0.001) && near_d(rect_var_y(off, center, 150.0), 0.0, 0.001),
          "%s: off center steady anchor must be flat 150", ec->id);
    CHECK(near_d(rect_mean_y(on, center), 150.0, 0.001) && near_d(rect_var_y(on, center, 150.0), 0.0, 0.001),
          "%s: on center steady anchor must stay flat 150", ec->id);
    CHECK(near_d(center_chroma_off.mean_l1, 0.0, 0.001) && near_d(center_chroma_on.mean_l1, 0.0, 0.001),
          "%s: center chroma must stay neutral 128", ec->id);
    for (y = center.y; y < center.y + center.h; ++y) {
        for (x = center.x; x < center.x + center.w; ++x) {
            if (img_y(off, x, y) != img_y(on, x, y) || img_u(off, x, y) != img_u(on, x, y) ||
                img_v(off, x, y) != img_v(on, x, y)) {
                ++center_diff;
            }
        }
    }
    CHECK(center_diff == 0, "%s: center steady anchor must not change between arms (diff=%d)", ec->id,
          center_diff);
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            if (in_any_roi(ec, x, y)) {
                continue;
            }
            if (img_y(off, x, y) != 150u || img_y(on, x, y) != 150u || img_u(off, x, y) != 128u ||
                img_v(off, x, y) != 128u || img_u(on, x, y) != 128u || img_v(on, x, y) != 128u) {
                ++outside_bad;
            }
        }
    }
    CHECK(outside_bad == 0, "%s: off-ROI flat field reference 150 neutral must stay steady (bad=%d)", ec->id,
          outside_bad);

    for (i = 0; i < 4u; ++i) {
        const expected_roi *ce = find_expected_roi(ec, corner_names[i]);
        t_rect cr;
        chroma_stats co;
        chroma_stats cn;
        double mean_off;
        double mean_on;
        if (ce == NULL) {
            CHECK(0, "%s: missing expected LSC ROI %s", ec->id, corner_names[i]);
            return;
        }
        cr = rect_of(ce);
        mean_off = rect_mean_y(off, cr);
        mean_on = rect_mean_y(on, cr);
        corner_mean_off[i] = mean_off;
        corner_mean_on[i] = mean_on;
        compute_chroma_stats(off, cr, &co);
        compute_chroma_stats(on, cr, &cn);
        CHECK(near_d(mean_off, 110.0, 0.001) && near_d(rect_var_y(off, cr, mean_off), 0.0, 0.001),
              "%s: off %s must be flat corner falloff 110 (mean=%.3f)", ec->id, corner_names[i], mean_off);
        CHECK(near_d(co.mean_l1, 0.0, 0.001), "%s: off %s must be neutral chroma", ec->id, corner_names[i]);
        if (case_is_nochange(ec)) {
            CHECK(near_d(mean_on, 110.0, 0.001) && near_d(cn.mean_l1, 0.0, 0.001),
                  "%s: nochange %s must stay 110 neutral (mean=%.3f l1=%.3f)", ec->id, corner_names[i], mean_on,
                  cn.mean_l1);
        } else {
            CHECK(near_d(mean_on, 150.0, 0.001) && near_d(rect_var_y(on, cr, mean_on), 0.0, 0.001),
                  "%s: on %s luma falloff must be flattened to 150 (mean=%.3f)", ec->id, corner_names[i], mean_on);
            if (case_is_sidefx(ec)) {
                double cast_u = dabs(cn.mean_u - center_chroma_on.mean_u);
                double cast_v = dabs(cn.mean_v - center_chroma_on.mean_v);
                double cast = cast_u > cast_v ? cast_u : cast_v;
                if (cast > corner_cast_on) {
                    corner_cast_on = cast;
                }
                CHECK(near_d(cn.mean_l1, 24.0, 0.001) && cn.min_u == 140 && cn.max_u == 140 &&
                          cn.min_v == 140 && cn.max_v == 140,
                      "%s: sidefx %s corner chroma must be flat U=V=140 (mean_l1=%.3f U=%d..%d V=%d..%d)", ec->id,
                      corner_names[i], cn.mean_l1, cn.min_u, cn.max_u, cn.min_v, cn.max_v);
            } else {
                CHECK(near_d(cn.mean_l1, 0.0, 0.001) && cn.min_u == 128 && cn.max_u == 128 && cn.min_v == 128 &&
                          cn.max_v == 128,
                      "%s: positive %s corner chroma must stay neutral 128 (l1=%.3f)", ec->id, corner_names[i],
                      cn.mean_l1);
            }
        }
        if (rect_distinct_y(off, cr) != 1 || rect_distinct_y(on, cr) != 1) {
            ++corner_uniform_bad;
        }
    }
    CHECK(corner_uniform_bad == 0, "%s: each corner ROI must be a flat steady region in both arms", ec->id);

    for (i = 0; i < 4u; ++i) {
        double dev_off = dabs(150.0 - corner_mean_off[i]) / 150.0 * 100.0;
        double dev_on = dabs(150.0 - corner_mean_on[i]) / 150.0 * 100.0;
        if (dev_off > worst_dev_off) {
            worst_dev_off = dev_off;
        }
        if (dev_on > worst_dev_on) {
            worst_dev_on = dev_on;
        }
    }
    CHECK(near_d(worst_dev_off, 26.6666667, 0.01), "%s: off worst corner luma dev %.4f expected 26.6667%%", ec->id,
          worst_dev_off);
    if (case_is_nochange(ec)) {
        CHECK(near_d(worst_dev_on, 26.6666667, 0.01), "%s: nochange worst corner dev must stay %.4f", ec->id,
              worst_dev_on);
        CHECK(near_d(corner_cast_on, 0.0, 0.001), "%s: nochange corner color cast must be 0", ec->id);
    } else {
        CHECK(near_d(worst_dev_on, 0.0, 0.001),
              "%s: on worst corner luma dev %.4f must drop to 0 (falloff improved)", ec->id, worst_dev_on);
        if (case_is_sidefx(ec)) {
            CHECK(near_d(corner_cast_on, 12.0, 0.001) && corner_cast_on >= 1.5,
                  "%s: sidefx corner color cast %.3f expected 12.0 (>=1.5 cost)", ec->id, corner_cast_on);
        } else {
            CHECK(near_d(corner_cast_on, 0.0, 0.001), "%s: positive corner color cast must be 0", ec->id);
        }
    }
    /* Corner cast must remain unsaturated: no highlight clipping and max channel well below 250. */
    {
        t_rect full;
        full.x = 0;
        full.y = 0;
        full.w = CASE_W;
        full.h = CASE_H;
        compute_roi_rgb_stats(on, full, &rgb_on);
        CHECK(rgb_on.clip_count == 0 && rgb_on.max_channel < 240,
              "%s: LSC corners must stay unsaturated (maxRGB=%d clip=%u)", ec->id, rgb_on.max_channel,
              (unsigned)rgb_on.clip_count);
        if (case_is_sidefx(ec)) {
            CHECK(rgb_on.max_channel >= 170 && rgb_on.max_channel <= 200,
                  "%s: sidefx cast must be measurable but not saturated (maxRGB=%d)", ec->id,
                  rgb_on.max_channel);
        }
    }
    if (g_print_keys) {
        (void)printf("KEY %s: corner_dev off=%.4f on=%.4f; corner_cast off=0.00 on=%.2f; maxRGB_on=%d\n", ec->id,
                     worst_dev_off, worst_dev_on, corner_cast_on, rgb_on.max_channel);
    }
}

static void check_crosstalk(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    const expected_roi *pr_e = find_expected_roi(ec, "maze");
    const expected_roi *gr_e = find_expected_roi(ec, "texture");
    t_rect pr;
    t_rect gr;
    double maze_mean_off;
    double maze_std_off;
    int maze_min_off;
    int maze_max_off;
    int maze_distinct_off;
    uint32_t maze_bright_off = 0;
    uint32_t maze_dark_off = 0;
    uint32_t maze_neutral_off = 0;
    uint32_t maze_bright_on = 0;
    uint32_t maze_dark_on = 0;
    double tex_mean_off;
    double tex_std_off;
    double tex_gx_off;
    double tex_gy_off;
    int tex_min_off;
    int tex_max_off;
    int tex_distinct_off;
    double tex_mean_on;
    double tex_std_on;
    double tex_gx_on;
    double tex_gy_on;
    int tex_min_on;
    int tex_max_on;
    int tex_distinct_on;
    int guard_mismatch = 0;
    double blur_absdiff;
    int outside_bad = 0;
    uint32_t x;
    uint32_t y;
    int uv_bad = 0;
    static const int top_row_samples[6] = {88, 168, 88, 168, 88, 168};

    if (pr_e == NULL || gr_e == NULL) {
        CHECK(0, "%s: missing expected crosstalk ROI names", ec->id);
        return;
    }
    pr = rect_of(pr_e);
    gr = rect_of(gr_e);
    uv_bad += !check_all_uv_neutral(off, "off", ec);
    uv_bad += !check_all_uv_neutral(on, "on", ec);
    CHECK(uv_bad == 0, "%s: crosstalk frames must keep neutral 128 chroma", ec->id);

    maze_mean_off = rect_mean_y(off, pr);
    maze_std_off = sqrt_approx(rect_var_y(off, pr, maze_mean_off));
    rect_minmax_y(off, pr, &maze_min_off, &maze_max_off);
    maze_distinct_off = rect_distinct_y(off, pr);
    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            int v = (int)img_y(off, x, y);
            if (v > 128) {
                ++maze_bright_off;
            } else if (v < 128) {
                ++maze_dark_off;
            } else {
                ++maze_neutral_off;
            }
            if (img_y(on, x, y) > 128u) {
                ++maze_bright_on;
            } else if (img_y(on, x, y) < 128u) {
                ++maze_dark_on;
            }
        }
    }
    CHECK(near_d(maze_mean_off, 128.329861, 0.001) && near_d(maze_std_off, 20.290312, 0.001),
          "%s: off maze mean/std %.4f/%.4f expected 128.3299/20.2903", ec->id, maze_mean_off, maze_std_off);
    CHECK(maze_min_off == 88 && maze_max_off == 168 && maze_distinct_off == 3,
          "%s: off maze luma range [%d,%d] distinct=%d expected [88,168]/3", ec->id, maze_min_off, maze_max_off,
          maze_distinct_off);
    CHECK(maze_bright_off == 306u && maze_dark_off == 287u && maze_neutral_off == 1711u,
          "%s: off maze counts bright/dark/neutral %u/%u/%u expected 306/287/1711", ec->id,
          (unsigned)maze_bright_off, (unsigned)maze_dark_off, (unsigned)maze_neutral_off);
    {
        int alt_ok = 1;
        int k;
        for (k = 0; k < 6; ++k) {
            if ((int)img_y(off, pr.x + 4u + 8u * (uint32_t)k, pr.y) != top_row_samples[k]) {
                alt_ok = 0;
            }
        }
        CHECK(alt_ok, "%s: off maze top border must alternate 8px segments 88/168/88/168/88/168", ec->id);
        CHECK(img_y(off, pr.x + 4u, pr.y + 4u) == 128u,
              "%s: off maze cell interior must expose flat background 128", ec->id);
    }

    tex_mean_off = rect_mean_y(off, gr);
    tex_std_off = sqrt_approx(rect_var_y(off, gr, tex_mean_off));
    tex_gx_off = rect_mean_abs_grad_x_y(off, gr);
    tex_gy_off = rect_mean_abs_grad_y_y(off, gr);
    rect_minmax_y(off, gr, &tex_min_off, &tex_max_off);
    tex_distinct_off = rect_distinct_y(off, gr);
    CHECK(near_d(tex_mean_off, 128.0, 0.001) && near_d(tex_std_off, 41.182521, 0.001),
          "%s: off guard texture mean/std %.4f/%.4f expected 128/41.1825", ec->id, tex_mean_off, tex_std_off);
    CHECK(tex_min_off == 72 && tex_max_off == 184 && tex_distinct_off == 4,
          "%s: off guard texture range [%d,%d] distinct=%d expected [72,184]/4", ec->id, tex_min_off, tex_max_off,
          tex_distinct_off);
    CHECK(near_d(tex_gx_off, 34.434783, 0.01) && near_d(tex_gy_off, 12.765957, 0.01),
          "%s: off guard texture grad x/y %.4f/%.4f expected 34.4348/12.7660", ec->id, tex_gx_off, tex_gy_off);
    {
        static const int tex_levels[4] = {72, 112, 144, 184};
        int lv;
        for (lv = 0; lv < 4; ++lv) {
            uint32_t cnt = 0;
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    if ((int)img_y(off, x, y) == tex_levels[lv]) {
                        ++cnt;
                    }
                }
            }
            CHECK(cnt == 288u, "%s: off guard texture level %d count %u expected 288", ec->id, tex_levels[lv],
                  (unsigned)cnt);
        }
    }

    if (case_is_nochange(ec)) {
        CHECK(maze_bright_on == maze_bright_off && maze_dark_on == maze_dark_off,
              "%s: nochange maze must preserve alternating bright/dark walls", ec->id);
    } else {
        int maze_on_min;
        int maze_on_max;
        rect_minmax_y(on, pr, &maze_on_min, &maze_on_max);
        maze_bright_on = 0;
        maze_dark_on = 0;
        for (y = pr.y; y < pr.y + pr.h; ++y) {
            for (x = pr.x; x < pr.x + pr.w; ++x) {
                if (img_y(on, x, y) > 128u) {
                    ++maze_bright_on;
                } else if (img_y(on, x, y) < 128u) {
                    ++maze_dark_on;
                }
            }
        }
        CHECK(maze_on_min == 128 && maze_on_max == 128 && maze_bright_on == 0u && maze_dark_on == 0u,
              "%s: on primary maze must be removed to flat 128 (range=[%d,%d] bright=%u dark=%u)", ec->id,
              maze_on_min, maze_on_max, (unsigned)maze_bright_on, (unsigned)maze_dark_on);
        CHECK(near_d(rect_var_y(on, pr, 128.0), 0.0, 0.001), "%s: on flat background must have zero variance",
              ec->id);
    }

    tex_mean_on = rect_mean_y(on, gr);
    tex_std_on = sqrt_approx(rect_var_y(on, gr, tex_mean_on));
    tex_gx_on = rect_mean_abs_grad_x_y(on, gr);
    tex_gy_on = rect_mean_abs_grad_y_y(on, gr);
    rect_minmax_y(on, gr, &tex_min_on, &tex_max_on);
    tex_distinct_on = rect_distinct_y(on, gr);
    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            if (img_y(off, x, y) != img_y(on, x, y)) {
                ++guard_mismatch;
            }
        }
    }
    blur_absdiff = rect_mean_abs_diff_y(off, on, gr);

    if (case_is_sidefx(ec)) {
        CHECK(guard_mismatch > 0, "%s: sidefx must alter guard texture", ec->id);
        CHECK(near_d(tex_mean_on, 128.0, 0.001) && tex_std_on >= 5.0 && tex_std_on <= 23.0 &&
                  tex_std_on <= 0.56 * tex_std_off,
              "%s: sidefx texture must be blurred (mean=%.3f std %.3f->%.3f expected <=0.56x)", ec->id, tex_mean_on,
              tex_std_off, tex_std_on);
        CHECK(tex_gx_on <= 0.45 * tex_gx_off,
              "%s: sidefx blur must cut horizontal texture gradient (%.3f->%.3f)", ec->id, tex_gx_off, tex_gx_on);
        CHECK(tex_gx_on + tex_gy_on <= 0.65 * (tex_gx_off + tex_gy_off),
              "%s: sidefx blur must cut total texture gradient (%.3f->%.3f)", ec->id, tex_gx_off + tex_gy_off,
              tex_gx_on + tex_gy_on);
        CHECK(near_d(blur_absdiff, 22.677083, 0.01),
              "%s: sidefx texture mean |off-on| %.4f expected 22.6771", ec->id, blur_absdiff);
        CHECK(tex_min_on == 72 && tex_max_on == 184 && tex_distinct_on > tex_distinct_off,
              "%s: blurred texture must change level structure (range=[%d,%d] distinct=%d)", ec->id, tex_min_on,
              tex_max_on, tex_distinct_on);
    } else {
        CHECK(guard_mismatch == 0, "%s: guard texture must be byte-preserved (mismatch=%d)", ec->id, guard_mismatch);
        CHECK(near_d(tex_mean_on, 128.0, 0.001) && near_d(tex_std_on, 41.182521, 0.001) &&
                  near_d(tex_gx_on, 34.434783, 0.01) && near_d(tex_gy_on, 12.765957, 0.01),
              "%s: guard texture stats must match off", ec->id);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            if (in_rect_u32(x, y, pr) || in_rect_u32(x, y, gr)) {
                continue;
            }
            if (img_y(off, x, y) != 128u || img_y(on, x, y) != 128u) {
                ++outside_bad;
            }
        }
    }
    CHECK(outside_bad == 0, "%s: off-ROI flat reference 128 must stay steady (bad=%d)", ec->id, outside_bad);
    if (g_print_keys) {
        (void)printf("KEY %s: maze bright/dark/neutral off=%u/%u/%u; texture std %.3f->%.3f grad_x %.3f->%.3f "
                     "grad_y %.3f->%.3f absdiff=%.4f\n",
                     ec->id, (unsigned)maze_bright_off, (unsigned)maze_dark_off, (unsigned)maze_neutral_off,
                     tex_std_off, tex_std_on, tex_gx_off, tex_gx_on, tex_gy_off, tex_gy_on, blur_absdiff);
    }
}

static void check_false_color(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    const expected_roi *pr_e = find_expected_roi(ec, "neutral_edges");
    const expected_roi *gr_e = find_expected_roi(ec, "color_detail");
    t_rect pr;
    t_rect gr;
    double mesh_mean_off;
    double mesh_std_off;
    int mesh_min_off;
    int mesh_max_off;
    uint32_t dark_off = 0;
    uint32_t light_off = 0;
    chroma_stats uv_off;
    chroma_stats uv_on;
    chroma_stats guard_uv_off;
    chroma_stats guard_uv_on;
    double guard_mean_off;
    double guard_std_off;
    int guard_min_off;
    int guard_max_off;
    int guard_distinct_off;
    int guard_y_mismatch = 0;
    int guard_uv_mismatch = 0;
    int outside_bad = 0;
    uint32_t x;
    uint32_t y;
    rgb_roi_stats guard_rgb_off;
    static const int bar_y[4] = {104, 150, 100, 180};
    static const int bar_u[4] = {96, 92, 188, 84};
    static const int bar_v[4] = {196, 92, 104, 152};

    if (pr_e == NULL || gr_e == NULL) {
        CHECK(0, "%s: missing expected false_color ROI names", ec->id);
        return;
    }
    pr = rect_of(pr_e);
    gr = rect_of(gr_e);

    mesh_mean_off = rect_mean_y(off, pr);
    mesh_std_off = sqrt_approx(rect_var_y(off, pr, mesh_mean_off));
    rect_minmax_y(off, pr, &mesh_min_off, &mesh_max_off);
    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            int v = (int)img_y(off, x, y);
            if (v == 40) {
                ++dark_off;
            } else if (v == 192) {
                ++light_off;
            }
        }
    }
    CHECK(near_d(mesh_mean_off, 116.0, 0.001) && near_d(mesh_std_off, 76.0, 0.001) && mesh_min_off == 40 &&
              mesh_max_off == 192,
          "%s: off neutral mesh mean/std/range %.3f/%.3f/[%d,%d] expected 116/76/[40,192]", ec->id, mesh_mean_off,
          mesh_std_off, mesh_min_off, mesh_max_off);
    CHECK(dark_off == 1152u && light_off == 1152u,
          "%s: off neutral mesh counts dark/light %u/%u expected 1152/1152", ec->id, (unsigned)dark_off,
          (unsigned)light_off);
    {
        int luma_mismatch = 0;
        for (y = pr.y; y < pr.y + pr.h; ++y) {
            for (x = pr.x; x < pr.x + pr.w; ++x) {
                if (img_y(off, x, y) != img_y(on, x, y)) {
                    ++luma_mismatch;
                }
            }
        }
        CHECK(luma_mismatch == 0, "%s: neutral mesh luma must be identical in A/B (mismatch=%d)", ec->id,
              luma_mismatch);
    }
    compute_chroma_stats(off, pr, &uv_off);
    compute_chroma_stats(on, pr, &uv_on);
    CHECK(near_d(uv_off.mean_l1, 32.0, 0.001) && uv_off.max_l1 == 32 && uv_off.min_u == 112 &&
              uv_off.max_u == 144 && uv_off.min_v == 112 && uv_off.max_v == 144 && uv_off.nonneutral == 576u,
          "%s: off false-color mesh UV mean/max l1 %.2f/%d U=%d..%d V=%d..%d expected 32/32 and [112,144]",
          ec->id, uv_off.mean_l1, uv_off.max_l1, uv_off.min_u, uv_off.max_u, uv_off.min_v, uv_off.max_v);
    if (case_is_nochange(ec)) {
        CHECK(near_d(uv_on.mean_l1, 32.0, 0.001) && uv_on.nonneutral == 576u,
              "%s: nochange false color must be preserved (l1=%.2f)", ec->id, uv_on.mean_l1);
    } else {
        CHECK(near_d(uv_on.mean_l1, 0.0, 0.001) && uv_on.max_l1 == 0 && uv_on.nonneutral == 0u &&
                  uv_on.min_u == 128 && uv_on.max_u == 128 && uv_on.min_v == 128 && uv_on.max_v == 128,
              "%s: on primary false color must be removed (l1=%.2f max=%d nonneutral=%u)", ec->id, uv_on.mean_l1,
              uv_on.max_l1, (unsigned)uv_on.nonneutral);
    }
    {
        int rgb_a[3];
        int rgb_b[3];
        int rgb_a2[3];
        int rgb_b2[3];
        yuv_limited_bt709_to_rgb((int)img_y(off, 10u, 10u), (int)img_u(off, 10u, 10u),
                                 (int)img_v(off, 10u, 10u), rgb_a);
        yuv_limited_bt709_to_rgb((int)img_y(on, 10u, 10u), (int)img_u(on, 10u, 10u),
                                 (int)img_v(on, 10u, 10u), rgb_b);
        yuv_limited_bt709_to_rgb((int)img_y(off, 10u, 8u), (int)img_u(off, 10u, 8u),
                                 (int)img_v(off, 10u, 8u), rgb_a2);
        yuv_limited_bt709_to_rgb((int)img_y(on, 10u, 8u), (int)img_u(on, 10u, 8u),
                                 (int)img_v(on, 10u, 8u), rgb_b2);
        CHECK(rgb_spread(rgb_a) >= 25, "%s: off false-color dark mesh must be visibly tinted (spread=%d)", ec->id,
              rgb_spread(rgb_a));
        CHECK(rgb_spread(rgb_a2) >= 25, "%s: off false-color light mesh must be visibly tinted (spread=%d)", ec->id,
              rgb_spread(rgb_a2));
        if (case_is_sidefx(ec) || case_is_positive(ec)) {
            CHECK(rgb_spread(rgb_b) <= 1 && rgb_spread(rgb_b2) <= 1,
                  "%s: on primary neutral mesh must convert to gray (spread=%d/%d)", ec->id, rgb_spread(rgb_b),
                  rgb_spread(rgb_b2));
        } else {
            CHECK(rgb_spread(rgb_b) == rgb_spread(rgb_a), "%s: nochange primary RGB must match off", ec->id);
        }
    }

    guard_mean_off = rect_mean_y(off, gr);
    guard_std_off = sqrt_approx(rect_var_y(off, gr, guard_mean_off));
    rect_minmax_y(off, gr, &guard_min_off, &guard_max_off);
    guard_distinct_off = rect_distinct_y(off, gr);
    CHECK(near_d(guard_mean_off, 133.5, 0.001) && near_d(guard_std_off, 33.267852, 0.001) &&
              guard_min_off == 100 && guard_max_off == 180 && guard_distinct_off == 4,
          "%s: off color_detail Y mean/std/range %.3f/%.3f/[%d,%d] distinct=%d expected 133.5/33.2679/[100,180]/4",
          ec->id, guard_mean_off, guard_std_off, guard_min_off, guard_max_off, guard_distinct_off);
    compute_chroma_stats(off, gr, &guard_uv_off);
    compute_chroma_stats(on, gr, &guard_uv_on);
    CHECK(near_d(guard_uv_off.mean_l1, 81.0, 0.001) && guard_uv_off.max_l1 == 100 &&
              guard_uv_off.min_u == 84 && guard_uv_off.max_u == 188 && guard_uv_off.min_v == 92 &&
              guard_uv_off.max_v == 196 && guard_uv_off.nonneutral == 288u,
          "%s: off color_detail UV mean/max l1 %.2f/%d expected 81/100", ec->id, guard_uv_off.mean_l1,
          guard_uv_off.max_l1);
    compute_roi_rgb_stats(off, gr, &guard_rgb_off);
    CHECK(guard_rgb_off.clip_count == 0 && guard_rgb_off.max_channel < 250,
          "%s: off true color detail must be unsaturated (maxRGB=%d clip=%u)", ec->id, guard_rgb_off.max_channel,
          (unsigned)guard_rgb_off.clip_count);
    {
        int b;
        for (b = 0; b < 4; ++b) {
            uint32_t sx;
            int rgb[3];
            sx = gr.x + 3u + 6u * (uint32_t)b;
            CHECK((int)img_y(off, sx, gr.y + 24u) == bar_y[b],
                  "%s: off color_detail bar %d luma %d expected %d", ec->id, b, (int)img_y(off, sx, gr.y + 24u),
                  bar_y[b]);
            CHECK((int)img_u(off, sx, gr.y + 24u) == bar_u[b] &&
                      (int)img_v(off, sx, gr.y + 24u) == bar_v[b],
                  "%s: off color_detail bar %d UV (%d,%d) expected (%d,%d)", ec->id, b,
                  (int)img_u(off, sx, gr.y + 24u), (int)img_v(off, sx, gr.y + 24u), bar_u[b], bar_v[b]);
            yuv_limited_bt709_to_rgb(bar_y[b], bar_u[b], bar_v[b], rgb);
            CHECK(rgb_spread(rgb) >= 80, "%s: off color_detail bar %d RGB spread %d expected >=80", ec->id, b,
                  rgb_spread(rgb));
        }
    }
    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            if (img_y(off, x, y) != img_y(on, x, y)) {
                ++guard_y_mismatch;
            }
            if (img_u(off, x, y) != img_u(on, x, y) || img_v(off, x, y) != img_v(on, x, y)) {
                ++guard_uv_mismatch;
            }
        }
    }
    CHECK(guard_y_mismatch == 0, "%s: color detail luma must be preserved in all variants (mismatch=%d)", ec->id,
          guard_y_mismatch);
    if (case_is_sidefx(ec)) {
        CHECK(guard_uv_mismatch > 0, "%s: sidefx must desaturate guard color detail", ec->id);
        CHECK(near_d(guard_uv_on.mean_l1, 0.0, 0.001) && guard_uv_on.max_l1 == 0 &&
                  guard_uv_on.nonneutral == 0u && guard_uv_on.min_u == 128 && guard_uv_on.max_u == 128 &&
                  guard_uv_on.min_v == 128 && guard_uv_on.max_v == 128,
              "%s: sidefx guard color detail must be desaturated to U=V=128 (l1=%.2f nonneutral=%u)", ec->id,
              guard_uv_on.mean_l1, (unsigned)guard_uv_on.nonneutral);
    } else {
        CHECK(guard_uv_mismatch == 0, "%s: guard color detail UV must be byte-preserved (mismatch=%d)", ec->id,
              guard_uv_mismatch);
        CHECK(near_d(guard_uv_on.mean_l1, 81.0, 0.001) && guard_uv_on.max_l1 == 100,
              "%s: guard color detail UV stats must match off", ec->id);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            if (in_rect_u32(x, y, pr) || in_rect_u32(x, y, gr)) {
                continue;
            }
            if (img_y(off, x, y) != 128u || img_y(on, x, y) != 128u || img_u(off, x, y) != 128u ||
                img_v(off, x, y) != 128u || img_u(on, x, y) != 128u || img_v(on, x, y) != 128u) {
                ++outside_bad;
            }
        }
    }
    CHECK(outside_bad == 0, "%s: off-ROI neutral gray 128 reference must stay steady (bad=%d)", ec->id,
          outside_bad);
    if (g_print_keys) {
        (void)printf("KEY %s: primary_false_color_l1 off=%.2f on=%.2f; guard_color_l1 off=%.2f on=%.2f; "
                     "guard_maxRGB_off=%d\n",
                     ec->id, uv_off.mean_l1, uv_on.mean_l1, guard_uv_off.mean_l1, guard_uv_on.mean_l1,
                     guard_rgb_off.max_channel);
    }
}

static void check_pfc(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    const expected_roi *pr_e = find_expected_roi(ec, "fringe");
    const expected_roi *gr_e = find_expected_roi(ec, "purple");
    t_rect pr;
    t_rect gr;
    double pr_mean_off;
    double pr_std_off;
    int pr_min_off;
    int pr_max_off;
    uint32_t dark_off = 0;
    uint32_t bright_off = 0;
    chroma_stats pr_uv_off;
    chroma_stats pr_uv_on;
    chroma_stats guard_uv_off;
    chroma_stats guard_uv_on;
    double guard_mean_off;
    double guard_std_off;
    int guard_min_off;
    int guard_max_off;
    int guard_distinct_off;
    int luma_mismatch_primary = 0;
    int guard_y_mismatch = 0;
    int guard_uv_mismatch = 0;
    int outside_bad = 0;
    int boundary_bad = 0;
    int plateau_bad = 0;
    int purple_luma_pixels = 0;
    int purple_uv_cols = 0;
    uint32_t x;
    uint32_t y;
    rgb_roi_stats guard_rgb_off;

    if (pr_e == NULL || gr_e == NULL) {
        CHECK(0, "%s: missing expected pfc ROI names", ec->id);
        return;
    }
    pr = rect_of(pr_e);
    gr = rect_of(gr_e);

    pr_mean_off = rect_mean_y(off, pr);
    pr_std_off = sqrt_approx(rect_var_y(off, pr, pr_mean_off));
    rect_minmax_y(off, pr, &pr_min_off, &pr_max_off);
    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            int v = (int)img_y(off, x, y);
            if (v == 32) {
                ++dark_off;
            } else if (v == 224) {
                ++bright_off;
            }
            if (img_y(off, x, y) != img_y(on, x, y)) {
                ++luma_mismatch_primary;
            }
            if (x == 31u && img_y(off, x, y) != 32u) {
                ++boundary_bad;
            }
            if (x == 32u && img_y(off, x, y) != 224u) {
                ++boundary_bad;
            }
            if (x >= 8u && x < 28u && img_u(off, x, y) != 128u) {
                ++plateau_bad;
            }
            if (x >= 32u && x < 56u && img_u(off, x, y) != 128u) {
                ++plateau_bad;
            }
            if (img_u(off, x, y) == 150u && img_v(off, x, y) == 164u) {
                ++purple_luma_pixels;
            }
        }
    }
    CHECK(near_d(pr_mean_off, 128.0, 0.001) && near_d(pr_std_off, 96.0, 0.001) && pr_min_off == 32 &&
              pr_max_off == 224,
          "%s: off primary fringe Y mean/std/range %.3f/%.3f/[%d,%d] expected 128/96/[32,224]", ec->id,
          pr_mean_off, pr_std_off, pr_min_off, pr_max_off);
    CHECK(dark_off == 1152u && bright_off == 1152u,
          "%s: off primary high-contrast edge counts dark/bright %u/%u expected 1152/1152", ec->id,
          (unsigned)dark_off, (unsigned)bright_off);
    CHECK(luma_mismatch_primary == 0, "%s: primary luma must be identical A/B (mismatch=%d)", ec->id,
          luma_mismatch_primary);
    CHECK(boundary_bad == 0, "%s: high-contrast edge must stay at x=31/32 (32 -> 224)", ec->id);
    CHECK(plateau_bad == 0, "%s: neutral steady dark/bright plateaus must stay neutral in off", ec->id);
    for (x = 0; x < CASE_W; ++x) {
        int is_purple_col = 1;
        for (y = pr.y; y < pr.y + pr.h; ++y) {
            if (img_u(off, x, y) != 150u || img_v(off, x, y) != 164u) {
                is_purple_col = 0;
                break;
            }
        }
        if (is_purple_col && x >= pr.x && x < pr.x + pr.w) {
            ++purple_uv_cols;
        }
    }
    CHECK(purple_luma_pixels == 192 && purple_uv_cols == 4,
          "%s: off purple fringe must be narrow 4px x 48 rows =192 pixels (pixels=%d cols=%d)", ec->id,
          purple_luma_pixels, purple_uv_cols);
    compute_chroma_stats(off, pr, &pr_uv_off);
    compute_chroma_stats(on, pr, &pr_uv_on);
    CHECK(near_d(pr_uv_off.mean_l1, 58.0 * 48.0 / 576.0, 0.001) && pr_uv_off.max_l1 == 58 &&
              pr_uv_off.min_u == 128 && pr_uv_off.max_u == 150 && pr_uv_off.min_v == 128 && pr_uv_off.max_v == 164 &&
              pr_uv_off.nonneutral == 48u,
          "%s: off fringe UV mean_l1=%.4f max=%d nonneutral=%u expected 4.8333/58/48", ec->id,
          pr_uv_off.mean_l1, pr_uv_off.max_l1, (unsigned)pr_uv_off.nonneutral);
    if (case_is_nochange(ec)) {
        CHECK(near_d(pr_uv_on.mean_l1, pr_uv_off.mean_l1, 0.001) && pr_uv_on.nonneutral == 48u,
              "%s: nochange purple fringe must be preserved (l1=%.4f)", ec->id, pr_uv_on.mean_l1);
    } else {
        CHECK(near_d(pr_uv_on.mean_l1, 0.0, 0.001) && pr_uv_on.max_l1 == 0 && pr_uv_on.nonneutral == 0u &&
                  pr_uv_on.min_u == 128 && pr_uv_on.max_u == 128 && pr_uv_on.min_v == 128 && pr_uv_on.max_v == 128,
              "%s: on primary purple fringe must be removed (l1=%.4f nonneutral=%u)", ec->id, pr_uv_on.mean_l1,
              (unsigned)pr_uv_on.nonneutral);
    }
    {
        int rgb_a[3];
        int rgb_b[3];
        yuv_limited_bt709_to_rgb((int)img_y(off, 28u, 32u), (int)img_u(off, 28u, 32u), (int)img_v(off, 28u, 32u),
                                 rgb_a);
        yuv_limited_bt709_to_rgb((int)img_y(on, 28u, 32u), (int)img_u(on, 28u, 32u), (int)img_v(on, 28u, 32u),
                                 rgb_b);
        CHECK(rgb_a[0] - rgb_a[1] >= 50 && rgb_a[2] - rgb_a[1] >= 40,
              "%s: off fringe dark-side RGB=%d,%d,%d must be purple (R/B above G)", ec->id, rgb_a[0], rgb_a[1],
              rgb_a[2]);
        if (case_is_sidefx(ec) || case_is_positive(ec)) {
            CHECK(rgb_spread(rgb_b) <= 1, "%s: on neutral dark-side edge must be gray (spread=%d)", ec->id,
                  rgb_spread(rgb_b));
        } else {
            CHECK(rgb_spread(rgb_b) == rgb_spread(rgb_a), "%s: nochange fringe RGB must match off", ec->id);
        }
    }

    guard_mean_off = rect_mean_y(off, gr);
    guard_std_off = sqrt_approx(rect_var_y(off, gr, guard_mean_off));
    rect_minmax_y(off, gr, &guard_min_off, &guard_max_off);
    guard_distinct_off = rect_distinct_y(off, gr);
    CHECK(near_d(guard_mean_off, 108.0, 0.001) && near_d(guard_std_off, 12.0, 0.001) &&
              guard_min_off == 96 && guard_max_off == 120 && guard_distinct_off == 2,
          "%s: off purple guard Y mean/std/range %.3f/%.3f/[%d,%d] distinct=%d expected 108/12/[96,120]/2", ec->id,
          guard_mean_off, guard_std_off, guard_min_off, guard_max_off, guard_distinct_off);
    compute_chroma_stats(off, gr, &guard_uv_off);
    compute_chroma_stats(on, gr, &guard_uv_on);
    CHECK(near_d(guard_uv_off.mean_l1, 92.0, 0.001) && guard_uv_off.max_l1 == 92 &&
              guard_uv_off.min_u == 164 && guard_uv_off.max_u == 164 && guard_uv_off.min_v == 184 &&
              guard_uv_off.max_v == 184 && guard_uv_off.nonneutral == 288u,
          "%s: off purple guard UV mean/max l1 %.2f/%d expected 92/92", ec->id, guard_uv_off.mean_l1,
          guard_uv_off.max_l1);
    compute_roi_rgb_stats(off, gr, &guard_rgb_off);
    CHECK(guard_rgb_off.clip_count == 0 && guard_rgb_off.max_channel < 250,
          "%s: off purple object must be unsaturated (maxRGB=%d clip=%u)", ec->id, guard_rgb_off.max_channel,
          (unsigned)guard_rgb_off.clip_count);
    {
        int rgb96[3];
        int rgb120[3];
        yuv_limited_bt709_to_rgb(96, 164, 184, rgb96);
        yuv_limited_bt709_to_rgb(120, 164, 184, rgb120);
        CHECK(rgb96[0] - rgb96[1] >= 60 && rgb96[2] - rgb96[1] >= 60,
              "%s: off purple object dark shading RGB=%d,%d,%d must be purple", ec->id, rgb96[0], rgb96[1],
              rgb96[2]);
        CHECK(rgb120[0] - rgb120[1] >= 60 && rgb120[2] - rgb120[1] >= 60,
              "%s: off purple object light shading RGB=%d,%d,%d must be purple", ec->id, rgb120[0], rgb120[1],
              rgb120[2]);
    }
    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            if (img_y(off, x, y) != img_y(on, x, y)) {
                ++guard_y_mismatch;
            }
            if (img_u(off, x, y) != img_u(on, x, y) || img_v(off, x, y) != img_v(on, x, y)) {
                ++guard_uv_mismatch;
            }
        }
    }
    CHECK(guard_y_mismatch == 0, "%s: purple object luma must be preserved in all variants (mismatch=%d)", ec->id,
          guard_y_mismatch);
    if (case_is_sidefx(ec)) {
        CHECK(guard_uv_mismatch > 0, "%s: sidefx must fade true purple object", ec->id);
        CHECK(near_d(guard_uv_on.mean_l1, 0.0, 0.001) && guard_uv_on.max_l1 == 0 &&
                  guard_uv_on.nonneutral == 0u && guard_uv_on.min_u == 128 && guard_uv_on.max_u == 128 &&
                  guard_uv_on.min_v == 128 && guard_uv_on.max_v == 128,
              "%s: sidefx purple guard must be faded to U=V=128 (l1=%.2f nonneutral=%u)", ec->id,
              guard_uv_on.mean_l1, (unsigned)guard_uv_on.nonneutral);
    } else {
        CHECK(guard_uv_mismatch == 0, "%s: purple object UV must be byte-preserved (mismatch=%d)", ec->id,
              guard_uv_mismatch);
        CHECK(near_d(guard_uv_on.mean_l1, 92.0, 0.001) && guard_uv_on.max_l1 == 92,
              "%s: purple object UV stats must match off", ec->id);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            if (in_any_roi(ec, x, y)) {
                continue;
            }
            if (img_y(off, x, y) != (x < 32u ? 32u : 224u) ||
                img_y(on, x, y) != (x < 32u ? 32u : 224u) || img_u(off, x, y) != 128u ||
                img_v(off, x, y) != 128u || img_u(on, x, y) != 128u || img_v(on, x, y) != 128u) {
                ++outside_bad;
            }
        }
    }
    CHECK(outside_bad == 0, "%s: off-ROI dark/bright plateau reference must stay steady (bad=%d)", ec->id,
          outside_bad);
    if (g_print_keys) {
        (void)printf("KEY %s: fringe_l1 off=%.4f on=%.4f purple_px=%d; purple_guard_l1 off=%.2f on=%.2f "
                     "guard_maxRGB_off=%d\n",
                     ec->id, pr_uv_off.mean_l1, pr_uv_on.mean_l1, purple_luma_pixels, guard_uv_off.mean_l1,
                     guard_uv_on.mean_l1, guard_rgb_off.max_channel);
    }
}

static void verify_case_pixels(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    uint32_t x;
    uint32_t y;
    int off_on_equal = memcmp(off->buf, on->buf, FRAME_BYTES) == 0;
    int diff_primary = 0;
    int diff_guard = 0;
    int diff_outside = 0;
    int is_nochange = case_is_nochange(ec);
    int is_positive = case_is_positive(ec);
    int is_lsc = case_is_lsc(ec);

    if (is_nochange) {
        CHECK(off_on_equal, "%s: nochange arm_b must be byte-identical to arm_a", ec->id);
    } else {
        CHECK(!off_on_equal, "%s: on must differ from off", ec->id);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            int same = img_y(off, x, y) == img_y(on, x, y) && img_u(off, x, y) == img_u(on, x, y) &&
                       img_v(off, x, y) == img_v(on, x, y);
            if (!same) {
                if (in_role_roi(ec, x, y, "primary")) {
                    ++diff_primary;
                }
                if (in_role_roi(ec, x, y, "guard")) {
                    ++diff_guard;
                }
                if (!in_any_roi(ec, x, y)) {
                    ++diff_outside;
                }
            }
        }
    }
    CHECK(diff_outside == 0, "%s: pixels outside all ROIs must stay unchanged (diff=%d)", ec->id, diff_outside);
    if (is_positive) {
        CHECK(diff_primary > 0, "%s: positive must change primary target ROI(s)", ec->id);
        if (!is_lsc) {
            CHECK(diff_guard == 0, "%s: positive must leave guard untouched (diff=%d)", ec->id, diff_guard);
        }
    } else if (!is_nochange) {
        CHECK(diff_primary > 0, "%s: sidefx must still improve primary target ROI(s)", ec->id);
        if (!is_lsc) {
            CHECK(diff_guard > 0, "%s: sidefx must show guard side-effect (diff=%d)", ec->id, diff_guard);
        }
    } else {
        CHECK(diff_primary == 0 && diff_guard == 0, "%s: nochange must not change any ROI pixel", ec->id);
    }

    if (strcmp(ec->module, "obc") == 0) {
        check_obc(ec, off, on);
    } else if (strcmp(ec->module, "lsc") == 0) {
        check_lsc(ec, off, on);
    } else if (strcmp(ec->module, "crosstalk") == 0) {
        check_crosstalk(ec, off, on);
    } else if (strcmp(ec->module, "false_color") == 0) {
        check_false_color(ec, off, on);
    } else if (strcmp(ec->module, "pfc") == 0) {
        check_pfc(ec, off, on);
    } else {
        CHECK(0, "%s: unknown module in expected table", ec->id);
    }
}

/* ------------------------------------------------------------------------- */
/* Manifest semantic checks and case verification                            */
/* ------------------------------------------------------------------------- */

static int relative_path_safe(const char *path)
{
    const char *p = path;
    if (path[0] == '\0' || path[0] == '/' || path[0] == '\\') {
        return 0;
    }
    while (*p != '\0') {
        const char *seg_start = p;
        size_t seg_len;
        while (*p != '\0' && *p != '/' && *p != '\\') {
            if (*p == ':') {
                return 0;
            }
            ++p;
        }
        seg_len = (size_t)(p - seg_start);
        if (seg_len == 0 || (seg_len == 1u && seg_start[0] == '.') ||
            (seg_len == 2u && seg_start[0] == '.' && seg_start[1] == '.')) {
            return 0;
        }
        if (*p == '/' || *p == '\\') {
            ++p;
            if (*p == '\0') {
                return 0;
            }
        }
    }
    return 1;
}

static void verify_roi_semantics(const expected_case *ec, const t_manifest *m)
{
    size_t i;
    size_t j;
    int primary_seen = 0;
    int guard_seen = 0;

    CHECK(m->roi_count == ec->roi_count, "%s: expected %u ROIs, got %u", ec->id, (unsigned)ec->roi_count,
          (unsigned)m->roi_count);
    if (m->roi_count != ec->roi_count) {
        return;
    }
    for (i = 0; i < ec->roi_count; ++i) {
        const expected_roi *er = &ec->rois[i];
        const t_roi *mr = NULL;
        for (j = 0; j < m->roi_count; ++j) {
            if (strcmp(m->rois[j].name, er->name) == 0) {
                mr = &m->rois[j];
                break;
            }
        }
        CHECK(mr != NULL, "%s: missing expected ROI '%s'", ec->id, er->name);
        if (mr == NULL) {
            continue;
        }
        CHECK(strcmp(mr->role, er->role) == 0, "%s: ROI %s role '%s' expected '%s'", ec->id, er->name, mr->role,
              er->role);
        CHECK(mr->x == er->x && mr->y == er->y && mr->width == er->w && mr->height == er->h,
              "%s: ROI %s geometry (%u,%u,%u,%u) expected (%u,%u,%u,%u)", ec->id, er->name, (unsigned)mr->x,
              (unsigned)mr->y, (unsigned)mr->width, (unsigned)mr->height, (unsigned)er->x, (unsigned)er->y,
              (unsigned)er->w, (unsigned)er->h);
    }
    for (i = 0; i < m->roi_count; ++i) {
        const t_roi *r = &m->rois[i];
        CHECK(name_is_safe(r->name), "%s: unsafe ROI name", ec->id);
        CHECK((r->x % 2u) == 0u && (r->y % 2u) == 0u && (r->width % 2u) == 0u && (r->height % 2u) == 0u,
              "%s: ROI %s boundaries must be even (x=%u y=%u w=%u h=%u)", ec->id, r->name, (unsigned)r->x,
              (unsigned)r->y, (unsigned)r->width, (unsigned)r->height);
        CHECK(r->width >= 16u && r->height >= 12u && (uint64_t)r->width * (uint64_t)r->height >= 192u,
              "%s: ROI %s needs enough sampling area (w=%u h=%u)", ec->id, r->name, (unsigned)r->width,
              (unsigned)r->height);
        CHECK(r->x + r->width <= CASE_W && r->y + r->height <= CASE_H,
              "%s: ROI %s out of frame (x+w=%u y+h=%u)", ec->id, r->name, (unsigned)(r->x + r->width),
              (unsigned)(r->y + r->height));
        if (strcmp(r->role, "primary") == 0) {
            ++primary_seen;
        } else if (strcmp(r->role, "guard") == 0) {
            ++guard_seen;
        } else {
            CHECK(0, "%s: invalid ROI role '%s'", ec->id, r->role);
        }
    }
    for (i = 0; i < m->roi_count; ++i) {
        for (j = i + 1u; j < m->roi_count; ++j) {
            const t_roi *a = &m->rois[i];
            const t_roi *b = &m->rois[j];
            int overlap = !(a->x + a->width <= b->x || b->x + b->width <= a->x ||
                            a->y + a->height <= b->y || b->y + b->height <= a->y);
            CHECK(!overlap, "%s: ROIs %s and %s must not overlap", ec->id, a->name, b->name);
        }
    }
    if (strcmp(ec->module, "lsc") == 0) {
        CHECK(primary_seen == 5 && guard_seen == 0,
              "%s: LSC requires exactly 5 primary ROIs (center+corners), got primary=%d guard=%d", ec->id,
              primary_seen, guard_seen);
    } else {
        CHECK(primary_seen == 1 && guard_seen == 1,
              "%s: requires one primary and one guard ROI (got %d/%d)", ec->id, primary_seen, guard_seen);
    }
}

static void verify_source_semantics(const expected_case *ec, const t_src *s, const char *expected_path,
                                    const char *arm_name)
{
    CHECK(strcmp(s->path, expected_path) == 0, "%s: %s path must be %s, got %s", ec->id, arm_name, expected_path,
          s->path);
    CHECK(relative_path_safe(s->path), "%s: %s path must be relative and safe", ec->id, arm_name);
    CHECK(strcmp(s->format, "nv12") == 0, "%s: %s format must be nv12", ec->id, arm_name);
    CHECK(s->width == CASE_W && s->height == CASE_H, "%s: %s dimensions must be 96x64", ec->id, arm_name);
    CHECK(s->frames == 1u, "%s: %s must be single frame", ec->id, arm_name);
    CHECK(s->stride_y == CASE_W && s->stride_uv == CASE_W, "%s: %s strides must be 96/96", ec->id, arm_name);
    CHECK(strcmp(s->range, "limited") == 0 && strcmp(s->matrix, "bt709") == 0,
          "%s: %s must be limited/bt709", ec->id, arm_name);
}

static void verify_case(const char *root, const expected_case *ec)
{
    char case_dir[TEST_MAX_PATH];
    char manifest_path[TEST_MAX_PATH];
    char off_path[TEST_MAX_PATH];
    char on_path[TEST_MAX_PATH];
    char expected_source_id[160];
    t_manifest m;
    char err[512];
    struct stat st;
    nv12_img off;
    nv12_img on;

    if (!join_path(case_dir, sizeof(case_dir), root, ec->id) ||
        !join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini") ||
        !join_path(off_path, sizeof(off_path), case_dir, "media/off.nv12") ||
        !join_path(on_path, sizeof(on_path), case_dir, "media/on.nv12")) {
        CHECK(0, "%s: path too long under %s", ec->id, root);
        return;
    }
    err[0] = '\0';
    if (!parse_manifest_file(manifest_path, &m, err, sizeof(err))) {
        CHECK(0, "%s: manifest validation failed: %s", ec->id, err);
        return;
    }
    (void)snprintf(expected_source_id, sizeof(expected_source_id), "isp-eval-synth-optics/0.3.0/%s", ec->id);
    CHECK(m.schema == 1u, "%s: schema must be 1", ec->id);
    CHECK(strcmp(m.provenance, "synthetic_selfcheck") == 0, "%s: provenance must be synthetic_selfcheck", ec->id);
    CHECK(strcmp(m.case_id, ec->id) == 0, "%s: case_id mismatch in manifest", ec->id);
    CHECK(strcmp(m.module, ec->module) == 0, "%s: module must be %s, got %s", ec->id, ec->module, m.module);
    CHECK(strcmp(m.scene, "") != 0 && strstr(m.scene, "synthetic") == NULL, "%s: scene must be readable/nonempty",
          ec->id);
    CHECK(strcmp(m.source_id, expected_source_id) == 0, "%s: source_id must be %s, got %s", ec->id,
          expected_source_id, m.source_id);
    CHECK(strcmp(m.source_frames, "frame 0 (single)") == 0, "%s: source_frames must be 'frame 0 (single)'", ec->id);
    CHECK(strcmp(m.exposure_group, "single") == 0, "%s: exposure_group must be single", ec->id);
    CHECK(strncmp(m.arm_a_config, "synthetic:", 10) == 0 && strncmp(m.arm_b_config, "synthetic:", 10) == 0,
          "%s: arm configs must carry synthetic prefix", ec->id);
    CHECK(strstr(m.arm_a_config, "=off;") != NULL, "%s: arm_a config must record off state", ec->id);
    if (case_is_nochange(ec)) {
        CHECK(strstr(m.arm_b_config, "=off;") != NULL,
              "%s: nochange arm_b config must record off state", ec->id);
        CHECK(strstr(m.arm_b_config, "identical_to_arm_a") != NULL, "%s: nochange arm_b config must be explicit",
              ec->id);
    } else {
        CHECK(strstr(m.arm_b_config, "=on;") != NULL, "%s: arm_b config must record on state", ec->id);
    }
    CHECK(strcmp(m.switch_confirmed, "yes") == 0, "%s: switch_confirmed must be yes", ec->id);
    CHECK(m.start_frame == 0u && m.frame_count == 1u && m.warmup_frames == 0u,
          "%s: single-frame timing must be 0/1/0", ec->id);
    CHECK(m.description[0] != '\0', "%s: description missing", ec->id);
    CHECK(strcmp(m.marker, "") != 0, "%s: generator marker missing", ec->id);
    CHECK(strcmp(m.variant, ec->variant_label) == 0, "%s: variant comment '%s' expected '%s'", ec->id, m.variant,
          ec->variant_label);
    CHECK(strcmp(m.expected_verdict, ec->expected_verdict) == 0,
          "%s: expected_verdict comment '%s' expected '%s'", ec->id, m.expected_verdict, ec->expected_verdict);

    verify_source_semantics(ec, &m.arm_a, "media/off.nv12", "arm_a");
    verify_source_semantics(ec, &m.arm_b, "media/on.nv12", "arm_b");
    verify_roi_semantics(ec, &m);

    CHECK(stat(off_path, &st) == 0 && S_ISREG(st.st_mode) && (size_t)st.st_size == FRAME_BYTES,
          "%s: off.nv12 missing or wrong size (%u expected)", ec->id, (unsigned)FRAME_BYTES);
    CHECK(stat(on_path, &st) == 0 && S_ISREG(st.st_mode) && (size_t)st.st_size == FRAME_BYTES,
          "%s: on.nv12 missing or wrong size (%u expected)", ec->id, (unsigned)FRAME_BYTES);
    if (!load_nv12(off_path, &off)) {
        CHECK(0, "%s: cannot load off.nv12", ec->id);
        return;
    }
    if (!load_nv12(on_path, &on)) {
        CHECK(0, "%s: cannot load on.nv12", ec->id);
        free_nv12(&off);
        return;
    }
    verify_case_pixels(ec, &off, &on);
    free_nv12(&off);
    free_nv12(&on);
}

static size_t build_expected_files(char expected[][TEST_MAX_PATH], size_t cap)
{
    size_t count = 0;
    size_t i;
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        char rel[TEST_MAX_PATH];
        if (count + 3u > cap) {
            break;
        }
        (void)snprintf(rel, sizeof(rel), "%s/manifest.ini", g_expected[i].id);
        memcpy(expected[count++], rel, strlen(rel) + 1u);
        (void)snprintf(rel, sizeof(rel), "%s/media/off.nv12", g_expected[i].id);
        memcpy(expected[count++], rel, strlen(rel) + 1u);
        (void)snprintf(rel, sizeof(rel), "%s/media/on.nv12", g_expected[i].id);
        memcpy(expected[count++], rel, strlen(rel) + 1u);
    }
    qsort(expected, count, sizeof(expected[0]), cmp_strings);
    return count;
}

static void verify_tree_exact(const char *root)
{
    static char expected[TEST_MAX_FILES][TEST_MAX_PATH];
    scan_ctx sc;
    size_t expected_count;
    size_t i;
    long long total_bytes = 0;
    long long media_bytes = 0;
    long long manifest_bytes = 0;

    scan_tree(root, &sc);
    CHECK(sc.error[0] == '\0', "scan of '%s' failed: %s", root, sc.error);
    if (sc.error[0] != '\0') {
        return;
    }
    expected_count = build_expected_files(expected, TEST_MAX_FILES);
    CHECK(sc.count == expected_count, "expected %u files under '%s', got %u", (unsigned)expected_count, root,
          (unsigned)sc.count);
    CHECK(expected_count == 48u, "expected file count constant must be 48 (got %u)", (unsigned)expected_count);
    if (sc.count != expected_count) {
        return;
    }
    for (i = 0; i < expected_count; ++i) {
        char full[TEST_MAX_PATH * 2];
        struct stat st;
        CHECK(strcmp(sc.entries[i], expected[i]) == 0, "file[%u]='%s' expected '%s'", (unsigned)i, sc.entries[i],
              expected[i]);
        (void)snprintf(full, sizeof(full), "%s/%s", root, expected[i]);
        if (stat(full, &st) == 0) {
            total_bytes += (long long)st.st_size;
            if (strstr(expected[i], "/media/") != NULL) {
                media_bytes += (long long)st.st_size;
            } else {
                manifest_bytes += (long long)st.st_size;
            }
        }
    }
    CHECK(total_bytes == EXPECTED_TOTAL_BYTES, "'%s' total bytes %lld expected %lld", root, total_bytes,
          (long long)EXPECTED_TOTAL_BYTES);
    CHECK(media_bytes == EXPECTED_MEDIA_BYTES, "'%s' media bytes %lld expected %lld", root, media_bytes,
          (long long)EXPECTED_MEDIA_BYTES);
    CHECK(manifest_bytes == EXPECTED_MANIFEST_BYTES, "'%s' manifest bytes %lld expected %lld", root,
          manifest_bytes, (long long)EXPECTED_MANIFEST_BYTES);
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        verify_case(root, &g_expected[i]);
    }
}

static void verify_all_cases(const char *root)
{
    size_t i;
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        verify_case(root, &g_expected[i]);
    }
}

/* ------------------------------------------------------------------------- */
/* Registry, replay and safety tests                                         */
/* ------------------------------------------------------------------------- */

static void test_registry(void)
{
    size_t i;
    CHECK(isp_eval_synth_optics_case_count() == EXPECTED_CASE_COUNT,
          "case_count %u expected %u", (unsigned)isp_eval_synth_optics_case_count(),
          (unsigned)EXPECTED_CASE_COUNT);
    CHECK(strcmp(isp_eval_synth_optics_version(), "0.3.0") == 0, "version must be 0.3.0");
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        const char *id = isp_eval_synth_optics_case_id(i);
        CHECK(id != NULL && strcmp(id, g_expected[i].id) == 0, "case_id[%u] mismatch", (unsigned)i);
        CHECK(find_expected(id) != NULL, "registered case_id not in expected table");
        CHECK(g_expected[i].module[0] != '\0' && g_expected[i].variant_label[0] != '\0' &&
                  g_expected[i].expected_verdict[0] != '\0',
              "expected table entry %u must carry module/variant/verdict", (unsigned)i);
    }
    CHECK(isp_eval_synth_optics_case_id(EXPECTED_CASE_COUNT) == NULL, "out-of-range case_id must be NULL");
}

static void test_bad_args(void)
{
    char err[256];
    char long_path[TEST_LONG_PATH];
    size_t i;

    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate(NULL, err, sizeof(err)) != 0, "NULL out dir must fail");
    CHECK(err[0] != '\0', "NULL out dir failure must set an error");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("", err, sizeof(err)) != 0, "empty out dir must fail");
    CHECK(err[0] != '\0', "empty out dir failure must set an error");
    CHECK(isp_eval_synth_optics_generate("optics_bad_arg", NULL, 0) == 0, "NULL err buffer should be allowed");
    (void)remove_tree("optics_bad_arg");
    for (i = 0; i < sizeof(long_path) - 1u; ++i) {
        long_path[i] = 'a';
    }
    long_path[sizeof(long_path) - 1u] = '\0';
    CHECK(isp_eval_synth_optics_generate(long_path, err, sizeof(err)) != 0, "overlong out dir must fail");
}

static void test_generate_and_replay(void)
{
    char err[512];
    scan_ctx a;
    scan_ctx b;
    char nested_first[TEST_MAX_PATH];
    struct stat st;

    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_a", err, sizeof(err)) == 0, "generate optics_a failed: %s", err);
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_b", err, sizeof(err)) == 0, "generate optics_b failed: %s", err);
    scan_tree("optics_a", &a);
    scan_tree("optics_b", &b);
    CHECK(compare_scans(&a, "optics_a", &b, "optics_b") == 1, "replay output must be byte-for-byte identical");
    verify_tree_exact("optics_a");

    /* Idempotent regeneration over our own output must succeed. */
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_a", err, sizeof(err)) == 0, "idempotent regenerate failed: %s", err);
    scan_tree("optics_a", &a);
    scan_tree("optics_b", &b);
    CHECK(compare_scans(&a, "optics_a", &b, "optics_b") == 1, "regenerated output must still match replay");

    /* Parent directory creation under --out. */
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_nested/deep/out", err, sizeof(err)) == 0,
          "nested output generation failed: %s", err);
    (void)snprintf(nested_first, sizeof(nested_first), "optics_nested/deep/out/synthetic_obc/manifest.ini");
    CHECK(stat(nested_first, &st) == 0 && S_ISREG(st.st_mode), "nested output manifest missing");
}

static void test_guard_refusal(void)
{
    char case_dir[TEST_MAX_PATH];
    char manifest_path[TEST_MAX_PATH * 2];
    char keep_path[TEST_MAX_PATH * 2];
    char probe[TEST_MAX_PATH * 2];
    char err[512] = "";
    const char *foreign = "# user data copy\n[manifest]\nschema = 1\n";
    const char *marker_only = "# generated by isp_eval_synth_optics 0.3.0\n[manifest]\nschema = 1\n";
    const char *file_content = "not a directory\n";
    size_t size = 0;
    uint8_t *buf;

    /* 1) Existing foreign case directory with manifest lacking our marker. */
    CHECK(make_dir_simple("optics_guard_foreign"), "cannot create guard root");
    (void)snprintf(case_dir, sizeof(case_dir), "optics_guard_foreign/synthetic_obc");
    CHECK(make_dir_simple(case_dir), "cannot create foreign case dir");
    (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
    (void)snprintf(keep_path, sizeof(keep_path), "%s/keep.txt", case_dir);
    CHECK(write_text_file(manifest_path, foreign), "cannot write foreign manifest");
    CHECK(write_text_file(keep_path, "keep me\n"), "cannot write foreign file");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_foreign", err, sizeof(err)) != 0,
          "generator must refuse foreign case directory");
    CHECK(strstr(err, "refus") != NULL, "refusal error should explain guard: '%s'", err);
    buf = read_whole_file(manifest_path, &size);
    CHECK(buf != NULL && size == strlen(foreign) && memcmp(buf, foreign, size) == 0,
          "foreign manifest must be untouched");
    free(buf);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 8u && memcmp(buf, "keep me\n", 8u) == 0, "foreign keep file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "optics_guard_foreign/synthetic_lsc");
    CHECK(!path_exists(probe), "other case dirs must not be created after preflight refusal");

    /* 2) Existing non-empty case dir without manifest. */
    CHECK(make_dir_simple("optics_guard_nonmanifest"), "cannot create guard2 root");
    (void)snprintf(case_dir, sizeof(case_dir), "optics_guard_nonmanifest/synthetic_lsc");
    CHECK(make_dir_simple(case_dir), "cannot create guard2 case dir");
    (void)snprintf(keep_path, sizeof(keep_path), "%s/user.bin", case_dir);
    CHECK(write_text_file(keep_path, "precious\n"), "cannot write guard2 user file");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_nonmanifest", err, sizeof(err)) != 0,
          "generator must refuse non-empty dir without manifest");
    CHECK(strstr(err, "refus") != NULL, "guard2 error should explain refusal: '%s'", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 9u && memcmp(buf, "precious\n", 9u) == 0, "guard2 user file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "optics_guard_nonmanifest/synthetic_obc");
    CHECK(!path_exists(probe), "guard2 preflight must not create earlier case dirs");

    /* 3) Output path exists as a regular file. */
    CHECK(write_text_file("optics_guard_file", file_content), "cannot write guard file");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_file", err, sizeof(err)) != 0,
          "generator must refuse existing regular file as out dir");
    buf = read_whole_file("optics_guard_file", &size);
    CHECK(buf != NULL && size == strlen(file_content) && memcmp(buf, file_content, size) == 0,
          "guard file must be untouched");
    free(buf);

    /* 4) Target case path exists as a regular file. */
    CHECK(make_dir_simple("optics_guard_casefile"), "cannot create guard casefile root");
    (void)snprintf(case_dir, sizeof(case_dir), "optics_guard_casefile/synthetic_crosstalk");
    CHECK(write_text_file(case_dir, file_content), "cannot write case path file");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_casefile", err, sizeof(err)) != 0,
          "generator must refuse regular file at case path");
    CHECK(strstr(err, "refus") != NULL, "case-file error should explain refusal: '%s'", err);
    buf = read_whole_file(case_dir, &size);
    CHECK(buf != NULL && size == strlen(file_content) && memcmp(buf, file_content, size) == 0,
          "case-path file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "optics_guard_casefile/synthetic_false_color");
    CHECK(!path_exists(probe), "case-file preflight must not create earlier case dirs");

    /* 5) Manifest has marker but lacks the generator source_id marker. */
    CHECK(make_dir_simple("optics_guard_markeronly"), "cannot create marker-only root");
    (void)snprintf(case_dir, sizeof(case_dir), "optics_guard_markeronly/synthetic_pfc");
    CHECK(make_dir_simple(case_dir), "cannot create marker-only case dir");
    (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
    CHECK(write_text_file(manifest_path, marker_only), "cannot write marker-only manifest");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_markeronly", err, sizeof(err)) != 0,
          "generator must refuse manifest with partial marker");
    buf = read_whole_file(manifest_path, &size);
    CHECK(buf != NULL && size == strlen(marker_only) && memcmp(buf, marker_only, size) == 0,
          "marker-only manifest must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "optics_guard_markeronly/synthetic_lsc");
    CHECK(!path_exists(probe), "marker-only preflight must not create other case dirs");

    /* 6) Existing empty case dir is reusable; unrelated user file in root is preserved. */
    CHECK(make_dir_simple("optics_guard_empty"), "cannot create empty guard root");
    (void)snprintf(case_dir, sizeof(case_dir), "optics_guard_empty/synthetic_false_color");
    CHECK(make_dir_simple(case_dir), "cannot create empty case dir");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_empty", err, sizeof(err)) == 0,
          "generator should reuse an empty case dir: %s", err);
    (void)snprintf(probe, sizeof(probe), "optics_guard_empty/synthetic_false_color/manifest.ini");
    CHECK(path_exists(probe), "empty case dir was not populated");
    verify_tree_exact("optics_guard_empty");

    CHECK(make_dir_simple("optics_guard_preserve"), "cannot create preserve root");
    (void)snprintf(keep_path, sizeof(keep_path), "optics_guard_preserve/keep.txt");
    CHECK(write_text_file(keep_path, "user notes\n"), "cannot write preserve user file");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_preserve", err, sizeof(err)) == 0,
          "generator should preserve unrelated root file: %s", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 11u && memcmp(buf, "user notes\n", 11u) == 0,
          "unrelated root user file must be untouched");
    free(buf);
    verify_all_cases("optics_guard_preserve");
    err[0] = '\0';
    CHECK(isp_eval_synth_optics_generate("optics_guard_preserve", err, sizeof(err)) == 0,
          "regeneration with preserved root file failed: %s", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 11u && memcmp(buf, "user notes\n", 11u) == 0,
          "unrelated root user file must still be untouched");
    free(buf);
}

static void cleanup_test_dirs(void)
{
    static const char *dirs[] = {
        "optics_a",          "optics_b",          "optics_nested",          "optics_bad_arg",
        "optics_guard_foreign", "optics_guard_nonmanifest", "optics_guard_file", "optics_guard_casefile",
        "optics_guard_markeronly", "optics_guard_empty", "optics_guard_preserve",
    };
    size_t i;
    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        (void)remove_tree(dirs[i]);
    }
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--verify") == 0) {
        g_print_keys = 1;
        verify_tree_exact(argv[2]);
        (void)printf("synth_optics verify: %d checks, %d failures\n", g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "usage: isp_eval_test_synth_optics [--verify <out_dir>]\n");
        return 2;
    }

    cleanup_test_dirs();
    test_registry();
    test_bad_args();
    test_generate_and_replay();
    test_guard_refusal();

    (void)printf("synth_optics selfcheck: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
