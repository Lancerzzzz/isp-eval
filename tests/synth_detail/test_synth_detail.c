/*
 * Self-contained tests for the v0.2 detail-module synthetic self-check
 * generator isp_eval_synth_detail.
 *
 * These tests do NOT depend on isp_eval_io or any evaluator. They:
 *  - generate the full 15-case set twice and require byte-for-byte replay
 *  - strictly parse every generated schema-1 manifest like an independent
 *    manifest reader (unknown keys, duplicates, required keys, relative paths,
 *    exact geometry/ROI/roles, provenance, generator marker and comments)
 *  - verify exact NV12 file sizes and independently recomputed per-case key
 *    pixel metrics with fixed expectations (no evaluator thresholds involved)
 *  - verify the generator refuses to overwrite foreign user data
 *  - support --verify <dir> for the CTest CLI round-trip test
 */

#include "synth_detail.h"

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
#define EXPECTED_CASE_COUNT 15u
#define T_MAX_ROIS 4u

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

typedef struct expected_case {
    const char *id;
    const char *module;
    const char *variant_label;
    const char *expected_verdict;
    const char *primary_name;
    uint32_t primary_x;
    uint32_t primary_y;
    uint32_t primary_w;
    uint32_t primary_h;
    const char *guard_name;
    uint32_t guard_x;
    uint32_t guard_y;
    uint32_t guard_w;
    uint32_t guard_h;
} expected_case;

static const expected_case g_expected[EXPECTED_CASE_COUNT] = {
    {"synthetic_luma_nr", "luma_nr", "positive", "improved", "flat", 8u, 8u, 40u, 48u, "fine_lines", 56u, 8u, 32u, 48u},
    {"synthetic_luma_nr_sidefx", "luma_nr", "side_effect_counterexample", "improved_with_cost", "flat", 8u, 8u, 40u, 48u,
     "fine_lines", 56u, 8u, 32u, 48u},
    {"synthetic_luma_nr_nochange", "luma_nr", "nochange_counterexample", "no_significant_change", "flat", 8u, 8u, 40u, 48u,
     "fine_lines", 56u, 8u, 32u, 48u},
    {"synthetic_chroma_nr", "chroma_nr", "positive", "improved", "chroma_flat", 8u, 8u, 40u, 48u, "color_edges", 56u, 8u,
     32u, 48u},
    {"synthetic_chroma_nr_sidefx", "chroma_nr", "side_effect_counterexample", "improved_with_cost", "chroma_flat", 8u,
     8u, 40u, 48u, "color_edges", 56u, 8u, 32u, 48u},
    {"synthetic_chroma_nr_nochange", "chroma_nr", "nochange_counterexample", "no_significant_change", "chroma_flat", 8u,
     8u, 40u, 48u, "color_edges", 56u, 8u, 32u, 48u},
    {"synthetic_sharpness", "sharpness", "positive", "improved", "edge", 40u, 8u, 16u, 48u, "flat", 56u, 8u, 32u, 48u},
    {"synthetic_sharpness_sidefx", "sharpness", "side_effect_counterexample", "improved_with_cost", "edge", 40u, 8u,
     16u, 48u, "flat", 56u, 8u, 32u, 48u},
    {"synthetic_sharpness_nochange", "sharpness", "nochange_counterexample", "no_significant_change", "edge", 40u, 8u,
     16u, 48u, "flat", 56u, 8u, 32u, 48u},
    {"synthetic_dpc", "dpc", "positive", "improved", "defects", 8u, 8u, 48u, 48u, "detail", 64u, 8u, 24u, 48u},
    {"synthetic_dpc_sidefx", "dpc", "side_effect_counterexample", "improved_with_cost", "defects", 8u, 8u, 48u, 48u,
     "detail", 64u, 8u, 24u, 48u},
    {"synthetic_dpc_nochange", "dpc", "nochange_counterexample", "no_significant_change", "defects", 8u, 8u, 48u, 48u,
     "detail", 64u, 8u, 24u, 48u},
    {"synthetic_despike", "despike", "positive", "improved", "spikes", 8u, 8u, 48u, 48u, "highlights", 64u, 8u, 24u, 48u},
    {"synthetic_despike_sidefx", "despike", "side_effect_counterexample", "improved_with_cost", "spikes", 8u, 8u, 48u,
     48u, "highlights", 64u, 8u, 24u, 48u},
    {"synthetic_despike_nochange", "despike", "nochange_counterexample", "no_significant_change", "spikes", 8u, 8u, 48u,
     48u, "highlights", 64u, 8u, 24u, 48u},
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
            if (strstr(p, "# generated by isp_eval_synth_detail 0.2.0") != NULL) {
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

static int in_rect_expected(uint32_t x, uint32_t y, const expected_case *ec, int guard)
{
    t_rect r;
    if (!guard) {
        r.x = ec->primary_x;
        r.y = ec->primary_y;
        r.w = ec->primary_w;
        r.h = ec->primary_h;
    } else {
        r.x = ec->guard_x;
        r.y = ec->guard_y;
        r.w = ec->guard_w;
        r.h = ec->guard_h;
    }
    return in_rect_u32(x, y, r);
}

static t_rect primary_rect(const expected_case *ec)
{
    t_rect r;
    r.x = ec->primary_x;
    r.y = ec->primary_y;
    r.w = ec->primary_w;
    r.h = ec->primary_h;
    return r;
}

static t_rect guard_rect(const expected_case *ec)
{
    t_rect r;
    r.x = ec->guard_x;
    r.y = ec->guard_y;
    r.w = ec->guard_w;
    r.h = ec->guard_h;
    return r;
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

static double rect_mean_abs_diff_vs_const_y(const nv12_img *im, t_rect r, int constant)
{
    double sum = 0.0;
    uint32_t x;
    uint32_t y;
    for (y = r.y; y < r.y + r.h; ++y) {
        for (x = r.x; x < r.x + r.w; ++x) {
            sum += (double)iabs((int)img_y(im, x, y) - constant);
        }
    }
    return sum / (double)(r.w * r.h);
}

/* Component analysis over Y foreground masks inside an ROI (4-connectivity). */
enum mask_mode {
    MASK_NON_128 = 0,
    MASK_BRIGHT_GE_180,
    MASK_ABS_DEV_GE_80
};

static int mask_fg(uint8_t y, int mode)
{
    if (mode == MASK_NON_128) {
        return y != 128u;
    }
    if (mode == MASK_BRIGHT_GE_180) {
        return y >= 180u;
    }
    return iabs((int)y - 128) >= 80;
}

static void analyze_components_y(const nv12_img *im, t_rect r, int mode, int *out_components, int *out_singles,
                                 int *out_max_size)
{
    uint8_t mask[64u * 64u];
    uint8_t seen[64u * 64u];
    uint16_t stack[64u * 64u];
    int components = 0;
    int singles = 0;
    int max_size = 0;
    uint32_t lx;
    uint32_t ly;
    size_t total = (size_t)r.w * r.h;

    memset(mask, 0, total);
    memset(seen, 0, total);
    for (ly = 0; ly < r.h; ++ly) {
        for (lx = 0; lx < r.w; ++lx) {
            mask[(size_t)ly * r.w + lx] = (uint8_t)(mask_fg(img_y(im, r.x + lx, r.y + ly), mode) ? 1 : 0);
        }
    }
    for (ly = 0; ly < r.h; ++ly) {
        for (lx = 0; lx < r.w; ++lx) {
            size_t start = (size_t)ly * r.w + lx;
            size_t top = 0;
            int size = 0;
            if (!mask[start] || seen[start]) {
                continue;
            }
            ++components;
            seen[start] = 1;
            stack[top++] = (uint16_t)start;
            while (top > 0) {
                size_t idx = stack[--top];
                uint32_t cx = (uint32_t)(idx % r.w);
                uint32_t cy = (uint32_t)(idx / r.w);
                ++size;
                if (cx > 0 && mask[idx - 1u] && !seen[idx - 1u]) {
                    seen[idx - 1u] = 1;
                    stack[top++] = (uint16_t)(idx - 1u);
                }
                if (cx + 1u < r.w && mask[idx + 1u] && !seen[idx + 1u]) {
                    seen[idx + 1u] = 1;
                    stack[top++] = (uint16_t)(idx + 1u);
                }
                if (cy > 0 && mask[idx - r.w] && !seen[idx - r.w]) {
                    seen[idx - r.w] = 1;
                    stack[top++] = (uint16_t)(idx - r.w);
                }
                if (cy + 1u < r.h && mask[idx + r.w] && !seen[idx + r.w]) {
                    seen[idx + r.w] = 1;
                    stack[top++] = (uint16_t)(idx + r.w);
                }
            }
            if (size == 1) {
                ++singles;
            }
            if (size > max_size) {
                max_size = size;
            }
        }
    }
    *out_components = components;
    *out_singles = singles;
    *out_max_size = max_size;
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

/* ------------------------------------------------------------------------- */
/* Per-case pixel checks                                                     */
/* ------------------------------------------------------------------------- */

static void check_luma_nr(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    t_rect pr = primary_rect(ec);
    t_rect gr = guard_rect(ec);
    size_t i;
    int uv_bad_off = 0;
    int uv_bad_on = 0;
    int off_min;
    int off_max;
    int on_min;
    int on_max;
    double off_mean = rect_mean_y(off, pr);
    double on_mean = rect_mean_y(on, pr);
    double off_var = rect_var_y(off, pr, off_mean);
    double on_var = rect_var_y(on, pr, on_mean);
    double off_std = sqrt_approx(off_var);
    double on_std = sqrt_approx(on_var);
    double off_grad = rect_mean_abs_grad_x_y(off, gr);
    double on_grad = rect_mean_abs_grad_x_y(on, gr);
    int g_off_min;
    int g_off_max;
    int g_on_min;
    int g_on_max;

    for (i = Y_BYTES; i < FRAME_BYTES; ++i) {
        if (off->buf[i] != 128u) {
            ++uv_bad_off;
        }
        if (on->buf[i] != 128u) {
            ++uv_bad_on;
        }
    }
    CHECK(uv_bad_off == 0 && uv_bad_on == 0, "%s: luma_nr UV plane must be neutral 128 (off bad=%d on bad=%d)",
          ec->id, uv_bad_off, uv_bad_on);
    rect_minmax_y(off, pr, &off_min, &off_max);
    rect_minmax_y(on, pr, &on_min, &on_max);
    rect_minmax_y(off, gr, &g_off_min, &g_off_max);
    rect_minmax_y(on, gr, &g_on_min, &g_on_max);

    /* Fixed off/base expectations: strong +/-16 flat noise, 68-code/px lines. */
    CHECK(near_d(off_mean, 128.0, 0.8), "%s: off primary mean %.3f should stay near 128", ec->id, off_mean);
    CHECK(off_std >= 8.5 && off_std <= 10.0, "%s: off primary noise std %.3f expected in [8.5,10.0]", ec->id,
          off_std);
    CHECK(off_min >= 112 && off_max <= 144 && off_max - off_min >= 24,
          "%s: off primary range [%d,%d] expected within [112,144] and wide", ec->id, off_min, off_max);
    CHECK(near_d(off_grad, 68.0, 0.01) && g_off_min == 60 && g_off_max == 196,
          "%s: off guard fine_lines gradient %.3f min=%d max=%d expected 68/60/196", ec->id, off_grad, g_off_min,
          g_off_max);

    if (ec->variant_label[0] == 'n') {
        /* nochange: arm_b is byte-identical to arm_a (also checked generically). */
        CHECK(near_d(on_std, off_std, 0.001) && near_d(on_grad, off_grad, 0.001),
              "%s: nochange stats must equal off", ec->id);
    } else {
        CHECK(near_d(on_mean, 128.0, 0.8), "%s: on primary mean %.3f should stay near 128", ec->id, on_mean);
        CHECK(on_std >= 1.0 && on_std <= 1.8, "%s: on primary residual noise std %.3f expected in [1.0,1.8]", ec->id,
              on_std);
        CHECK(on_min >= 126 && on_max <= 130, "%s: on primary residual range [%d,%d] expected in [126,130]", ec->id,
              on_min, on_max);
        CHECK(off_var > 0.0 && on_std / off_std <= 0.25,
              "%s: luma noise std must drop to <=25%% of off (off=%.3f on=%.3f)", ec->id, off_std, on_std);
        if (strcmp(ec->variant_label, "positive") == 0) {
            CHECK(near_d(on_grad, 68.0, 0.01) && g_on_min == 60 && g_on_max == 196,
                  "%s: positive guard fine_lines must be preserved (grad=%.3f min=%d max=%d)", ec->id, on_grad,
                  g_on_min, g_on_max);
        } else {
            double guard_diff = rect_mean_abs_diff_vs_const_y(off, gr, 128);
            CHECK(on_grad <= 0.01 && g_on_min == 128 && g_on_max == 128,
                  "%s: sidefx guard must be flattened to 128 (grad=%.3f min=%d max=%d)", ec->id, on_grad, g_on_min,
                  g_on_max);
            CHECK(near_d(guard_diff, 34.0, 0.01),
                  "%s: sidefx erased guard mean |off-128| %.3f expected 34.0", ec->id, guard_diff);
        }
    }
    if (g_print_keys) {
        (void)printf("KEY %s: primary_std off=%.3f on=%.3f; guard_grad off=%.3f on=%.3f; guard_range on=[%d,%d]\n",
                     ec->id, off_std, on_std, off_grad, on_grad, g_on_min, g_on_max);
    }
}

static void chroma_roi_stats(const nv12_img *im, t_rect r, double *mean_l1, int *max_l1, int *min_u, int *max_u,
                             int *min_v, int *max_v)
{
    double sum_l1 = 0.0;
    int mx_l1 = 0;
    int lo_u = 255;
    int hi_u = 0;
    int lo_v = 255;
    int hi_v = 0;
    uint32_t cx;
    uint32_t cy;
    for (cy = r.y / 2u; cy < (r.y + r.h) / 2u; ++cy) {
        for (cx = r.x / 2u; cx < (r.x + r.w) / 2u; ++cx) {
            int u = (int)im->buf[Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u];
            int v = (int)im->buf[Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u + 1u];
            int l1 = iabs(u - 128) + iabs(v - 128);
            sum_l1 += (double)l1;
            if (l1 > mx_l1) {
                mx_l1 = l1;
            }
            if (u < lo_u) {
                lo_u = u;
            }
            if (u > hi_u) {
                hi_u = u;
            }
            if (v < lo_v) {
                lo_v = v;
            }
            if (v > hi_v) {
                hi_v = v;
            }
        }
    }
    *mean_l1 = sum_l1 / (double)((r.w / 2u) * (r.h / 2u));
    *max_l1 = mx_l1;
    *min_u = lo_u;
    *max_u = hi_u;
    *min_v = lo_v;
    *max_v = hi_v;
}

static double chroma_edge_grad_mean(const nv12_img *im, t_rect r)
{
    double sum = 0.0;
    uint32_t cy;
    uint32_t cx;
    uint32_t pairs = 0;
    for (cy = r.y / 2u; cy < (r.y + r.h) / 2u; ++cy) {
        for (cx = r.x / 2u; cx + 1u < (r.x + r.w) / 2u; ++cx) {
            size_t p0 = Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u;
            size_t p1 = p0 + 2u;
            int du = iabs((int)im->buf[p1] - (int)im->buf[p0]);
            int dv = iabs((int)im->buf[p1 + 1u] - (int)im->buf[p0 + 1u]);
            sum += (double)(du + dv);
            ++pairs;
        }
    }
    return sum / (double)pairs;
}

static void check_chroma_nr(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    t_rect pr = primary_rect(ec);
    t_rect gr = guard_rect(ec);
    uint32_t cx;
    uint32_t cy;
    uint32_t x;
    uint32_t y;
    double off_sq = 0.0;
    double on_sq = 0.0;
    uint32_t off_dev_big = 0;
    uint32_t on_dev_big = 0;
    double off_rms;
    double on_rms;
    double off_l1;
    double on_l1;
    int off_max_l1;
    int on_max_l1;
    int lo_u;
    int hi_u;
    int lo_v;
    int hi_v;
    int p_lo_u = 0;
    int p_hi_u = 0;
    int p_lo_v = 0;
    int p_hi_v = 0;
    int dummy;
    double off_grad;
    double on_grad;
    int non_neutral_primary_y = 0;
    int guard_y_mismatch = 0;

    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            if (img_y(off, x, y) != 128u || img_y(on, x, y) != 128u) {
                ++non_neutral_primary_y;
            }
        }
    }
    CHECK(non_neutral_primary_y == 0, "%s: primary Y must stay flat 128 (bad=%d)", ec->id, non_neutral_primary_y);

    for (cy = pr.y / 2u; cy < (pr.y + pr.h) / 2u; ++cy) {
        for (cx = pr.x / 2u; cx < (pr.x + pr.w) / 2u; ++cx) {
            size_t po = Y_BYTES + (size_t)cy * CASE_W + (size_t)cx * 2u;
            int duo = (int)off->buf[po] - 128;
            int dvo = (int)off->buf[po + 1u] - 128;
            int duo2 = (int)on->buf[po] - 128;
            int dvo2 = (int)on->buf[po + 1u] - 128;
            off_sq += (double)duo * (double)duo + (double)dvo * (double)dvo;
            on_sq += (double)duo2 * (double)duo2 + (double)dvo2 * (double)dvo2;
            if (iabs(duo) >= 12 || iabs(dvo) >= 12) {
                ++off_dev_big;
            }
            if (iabs(duo2) >= 2 || iabs(dvo2) >= 2) {
                ++on_dev_big;
            }
        }
    }
    off_rms = sqrt_approx(off_sq / (double)((pr.w / 2u) * (pr.h / 2u) * 2u));
    on_rms = sqrt_approx(on_sq / (double)((pr.w / 2u) * (pr.h / 2u) * 2u));
    chroma_roi_stats(off, pr, &off_l1, &dummy, &p_lo_u, &p_hi_u, &p_lo_v, &p_hi_v);
    chroma_roi_stats(off, gr, &off_l1, &off_max_l1, &lo_u, &hi_u, &lo_v, &hi_v);
    chroma_roi_stats(on, gr, &on_l1, &on_max_l1, &dummy, &dummy, &dummy, &dummy);
    off_grad = chroma_edge_grad_mean(off, gr);
    on_grad = chroma_edge_grad_mean(on, gr);

    CHECK(off_rms >= 9.0 && off_rms <= 12.0, "%s: off primary chroma noise rms %.3f expected in [9,12]", ec->id,
          off_rms);
    CHECK(off_dev_big >= 250u, "%s: off primary must have many strong UV noise samples (count=%u)", ec->id,
          (unsigned)off_dev_big);
    CHECK(p_lo_u >= 110 && p_hi_u <= 146 && p_lo_v >= 110 && p_hi_v <= 146,
          "%s: off primary UV must stay inside [110,146] (U=[%d,%d] V=[%d,%d])", ec->id, p_lo_u, p_hi_u, p_lo_v,
          p_hi_v);
    CHECK(near_d(off_l1, 85.5, 0.01) && off_max_l1 == 120,
          "%s: off guard saturated bars mean chroma L1 %.3f max %d expected 85.5/120", ec->id, off_l1, off_max_l1);
    CHECK(near_d(off_grad, 30.8, 0.05), "%s: off guard chroma edge grad %.3f expected 30.8", ec->id, off_grad);

    if (ec->variant_label[0] == 'n') {
        CHECK(near_d(on_rms, off_rms, 0.001) && near_d(on_l1, off_l1, 0.001) && near_d(on_grad, off_grad, 0.001),
              "%s: nochange chroma stats must equal off", ec->id);
    } else {
        CHECK(on_rms <= 1.2, "%s: on primary residual chroma rms %.3f expected <=1.2", ec->id, on_rms);
        CHECK(on_dev_big == 0u, "%s: on primary residual UV must stay within +/-1 (big=%u)", ec->id,
              (unsigned)on_dev_big);
        CHECK(off_rms > 0.0 && on_rms / off_rms <= 0.2, "%s: chroma noise rms must drop to <=20%% of off (%.3f/%.3f)",
              ec->id, on_rms, off_rms);
        if (strcmp(ec->variant_label, "positive") == 0) {
            CHECK(near_d(on_l1, 85.5, 0.01) && on_max_l1 == 120,
                  "%s: positive guard color bars must be preserved (l1=%.3f max=%d)", ec->id, on_l1, on_max_l1);
            CHECK(near_d(on_grad, 30.8, 0.05), "%s: positive guard chroma edge grad %.3f expected 30.8", ec->id,
                  on_grad);
        } else {
            CHECK(near_d(on_l1, 0.0, 0.001) && on_max_l1 == 0 && near_d(on_grad, 0.0, 0.001),
                  "%s: sidefx guard must lose all chroma (l1=%.3f max=%d grad=%.3f)", ec->id, on_l1, on_max_l1,
                  on_grad);
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    if (img_y(off, x, y) != img_y(on, x, y)) {
                        ++guard_y_mismatch;
                    }
                }
            }
            CHECK(guard_y_mismatch == 0, "%s: sidefx guard must keep luma Y unchanged (mismatch=%d)", ec->id,
                  guard_y_mismatch);
        }
    }

    /* Independent limited BT.709 conversion sanity at bar centers (semantic). */
    {
        static const uint32_t pts[3][2] = {{60u, 32u}, {72u, 32u}, {84u, 32u}};
        int i;
        for (i = 0; i < 3; ++i) {
            int rgb[3];
            yuv_limited_bt709_to_rgb((int)img_y(off, pts[i][0], pts[i][1]), (int)img_u(off, pts[i][0], pts[i][1]),
                                     (int)img_v(off, pts[i][0], pts[i][1]), rgb);
            if (i == 0) {
                CHECK(rgb[0] - rgb[2] >= 80, "%s: bar0 off should be saturated warm (RGB=%d,%d,%d)", ec->id, rgb[0],
                      rgb[1], rgb[2]);
            } else if (i == 1) {
                CHECK(rgb[2] - rgb[0] >= 80, "%s: bar1 off should be saturated blue (RGB=%d,%d,%d)", ec->id, rgb[0],
                      rgb[1], rgb[2]);
            } else {
                CHECK(rgb[1] - rgb[2] >= 60 && rgb[1] - rgb[0] >= 60,
                      "%s: bar2 off should be saturated green (RGB=%d,%d,%d)", ec->id, rgb[0], rgb[1], rgb[2]);
            }
            if (ec->variant_label[0] == 'n' || strcmp(ec->variant_label, "side_effect_counterexample") == 0) {
                if (ec->variant_label[0] == 'n') {
                    int rgb_on[3];
                    yuv_limited_bt709_to_rgb((int)img_y(on, pts[i][0], pts[i][1]),
                                             (int)img_u(on, pts[i][0], pts[i][1]),
                                             (int)img_v(on, pts[i][0], pts[i][1]), rgb_on);
                    CHECK(rgb_on[0] == rgb[0] && rgb_on[1] == rgb[1] && rgb_on[2] == rgb[2],
                          "%s: nochange guard color must equal off", ec->id);
                } else {
                    int rgb_on[3];
                    int spread;
                    yuv_limited_bt709_to_rgb((int)img_y(on, pts[i][0], pts[i][1]),
                                             (int)img_u(on, pts[i][0], pts[i][1]),
                                             (int)img_v(on, pts[i][0], pts[i][1]), rgb_on);
                    spread = rgb_on[0] > rgb_on[1] ? rgb_on[0] - rgb_on[1] : rgb_on[1] - rgb_on[0];
                    if (rgb_on[2] - rgb_on[0] > spread) {
                        spread = rgb_on[2] - rgb_on[0];
                    }
                    if (rgb_on[0] - rgb_on[2] > spread) {
                        spread = rgb_on[0] - rgb_on[2];
                    }
                    CHECK(spread <= 1, "%s: sidefx guard should be neutral gray (RGB=%d,%d,%d)", ec->id, rgb_on[0],
                          rgb_on[1], rgb_on[2]);
                }
            }
        }
    }

    /* Count structured chroma edges per row inside guard (expected 4). */
    {
        uint32_t row = gr.y / 2u;
        uint32_t edges = 0;
        for (cx = gr.x / 2u; cx + 1u < (gr.x + gr.w) / 2u; ++cx) {
            size_t p0 = Y_BYTES + (size_t)row * CASE_W + (size_t)cx * 2u;
            size_t p1 = p0 + 2u;
            int diff = iabs((int)off->buf[p1] - (int)off->buf[p0]) +
                       iabs((int)off->buf[p1 + 1u] - (int)off->buf[p0 + 1u]);
            if (diff >= 50) {
                ++edges;
            }
        }
        CHECK(edges == 4u, "%s: off guard row should have 4 strong chroma edges (found=%u)", ec->id,
              (unsigned)edges);
    }

    if (g_print_keys) {
        (void)printf("KEY %s: primary_chroma_rms off=%.3f on=%.3f; guard_chroma_l1 off=%.2f on=%.2f; "
                     "guard_chroma_grad off=%.2f on=%.2f\n",
                     ec->id, off_rms, on_rms, off_l1, on_l1, off_grad, on_grad);
    }
}

static int max_adj_diff_row(const nv12_img *im, t_rect r, int *interior_count)
{
    int maxdiff = 0;
    int interior = 0;
    uint32_t x;
    int prev = (int)img_y(im, r.x, 32u);
    for (x = r.x + 1u; x < r.x + r.w; ++x) {
        int cur = (int)img_y(im, x, 32u);
        int d = iabs(cur - prev);
        if (d > maxdiff) {
            maxdiff = d;
        }
        prev = cur;
    }
    for (x = r.x; x < r.x + r.w; ++x) {
        int v = (int)img_y(im, x, 32u);
        if (v > 72 && v < 184) {
            ++interior;
        }
    }
    *interior_count = interior;
    return maxdiff;
}

static void check_sharpness(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    t_rect pr = primary_rect(ec);
    t_rect gr = guard_rect(ec);
    uint32_t x;
    uint32_t y;
    size_t i;
    int p_off_min;
    int p_off_max;
    int p_on_min;
    int p_on_max;
    int off_interior;
    int on_interior;
    int off_maxdiff;
    int on_maxdiff;
    int nonconst_primary_off = 0;
    int nonconst_primary_on = 0;
    int uv_bad = 0;
    int off_low_cols = 0;
    int off_high_cols = 0;
    int on_low_cols = 0;
    int on_high_cols = 0;
    int guard_outside_band = 0;
    double g_off_mean = rect_mean_y(off, gr);
    double g_on_mean = rect_mean_y(on, gr);
    double g_off_var = rect_var_y(off, gr, g_off_mean);
    double g_on_var = rect_var_y(on, gr, g_on_mean);
    double g_off_std = sqrt_approx(g_off_var);
    double g_on_std = sqrt_approx(g_on_var);
    int g_on_min = 0;
    int g_on_max = 0;

    for (i = Y_BYTES; i < FRAME_BYTES; ++i) {
        if (off->buf[i] != 128u || on->buf[i] != 128u) {
            ++uv_bad;
        }
    }
    CHECK(uv_bad == 0, "%s: sharpness UV must be neutral 128 (bad=%d)", ec->id, uv_bad);
    rect_minmax_y(off, pr, &p_off_min, &p_off_max);
    rect_minmax_y(on, pr, &p_on_min, &p_on_max);
    rect_minmax_y(on, gr, &g_on_min, &g_on_max);
    /* Whole-frame min/max (no clipping anywhere). */
    {
        int f_off_min;
        int f_off_max;
        int f_on_min;
        int f_on_max;
        t_rect full;
        full.x = 0;
        full.y = 0;
        full.w = CASE_W;
        full.h = CASE_H;
        rect_minmax_y(off, full, &f_off_min, &f_off_max);
        rect_minmax_y(on, full, &f_on_min, &f_on_max);
        CHECK(f_off_min == 72 && f_off_max == 184, "%s: off whole-frame Y [%d,%d] expected [72,184]", ec->id,
              f_off_min, f_off_max);
        CHECK(f_off_min > 16 && f_off_max < 235 && f_on_min > 16 && f_on_max < 235,
              "%s: sharpness must stay non-clipped inside limited range (off=[%d,%d] on=[%d,%d])", ec->id,
              f_off_min, f_off_max, f_on_min, f_on_max);
        if (strcmp(ec->variant_label, "positive") == 0) {
            CHECK(f_on_min == 72 && f_on_max == 184,
                  "%s: positive sharpening must not overshoot/clip ([%d,%d])", ec->id, f_on_min, f_on_max);
        } else if (strcmp(ec->variant_label, "side_effect_counterexample") == 0) {
            CHECK(f_on_min == 72 && f_on_max == 220, "%s: sidefx whole-frame Y [%d,%d] expected [72,220]", ec->id,
                  f_on_min, f_on_max);
        }
    }
    CHECK(p_off_min == 72 && p_off_max == 184, "%s: off primary Y [%d,%d] expected [72,184]", ec->id, p_off_min,
          p_off_max);
    if (strcmp(ec->variant_label, "positive") == 0) {
        CHECK(p_on_min == 72 && p_on_max == 184, "%s: positive primary Y [%d,%d] expected [72,184]", ec->id,
              p_on_min, p_on_max);
    } else if (strcmp(ec->variant_label, "side_effect_counterexample") == 0) {
        CHECK(p_on_min == 72 && p_on_max == 220, "%s: sidefx primary Y [%d,%d] expected [72,220]", ec->id,
              p_on_min, p_on_max);
    }

    for (x = pr.x; x < pr.x + pr.w; ++x) {
        uint8_t ref_off = img_y(off, x, pr.y);
        uint8_t ref_on = img_y(on, x, pr.y);
        for (y = pr.y + 1u; y < pr.y + pr.h; ++y) {
            if (img_y(off, x, y) != ref_off) {
                ++nonconst_primary_off;
            }
            if (img_y(on, x, y) != ref_on) {
                ++nonconst_primary_on;
            }
        }
    }
    CHECK(nonconst_primary_off == 0 && nonconst_primary_on == 0,
          "%s: primary edge must be vertically invariant (off_bad=%d on_bad=%d)", ec->id, nonconst_primary_off,
          nonconst_primary_on);
    off_maxdiff = max_adj_diff_row(off, pr, &off_interior);
    on_maxdiff = max_adj_diff_row(on, pr, &on_interior);
    CHECK(off_maxdiff == 14 && off_interior == 8,
          "%s: off edge expected max step 14 and 8 interior ramp cols (max=%d interior=%d)", ec->id, off_maxdiff,
          off_interior);

    /* Both sides of the primary edge must expose consistent steady plateau
     * values in A and B (low=72 on the left, high=184 on the right); the
     * transitions between them may narrow/overshoot, but the plateaus must
     * remain the same physical levels and occupy enough of both halves. */
    for (x = pr.x; x < pr.x + pr.w; ++x) {
        int voff = (int)img_y(off, x, 32u);
        int von = (int)img_y(on, x, 32u);
        if (voff == 72) {
            ++off_low_cols;
        }
        if (voff == 184) {
            ++off_high_cols;
        }
        if (von == 72) {
            ++on_low_cols;
        }
        if (von == 184) {
            ++on_high_cols;
        }
    }
    CHECK(off_low_cols >= 4 && off_high_cols >= 4 && on_low_cols >= 4 && on_high_cols >= 4,
          "%s: both arms need steady low(72) and high(184) plateaus in primary "
          "(off low/high=%d/%d on low/high=%d/%d)",
          ec->id, off_low_cols, off_high_cols, on_low_cols, on_high_cols);
    CHECK(img_y(off, pr.x, 32u) == 72u && img_y(on, pr.x, 32u) == 72u &&
              img_y(off, pr.x + pr.w - 1u, 32u) == 184u && img_y(on, pr.x + pr.w - 1u, 32u) == 184u,
          "%s: left plateau must be 72 and right plateau 184 in both arms", ec->id);

    if (ec->variant_label[0] != 'n') {
        CHECK(on_maxdiff >= 100 && on_interior == 0,
              "%s: on edge must narrow to 1px step (max_step=%d interior=%d)", ec->id, on_maxdiff, on_interior);
        if (strcmp(ec->variant_label, "positive") == 0) {
            CHECK(on_maxdiff == 112, "%s: positive step max gradient %d expected 112", ec->id, on_maxdiff);
            CHECK(near_d(g_on_std, 0.0, 0.001) && near_d(g_on_mean, 184.0, 0.001),
                  "%s: positive guard flat must stay clean 184 (mean=%.3f std=%.3f)", ec->id, g_on_mean, g_on_std);
            CHECK(g_on_min == 184 && g_on_max == 184, "%s: positive guard min/max [%d,%d] expected 184/184", ec->id,
                  g_on_min, g_on_max);
        } else {
            CHECK(on_maxdiff == 148, "%s: sidefx primary step max gradient %d expected 148", ec->id, on_maxdiff);
            {
                int narrow_ok = 1;
                int overshoot_pixels = 0;
                for (y = pr.y; y < pr.y + pr.h; ++y) {
                    for (x = pr.x; x < pr.x + pr.w; ++x) {
                        int v = (int)img_y(on, x, y);
                        if (x < 48u) {
                            if (v != 72) {
                                narrow_ok = 0;
                            }
                        } else if (x == 48u) {
                            if (v != 220) {
                                narrow_ok = 0;
                            }
                        } else if (v != 184) {
                            narrow_ok = 0;
                        }
                        if (v > 184) {
                            ++overshoot_pixels;
                        }
                    }
                }
                CHECK(narrow_ok, "%s: sidefx primary must be 72 left, x48=220 overshoot, x49..55=184 plateau",
                      ec->id);
                CHECK(overshoot_pixels == (int)pr.h,
                      "%s: sidefx primary overshoot must be exactly one narrow edge column (pixels=%d expected %u)",
                      ec->id, overshoot_pixels, (unsigned)pr.h);
            }
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    int v = (int)img_y(on, x, y);
                    if (v < 177 || v > 191) {
                        ++guard_outside_band;
                    }
                }
            }
            CHECK(guard_outside_band == 0,
                  "%s: sidefx guard must be actual flat 184 plateau + noise band [177,191] (outside=%d)",
                  ec->id, guard_outside_band);
            CHECK(g_on_min >= 177 && g_on_max <= 191 && g_on_min <= 178 && g_on_max >= 190,
                  "%s: sidefx guard noise must span plateau +/-7 (min=%d max=%d)", ec->id, g_on_min, g_on_max);
            CHECK(near_d(g_on_mean, 184.0, 0.5),
                  "%s: sidefx guard mean %.3f must stay centered on flat plateau 184", ec->id, g_on_mean);
            CHECK(g_on_std >= 3.0 && g_on_std <= 5.0 && g_on_var >= 8.0 && g_on_var <= 25.0,
                  "%s: sidefx guard noise std %.3f expected ~4.32 (var %.2f) on flat plateau", ec->id, g_on_std,
                  g_on_var);
        }
    } else {
        CHECK(on_maxdiff == off_maxdiff && on_interior == off_interior,
              "%s: nochange edge stats must equal off", ec->id);
        CHECK(near_d(g_on_std, g_off_std, 0.001) && near_d(g_on_mean, g_off_mean, 0.001),
              "%s: nochange guard stats must equal off", ec->id);
    }
    if (g_print_keys) {
        (void)printf("KEY %s: edge_maxstep off=%d on=%d; edge_interior off=%d on=%d; guard_mean off=%.3f on=%.3f; "
                     "guard_std off=%.3f on=%.3f; guard_max on=%d\n",
                     ec->id, off_maxdiff, on_maxdiff, off_interior, on_interior, g_off_mean, g_on_mean, g_off_std,
                     g_on_std, g_on_max);
    }
}

static void check_dpc(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    t_rect pr = primary_rect(ec);
    t_rect gr = guard_rect(ec);
    uint32_t x;
    uint32_t y;
    int nonbg = 0;
    int bright = 0;
    int dark = 0;
    int pmin = 255;
    int pmax = 0;
    int maxdev = 0;
    int components;
    int singles;
    int maxsize;
    int g_bright = 0;
    int g_dark = 0;
    int g_min = 255;
    int g_max = 0;
    int on_nonbg = 0;
    int line_bright_ok = 1;
    int line_dark_ok = 1;
    int spot_ok = 1;
    double guard_diff = rect_mean_abs_diff_vs_const_y(off, gr, 128);
    double guard_pair_diff = 0.0;

    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            int v = (int)img_y(off, x, y);
            int dev = iabs(v - 128);
            if (v != 128) {
                ++nonbg;
            }
            if (v > 128) {
                ++bright;
            }
            if (v < 128) {
                ++dark;
            }
            if (v < pmin) {
                pmin = v;
            }
            if (v > pmax) {
                pmax = v;
            }
            if (dev > maxdev) {
                maxdev = dev;
            }
            if (img_y(on, x, y) != 128u) {
                ++on_nonbg;
            }
        }
    }
    analyze_components_y(off, pr, MASK_NON_128, &components, &singles, &maxsize);
    CHECK(nonbg == 21 && bright == 11 && dark == 10,
          "%s: off primary defects expected 21 pixels (11 bright/10 dark), got %d (%d/%d)", ec->id, nonbg, bright,
          dark);
    CHECK(pmin == 24 && pmax == 232 && maxdev == 104,
          "%s: off primary defect range expected [24,232] maxdev 104, got [%d,%d] dev %d", ec->id, pmin, pmax,
          maxdev);
    CHECK(components == 12 && singles == 8 && maxsize == 4,
          "%s: off primary components expected 12/8 singles/max4, got %d/%d/%d", ec->id, components, singles,
          maxsize);

    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            int v = (int)img_y(off, x, y);
            guard_pair_diff += (double)iabs(v - (int)img_y(on, x, y));
            if (v >= 180) {
                ++g_bright;
            }
            if (v <= 80) {
                ++g_dark;
            }
            if (v < g_min) {
                g_min = v;
            }
            if (v > g_max) {
                g_max = v;
            }
        }
    }
    guard_pair_diff /= (double)(gr.w * gr.h);
    CHECK(g_bright == 48 && g_dark == 40 && g_min == 52 && g_max == 218,
          "%s: off guard detail expected bright48 dark40 min52 max218, got %d/%d/%d/%d", ec->id, g_bright, g_dark,
          g_min, g_max);
    for (y = 12u; y <= 51u; ++y) {
        if (img_y(off, 68u, y) != 204u) {
            line_bright_ok = 0;
        }
        if (img_y(off, 72u, y) != 52u) {
            line_dark_ok = 0;
        }
    }
    if (img_y(off, 78u, 16u) != 212u || img_y(off, 79u, 17u) != 212u || img_y(off, 80u, 40u) != 218u ||
        img_y(off, 81u, 41u) != 218u) {
        spot_ok = 0;
    }
    CHECK(line_bright_ok && line_dark_ok && spot_ok,
          "%s: off guard real 1px lines and 2x2 spots must match fixed values", ec->id);

    if (ec->variant_label[0] == 'n') {
        CHECK(on_nonbg == nonbg, "%s: nochange defect count must equal off", ec->id);
    } else {
        CHECK(on_nonbg == 0, "%s: on primary defects must be fully corrected (non-bg=%d)", ec->id, on_nonbg);
        if (strcmp(ec->variant_label, "positive") == 0) {
            int guard_mismatch = 0;
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    if (img_y(off, x, y) != img_y(on, x, y)) {
                        ++guard_mismatch;
                    }
                }
            }
            CHECK(guard_mismatch == 0, "%s: positive guard detail must be preserved exactly (mismatch=%d)", ec->id,
                  guard_mismatch);
        } else {
            int on_g_bright = 0;
            int on_g_min = 255;
            int on_g_max = 0;
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    int v = (int)img_y(on, x, y);
                    if (v >= 180) {
                        ++on_g_bright;
                    }
                    if (v < on_g_min) {
                        on_g_min = v;
                    }
                    if (v > on_g_max) {
                        on_g_max = v;
                    }
                }
            }
            CHECK(on_g_bright == 0 && on_g_min == 128 && on_g_max == 128,
                  "%s: sidefx guard detail must be erased to 128 (bright=%d range=[%d,%d])", ec->id, on_g_bright,
                  on_g_min, on_g_max);
            CHECK(near_d(guard_diff, 6776.0 / 1152.0, 0.01),
                  "%s: sidefx erased guard mean |off-128| %.4f expected %.4f", ec->id, guard_diff,
                  6776.0 / 1152.0);
            CHECK(near_d(guard_pair_diff, 6776.0 / 1152.0, 0.01),
                  "%s: sidefx guard mean |off-on| %.4f expected %.4f", ec->id, guard_pair_diff, 6776.0 / 1152.0);
        }
    }
    if (g_print_keys) {
        (void)printf("KEY %s: defects off=%d (components=%d singles=%d max=%d) on_nonbg=%d; "
                     "guard detail bright=%d dark=%d; guard_pair_diff=%.4f\n",
                     ec->id, nonbg, components, singles, maxsize, on_nonbg, g_bright, g_dark, guard_pair_diff);
    }
}

static void check_despike(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    t_rect pr = primary_rect(ec);
    t_rect gr = guard_rect(ec);
    uint32_t x;
    uint32_t y;
    int spikes = 0;
    int bright = 0;
    int dark = 0;
    int pmin = 255;
    int pmax = 0;
    int components;
    int singles;
    int maxsize;
    int neighbor_violations = 0;
    int on_nonbg = 0;
    int g_bright = 0;
    int g_min = 255;
    int g_max = 0;
    double g_bright_sum = 0.0;
    int g_components;
    int g_singles;
    int g_maxsize;
    double guard_diff = rect_mean_abs_diff_vs_const_y(off, gr, 128);
    double guard_pair_diff = 0.0;

    for (y = pr.y; y < pr.y + pr.h; ++y) {
        for (x = pr.x; x < pr.x + pr.w; ++x) {
            int v = (int)img_y(off, x, y);
            int dev = iabs(v - 128);
            if (dev >= 80) {
                int dx;
                int dy;
                ++spikes;
                if (v > 128) {
                    ++bright;
                } else {
                    ++dark;
                }
                if (v < pmin) {
                    pmin = v;
                }
                if (v > pmax) {
                    pmax = v;
                }
                for (dy = -1; dy <= 1; ++dy) {
                    for (dx = -1; dx <= 1; ++dx) {
                        int nx;
                        int ny;
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        nx = (int)x + dx;
                        ny = (int)y + dy;
                        if (nx >= 0 && nx < (int)CASE_W && ny >= 0 && ny < (int)CASE_H) {
                            if (iabs((int)img_y(off, (uint32_t)nx, (uint32_t)ny) - 128) >= 80) {
                                ++neighbor_violations;
                            }
                        }
                    }
                }
            }
            if (img_y(on, x, y) != 128u) {
                ++on_nonbg;
            }
        }
    }
    analyze_components_y(off, pr, MASK_ABS_DEV_GE_80, &components, &singles, &maxsize);
    CHECK(spikes == 24 && bright == 12 && dark == 12 && pmin == 24 && pmax == 232,
          "%s: off primary impulses expected 24 (12/12) range [24,232], got %d (%d/%d) [%d,%d]", ec->id, spikes,
          bright, dark, pmin, pmax);
    CHECK(components == 24 && singles == 24 && maxsize == 1,
          "%s: off impulses must be isolated 1px components, got comps=%d singles=%d max=%d", ec->id, components,
          singles, maxsize);
    CHECK(neighbor_violations == 0, "%s: off impulses must have no 8-neighbor impulse (violations=%d)", ec->id,
          neighbor_violations);

    for (y = gr.y; y < gr.y + gr.h; ++y) {
        for (x = gr.x; x < gr.x + gr.w; ++x) {
            int v = (int)img_y(off, x, y);
            guard_pair_diff += (double)iabs(v - (int)img_y(on, x, y));
            if (v >= 180) {
                ++g_bright;
                g_bright_sum += (double)v;
            }
            if (v < g_min) {
                g_min = v;
            }
            if (v > g_max) {
                g_max = v;
            }
        }
    }
    guard_pair_diff /= (double)(gr.w * gr.h);
    analyze_components_y(off, gr, MASK_BRIGHT_GE_180, &g_components, &g_singles, &g_maxsize);
    CHECK(g_bright == 96 && g_min == 128 && g_max == 226,
          "%s: off guard highlights expected 96 bright px max226 min128, got %d/%d/%d", ec->id, g_bright, g_min,
          g_max);
    CHECK(near_d(g_bright_sum / (double)g_bright, 213.0, 0.001),
          "%s: off guard bright spots mean %.3f expected 213.0", ec->id, g_bright_sum / (double)g_bright);
    CHECK(g_components == 6 && g_singles == 0 && g_maxsize == 16,
          "%s: off guard highlights must be 6 real 4x4 spots (comps=%d singles=%d max=%d)", ec->id, g_components,
          g_singles, g_maxsize);

    if (ec->variant_label[0] == 'n') {
        CHECK(on_nonbg == spikes, "%s: nochange impulse count must equal off", ec->id);
    } else {
        CHECK(on_nonbg == 0, "%s: on primary impulses must be fully removed (non-bg=%d)", ec->id, on_nonbg);
        if (strcmp(ec->variant_label, "positive") == 0) {
            int guard_mismatch = 0;
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    if (img_y(off, x, y) != img_y(on, x, y)) {
                        ++guard_mismatch;
                    }
                }
            }
            CHECK(guard_mismatch == 0, "%s: positive highlights must be preserved exactly (mismatch=%d)", ec->id,
                  guard_mismatch);
        } else {
            int on_g_bright = 0;
            int on_g_min = 255;
            int on_g_max = 0;
            for (y = gr.y; y < gr.y + gr.h; ++y) {
                for (x = gr.x; x < gr.x + gr.w; ++x) {
                    int v = (int)img_y(on, x, y);
                    if (v >= 180) {
                        ++on_g_bright;
                    }
                    if (v < on_g_min) {
                        on_g_min = v;
                    }
                    if (v > on_g_max) {
                        on_g_max = v;
                    }
                }
            }
            CHECK(on_g_bright == 0 && on_g_min == 128 && on_g_max == 128,
                  "%s: sidefx guard highlights must be erased to 128 (bright=%d range=[%d,%d])", ec->id,
                  on_g_bright, on_g_min, on_g_max);
            CHECK(near_d(guard_diff, 8160.0 / 1152.0, 0.01),
                  "%s: sidefx erased guard mean |off-128| %.4f expected %.4f", ec->id, guard_diff,
                  8160.0 / 1152.0);
            CHECK(near_d(guard_pair_diff, 8160.0 / 1152.0, 0.01),
                  "%s: sidefx guard mean |off-on| %.4f expected %.4f", ec->id, guard_pair_diff, 8160.0 / 1152.0);
        }
    }
    if (g_print_keys) {
        (void)printf("KEY %s: impulses off=%d (components=%d singles=%d max=%d) on_nonbg=%d; "
                     "guard highlights bright=%d comps=%d mean=%.2f max=%d; guard_pair_diff=%.4f\n",
                     ec->id, spikes, components, singles, maxsize, on_nonbg, g_bright, g_components,
                     g_bright_sum / (double)g_bright, g_max, guard_pair_diff);
    }
}

static void verify_case_pixels(const expected_case *ec, const nv12_img *off, const nv12_img *on)
{
    uint32_t x;
    uint32_t y;
    int off_on_equal = memcmp(off->buf, on->buf, FRAME_BYTES) == 0;
    int diff_primary = 0;
    int diff_guard = 0;
    int diff_outside_primary = 0;
    int diff_outside_both = 0;
    int is_nochange = (strcmp(ec->variant_label, "nochange_counterexample") == 0);
    int is_positive = (strcmp(ec->variant_label, "positive") == 0);
    int is_sharpness = (strcmp(ec->module, "sharpness") == 0);

    if (is_nochange) {
        CHECK(off_on_equal, "%s: nochange arm_b must be byte-identical to arm_a", ec->id);
    } else {
        CHECK(!off_on_equal, "%s: on must differ from off", ec->id);
    }
    for (y = 0; y < CASE_H; ++y) {
        for (x = 0; x < CASE_W; ++x) {
            int ip = in_rect_expected(x, y, ec, 0);
            int ig = in_rect_expected(x, y, ec, 1);
            int allowed_outside = 0;
            int same = img_y(off, x, y) == img_y(on, x, y) && img_u(off, x, y) == img_u(on, x, y) &&
                       img_v(off, x, y) == img_v(on, x, y);
            if (is_sharpness) {
                /* The single vertical transition spans the full frame height,
                 * so its changed columns legitimately extend outside the
                 * ROI y-range; only columns inside the primary (positive)
                 * or primary+guard (sidefx) column spans may change. */
                int in_primary_cols = x >= ec->primary_x && x < ec->primary_x + ec->primary_w;
                int in_guard_cols = x >= ec->guard_x && x < ec->guard_x + ec->guard_w;
                allowed_outside = is_positive ? in_primary_cols : (in_primary_cols || in_guard_cols);
            }
            if (!same) {
                if (ip) {
                    ++diff_primary;
                }
                if (ig) {
                    ++diff_guard;
                }
                if (!ip && !allowed_outside) {
                    ++diff_outside_primary;
                }
                if (!ip && !ig) {
                    if (!allowed_outside) {
                        ++diff_outside_both;
                    }
                }
            }
        }
    }
    if (is_positive) {
        CHECK(diff_primary > 0, "%s: positive must change primary targets", ec->id);
        CHECK(diff_guard == 0, "%s: positive must leave guard untouched", ec->id);
        CHECK(diff_outside_primary == 0, "%s: positive must leave pixels outside primary untouched", ec->id);
    } else if (!is_nochange) {
        CHECK(diff_primary > 0, "%s: sidefx must improve primary targets", ec->id);
        CHECK(diff_guard > 0, "%s: sidefx must show guard side-effect", ec->id);
        CHECK(diff_outside_both == 0, "%s: sidefx must leave pixels outside primary+guard untouched", ec->id);
    } else {
        CHECK(diff_primary == 0 && diff_guard == 0 && diff_outside_both == 0,
              "%s: nochange must not change any pixel", ec->id);
    }

    if (strcmp(ec->module, "luma_nr") == 0) {
        check_luma_nr(ec, off, on);
    } else if (strcmp(ec->module, "chroma_nr") == 0) {
        check_chroma_nr(ec, off, on);
    } else if (strcmp(ec->module, "sharpness") == 0) {
        check_sharpness(ec, off, on);
    } else if (strcmp(ec->module, "dpc") == 0) {
        check_dpc(ec, off, on);
    } else if (strcmp(ec->module, "despike") == 0) {
        check_despike(ec, off, on);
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
    int primary_seen = 0;
    int guard_seen = 0;
    size_t i;
    t_rect pr;
    t_rect gr;

    CHECK(m->roi_count == 2u, "%s: expected exactly 2 ROIs (primary+guard), got %u", ec->id,
          (unsigned)m->roi_count);
    if (m->roi_count != 2u) {
        return;
    }
    pr.x = m->rois[0].x;
    pr.y = m->rois[0].y;
    pr.w = m->rois[0].width;
    pr.h = m->rois[0].height;
    gr.x = m->rois[1].x;
    gr.y = m->rois[1].y;
    gr.w = m->rois[1].width;
    gr.h = m->rois[1].height;
    for (i = 0; i < m->roi_count; ++i) {
        const t_roi *r = &m->rois[i];
        CHECK(name_is_safe(r->name), "%s: unsafe ROI name", ec->id);
        CHECK((r->x % 2u) == 0u && (r->y % 2u) == 0u && (r->width % 2u) == 0u && (r->height % 2u) == 0u,
              "%s: ROI %s boundaries must be even (x=%u y=%u w=%u h=%u)", ec->id, r->name, (unsigned)r->x,
              (unsigned)r->y, (unsigned)r->width, (unsigned)r->height);
        CHECK(r->width >= 8u && r->height >= 8u, "%s: ROI %s needs sampling space (w=%u h=%u)", ec->id, r->name,
              (unsigned)r->width, (unsigned)r->height);
        CHECK(r->x + r->width <= CASE_W && r->y + r->height <= CASE_H,
              "%s: ROI %s out of frame", ec->id, r->name);
    }
    for (i = 0; i < m->roi_count; ++i) {
        const t_roi *r = &m->rois[i];
        if (strcmp(r->role, "primary") == 0) {
            ++primary_seen;
            CHECK(strcmp(r->name, ec->primary_name) == 0 && r->x == ec->primary_x && r->y == ec->primary_y &&
                      r->width == ec->primary_w && r->height == ec->primary_h,
                  "%s: primary ROI must be %s (%u,%u,%u,%u), got %s (%u,%u,%u,%u)", ec->id, ec->primary_name,
                  (unsigned)ec->primary_x, (unsigned)ec->primary_y, (unsigned)ec->primary_w,
                  (unsigned)ec->primary_h, r->name, (unsigned)r->x, (unsigned)r->y, (unsigned)r->width,
                  (unsigned)r->height);
        } else if (strcmp(r->role, "guard") == 0) {
            ++guard_seen;
            CHECK(strcmp(r->name, ec->guard_name) == 0 && r->x == ec->guard_x && r->y == ec->guard_y &&
                      r->width == ec->guard_w && r->height == ec->guard_h,
                  "%s: guard ROI must be %s (%u,%u,%u,%u), got %s (%u,%u,%u,%u)", ec->id, ec->guard_name,
                  (unsigned)ec->guard_x, (unsigned)ec->guard_y, (unsigned)ec->guard_w, (unsigned)ec->guard_h,
                  r->name, (unsigned)r->x, (unsigned)r->y, (unsigned)r->width, (unsigned)r->height);
        } else {
            CHECK(0, "%s: invalid ROI role '%s'", ec->id, r->role);
        }
    }
    CHECK(primary_seen == 1 && guard_seen == 1, "%s: requires one primary and one guard ROI (got %d/%d)", ec->id,
          primary_seen, guard_seen);
    {
        int overlap = !(pr.x + pr.w <= gr.x || gr.x + gr.w <= pr.x || pr.y + pr.h <= gr.y ||
                        gr.y + gr.h <= pr.y);
        CHECK(!overlap, "%s: primary and guard ROIs must not overlap", ec->id);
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
    (void)snprintf(expected_source_id, sizeof(expected_source_id), "isp-eval-synth-detail/0.2.0/%s", ec->id);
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
    if (strcmp(ec->variant_label, "nochange_counterexample") == 0) {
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

    scan_tree(root, &sc);
    CHECK(sc.error[0] == '\0', "scan of '%s' failed: %s", root, sc.error);
    if (sc.error[0] != '\0') {
        return;
    }
    expected_count = build_expected_files(expected, TEST_MAX_FILES);
    CHECK(sc.count == expected_count, "%s: expected %u files, found %u", root, (unsigned)expected_count,
          (unsigned)sc.count);
    for (i = 0; i < sc.count && i < expected_count; ++i) {
        char p[TEST_MAX_PATH * 2];
        struct stat st;
        CHECK(strcmp(sc.entries[i], expected[i]) == 0, "%s: unexpected file '%s' (expected '%s')", root,
              sc.entries[i], expected[i]);
        (void)snprintf(p, sizeof(p), "%s/%s", root, sc.entries[i]);
        CHECK(stat(p, &st) == 0, "%s: stat failed for '%s'", root, p);
        if (stat(p, &st) == 0) {
            total_bytes += (long long)st.st_size;
            if (strstr(sc.entries[i], "/media/") != NULL) {
                media_bytes += (long long)st.st_size;
            }
        }
    }
    CHECK(media_bytes == 30LL * (long long)FRAME_BYTES,
          "%s: total media bytes %lld expected %lld", root, media_bytes, 30LL * (long long)FRAME_BYTES);
    CHECK(total_bytes > media_bytes && total_bytes <= media_bytes + 60000LL,
          "%s: total tree size %lld bytes outside expected small budget (media %lld)", root, total_bytes,
          media_bytes);
    if (g_print_keys) {
        (void)printf("TREE %s: %u files, media=%ld bytes, total=%ld bytes\n", root, (unsigned)sc.count,
                     (long)media_bytes, (long)total_bytes);
    }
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
/* Generator safety tests                                                    */
/* ------------------------------------------------------------------------- */

static void test_registry(void)
{
    size_t count = isp_eval_synth_detail_case_count();
    size_t i;
    size_t j;
    const char *version = isp_eval_synth_detail_version();

    CHECK(count == EXPECTED_CASE_COUNT, "generator reports %u cases, expected %u", (unsigned)count,
          (unsigned)EXPECTED_CASE_COUNT);
    CHECK(version != NULL && strcmp(version, "0.2.0") == 0, "generator version should be 0.2.0");
    CHECK(isp_eval_synth_detail_case_id(99999u) == NULL, "out-of-range case index must return NULL");
    for (i = 0; i < EXPECTED_CASE_COUNT; ++i) {
        int found = 0;
        for (j = 0; j < count; ++j) {
            const char *cid = isp_eval_synth_detail_case_id(j);
            if (cid != NULL && strcmp(cid, g_expected[i].id) == 0) {
                found = 1;
            }
        }
        CHECK(found, "expected case '%s' missing from generator registry", g_expected[i].id);
    }
    for (j = 0; j < count; ++j) {
        const char *cid = isp_eval_synth_detail_case_id(j);
        CHECK(cid != NULL && find_expected(cid) != NULL, "unexpected registry case '%s'",
              cid != NULL ? cid : "(null)");
    }
}

static void test_bad_args(void)
{
    char err[128] = "";
    char long_path[2200];

    CHECK(isp_eval_synth_detail_generate(NULL, err, sizeof(err)) != 0, "NULL out dir must fail");
    CHECK(err[0] != '\0', "NULL out dir should set an error message");
    CHECK(isp_eval_synth_detail_generate("", err, sizeof(err)) != 0, "empty out dir must fail");
    CHECK(isp_eval_synth_detail_generate(NULL, NULL, 0) != 0, "NULL/zero error buffer must not crash");
    memset(long_path, 'x', sizeof(long_path) - 1u);
    long_path[sizeof(long_path) - 1u] = '\0';
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate(long_path, err, sizeof(err)) != 0, "overlong out path must fail");
    CHECK(err[0] != '\0', "overlong path should set an error message");
}

static void test_generate_and_replay(void)
{
    char err[512] = "";
    scan_ctx sa;
    scan_ctx sb;
    const char *nested = "detail_nested/level2/output";
    char nested_manifest[TEST_MAX_PATH];

    CHECK(isp_eval_synth_detail_generate("detail_a", err, sizeof(err)) == 0, "generate detail_a failed: %s", err);
    CHECK(isp_eval_synth_detail_generate("detail_b", err, sizeof(err)) == 0, "generate detail_b failed: %s", err);

    scan_tree("detail_a", &sa);
    scan_tree("detail_b", &sb);
    CHECK(sa.error[0] == '\0' && sb.error[0] == '\0', "scan failed: %s / %s", sa.error, sb.error);
    CHECK(sa.count == 45u, "expected 45 generated files, found %u", (unsigned)sa.count);
    CHECK(compare_scans(&sa, "detail_a", &sb, "detail_b"), "replay generation is not byte-identical");

    g_print_keys = 1;
    verify_tree_exact("detail_a");
    g_print_keys = 0;
    verify_tree_exact("detail_b");

    /* Regenerating over our own output must be deterministic and idempotent. */
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_a", err, sizeof(err)) == 0, "regenerate detail_a failed: %s", err);
    scan_tree("detail_a", &sa);
    CHECK(sa.error[0] == '\0', "rescan failed: %s", sa.error);
    CHECK(compare_scans(&sa, "detail_a", &sb, "detail_b"), "regeneration changed output bytes");

    /* Nested output path creation (parents created under --out path). */
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate(nested, err, sizeof(err)) == 0, "nested output generation failed: %s", err);
    CHECK(join_path(nested_manifest, sizeof(nested_manifest), nested, "synthetic_dpc/manifest.ini"),
          "nested path too long");
    CHECK(path_exists(nested_manifest), "nested output manifest missing");
    verify_all_cases(nested);
}

static void test_guard_refusal(void)
{
    char case_dir[TEST_MAX_PATH];
    char manifest_path[TEST_MAX_PATH * 2];
    char keep_path[TEST_MAX_PATH * 2];
    char probe[TEST_MAX_PATH * 2];
    char err[512] = "";
    const char *foreign = "# user data copy\n[manifest]\nschema = 1\n";
    const char *marker_only = "# generated by isp_eval_synth_detail 0.2.0\n[manifest]\nschema = 1\n";
    const char *file_content = "not a directory\n";
    size_t size = 0;
    uint8_t *buf;

    /* 1) Existing foreign case directory with manifest lacking our marker. */
    CHECK(make_dir_simple("detail_guard_foreign"), "cannot create guard root");
    (void)snprintf(case_dir, sizeof(case_dir), "detail_guard_foreign/synthetic_luma_nr");
    CHECK(make_dir_simple(case_dir), "cannot create foreign case dir");
    (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
    (void)snprintf(keep_path, sizeof(keep_path), "%s/keep.txt", case_dir);
    CHECK(write_text_file(manifest_path, foreign), "cannot write foreign manifest");
    CHECK(write_text_file(keep_path, "keep me\n"), "cannot write foreign file");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_foreign", err, sizeof(err)) != 0,
          "generator must refuse foreign case directory");
    CHECK(strstr(err, "refus") != NULL, "refusal error should explain guard: '%s'", err);
    buf = read_whole_file(manifest_path, &size);
    CHECK(buf != NULL && size == strlen(foreign) && memcmp(buf, foreign, size) == 0,
          "foreign manifest must be untouched");
    free(buf);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 8u && memcmp(buf, "keep me\n", 8u) == 0, "foreign keep file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "detail_guard_foreign/synthetic_chroma_nr");
    CHECK(!path_exists(probe), "other case dirs must not be created after preflight refusal");

    /* 2) Existing non-empty case dir without manifest. */
    CHECK(make_dir_simple("detail_guard_nonmanifest"), "cannot create guard2 root");
    (void)snprintf(case_dir, sizeof(case_dir), "detail_guard_nonmanifest/synthetic_dpc");
    CHECK(make_dir_simple(case_dir), "cannot create guard2 case dir");
    (void)snprintf(keep_path, sizeof(keep_path), "%s/user.bin", case_dir);
    CHECK(write_text_file(keep_path, "precious\n"), "cannot write guard2 user file");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_nonmanifest", err, sizeof(err)) != 0,
          "generator must refuse non-empty dir without manifest");
    CHECK(strstr(err, "refus") != NULL, "guard2 error should explain refusal: '%s'", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 9u && memcmp(buf, "precious\n", 9u) == 0, "guard2 user file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "detail_guard_nonmanifest/synthetic_luma_nr");
    CHECK(!path_exists(probe), "guard2 preflight must not create earlier case dirs");

    /* 3) Output path exists as a regular file. */
    CHECK(write_text_file("detail_guard_file", file_content), "cannot write guard file");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_file", err, sizeof(err)) != 0,
          "generator must refuse existing regular file as out dir");
    buf = read_whole_file("detail_guard_file", &size);
    CHECK(buf != NULL && size == strlen(file_content) && memcmp(buf, file_content, size) == 0,
          "guard file must be untouched");
    free(buf);

    /* 4) Target case path exists as a regular file. */
    CHECK(make_dir_simple("detail_guard_casefile"), "cannot create guard casefile root");
    (void)snprintf(case_dir, sizeof(case_dir), "detail_guard_casefile/synthetic_sharpness");
    CHECK(write_text_file(case_dir, file_content), "cannot write case path file");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_casefile", err, sizeof(err)) != 0,
          "generator must refuse regular file at case path");
    CHECK(strstr(err, "refus") != NULL, "case-file error should explain refusal: '%s'", err);
    buf = read_whole_file(case_dir, &size);
    CHECK(buf != NULL && size == strlen(file_content) && memcmp(buf, file_content, size) == 0,
          "case-path file must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "detail_guard_casefile/synthetic_luma_nr");
    CHECK(!path_exists(probe), "case-file preflight must not create earlier case dirs");

    /* 5) Manifest has marker but lacks the generator source_id marker. */
    CHECK(make_dir_simple("detail_guard_markeronly"), "cannot create marker-only root");
    (void)snprintf(case_dir, sizeof(case_dir), "detail_guard_markeronly/synthetic_despike");
    CHECK(make_dir_simple(case_dir), "cannot create marker-only case dir");
    (void)snprintf(manifest_path, sizeof(manifest_path), "%s/manifest.ini", case_dir);
    CHECK(write_text_file(manifest_path, marker_only), "cannot write marker-only manifest");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_markeronly", err, sizeof(err)) != 0,
          "generator must refuse manifest with partial marker");
    buf = read_whole_file(manifest_path, &size);
    CHECK(buf != NULL && size == strlen(marker_only) && memcmp(buf, marker_only, size) == 0,
          "marker-only manifest must be untouched");
    free(buf);
    (void)snprintf(probe, sizeof(probe), "detail_guard_markeronly/synthetic_luma_nr");
    CHECK(!path_exists(probe), "marker-only preflight must not create earlier case dirs");

    /* 6) Existing empty case dir is reusable; unrelated user file in root is preserved. */
    CHECK(make_dir_simple("detail_guard_empty"), "cannot create empty guard root");
    (void)snprintf(case_dir, sizeof(case_dir), "detail_guard_empty/synthetic_despike");
    CHECK(make_dir_simple(case_dir), "cannot create empty case dir");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_empty", err, sizeof(err)) == 0,
          "generator should reuse an empty case dir: %s", err);
    (void)snprintf(probe, sizeof(probe), "detail_guard_empty/synthetic_despike/manifest.ini");
    CHECK(path_exists(probe), "empty case dir was not populated");
    verify_all_cases("detail_guard_empty");

    CHECK(make_dir_simple("detail_guard_preserve"), "cannot create preserve root");
    (void)snprintf(keep_path, sizeof(keep_path), "detail_guard_preserve/keep.txt");
    CHECK(write_text_file(keep_path, "user notes\n"), "cannot write preserve user file");
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_preserve", err, sizeof(err)) == 0,
          "generator should preserve unrelated root file: %s", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 11u && memcmp(buf, "user notes\n", 11u) == 0,
          "unrelated root user file must be untouched");
    free(buf);
    verify_all_cases("detail_guard_preserve");
    /* Regeneration over our own output while keeping user file must still work. */
    err[0] = '\0';
    CHECK(isp_eval_synth_detail_generate("detail_guard_preserve", err, sizeof(err)) == 0,
          "regeneration with preserved root file failed: %s", err);
    buf = read_whole_file(keep_path, &size);
    CHECK(buf != NULL && size == 11u && memcmp(buf, "user notes\n", 11u) == 0,
          "unrelated root user file must still be untouched");
    free(buf);
}

static void cleanup_test_dirs(void)
{
    static const char *dirs[] = {
        "detail_a",          "detail_b",          "detail_nested",          "detail_guard_foreign",
        "detail_guard_nonmanifest", "detail_guard_file", "detail_guard_casefile", "detail_guard_markeronly",
        "detail_guard_empty", "detail_guard_preserve",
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
        (void)printf("synth_detail verify: %d checks, %d failures\n", g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "usage: isp_eval_test_synth_detail [--verify <out_dir>]\n");
        return 2;
    }

    cleanup_test_dirs();
    test_registry();
    test_bad_args();
    test_generate_and_replay();
    test_guard_refusal();

    (void)printf("synth_detail selfcheck: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
