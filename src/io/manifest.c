#if !defined(_WIN32) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700
#endif

#include "isp_eval/manifest.h"
#include "isp_eval/p0.h"

#include "io_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IO_LINE_MAX 2048u
#define IO_MAX_SECTION_KEYS 16u

enum section_kind {
    SEC_NONE = 0,
    SEC_MANIFEST,
    SEC_CASE,
    SEC_ARM_A,
    SEC_ARM_B,
    SEC_REF,
    SEC_ROI
};

enum source_key {
    SK_PATH = 0,
    SK_FORMAT,
    SK_WIDTH,
    SK_HEIGHT,
    SK_FRAMES,
    SK_STRIDE_Y,
    SK_STRIDE_UV,
    SK_RANGE,
    SK_MATRIX,
    SK_COUNT
};

enum manifest_key { MK_SCHEMA = 0, MK_PROVENANCE, MK_CASE_ID, MK_COUNT };

enum case_key {
    CK_MODULE = 0,
    CK_SCENE,
    CK_SOURCE_ID,
    CK_SOURCE_FRAMES,
    CK_EXPOSURE_GROUP,
    CK_ARM_A_CONFIG,
    CK_ARM_B_CONFIG,
    CK_SWITCH_CONFIRMED,
    CK_START_FRAME,
    CK_FRAME_COUNT,
    CK_WARMUP_FRAMES,
    CK_DESCRIPTION,
    CK_STATIC_SCENE_CONFIRMED,
    CK_COUNT
};

enum roi_key { RK_X = 0, RK_Y, RK_WIDTH, RK_HEIGHT, RK_ROLE, RK_COUNT };

enum ref_key { RKEY_VALID = 0, RKEY_REASON = 1 };

enum chart_key { CHART_COLS = 0, CHART_ROWS, CHART_INSET, CHART_COUNT };

typedef struct source_parse {
    isp_eval_source_spec spec;
    uint32_t lines[SK_COUNT];
    uint32_t chart_lines[CHART_COUNT];
    uint32_t chart_values[CHART_COUNT];
} source_parse;

typedef struct section_ctx {
    int kind;
    uint32_t line;
    char label[96];
    uint32_t key_line[IO_MAX_SECTION_KEYS];
    isp_eval_roi roi;
    int ref_kind;
    bool ref_valid;
    char ref_reason[ISP_EVAL_REASON_MAX];
    source_parse src;
} section_ctx;

typedef struct parse_state {
    isp_eval_manifest manifest;
    char manifest_dir[ISP_EVAL_PATH_MAX];
    bool seen_manifest;
    bool seen_case;
    bool seen_arm_a;
    bool seen_arm_b;
    bool ref_seen[ISP_EVAL_REF_KIND_COUNT];
    section_ctx ctx;
} parse_state;

static const char *const source_key_names[SK_COUNT] = {"path",    "format",  "width",  "height", "frames",
                                                       "stride_y", "stride_uv", "range", "matrix"};
static const char *const chart_key_names[CHART_COUNT] = {"chart_cols", "chart_rows", "chart_inset"};

static isp_eval_status manifest_error(isp_eval_error *err, uint32_t line, const char *fmt, ...)
{
    char detail[200];
    char message[ISP_EVAL_REASON_MAX];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    detail[sizeof(detail) - 1] = '\0';
    if (line > 0u) {
        (void)snprintf(message, sizeof(message), "line %lu: %s", (unsigned long)line, detail);
    } else {
        (void)snprintf(message, sizeof(message), "%s", detail);
    }
    return isp_eval_error_set(err, ISP_EVAL_ERR_MANIFEST, message);
}

static bool is_space_char(char ch)
{
    return ch == ' ' || ch == '\t';
}

static bool path_is_absolute(const char *path)
{
#if defined(_WIN32)
    if (path[0] == '/' || path[0] == '\\') {
        return true;
    }
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':' &&
        (path[2] == '/' || path[2] == '\\')) {
        return true;
    }
    return false;
#else
    return path[0] == '/';
#endif
}

static void normalize_slashes(char *path)
{
    char *p;

    for (p = path; *p != '\0'; ++p) {
        if (*p == '\\') {
            *p = '/';
        }
    }
}

#if !defined(_WIN32)
/* Resolve directories in filesystem order (including symlink/..), not the
 * final filename: a manifest symlink is anchored in the directory containing
 * that final link, not at its target. Unavailable media remain the concern of
 * source_open; in that case preserve all the original absolute components. */
static char *posix_resolve_parent(const char *path, bool require_parent)
{
    const char *slash = strrchr(path, '/');
    const char *leaf = slash == NULL ? path : slash + 1;
    size_t parent_len = (size_t)(leaf - path);
    size_t leaf_len = strlen(leaf);
    char *parent;
    char *physical;
    char *result;

    parent = (char *)malloc(parent_len == 0u ? sizeof(".") : parent_len + 1u);
    if (parent == NULL) {
        return NULL;
    }
    if (parent_len == 0u) {
        memcpy(parent, ".", sizeof("."));
    } else {
        /* Keep the trailing slash: a non-directory parent must not resolve. */
        memcpy(parent, path, parent_len);
        parent[parent_len] = '\0';
    }
    physical = realpath(parent, NULL);
    free(parent);
    if (physical == NULL) {
        if (require_parent || !path_is_absolute(path)) {
            return NULL;
        }
        result = (char *)malloc(strlen(path) + 1u);
        if (result != NULL) {
            strcpy(result, path);
        }
        return result;
    }

    parent_len = strlen(physical);
    result = NULL;
    if (parent_len <= SIZE_MAX - leaf_len - 2u) {
        result = (char *)malloc(parent_len + leaf_len + 2u);
        if (result != NULL) {
            memcpy(result, physical, parent_len);
            if (result[parent_len - 1u] != '/') {
                result[parent_len++] = '/';
            }
            memcpy(result + parent_len, leaf, leaf_len + 1u);
        }
    }
    free(physical);
    return result;
}
#endif

static bool compute_manifest_dir(const char *manifest_path, char *dir, size_t cap, char **open_path,
                                 isp_eval_error *err)
{
#if defined(_WIN32)
    char *abs = _fullpath(NULL, manifest_path, 0);
    (void)open_path;
#else
    char *abs = posix_resolve_parent(manifest_path, true);
#endif
    char *slash;

    if (abs == NULL) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot resolve manifest path");
        return false;
    }
#if defined(_WIN32)
    normalize_slashes(abs);
#endif
    slash = strrchr(abs, '/');
    if (slash != NULL) {
        size_t dlen = (size_t)(slash - abs) + 1u;

        if (dlen >= cap) {
            free(abs);
            (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "manifest directory path is too long");
            return false;
        }
        memcpy(dir, abs, dlen);
        dir[dlen] = '\0';
    } else {
        dir[0] = '\0';
    }
#if defined(_WIN32)
    free(abs);
#else
    *open_path = abs;
#endif
    return true;
}

static isp_eval_status resolve_path(const char *manifest_dir, const char *raw, char *out, size_t cap,
                                    const char *field_name, uint32_t line, isp_eval_error *err)
{
    size_t raw_len = strlen(raw);
    size_t dir_len = strlen(manifest_dir);
    char *candidate;
    char *resolved = NULL;
    size_t field_offset = 0u;
    size_t resolved_len;

    if (raw_len == 0u) {
        return manifest_error(err, line, "%s must not be empty", field_name);
    }
    if (raw_len >= cap) {
        return manifest_error(err, line, "%s exceeds maximum length %lu", field_name, (unsigned long)(cap - 1u));
    }
    candidate = (char *)malloc(dir_len + raw_len + 2u);
    if (candidate == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory resolving path");
    }
    if (path_is_absolute(raw)) {
        memcpy(candidate, raw, raw_len + 1u);
    } else if (dir_len > 0u) {
        memcpy(candidate, manifest_dir, dir_len);
#if defined(_WIN32)
        candidate[dir_len] = '/';
        field_offset = dir_len + 1u;
#else
        /* The native anchor includes its final slash. */
        field_offset = dir_len;
#endif
        memcpy(candidate + field_offset, raw, raw_len + 1u);
    } else {
        memcpy(candidate, raw, raw_len + 1u);
    }
#if defined(_WIN32)
    resolved = _fullpath(NULL, candidate, 0);
#else
    /* Convert separators in the INI field only, not in the native anchor. */
    normalize_slashes(candidate + field_offset);
    resolved = posix_resolve_parent(candidate, false);
#endif
    free(candidate);
    if (resolved == NULL) {
        return manifest_error(err, line, "cannot resolve %s '%s'", field_name, raw);
    }
#if defined(_WIN32)
    normalize_slashes(resolved);
#endif
    resolved_len = strlen(resolved);
    if (resolved_len >= cap) {
        free(resolved);
        return manifest_error(err, line, "resolved %s exceeds maximum path length %lu", field_name,
                              (unsigned long)(cap - 1u));
    }
    memcpy(out, resolved, resolved_len + 1u);
    free(resolved);
    return ISP_EVAL_OK;
}

static isp_eval_status copy_text_field(char *dst, size_t cap, const char *value, bool require_nonempty,
                                       const char *field, uint32_t line, isp_eval_error *err)
{
    size_t len = strlen(value);

    if (len >= cap) {
        return manifest_error(err, line, "%s exceeds maximum length %lu", field, (unsigned long)(cap - 1u));
    }
    if (require_nonempty && len == 0u) {
        return manifest_error(err, line, "%s must not be empty", field);
    }
    memcpy(dst, value, len + 1u);
    return ISP_EVAL_OK;
}

static isp_eval_status copy_ident_field(char *dst, size_t cap, const char *value, const char *field, uint32_t line,
                                        isp_eval_error *err)
{
    size_t len = strlen(value);
    size_t i;

    if (len == 0u) {
        return manifest_error(err, line, "%s must not be empty", field);
    }
    if (len >= cap) {
        return manifest_error(err, line, "%s exceeds maximum length %lu", field, (unsigned long)(cap - 1u));
    }
    for (i = 0; i < len; ++i) {
        char ch = value[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' ||
              ch == '-')) {
            return manifest_error(err, line, "%s has invalid character", field);
        }
    }
    memcpy(dst, value, len + 1u);
    return ISP_EVAL_OK;
}

static bool utf8_valid(const unsigned char *s, size_t len, const char **why)
{
    size_t i = 0;

    while (i < len) {
        unsigned char c = s[i];
        unsigned int cp;

        if (c < 0x80u) {
            i += 1u;
            continue;
        }
        if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1u >= len || (s[i + 1u] & 0xC0u) != 0x80u) {
                *why = "invalid UTF-8 sequence";
                return false;
            }
            cp = ((unsigned int)(c & 0x1Fu) << 6) | (unsigned int)(s[i + 1u] & 0x3Fu);
            if (cp >= 0x80u && cp <= 0x9Fu) {
                *why = "control character";
                return false;
            }
            i += 2u;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            if (i + 2u >= len || (s[i + 1u] & 0xC0u) != 0x80u || (s[i + 2u] & 0xC0u) != 0x80u) {
                *why = "invalid UTF-8 sequence";
                return false;
            }
            cp = ((unsigned int)(c & 0x0Fu) << 12) | ((unsigned int)(s[i + 1u] & 0x3Fu) << 6) |
                 (unsigned int)(s[i + 2u] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                *why = "invalid UTF-8 sequence";
                return false;
            }
            i += 3u;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            if (i + 3u >= len || (s[i + 1u] & 0xC0u) != 0x80u || (s[i + 2u] & 0xC0u) != 0x80u ||
                (s[i + 3u] & 0xC0u) != 0x80u) {
                *why = "invalid UTF-8 sequence";
                return false;
            }
            cp = ((unsigned int)(c & 0x07u) << 18) | ((unsigned int)(s[i + 1u] & 0x3Fu) << 12) |
                 ((unsigned int)(s[i + 2u] & 0x3Fu) << 6) | (unsigned int)(s[i + 3u] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) {
                *why = "invalid UTF-8 sequence";
                return false;
            }
            i += 4u;
        } else {
            *why = "invalid UTF-8 sequence";
            return false;
        }
    }
    return true;
}

typedef struct byte_reader {
    FILE *fp;
    unsigned char pending[3];
    int pending_len;
    int pending_pos;
} byte_reader;

static int byte_reader_next(byte_reader *br)
{
    if (br->pending_pos < br->pending_len) {
        return (int)br->pending[br->pending_pos++];
    }
    return fgetc(br->fp);
}

static void byte_reader_init(byte_reader *br, FILE *fp)
{
    int i;

    br->fp = fp;
    br->pending_len = 0;
    br->pending_pos = 0;
    for (i = 0; i < 3; ++i) {
        int c = fgetc(fp);

        if (c == EOF) {
            break;
        }
        br->pending[br->pending_len++] = (unsigned char)c;
    }
    if (br->pending_len == 3 && br->pending[0] == 0xEFu && br->pending[1] == 0xBBu && br->pending[2] == 0xBFu) {
        br->pending_len = 0;
    }
}

static isp_eval_status mark_section_key(section_ctx *ctx, unsigned int idx, const char *key, uint32_t line,
                                        isp_eval_error *err)
{
    if (idx >= IO_MAX_SECTION_KEYS) {
        return manifest_error(err, line, "internal key index overflow");
    }
    if (ctx->key_line[idx] != 0u) {
        return manifest_error(err, line, "duplicate key '%s' in [%s]", key, ctx->label);
    }
    ctx->key_line[idx] = line;
    return ISP_EVAL_OK;
}

static isp_eval_status mark_source_key(source_parse *sp, unsigned int idx, const char *key, const char *label,
                                       uint32_t line, isp_eval_error *err)
{
    if (idx >= SK_COUNT) {
        return manifest_error(err, line, "internal key index overflow");
    }
    if (sp->lines[idx] != 0u) {
        return manifest_error(err, line, "duplicate key '%s' in [%s]", key, label);
    }
    sp->lines[idx] = line;
    return ISP_EVAL_OK;
}

static isp_eval_status handle_source_key(const parse_state *ps, section_ctx *ctx, const char *key, const char *value,
                                         uint32_t line, bool *matched, isp_eval_error *err)
{
    source_parse *sp = &ctx->src;
    isp_eval_status st;

    *matched = true;
    if (strcmp(key, "path") == 0) {
        st = mark_source_key(sp, SK_PATH, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        return resolve_path(ps->manifest_dir, value, sp->spec.path, sizeof(sp->spec.path), "path", line, err);
    }
    if (strcmp(key, "format") == 0) {
        isp_eval_pixel_format fmt;

        st = mark_source_key(sp, SK_FORMAT, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!isp_eval_pixel_format_from_name(value, &fmt)) {
            return manifest_error(err, line, "[%s] invalid format '%s'", ctx->label, value);
        }
        sp->spec.format = fmt;
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "width") == 0 || strcmp(key, "height") == 0) {
        bool is_width = strcmp(key, "width") == 0;
        unsigned int idx = is_width ? (unsigned int)SK_WIDTH : (unsigned int)SK_HEIGHT;
        uint32_t v;

        st = mark_source_key(sp, idx, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!io_parse_u32(value, &v)) {
            return manifest_error(err, line, "[%s] invalid integer for %s: '%s'", ctx->label, key, value);
        }
        if (v == 0u) {
            return manifest_error(err, line, "[%s] %s must be >= 1", ctx->label, key);
        }
        if (is_width) {
            sp->spec.width = v;
        } else {
            sp->spec.height = v;
        }
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "frames") == 0) {
        uint32_t v;

        st = mark_source_key(sp, SK_FRAMES, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!io_parse_u32(value, &v)) {
            return manifest_error(err, line, "[%s] invalid integer for frames: '%s'", ctx->label, value);
        }
        if (v == 0u) {
            return manifest_error(err, line, "[%s] frames must be >= 1", ctx->label);
        }
        sp->spec.frames = v;
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "stride_y") == 0 || strcmp(key, "stride_uv") == 0) {
        bool is_y = strcmp(key, "stride_y") == 0;
        unsigned int idx = is_y ? (unsigned int)SK_STRIDE_Y : (unsigned int)SK_STRIDE_UV;
        uint32_t v;

        st = mark_source_key(sp, idx, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!io_parse_u32(value, &v)) {
            return manifest_error(err, line, "[%s] invalid integer for %s: '%s'", ctx->label, key, value);
        }
        if (is_y) {
            sp->spec.stride_y = v;
        } else {
            sp->spec.stride_uv = v;
        }
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "range") == 0) {
        isp_eval_yuv_range range;

        st = mark_source_key(sp, SK_RANGE, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!isp_eval_range_from_name(value, &range)) {
            return manifest_error(err, line, "[%s] invalid range '%s'", ctx->label, value);
        }
        sp->spec.range = range;
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "matrix") == 0) {
        isp_eval_yuv_matrix matrix;

        st = mark_source_key(sp, SK_MATRIX, key, ctx->label, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (!isp_eval_matrix_from_name(value, &matrix)) {
            return manifest_error(err, line, "[%s] invalid matrix '%s'", ctx->label, value);
        }
        sp->spec.matrix = matrix;
        return ISP_EVAL_OK;
    }
    *matched = false;
    return ISP_EVAL_OK;
}

static isp_eval_status require_source_key(const source_parse *sp, unsigned int idx, const char *label,
                                          uint32_t section_line, isp_eval_error *err)
{
    if (sp->lines[idx] == 0u) {
        return manifest_error(err, section_line, "[%s] missing required key '%s'", label, source_key_names[idx]);
    }
    return ISP_EVAL_OK;
}

static isp_eval_status finish_source(const char *label, uint32_t section_line, const source_parse *sp,
                                     isp_eval_source_spec *out, isp_eval_error *err)
{
    static const unsigned int required_base[] = {SK_PATH, SK_FORMAT, SK_WIDTH, SK_HEIGHT, SK_FRAMES};
    isp_eval_source_spec spec = sp->spec;
    size_t i;
    isp_eval_status st;

    for (i = 0; i < sizeof(required_base) / sizeof(required_base[0]); ++i) {
        st = require_source_key(sp, required_base[i], label, section_line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    if (spec.format == ISP_EVAL_PIX_NV12) {
        static const unsigned int required_nv12[] = {SK_STRIDE_Y, SK_STRIDE_UV, SK_RANGE, SK_MATRIX};
        uint64_t y_bytes;
        uint64_t uv_bytes;
        uint64_t frame_bytes;
        uint64_t total_bytes;

        for (i = 0; i < sizeof(required_nv12) / sizeof(required_nv12[0]); ++i) {
            st = require_source_key(sp, required_nv12[i], label, section_line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
        }
        if ((spec.width % 2u) != 0u) {
            return manifest_error(err, sp->lines[SK_WIDTH], "[%s] nv12 width must be even", label);
        }
        if ((spec.height % 2u) != 0u) {
            return manifest_error(err, sp->lines[SK_HEIGHT], "[%s] nv12 height must be even", label);
        }
        if (spec.stride_y < spec.width) {
            return manifest_error(err, sp->lines[SK_STRIDE_Y], "[%s] nv12 stride_y must be >= width", label);
        }
        if (spec.stride_uv < spec.width || (spec.stride_uv % 2u) != 0u) {
            return manifest_error(err, sp->lines[SK_STRIDE_UV],
                                  "[%s] nv12 stride_uv must be >= width and even", label);
        }
        if (spec.range != ISP_EVAL_RANGE_LIMITED && spec.range != ISP_EVAL_RANGE_FULL) {
            return manifest_error(err, sp->lines[SK_RANGE], "[%s] nv12 range must be limited or full", label);
        }
        if (spec.matrix != ISP_EVAL_MATRIX_BT601 && spec.matrix != ISP_EVAL_MATRIX_BT709) {
            return manifest_error(err, sp->lines[SK_MATRIX], "[%s] nv12 matrix must be bt601 or bt709", label);
        }
        if (!io_mul_u64((uint64_t)spec.stride_y, (uint64_t)spec.height, &y_bytes) ||
            !io_mul_u64((uint64_t)spec.stride_uv, (uint64_t)(spec.height / 2u), &uv_bytes) ||
            !io_add_u64(y_bytes, uv_bytes, &frame_bytes)) {
            return manifest_error(err, sp->lines[SK_STRIDE_Y], "[%s] nv12 frame size overflow", label);
        }
        if (!io_mul_u64(frame_bytes, (uint64_t)spec.frames, &total_bytes)) {
            return manifest_error(err, sp->lines[SK_FRAMES], "[%s] nv12 total size overflow", label);
        }
        if (frame_bytes > (uint64_t)(size_t)-1) {
            return manifest_error(err, sp->lines[SK_STRIDE_Y], "[%s] nv12 frame is too large", label);
        }
        *out = spec;
        return ISP_EVAL_OK;
    }
    if (spec.format == ISP_EVAL_PIX_RGB24) {
        static const unsigned int forbidden[] = {SK_STRIDE_Y, SK_STRIDE_UV, SK_RANGE, SK_MATRIX};
        uint64_t raster_bytes;

        if (spec.frames != 1u) {
            return manifest_error(err, sp->lines[SK_FRAMES], "[%s] ppm frames must be 1", label);
        }
        for (i = 0; i < sizeof(forbidden) / sizeof(forbidden[0]); ++i) {
            if (sp->lines[forbidden[i]] != 0u) {
                return manifest_error(err, sp->lines[forbidden[i]],
                                      "[%s] key '%s' is not allowed for format ppm", label,
                                      source_key_names[forbidden[i]]);
            }
        }
        if (spec.width > UINT32_MAX / 3u) {
            return manifest_error(err, sp->lines[SK_WIDTH], "[%s] ppm width overflows stride", label);
        }
        spec.stride_y = spec.width * 3u;
        spec.stride_uv = 0u;
        spec.range = ISP_EVAL_RANGE_FULL;
        spec.matrix = ISP_EVAL_MATRIX_RGB;
        if (!io_mul_u64((uint64_t)spec.stride_y, (uint64_t)spec.height, &raster_bytes)) {
            return manifest_error(err, sp->lines[SK_HEIGHT], "[%s] ppm raster size overflow", label);
        }
        if (raster_bytes > (uint64_t)(size_t)-1) {
            return manifest_error(err, sp->lines[SK_HEIGHT], "[%s] ppm raster is too large", label);
        }
        *out = spec;
        return ISP_EVAL_OK;
    }
    return manifest_error(err, sp->lines[SK_FORMAT], "[%s] unsupported format", label);
}

static isp_eval_status finish_ref(parse_state *ps, section_ctx *ctx, isp_eval_error *err)
{
    isp_eval_ref_spec *ref = &ps->manifest.refs[ctx->ref_kind];
    isp_eval_status st;

    if (ctx->key_line[RKEY_VALID] == 0u) {
        return manifest_error(err, ctx->line, "[%s] missing required key 'valid'", ctx->label);
    }
    if (ctx->ref_valid) {
        if (ctx->key_line[RKEY_REASON] != 0u) {
            return manifest_error(err, ctx->key_line[RKEY_REASON],
                                  "[%s] key 'reason' is not allowed when valid = yes", ctx->label);
        }
        st = finish_source(ctx->label, ctx->line, &ctx->src, &ref->source, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (ctx->ref_kind == (int)ISP_EVAL_REF_COLOR_CHART || ctx->ref_kind == (int)ISP_EVAL_REF_FULL_COLOR) {
            if (ref->source.format != ISP_EVAL_PIX_RGB24) {
                uint32_t fline = ctx->src.lines[SK_FORMAT] != 0u ? ctx->src.lines[SK_FORMAT] : ctx->line;
                return manifest_error(err, fline, "[%s] format must be ppm", ctx->label);
            }
            if (ref->source.frames != 1u) {
                uint32_t fline = ctx->src.lines[SK_FRAMES] != 0u ? ctx->src.lines[SK_FRAMES] : ctx->line;
                return manifest_error(err, fline, "[%s] frames must be 1", ctx->label);
            }
        }
        if (ctx->ref_kind == (int)ISP_EVAL_REF_COLOR_CHART) {
            uint32_t cols;
            uint32_t rows;
            uint32_t inset;
            size_t i;

            for (i = 0; i < CHART_COUNT; ++i) {
                if (ctx->src.chart_lines[i] == 0u) {
                    return manifest_error(err, ctx->line, "[%s] missing required key '%s'", ctx->label,
                                          chart_key_names[i]);
                }
            }
            cols = ctx->src.chart_values[CHART_COLS];
            rows = ctx->src.chart_values[CHART_ROWS];
            inset = ctx->src.chart_values[CHART_INSET];
            if (cols == 0u) {
                return manifest_error(err, ctx->src.chart_lines[CHART_COLS], "[%s] chart_cols must be >= 1",
                                      ctx->label);
            }
            if (rows == 0u) {
                return manifest_error(err, ctx->src.chart_lines[CHART_ROWS], "[%s] chart_rows must be >= 1",
                                      ctx->label);
            }
            if ((uint64_t)(ref->source.width / cols) <= 2u * (uint64_t)inset) {
                return manifest_error(err, ctx->line,
                                      "[%s] must satisfy width/chart_cols > 2*chart_inset", ctx->label);
            }
            if ((uint64_t)(ref->source.height / rows) <= 2u * (uint64_t)inset) {
                return manifest_error(err, ctx->line,
                                      "[%s] must satisfy height/chart_rows > 2*chart_inset", ctx->label);
            }
            ref->chart_cols = cols;
            ref->chart_rows = rows;
            ref->chart_inset = inset;
        }
        ref->present = true;
        ref->valid = true;
        ref->invalid_reason[0] = '\0';
        return ISP_EVAL_OK;
    }
    {
        size_t i;

        for (i = 0; i < SK_COUNT; ++i) {
            if (ctx->src.lines[i] != 0u) {
                return manifest_error(err, ctx->src.lines[i],
                                      "[%s] key '%s' is not allowed when valid = no", ctx->label,
                                      source_key_names[i]);
            }
        }
        for (i = 0; i < CHART_COUNT; ++i) {
            if (ctx->src.chart_lines[i] != 0u) {
                return manifest_error(err, ctx->src.chart_lines[i],
                                      "[%s] key '%s' is not allowed when valid = no", ctx->label,
                                      chart_key_names[i]);
            }
        }
    }
    if (ctx->key_line[RKEY_REASON] == 0u) {
        return manifest_error(err, ctx->line, "[%s] missing required key 'reason' when valid = no", ctx->label);
    }
    if (ctx->ref_reason[0] == '\0') {
        return manifest_error(err, ctx->key_line[RKEY_REASON], "[%s] reason must not be empty", ctx->label);
    }
    ref->present = true;
    ref->valid = false;
    (void)snprintf(ref->invalid_reason, sizeof(ref->invalid_reason), "%s", ctx->ref_reason);
    return ISP_EVAL_OK;
}

static isp_eval_status finish_section(parse_state *ps, isp_eval_error *err)
{
    section_ctx *ctx = &ps->ctx;
    size_t i;

    switch (ctx->kind) {
    case SEC_NONE:
        return ISP_EVAL_OK;
    case SEC_MANIFEST: {
        static const unsigned int req[] = {MK_SCHEMA, MK_PROVENANCE, MK_CASE_ID};
        static const char *const names[] = {"schema", "provenance", "case_id"};

        for (i = 0; i < sizeof(req) / sizeof(req[0]); ++i) {
            if (ctx->key_line[req[i]] == 0u) {
                return manifest_error(err, ctx->line, "[%s] missing required key '%s'", ctx->label, names[i]);
            }
        }
        return ISP_EVAL_OK;
    }
    case SEC_CASE: {
        static const unsigned int req[] = {CK_MODULE,          CK_SCENE,        CK_SOURCE_ID,
                                           CK_SOURCE_FRAMES,   CK_EXPOSURE_GROUP, CK_ARM_A_CONFIG,
                                           CK_ARM_B_CONFIG,    CK_SWITCH_CONFIRMED, CK_START_FRAME,
                                           CK_FRAME_COUNT,     CK_WARMUP_FRAMES};
        static const char *const names[] = {"module",          "scene",        "source_id",
                                            "source_frames",   "exposure_group", "arm_a_config",
                                            "arm_b_config",    "switch_confirmed", "start_frame",
                                            "frame_count",     "warmup_frames"};

        for (i = 0; i < sizeof(req) / sizeof(req[0]); ++i) {
            if (ctx->key_line[req[i]] == 0u) {
                return manifest_error(err, ctx->line, "[%s] missing required key '%s'", ctx->label, names[i]);
            }
        }
        if (ps->manifest.warmup_frames > ps->manifest.start_frame) {
            return manifest_error(err, ctx->key_line[CK_WARMUP_FRAMES],
                                  "[%s] warmup_frames must be <= start_frame", ctx->label);
        }
        if (ctx->key_line[CK_STATIC_SCENE_CONFIRMED] != 0u && !isp_eval_p0_is_temporal(ps->manifest.module)) {
            return manifest_error(err, ctx->key_line[CK_STATIC_SCENE_CONFIRMED],
                                  "[%s] static_scene_confirmed is only for NR multiframe modules", ctx->label);
        }
        return ISP_EVAL_OK;
    }
    case SEC_ARM_A:
        return finish_source(ctx->label, ctx->line, &ctx->src, &ps->manifest.arm_a, err);
    case SEC_ARM_B:
        return finish_source(ctx->label, ctx->line, &ctx->src, &ps->manifest.arm_b, err);
    case SEC_REF:
        return finish_ref(ps, ctx, err);
    case SEC_ROI: {
        static const unsigned int req[] = {RK_X, RK_Y, RK_WIDTH, RK_HEIGHT, RK_ROLE};
        static const char *const names[] = {"x", "y", "width", "height", "role"};

        for (i = 0; i < sizeof(req) / sizeof(req[0]); ++i) {
            if (ctx->key_line[req[i]] == 0u) {
                return manifest_error(err, ctx->line, "[%s] missing required key '%s'", ctx->label, names[i]);
            }
        }
        if (ps->manifest.roi_count >= (size_t)ISP_EVAL_MAX_ROIS) {
            return manifest_error(err, ctx->line, "too many [roi.*] sections (max %d)", ISP_EVAL_MAX_ROIS);
        }
        ps->manifest.rois[ps->manifest.roi_count] = ctx->roi;
        ++ps->manifest.roi_count;
        return ISP_EVAL_OK;
    }
    default:
        return ISP_EVAL_OK;
    }
}

static void reset_ctx(section_ctx *ctx, int kind, uint32_t line, const char *label)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->kind = kind;
    ctx->line = line;
    (void)snprintf(ctx->label, sizeof(ctx->label), "%s", label);
}

static isp_eval_status activate_section(parse_state *ps, const char *name, uint32_t line, isp_eval_error *err)
{
    if (strcmp(name, "manifest") == 0) {
        if (ps->seen_manifest) {
            return manifest_error(err, line, "duplicate section '[%s]'", name);
        }
        ps->seen_manifest = true;
        reset_ctx(&ps->ctx, SEC_MANIFEST, line, "manifest");
        return ISP_EVAL_OK;
    }
    if (strcmp(name, "case") == 0) {
        if (ps->seen_case) {
            return manifest_error(err, line, "duplicate section '[%s]'", name);
        }
        ps->seen_case = true;
        reset_ctx(&ps->ctx, SEC_CASE, line, "case");
        return ISP_EVAL_OK;
    }
    if (strcmp(name, "arm_a") == 0) {
        if (ps->seen_arm_a) {
            return manifest_error(err, line, "duplicate section '[%s]'", name);
        }
        ps->seen_arm_a = true;
        reset_ctx(&ps->ctx, SEC_ARM_A, line, "arm_a");
        return ISP_EVAL_OK;
    }
    if (strcmp(name, "arm_b") == 0) {
        if (ps->seen_arm_b) {
            return manifest_error(err, line, "duplicate section '[%s]'", name);
        }
        ps->seen_arm_b = true;
        reset_ctx(&ps->ctx, SEC_ARM_B, line, "arm_b");
        return ISP_EVAL_OK;
    }
    if (strncmp(name, "ref.", 4u) == 0) {
        const char *kind_text = name + 4;
        isp_eval_ref_kind kind;

        if (kind_text[0] == '\0' || !isp_eval_ref_kind_from_name(kind_text, &kind)) {
            return manifest_error(err, line, "unknown section '[%s]'", name);
        }
        if (ps->ref_seen[kind]) {
            return manifest_error(err, line, "duplicate section '[%s]'", name);
        }
        ps->ref_seen[kind] = true;
        reset_ctx(&ps->ctx, SEC_REF, line, name);
        ps->ctx.ref_kind = (int)kind;
        return ISP_EVAL_OK;
    }
    if (strncmp(name, "roi.", 4u) == 0) {
        const char *roi_name = name + 4;
        char validated[ISP_EVAL_NAME_MAX];
        char label[96];
        size_t i;
        isp_eval_status st;

        st = copy_ident_field(validated, sizeof(validated), roi_name, "roi name", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        for (i = 0; i < ps->manifest.roi_count; ++i) {
            if (strcmp(ps->manifest.rois[i].name, validated) == 0) {
                return manifest_error(err, line, "duplicate section '[%s]'", name);
            }
        }
        if (ps->manifest.roi_count >= (size_t)ISP_EVAL_MAX_ROIS) {
            return manifest_error(err, line, "too many [roi.*] sections (max %d)", ISP_EVAL_MAX_ROIS);
        }
        (void)snprintf(label, sizeof(label), "roi.%s", validated);
        reset_ctx(&ps->ctx, SEC_ROI, line, label);
        memcpy(ps->ctx.roi.name, validated, strlen(validated) + 1u);
        return ISP_EVAL_OK;
    }
    return manifest_error(err, line, "unknown section '[%s]'", name);
}

static isp_eval_status handle_ref_key(parse_state *ps, const char *key, const char *value, uint32_t line,
                                      isp_eval_error *err)
{
    section_ctx *ctx = &ps->ctx;
    bool matched = false;
    isp_eval_status st;

    if (strcmp(key, "valid") == 0) {
        st = mark_section_key(ctx, (unsigned int)RKEY_VALID, key, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (strcmp(value, "yes") == 0) {
            ctx->ref_valid = true;
        } else if (strcmp(value, "no") == 0) {
            ctx->ref_valid = false;
        } else {
            return manifest_error(err, line, "[%s] valid must be yes or no", ctx->label);
        }
        return ISP_EVAL_OK;
    }
    if (strcmp(key, "reason") == 0) {
        st = mark_section_key(ctx, (unsigned int)RKEY_REASON, key, line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        return copy_text_field(ctx->ref_reason, sizeof(ctx->ref_reason), value, false, "reason", line, err);
    }
    st = handle_source_key(ps, ctx, key, value, line, &matched, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (matched) {
        return ISP_EVAL_OK;
    }
    if (ctx->ref_kind == (int)ISP_EVAL_REF_COLOR_CHART) {
        unsigned int idx = CHART_COUNT;
        uint32_t v;

        if (strcmp(key, "chart_cols") == 0) {
            idx = CHART_COLS;
        } else if (strcmp(key, "chart_rows") == 0) {
            idx = CHART_ROWS;
        } else if (strcmp(key, "chart_inset") == 0) {
            idx = CHART_INSET;
        }
        if (idx != CHART_COUNT) {
            if (ctx->src.chart_lines[idx] != 0u) {
                return manifest_error(err, line, "duplicate key '%s' in [%s]", key, ctx->label);
            }
            ctx->src.chart_lines[idx] = line;
            if (!io_parse_u32(value, &v)) {
                return manifest_error(err, line, "[%s] invalid integer for %s: '%s'", ctx->label, key, value);
            }
            if ((idx == CHART_COLS || idx == CHART_ROWS) && v == 0u) {
                return manifest_error(err, line, "[%s] %s must be >= 1", ctx->label, key);
            }
            ctx->src.chart_values[idx] = v;
            return ISP_EVAL_OK;
        }
    }
    return manifest_error(err, line, "unknown key '%s' in [%s]", key, ctx->label);
}

static isp_eval_status handle_key(parse_state *ps, const char *key, const char *value, uint32_t line,
                                  isp_eval_error *err)
{
    section_ctx *ctx = &ps->ctx;
    isp_eval_status st;
    bool matched = false;

    switch (ctx->kind) {
    case SEC_MANIFEST:
        if (strcmp(key, "schema") == 0) {
            uint32_t v;

            st = mark_section_key(ctx, (unsigned int)MK_SCHEMA, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!io_parse_u32(value, &v)) {
                return manifest_error(err, line, "[%s] invalid integer for schema: '%s'", ctx->label, value);
            }
            if (v != 1u) {
                return manifest_error(err, line, "[%s] unsupported schema %lu (expected 1)", ctx->label,
                                      (unsigned long)v);
            }
            ps->manifest.schema_version = v;
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "provenance") == 0) {
            isp_eval_provenance provenance;

            st = mark_section_key(ctx, (unsigned int)MK_PROVENANCE, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!isp_eval_provenance_from_name(value, &provenance)) {
                return manifest_error(err, line, "[%s] invalid provenance '%s'", ctx->label, value);
            }
            ps->manifest.provenance = provenance;
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "case_id") == 0) {
            st = mark_section_key(ctx, (unsigned int)MK_CASE_ID, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            return copy_ident_field(ps->manifest.case_id, sizeof(ps->manifest.case_id), value, "case_id", line, err);
        }
        break;
    case SEC_CASE:
        if (strcmp(key, "module") == 0) {
            isp_eval_module module;

            st = mark_section_key(ctx, (unsigned int)CK_MODULE, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!isp_eval_module_from_name(value, &module)) {
                return manifest_error(err, line, "[%s] invalid module '%s'", ctx->label, value);
            }
            ps->manifest.module = module;
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "scene") == 0) {
            st = mark_section_key(ctx, (unsigned int)CK_SCENE, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            return copy_text_field(ps->manifest.scene, sizeof(ps->manifest.scene), value, true, "scene", line, err);
        }
        if (strcmp(key, "source_id") == 0 || strcmp(key, "source_frames") == 0 ||
            strcmp(key, "exposure_group") == 0) {
            unsigned int idx = strcmp(key, "source_id") == 0   ? (unsigned int)CK_SOURCE_ID
                               : strcmp(key, "source_frames") == 0 ? (unsigned int)CK_SOURCE_FRAMES
                                                                   : (unsigned int)CK_EXPOSURE_GROUP;
            char *dst = strcmp(key, "source_id") == 0     ? ps->manifest.source_id
                        : strcmp(key, "source_frames") == 0 ? ps->manifest.source_frames
                                                            : ps->manifest.exposure_group;
            size_t cap = strcmp(key, "source_id") == 0     ? sizeof(ps->manifest.source_id)
                         : strcmp(key, "source_frames") == 0 ? sizeof(ps->manifest.source_frames)
                                                             : sizeof(ps->manifest.exposure_group);

            st = mark_section_key(ctx, idx, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            return copy_text_field(dst, cap, value, true, key, line, err);
        }
        if (strcmp(key, "arm_a_config") == 0 || strcmp(key, "arm_b_config") == 0) {
            bool is_a = strcmp(key, "arm_a_config") == 0;
            unsigned int idx = is_a ? (unsigned int)CK_ARM_A_CONFIG : (unsigned int)CK_ARM_B_CONFIG;

            st = mark_section_key(ctx, idx, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            return copy_text_field(is_a ? ps->manifest.arm_a_config : ps->manifest.arm_b_config,
                                   is_a ? sizeof(ps->manifest.arm_a_config) : sizeof(ps->manifest.arm_b_config),
                                   value, true, key, line, err);
        }
        if (strcmp(key, "switch_confirmed") == 0 || strcmp(key, "static_scene_confirmed") == 0) {
            bool is_switch = strcmp(key, "switch_confirmed") == 0;
            bool *dst = is_switch ? &ps->manifest.switch_confirmed : &ps->manifest.static_scene_confirmed;

            st = mark_section_key(ctx, is_switch ? CK_SWITCH_CONFIRMED : CK_STATIC_SCENE_CONFIRMED, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (strcmp(value, "yes") == 0) {
                *dst = true;
            } else if (strcmp(value, "no") == 0) {
                *dst = false;
            } else {
                return manifest_error(err, line, "[%s] %s must be yes or no", ctx->label, key);
            }
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "start_frame") == 0 || strcmp(key, "frame_count") == 0 ||
            strcmp(key, "warmup_frames") == 0) {
            unsigned int idx = strcmp(key, "start_frame") == 0    ? (unsigned int)CK_START_FRAME
                               : strcmp(key, "frame_count") == 0 ? (unsigned int)CK_FRAME_COUNT
                                                                 : (unsigned int)CK_WARMUP_FRAMES;
            uint32_t v;

            st = mark_section_key(ctx, idx, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!io_parse_u32(value, &v)) {
                return manifest_error(err, line, "[%s] invalid integer for %s: '%s'", ctx->label, key, value);
            }
            if (strcmp(key, "start_frame") == 0) {
                ps->manifest.start_frame = v;
            } else if (strcmp(key, "frame_count") == 0) {
                if (v == 0u) {
                    return manifest_error(err, line, "[%s] frame_count must be >= 1", ctx->label);
                }
                ps->manifest.frame_count = v;
            } else {
                ps->manifest.warmup_frames = v;
            }
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "description") == 0) {
            st = mark_section_key(ctx, (unsigned int)CK_DESCRIPTION, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            return copy_text_field(ps->manifest.description, sizeof(ps->manifest.description), value, false,
                                   "description", line, err);
        }
        break;
    case SEC_ARM_A:
    case SEC_ARM_B:
        st = handle_source_key(ps, ctx, key, value, line, &matched, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (matched) {
            return ISP_EVAL_OK;
        }
        break;
    case SEC_REF:
        return handle_ref_key(ps, key, value, line, err);
    case SEC_ROI:
        if (strcmp(key, "x") == 0 || strcmp(key, "y") == 0 || strcmp(key, "width") == 0 ||
            strcmp(key, "height") == 0) {
            unsigned int idx = strcmp(key, "x") == 0        ? (unsigned int)RK_X
                               : strcmp(key, "y") == 0      ? (unsigned int)RK_Y
                               : strcmp(key, "width") == 0  ? (unsigned int)RK_WIDTH
                                                            : (unsigned int)RK_HEIGHT;
            uint32_t v;

            st = mark_section_key(ctx, idx, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!io_parse_u32(value, &v)) {
                return manifest_error(err, line, "[%s] invalid integer for %s: '%s'", ctx->label, key, value);
            }
            if ((idx == RK_WIDTH || idx == RK_HEIGHT) && v == 0u) {
                return manifest_error(err, line, "[%s] %s must be >= 1", ctx->label, key);
            }
            if (idx == RK_X) {
                ctx->roi.x = v;
            } else if (idx == RK_Y) {
                ctx->roi.y = v;
            } else if (idx == RK_WIDTH) {
                ctx->roi.width = v;
            } else {
                ctx->roi.height = v;
            }
            return ISP_EVAL_OK;
        }
        if (strcmp(key, "role") == 0) {
            isp_eval_roi_role role;

            st = mark_section_key(ctx, (unsigned int)RK_ROLE, key, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
            if (!isp_eval_roi_role_from_name(value, &role)) {
                return manifest_error(err, line, "[%s] invalid role '%s'", ctx->label, value);
            }
            ctx->roi.role = role;
            return ISP_EVAL_OK;
        }
        break;
    default:
        return manifest_error(err, line, "key '%s' outside any section", key);
    }
    return manifest_error(err, line, "unknown key '%s' in [%s]", key, ctx->label);
}

static isp_eval_status process_line(parse_state *ps, char *line, size_t len, uint32_t line_no, isp_eval_error *err)
{
    const char *why = NULL;
    size_t start = 0;
    size_t end = len;

    if (!utf8_valid((const unsigned char *)line, len, &why)) {
        return manifest_error(err, line_no, "%s", why);
    }
    while (start < end && is_space_char(line[start])) {
        ++start;
    }
    while (end > start && is_space_char(line[end - 1u])) {
        --end;
    }
    if (start == end) {
        return ISP_EVAL_OK;
    }
    line[end] = '\0';
    if (line[start] == '#') {
        return ISP_EVAL_OK;
    }
    if (line[start] == '[') {
        char *name;
        size_t name_len;
        isp_eval_status st;

        if (line[end - 1u] != ']') {
            return manifest_error(err, line_no, "malformed section header");
        }
        name_len = end - start - 2u;
        line[end - 1u] = '\0';
        name = line + start + 1u;
        if (name_len == 0u) {
            return manifest_error(err, line_no, "empty section name");
        }
        if (strlen(name) != name_len || strchr(name, '[') != NULL || strchr(name, ']') != NULL) {
            return manifest_error(err, line_no, "invalid section name");
        }
        st = finish_section(ps, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        return activate_section(ps, name, line_no, err);
    }
    {
        char *eq = (char *)memchr(line + start, '=', end - start);
        char *kstart;
        char *kend;
        char *vstart;
        char *vend;

        if (eq == NULL) {
            return manifest_error(err, line_no, "expected key = value or section header");
        }
        kstart = line + start;
        kend = eq;
        while (kstart < kend && is_space_char(*kstart)) {
            ++kstart;
        }
        while (kend > kstart && is_space_char(kend[-1])) {
            --kend;
        }
        if (kstart == kend) {
            return manifest_error(err, line_no, "empty key");
        }
        *kend = '\0';
        vstart = eq + 1;
        vend = line + end;
        while (vstart < vend && is_space_char(*vstart)) {
            ++vstart;
        }
        while (vend > vstart && is_space_char(vend[-1])) {
            --vend;
        }
        *vend = '\0';
        if (ps->ctx.kind == SEC_NONE) {
            return manifest_error(err, line_no, "key '%s' outside any section", kstart);
        }
        return handle_key(ps, kstart, vstart, line_no, err);
    }
}

isp_eval_status isp_eval_manifest_load_file(const char *path, isp_eval_manifest *out, isp_eval_error *err)
{
    FILE *fp = NULL;
    char *open_path = NULL;
    parse_state *ps = NULL;
    byte_reader br;
    uint32_t line_no = 0;
    isp_eval_status st = ISP_EVAL_OK;

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out manifest is null");
    }
    memset(out, 0, sizeof(*out));
    if (path == NULL || path[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "manifest path is null or empty");
    }
    ps = (parse_state *)calloc(1u, sizeof(*ps));
    if (ps == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating manifest parser");
    }
    if (!compute_manifest_dir(path, ps->manifest_dir, sizeof(ps->manifest_dir), &open_path, err)) {
        free(ps);
        return err != NULL ? err->status : ISP_EVAL_ERR_IO;
    }
    fp = fopen(open_path != NULL ? open_path : path, "rb");
    free(open_path);
    if (fp == NULL) {
        char message[ISP_EVAL_REASON_MAX];

        (void)snprintf(message, sizeof(message), "cannot open manifest '%s'", path);
        st = isp_eval_error_set(err, ISP_EVAL_ERR_IO, message);
        free(ps);
        return st;
    }
    byte_reader_init(&br, fp);
    for (;;) {
        char line[IO_LINE_MAX + 1u];
        size_t len = 0;
        bool got_any = false;
        bool ended = false;
        bool eof_reached = false;
        uint32_t cur_line = line_no + 1u;

        while (!ended) {
            int ch = byte_reader_next(&br);

            if (ch == EOF) {
                if (ferror(fp)) {
                    st = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading manifest");
                    goto done;
                }
                eof_reached = true;
                ended = true;
                break;
            }
            got_any = true;
            if (ch == '\n') {
                ended = true;
                break;
            }
            if (ch == '\r') {
                int next = byte_reader_next(&br);

                if (next == '\n') {
                    ended = true;
                    break;
                }
                if (next == EOF && ferror(fp)) {
                    st = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading manifest");
                    goto done;
                }
                st = manifest_error(err, cur_line, "control character (bare CR)");
                goto done;
            }
            if (ch == '\t' || (ch >= 0x20 && ch <= 0x7E) || ch >= 0x80) {
                if (len >= IO_LINE_MAX) {
                    st = manifest_error(err, cur_line, "line exceeds %lu bytes", (unsigned long)IO_LINE_MAX);
                    goto done;
                }
                line[len++] = (char)ch;
            } else {
                st = manifest_error(err, cur_line, "control character 0x%02X", (unsigned int)ch);
                goto done;
            }
        }
        if (!got_any) {
            break;
        }
        line_no = cur_line;
        line[len] = '\0';
        st = process_line(ps, line, len, cur_line, err);
        if (st != ISP_EVAL_OK) {
            goto done;
        }
        if (eof_reached) {
            break;
        }
    }
    st = finish_section(ps, err);
    if (st != ISP_EVAL_OK) {
        goto done;
    }
    {
        uint32_t final_line = line_no > 0u ? line_no : 1u;

        if (!ps->seen_manifest) {
            st = manifest_error(err, final_line, "missing required section [manifest]");
            goto done;
        }
        if (!ps->seen_case) {
            st = manifest_error(err, final_line, "missing required section [case]");
            goto done;
        }
        if (!ps->seen_arm_a) {
            st = manifest_error(err, final_line, "missing required section [arm_a]");
            goto done;
        }
        if (!ps->seen_arm_b) {
            st = manifest_error(err, final_line, "missing required section [arm_b]");
            goto done;
        }
        if (ps->manifest.roi_count == 0u) {
            st = manifest_error(err, final_line, "at least one [roi.<name>] section is required");
            goto done;
        }
    }
    *out = ps->manifest;
    st = ISP_EVAL_OK;
done:
    (void)fclose(fp);
    free(ps);
    return st;
}
