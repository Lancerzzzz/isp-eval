/*
 * Shared pure C11 helpers for the trace manifest/CSV parser and report writer:
 * diagnostics, strict scalar parsing, bounded line reading, path
 * canonicalisation and configuration compatibility checks.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "trace_io_internal.h"

#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <stdlib.h>
#else
#include <unistd.h>
#endif

/* ------------------------------------------------------------------------- */
/* Text formatting and diagnostics                                           */
/* ------------------------------------------------------------------------- */

void trace_io_format(char *dst, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (dst == NULL || cap == 0) {
        return;
    }
    if (fmt == NULL) {
        dst[0] = '\0';
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(dst, cap, fmt, ap);
    va_end(ap);
    if (written < 0) {
        dst[0] = '\0';
    } else {
        dst[cap - 1] = '\0';
    }
}

static isp_eval_status fail_v(isp_eval_error *err, isp_eval_status status, const char *fmt, va_list ap)
{
    char message[ISP_EVAL_REASON_MAX];

    message[0] = '\0';
    if (fmt != NULL) {
        (void)vsnprintf(message, sizeof(message), fmt, ap);
    }
    message[sizeof(message) - 1] = '\0';
    return isp_eval_error_set(err, status, message);
}

isp_eval_status trace_io_fail(isp_eval_error *err, isp_eval_status status, const char *fmt, ...)
{
    va_list ap;
    isp_eval_status result;

    va_start(ap, fmt);
    result = fail_v(err, status, fmt, ap);
    va_end(ap);
    return result;
}

isp_eval_status trace_io_fail_line(isp_eval_error *err, isp_eval_status status, uint32_t line, const char *fmt, ...)
{
    char detail[160];
    char message[ISP_EVAL_REASON_MAX];
    va_list ap;

    detail[0] = '\0';
    if (fmt != NULL) {
        va_start(ap, fmt);
        (void)vsnprintf(detail, sizeof(detail), fmt, ap);
        va_end(ap);
    }
    detail[sizeof(detail) - 1] = '\0';
    if (line > 0u) {
        (void)snprintf(message, sizeof(message), "line %lu: %s", (unsigned long)line, detail);
    } else {
        (void)snprintf(message, sizeof(message), "%s", detail);
    }
    message[sizeof(message) - 1] = '\0';
    return isp_eval_error_set(err, status, message);
}

static void diag_set(char *dst, size_t cap, bool *flag, uint32_t line, const char *fmt, va_list ap)
{
    char detail[180];
    char message[ISP_EVAL_REASON_MAX];

    if (*flag) {
        return;
    }
    detail[0] = '\0';
    (void)vsnprintf(detail, sizeof(detail), fmt, ap);
    detail[sizeof(detail) - 1] = '\0';
    if (line > 0u) {
        (void)snprintf(message, sizeof(message), "line %lu: %s", (unsigned long)line, detail);
    } else {
        (void)snprintf(message, sizeof(message), "%s", detail);
    }
    message[sizeof(message) - 1] = '\0';
    trace_io_copy_text(dst, cap, message);
    *flag = true;
}

void trace_io_diag_invalid(trace_io_log_diag *diag, uint32_t line, const char *fmt, ...)
{
    va_list ap;

    if (diag == NULL) {
        return;
    }
    va_start(ap, fmt);
    diag_set(diag->invalid_reason, sizeof(diag->invalid_reason), &diag->has_invalid, line, fmt, ap);
    va_end(ap);
}

void trace_io_diag_unverified(trace_io_log_diag *diag, uint32_t line, const char *fmt, ...)
{
    va_list ap;

    if (diag == NULL) {
        return;
    }
    va_start(ap, fmt);
    diag_set(diag->unverified_reason, sizeof(diag->unverified_reason), &diag->has_unverified, line, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------------- */
/* Strict scalar parsing                                                     */
/* ------------------------------------------------------------------------- */

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

bool trace_io_parse_u64(const char *text, uint64_t *out)
{
    uint64_t value = 0u;
    size_t i;

    if (text == NULL || out == NULL || text[0] == '\0') {
        return false;
    }
    for (i = 0; text[i] != '\0'; ++i) {
        unsigned int digit;

        if (!is_digit(text[i])) {
            return false;
        }
        digit = (unsigned int)(text[i] - '0');
        if (value > (UINT64_MAX - (uint64_t)digit) / 10u) {
            return false;
        }
        value = value * 10u + (uint64_t)digit;
    }
    *out = value;
    return true;
}

bool trace_io_parse_u32(const char *text, uint32_t *out)
{
    uint64_t value = 0u;

    if (text == NULL || out == NULL || text[0] == '\0') {
        return false;
    }
    if (!trace_io_parse_u64(text, &value) || value > (uint64_t)UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

bool trace_io_parse_decimal(const char *text, double *out)
{
    const char *p;
    bool digits_before = false;
    bool digits_after = false;
    char *end = NULL;
    double value;

    if (text == NULL || out == NULL || text[0] == '\0') {
        return false;
    }
    p = text;
    if (*p == '+' || *p == '-') {
        ++p;
    }
    while (is_digit(*p)) {
        digits_before = true;
        ++p;
    }
    if (*p == '.') {
        ++p;
        while (is_digit(*p)) {
            digits_after = true;
            ++p;
        }
    }
    if (!digits_before && !digits_after) {
        return false;
    }
    if (*p == 'e' || *p == 'E') {
        bool exp_digits = false;
        ++p;
        if (*p == '+' || *p == '-') {
            ++p;
        }
        while (is_digit(*p)) {
            exp_digits = true;
            ++p;
        }
        if (!exp_digits) {
            return false;
        }
    }
    if (*p != '\0') {
        return false;
    }
    value = strtod(text, &end);
    if (end != p) {
        return false;
    }
    /* Finite only: reject overflow to inf and NaN (syntax already excludes nan). */
    if (!(value == value) || value > DBL_MAX || value < -DBL_MAX) {
        return false;
    }
    *out = value;
    return true;
}

bool trace_io_config_compatible(const char *a, const char *b)
{
    size_t la;
    size_t lb;

    if (a == NULL || b == NULL || a[0] == '\0' || b[0] == '\0') {
        return true;
    }
    if (strcmp(a, b) == 0) {
        return true;
    }
    la = strlen(a);
    lb = strlen(b);
    if (la < lb && strncmp(a, b, la) == 0) {
        char c = b[la];
        if (c == ';' || c == ',' || c == ' ' || c == '\t' || c == '/' || c == '|' || c == ':') {
            return true;
        }
    }
    if (lb < la && strncmp(a, b, lb) == 0) {
        char c = a[lb];
        if (c == ';' || c == ',' || c == ' ' || c == '\t' || c == '/' || c == '|' || c == ':') {
            return true;
        }
    }
    return false;
}

void trace_io_copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1] = '\0';
}

size_t trace_io_trim_left(char **text)
{
    char *p;

    if (text == NULL || *text == NULL) {
        return 0;
    }
    p = *text;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    *text = p;
    return strlen(p);
}

void trace_io_trim(char **text)
{
    char *p;
    size_t len;

    if (text == NULL || *text == NULL) {
        return;
    }
    p = *text;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    len = strlen(p);
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) {
        --len;
    }
    p[len] = '\0';
    *text = p;
}

/* ------------------------------------------------------------------------- */
/* Path canonicalisation (lexical absolute, '/' separated)                   */
/* ------------------------------------------------------------------------- */

#if !defined(_WIN32)

static bool path_normalize_absolute(const char *raw, char *out, size_t cap)
{
    size_t raw_len = strlen(raw);
    size_t out_len = 0;
    size_t i = 0;

    if (raw_len == 0 || raw[0] != '/') {
        return false;
    }
    if (cap < 2) {
        return false;
    }
    out[out_len++] = '/';
    out[out_len] = '\0';
    while (i < raw_len) {
        size_t start;
        size_t comp_len;

        while (i < raw_len && raw[i] == '/') {
            ++i;
        }
        start = i;
        while (i < raw_len && raw[i] != '/') {
            ++i;
        }
        comp_len = i - start;
        if (comp_len == 0) {
            continue;
        }
        if (comp_len == 1 && raw[start] == '.') {
            continue;
        }
        if (comp_len == 2 && raw[start] == '.' && raw[start + 1] == '.') {
            if (out_len > 1) {
                size_t cut = out_len - 1;
                while (cut > 1 && out[cut - 1] != '/') {
                    --cut;
                }
                out_len = (cut == 1) ? 1 : cut - 1;
                out[out_len] = '\0';
            }
            continue;
        }
        if (out_len > 1 && out[out_len - 1] != '/') {
            if (out_len + 1 >= cap) {
                return false;
            }
            out[out_len++] = '/';
        }
        if (out_len + comp_len >= cap) {
            return false;
        }
        memcpy(out + out_len, raw + start, comp_len);
        out_len += comp_len;
        out[out_len] = '\0';
    }
    return true;
}

#endif

bool trace_io_path_canonicalize(const char *path, char *out, size_t cap, isp_eval_error *err)
{
    if (path == NULL || out == NULL || cap == 0) {
        return false;
    }
#if defined(_WIN32)
    {
        char *resolved = _fullpath(NULL, path, 0);
        size_t len;
        size_t i;

        if (resolved == NULL) {
            (void)trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot resolve path '%s'", path);
            return false;
        }
        len = strlen(resolved);
        if (len >= cap) {
            free(resolved);
            (void)trace_io_fail(err, ISP_EVAL_ERR_IO, "resolved path exceeds maximum length %lu",
                                (unsigned long)(cap - 1u));
            return false;
        }
        for (i = 0; i < len; ++i) {
            if (resolved[i] == '\\') {
                resolved[i] = '/';
            }
        }
        while (len > 1u && resolved[len - 1u] == '/') {
            if (len == 3u && resolved[1] == ':') {
                break;
            }
            resolved[--len] = '\0';
        }
        memcpy(out, resolved, len + 1u);
        free(resolved);
        return true;
    }
#else
    {
        char cwd[4096];
        char *combined;
        bool ok;
        size_t path_len = strlen(path);
        size_t cwd_len = 0;

        if (path[0] == '/') {
            ok = path_normalize_absolute(path, out, cap);
        } else {
            if (getcwd(cwd, sizeof(cwd)) == NULL) {
                (void)trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot resolve current directory");
                return false;
            }
            cwd_len = strlen(cwd);
            combined = (char *)malloc(cwd_len + 1u + path_len + 1u);
            if (combined == NULL) {
                (void)trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory resolving path");
                return false;
            }
            memcpy(combined, cwd, cwd_len);
            combined[cwd_len] = '/';
            memcpy(combined + cwd_len + 1u, path, path_len + 1u);
            ok = path_normalize_absolute(combined, out, cap);
            free(combined);
        }
        if (!ok) {
            (void)trace_io_fail(err, ISP_EVAL_ERR_IO, "resolved path exceeds maximum length %lu",
                                (unsigned long)(cap - 1u));
            return false;
        }
        return true;
    }
#endif
}

int trace_io_stat_is_dir(const char *path)
{
#if defined(_WIN32)
    struct _stat st;
    if (_stat(path, &st) != 0) {
        return -1;
    }
    return (st.st_mode & _S_IFDIR) != 0 ? 1 : 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) {
        return -1;
    }
    return S_ISDIR(st.st_mode) ? 1 : 0;
#endif
}

bool trace_io_paths_equal(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
#if defined(_WIN32)
    return _stricmp(a, b) == 0;
#else
    return strcmp(a, b) == 0;
#endif
}

/* ------------------------------------------------------------------------- */
/* Bounded line reader (UTF-8, LF/CRLF, BOM, line length limit)              */
/* ------------------------------------------------------------------------- */

static int reader_raw_byte(trace_io_line_reader *reader)
{
    if (reader->pending_pos < reader->pending_len) {
        return (int)reader->pending[reader->pending_pos++];
    }
    return fgetc(reader->fp);
}

bool trace_io_line_reader_init(trace_io_line_reader *reader, FILE *fp, size_t max_len)
{
    int i;

    if (reader == NULL || fp == NULL) {
        return false;
    }
    memset(reader, 0, sizeof(*reader));
    reader->fp = fp;
    reader->max_len = max_len;
    if (max_len == (size_t)-1) {
        return false;
    }
    reader->cap = max_len + 1u;
    reader->buf = (char *)malloc(reader->cap);
    if (reader->buf == NULL) {
        return false;
    }
    for (i = 0; i < 3; ++i) {
        int c = fgetc(fp);
        if (c == EOF) {
            break;
        }
        reader->pending[reader->pending_len++] = (unsigned char)c;
    }
    if (reader->pending_len == 3 && reader->pending[0] == 0xEFu && reader->pending[1] == 0xBBu &&
        reader->pending[2] == 0xBFu) {
        reader->pending_len = 0;
    }
    return true;
}

void trace_io_line_reader_free(trace_io_line_reader *reader)
{
    if (reader == NULL) {
        return;
    }
    free(reader->buf);
    reader->buf = NULL;
    reader->cap = 0;
}

static bool line_utf8_valid(const unsigned char *s, size_t len)
{
    size_t i = 0;

    while (i < len) {
        unsigned char c = s[i];
        unsigned int cp;

        if (c < 0x80u) {
            if (c < 0x20u && c != (unsigned char)'\t') {
                return false;
            }
            if (c == 0x7Fu) {
                return false;
            }
            ++i;
            continue;
        }
        if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1u >= len || (s[i + 1u] & 0xC0u) != 0x80u) {
                return false;
            }
            cp = ((unsigned int)(c & 0x1Fu) << 6) | (unsigned int)(s[i + 1u] & 0x3Fu);
            if (cp >= 0x80u && cp <= 0x9Fu) {
                return false;
            }
            i += 2u;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            if (i + 2u >= len || (s[i + 1u] & 0xC0u) != 0x80u || (s[i + 2u] & 0xC0u) != 0x80u) {
                return false;
            }
            cp = ((unsigned int)(c & 0x0Fu) << 12) | ((unsigned int)(s[i + 1u] & 0x3Fu) << 6) |
                 (unsigned int)(s[i + 2u] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                return false;
            }
            i += 3u;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            if (i + 3u >= len || (s[i + 1u] & 0xC0u) != 0x80u || (s[i + 2u] & 0xC0u) != 0x80u ||
                (s[i + 3u] & 0xC0u) != 0x80u) {
                return false;
            }
            cp = ((unsigned int)(c & 0x07u) << 18) | ((unsigned int)(s[i + 1u] & 0x3Fu) << 12) |
                 ((unsigned int)(s[i + 2u] & 0x3Fu) << 6) | (unsigned int)(s[i + 3u] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) {
                return false;
            }
            i += 4u;
        } else {
            return false;
        }
    }
    return true;
}

trace_io_line_result trace_io_line_reader_next(trace_io_line_reader *reader, char *detail, size_t detail_cap)
{
    int c;
    size_t len = 0;
    char *buf;

    if (detail != NULL && detail_cap > 0) {
        detail[0] = '\0';
    }
    if (reader == NULL || reader->buf == NULL) {
        if (detail != NULL && detail_cap > 0) {
            trace_io_format(detail, detail_cap, "invalid line reader");
        }
        return TRACE_IO_LINE_ERROR;
    }
    buf = reader->buf;
    c = reader_raw_byte(reader);
    if (c == EOF) {
        if (ferror(reader->fp)) {
            if (detail != NULL && detail_cap > 0) {
                trace_io_format(detail, detail_cap, "read error");
            }
            return TRACE_IO_LINE_ERROR;
        }
        return TRACE_IO_LINE_EOF;
    }
    ++reader->line_no;
    for (;;) {
        if (c == '\r') {
            int next = reader_raw_byte(reader);
            if (next == EOF) {
                if (detail != NULL && detail_cap > 0) {
                    trace_io_format(detail, detail_cap, "bare carriage return (LF or CRLF required)");
                }
                return TRACE_IO_LINE_ERROR;
            }
            if (next == '\n') {
                break;
            }
            if (detail != NULL && detail_cap > 0) {
                trace_io_format(detail, detail_cap, "bare carriage return (LF or CRLF required)");
            }
            return TRACE_IO_LINE_ERROR;
        }
        if (c == '\n') {
            break;
        }
        if (len >= reader->max_len) {
            if (detail != NULL && detail_cap > 0) {
                trace_io_format(detail, detail_cap, "line exceeds maximum length %lu bytes",
                                (unsigned long)reader->max_len);
            }
            return TRACE_IO_LINE_ERROR;
        }
        if (c == 0) {
            if (detail != NULL && detail_cap > 0) {
                trace_io_format(detail, detail_cap, "NUL byte in text");
            }
            return TRACE_IO_LINE_ERROR;
        }
        if ((c < 0x20 && c != '\t') || c == 0x7F) {
            if (detail != NULL && detail_cap > 0) {
                trace_io_format(detail, detail_cap, "control character 0x%02x", (unsigned int)c);
            }
            return TRACE_IO_LINE_ERROR;
        }
        buf[len++] = (char)c;
        c = reader_raw_byte(reader);
        if (c == EOF) {
            if (ferror(reader->fp)) {
                if (detail != NULL && detail_cap > 0) {
                    trace_io_format(detail, detail_cap, "read error");
                }
                return TRACE_IO_LINE_ERROR;
            }
            break;
        }
    }
    buf[len] = '\0';
    if (!line_utf8_valid((const unsigned char *)buf, len)) {
        if (detail != NULL && detail_cap > 0) {
            trace_io_format(detail, detail_cap, "invalid UTF-8 sequence or C1 control character");
        }
        return TRACE_IO_LINE_ERROR;
    }
    return TRACE_IO_LINE_OK;
}
