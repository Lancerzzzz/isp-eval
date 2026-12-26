/*
 * v0.6 offline visual report parser stream.
 *
 * Implements isp_eval_html_parse_directory(): reads ONLY
 *   <input_dir>/summary.txt  (<= ISP_EVAL_HTML_MAX_SUMMARY_BYTES)
 *   <input_dir>/metrics.csv  (<= ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES)
 * from an existing v0.5 report directory and cross-validates the frozen
 * summary fields, metric rows, RFC4180 CSV fields, valid flags and
 * directions. It never reads crops/, manifests, raw media or trace CSVs,
 * never writes files, never calls an evaluator and never recomputes metrics
 * or verdicts. Pure C11 + standard C library only.
 */
#include "isp_eval/html_report.h"
#include "isp_eval/trace.h"

#include <errno.h>
#include <float.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

/* ------------------------------------------------------------------------- */
/* Small slice and error helpers                                             */
/* ------------------------------------------------------------------------- */

typedef struct text_slice {
    const char *p;
    size_t n;
} text_slice;

static bool slice_eq(text_slice s, const char *lit)
{
    size_t len = strlen(lit);

    return s.n == len && (len == 0u || memcmp(s.p, lit, len) == 0);
}

static const char *slice_find(const char *start, const char *end, const char *needle)
{
    size_t nlen = strlen(needle);
    const char *p = start;

    if (nlen == 0u) {
        return start;
    }
    while (p <= end && (size_t)(end - p) >= nlen) {
        if (p[0] == needle[0] && memcmp(p, needle, nlen) == 0) {
            return p;
        }
        ++p;
    }
    return NULL;
}

static isp_eval_status fail_line(isp_eval_error *err, isp_eval_status status, const char *file, unsigned long line,
                                 const char *fmt, ...)
{
    char detail[192];
    char message[ISP_EVAL_REASON_MAX];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    if (line > 0u) {
        (void)snprintf(message, sizeof(message), "%s line %lu: %s", file, line, detail);
    } else {
        (void)snprintf(message, sizeof(message), "%s: %s", file, detail);
    }
    return isp_eval_error_set(err, status, message);
}

static bool copy_slice_text(char *dst, size_t cap, text_slice s)
{
    if (dst == NULL || cap == 0u || s.n >= cap) {
        return false;
    }
    if (s.n > 0u) {
        memcpy(dst, s.p, s.n);
    }
    dst[s.n] = '\0';
    return true;
}

static bool is_ascii_digit(char c)
{
    return c >= '0' && c <= '9';
}

/*
 * Finite decimal number syntax accepted for report numeric text: optional
 * sign, digits with optional decimal point, optional exponent. Rejects
 * whitespace, hex, nan/inf, empty and overflowing values. Caller-provided
 * slices are always short model value texts (< 48 bytes).
 */
static bool is_finite_decimal(text_slice s)
{
    char buf[64];
    size_t i = 0u;
    bool digits_before = false;
    bool digits_after = false;
    char *end = NULL;
    double value;

    if (s.n == 0u || s.n >= sizeof(buf)) {
        return false;
    }
    memcpy(buf, s.p, s.n);
    buf[s.n] = '\0';
    if (buf[i] == '+' || buf[i] == '-') {
        ++i;
    }
    while (buf[i] != '\0' && is_ascii_digit(buf[i])) {
        digits_before = true;
        ++i;
    }
    if (buf[i] == '.') {
        ++i;
        while (buf[i] != '\0' && is_ascii_digit(buf[i])) {
            digits_after = true;
            ++i;
        }
    }
    if (!digits_before && !digits_after) {
        return false;
    }
    if (buf[i] == 'e' || buf[i] == 'E') {
        bool exp_digits = false;
        ++i;
        if (buf[i] == '+' || buf[i] == '-') {
            ++i;
        }
        while (buf[i] != '\0' && is_ascii_digit(buf[i])) {
            exp_digits = true;
            ++i;
        }
        if (!exp_digits) {
            return false;
        }
    }
    if (buf[i] != '\0') {
        return false;
    }
    errno = 0;
    value = strtod(buf, &end);
    if (end == NULL || *end != '\0') {
        return false;
    }
    if (!(value == value) || value > DBL_MAX || value < -DBL_MAX) {
        return false;
    }
    return true;
}

static bool parse_unsigned_decimal(text_slice s, uint64_t max_value, uint64_t *out)
{
    uint64_t value = 0u;
    size_t i;

    if (s.n == 0u) {
        return false;
    }
    for (i = 0u; i < s.n; ++i) {
        unsigned digit;
        if (!is_ascii_digit(s.p[i])) {
            return false;
        }
        digit = (unsigned)(s.p[i] - '0');
        if (value > (max_value - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
    }
    if (out != NULL) {
        *out = value;
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* File input (only summary.txt and metrics.csv, regular files, size limited)*/
/* ------------------------------------------------------------------------- */

static char *join_input_path(const char *dir, const char *leaf)
{
    size_t dir_len = strlen(dir);
    size_t leaf_len = strlen(leaf);
    bool need_sep = !(dir_len > 0u && (dir[dir_len - 1u] == '/' || dir[dir_len - 1u] == '\\'));
    size_t total;
    char *path;

    if (dir_len > (size_t)-1 - leaf_len - 2u) {
        return NULL;
    }
    total = dir_len + (need_sep ? 1u : 0u) + leaf_len + 1u;
    path = (char *)malloc(total);
    if (path == NULL) {
        return NULL;
    }
    memcpy(path, dir, dir_len);
    if (need_sep) {
        path[dir_len] = '/';
    }
    memcpy(path + dir_len + (need_sep ? 1u : 0u), leaf, leaf_len + 1u);
    return path;
}

static int stat_regular_file(const char *path, uint64_t *size_out, int *error_out)
{
#ifdef _WIN32
    struct _stat st;
    if (_stat(path, &st) != 0) {
        *error_out = errno;
        return 0;
    }
    *error_out = 0;
    if ((st.st_mode & _S_IFREG) == 0) {
        return -1; /* exists but not a regular file */
    }
    if (st.st_size < 0) {
        return -1;
    }
    *size_out = (uint64_t)st.st_size;
    return 1;
#else
    struct stat st;
    if (stat(path, &st) != 0) {
        *error_out = errno;
        return 0;
    }
    *error_out = 0;
    if (!S_ISREG(st.st_mode) || st.st_size < 0) {
        return -1;
    }
    *size_out = (uint64_t)st.st_size;
    return 1;
#endif
}

static isp_eval_status read_input_file(const char *input_dir, const char *leaf, size_t limit, char **out_buf,
                                       size_t *out_len, isp_eval_error *err)
{
    char *path = join_input_path(input_dir, leaf);
    uint64_t size = 0u;
    int stat_error = 0;
    int kind;
    FILE *fp = NULL;
    char *buf = NULL;
    size_t got;
    int extra;

    *out_buf = NULL;
    *out_len = 0u;
    if (path == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory building input file path");
    }
    kind = stat_regular_file(path, &size, &stat_error);
    if (kind == 0) {
        isp_eval_status status = (stat_error == ENOENT || stat_error == ENOTDIR) ? ISP_EVAL_ERR_MISSING_INPUT
                                                                               : ISP_EVAL_ERR_IO;
        free(path);
        return fail_line(err, status, leaf, 0u, "cannot open input file (%s)",
                         status == ISP_EVAL_ERR_MISSING_INPUT ? "missing" : "stat failed");
    }
    if (kind < 0) {
        free(path);
        return fail_line(err, ISP_EVAL_ERR_IO, leaf, 0u, "input path is not a regular file");
    }
    if (size > (uint64_t)limit) {
        free(path);
        return fail_line(err, ISP_EVAL_ERR_FORMAT, leaf, 0u, "input file exceeds maximum size %lu bytes",
                         (unsigned long)limit);
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        isp_eval_status status = (errno == ENOENT || errno == ENOTDIR) ? ISP_EVAL_ERR_MISSING_INPUT : ISP_EVAL_ERR_IO;
        free(path);
        return fail_line(err, status, leaf, 0u, "cannot open input file (%s)",
                         status == ISP_EVAL_ERR_MISSING_INPUT ? "missing" : "open failed");
    }
    free(path);
    path = NULL;
    buf = (char *)malloc((size_t)size + 1u);
    if (buf == NULL) {
        (void)fclose(fp);
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory reading input file");
    }
    got = fread(buf, 1u, (size_t)size, fp);
    if (got != (size_t)size) {
        (void)fclose(fp);
        free(buf);
        return fail_line(err, ISP_EVAL_ERR_IO, leaf, 0u, "failed to read complete input file");
    }
    extra = fgetc(fp);
    if (extra != EOF) {
        (void)fclose(fp);
        free(buf);
        return fail_line(err, ISP_EVAL_ERR_FORMAT, leaf, 0u, "input file grew beyond its checked size");
    }
    if (ferror(fp)) {
        (void)fclose(fp);
        free(buf);
        return fail_line(err, ISP_EVAL_ERR_IO, leaf, 0u, "input read error");
    }
    if (fclose(fp) != 0) {
        free(buf);
        return fail_line(err, ISP_EVAL_ERR_IO, leaf, 0u, "input close error");
    }
    buf[got] = '\0';
    if (memchr(buf, '\0', got) != NULL) {
        free(buf);
        return fail_line(err, ISP_EVAL_ERR_FORMAT, leaf, 0u, "input file contains a NUL byte");
    }
    *out_buf = buf;
    *out_len = got;
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Kind detection and frozen key tables                                      */
/* ------------------------------------------------------------------------- */

enum summary_kind {
    SUMMARY_KIND_UNKNOWN = 0,
    SUMMARY_KIND_IMAGE = 1,
    SUMMARY_KIND_TRACE = 2
};

static const char *const k_image_marker_keys[] = {
    "case_id",       "source_id",     "source_frames", "exposure_group", "arm_a_config",
    "arm_b_config",  "switch_confirmed", "evaluator_version", "contract_version", "verdict",
    "verdict_reason", "crop_frame_offset", "crops", "crop", "crop_error",
};

static const char *const k_trace_marker_keys[] = {
    "trace_schema",         "trace_id",           "source",          "device",
    "time_basis",           "sync_tolerance_ms",  "frame_count",     "event_count",
    "reference_count",      "log_format",         "log_format_reason", "controlled_ab",
    "controlled_ab_reason", "hardware_evidence",  "hardware_evidence_reason",
    "references",           "reference",          "missing_fields",  "frame_reference_missing",
};

static bool key_in_list(text_slice key, const char *const *list, size_t count)
{
    size_t i;

    for (i = 0u; i < count; ++i) {
        if (slice_eq(key, list[i])) {
            return true;
        }
    }
    return false;
}

static isp_eval_status detect_summary_kind(const char *buf, size_t len, enum summary_kind *out_kind,
                                           isp_eval_error *err)
{
    size_t pos = 0u;
    bool has_image = false;
    bool has_trace = false;

    while (pos < len) {
        size_t start = pos;
        size_t line_len;
        size_t colon = (size_t)-1;
        size_t i;

        while (pos < len && buf[pos] != '\n') {
            ++pos;
        }
        line_len = pos - start;
        if (pos < len) {
            ++pos;
        }
        for (i = 0u; i < line_len; ++i) {
            if (buf[start + i] == ':') {
                colon = i;
                break;
            }
        }
        if (colon != (size_t)-1 && colon > 0u) {
            text_slice key;
            key.p = buf + start;
            key.n = colon;
            if (key_in_list(key, k_image_marker_keys, sizeof(k_image_marker_keys) / sizeof(k_image_marker_keys[0]))) {
                has_image = true;
            }
            if (key_in_list(key, k_trace_marker_keys, sizeof(k_trace_marker_keys) / sizeof(k_trace_marker_keys[0]))) {
                has_trace = true;
            }
        }
    }
    if (has_image && has_trace) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "ambiguous report type (both image-run and trace keys present)");
    }
    if (!has_image && !has_trace) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u, "unrecognized report type");
    }
    *out_kind = has_image ? SUMMARY_KIND_IMAGE : SUMMARY_KIND_TRACE;
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Metric summary line parsing (shared by image-run and trace)               */
/* ------------------------------------------------------------------------- */

typedef struct summary_metric_row {
    char id[ISP_EVAL_METRIC_ID_MAX];
    char role[24];
    char direction[24];
    char a[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char b[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char delta[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    bool valid;
} summary_metric_row;

static bool allowed_role(text_slice s)
{
    return slice_eq(s, "target") || slice_eq(s, "side_effect");
}

static bool allowed_direction(text_slice s)
{
    return slice_eq(s, "higher_is_better") || slice_eq(s, "lower_is_better") || slice_eq(s, "none");
}

static isp_eval_status parse_summary_metric_line(const char *line, size_t len, summary_metric_row *row,
                                                 unsigned long line_no, isp_eval_error *err)
{
    const char *end = line + len;
    const char *p;
    const char *m;
    text_slice id;
    text_slice label;
    text_slice role;
    text_slice direction;
    text_slice unit;
    text_slice a;
    text_slice b;
    text_slice delta;
    text_slice valid;
    text_slice reason;

    memset(row, 0, sizeof(*row));
    p = line + strlen("metric: ");
    m = slice_find(p, end, " | ");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing id separator)");
    }
    id.p = p;
    id.n = (size_t)(m - p);
    p = m + 3u;
    m = slice_find(p, end, " | role=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing role)");
    }
    label.p = p;
    label.n = (size_t)(m - p);
    p = m + strlen(" | role=");
    m = slice_find(p, end, " | direction=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing direction)");
    }
    role.p = p;
    role.n = (size_t)(m - p);
    p = m + strlen(" | direction=");
    m = slice_find(p, end, " | unit=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing unit)");
    }
    direction.p = p;
    direction.n = (size_t)(m - p);
    p = m + strlen(" | unit=");
    m = slice_find(p, end, " | a=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing a value)");
    }
    unit.p = p;
    unit.n = (size_t)(m - p);
    p = m + strlen(" | a=");
    m = slice_find(p, end, " | b=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing b value)");
    }
    a.p = p;
    a.n = (size_t)(m - p);
    p = m + strlen(" | b=");
    m = slice_find(p, end, " | delta=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing delta)");
    }
    b.p = p;
    b.n = (size_t)(m - p);
    p = m + strlen(" | delta=");
    m = slice_find(p, end, " | valid=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing valid)");
    }
    delta.p = p;
    delta.n = (size_t)(m - p);
    p = m + strlen(" | valid=");
    m = slice_find(p, end, " | reason=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed metric line (missing reason)");
    }
    valid.p = p;
    valid.n = (size_t)(m - p);
    p = m + strlen(" | reason=");
    reason.p = p;
    reason.n = (size_t)(end - p);

    if (id.n == 0u || id.n >= sizeof(row->id)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric id length");
    }
    if (label.n >= ISP_EVAL_LABEL_MAX) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "metric label exceeds maximum length");
    }
    if (!allowed_role(role)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric role '%.*s'",
                         (int)(role.n > 32u ? 32u : role.n), role.p);
    }
    if (!allowed_direction(direction)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric direction '%.*s'",
                         (int)(direction.n > 32u ? 32u : direction.n), direction.p);
    }
    if (unit.n == 0u || unit.n >= ISP_EVAL_UNIT_MAX) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric unit length");
    }
    if (a.n >= sizeof(row->a) || b.n >= sizeof(row->b) || delta.n >= sizeof(row->delta)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "metric numeric text exceeds maximum length");
    }
    if (reason.n == 0u || reason.n >= ISP_EVAL_REASON_MAX) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric reason length");
    }
    if (!slice_eq(valid, "true") && !slice_eq(valid, "false")) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid metric valid flag '%.*s'",
                         (int)(valid.n > 16u ? 16u : valid.n), valid.p);
    }
    row->valid = slice_eq(valid, "true");

    if (!copy_slice_text(row->id, sizeof(row->id), id) || !copy_slice_text(row->role, sizeof(row->role), role) ||
        !copy_slice_text(row->direction, sizeof(row->direction), direction)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "metric field exceeds maximum length");
    }
    if (row->valid) {
        if (!is_finite_decimal(a) || !is_finite_decimal(b) || !is_finite_decimal(delta)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "valid metric has a malformed or missing numeric value");
        }
        if (!copy_slice_text(row->a, sizeof(row->a), a) || !copy_slice_text(row->b, sizeof(row->b), b) ||
            !copy_slice_text(row->delta, sizeof(row->delta), delta)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "metric numeric text too long");
        }
    } else {
        if (!slice_eq(a, "n/a") || !slice_eq(b, "n/a") || !slice_eq(delta, "n/a")) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "invalid metric must use n/a for a, b and delta");
        }
        row->a[0] = '\0';
        row->b[0] = '\0';
        row->delta[0] = '\0';
    }
    return ISP_EVAL_OK;
}

static isp_eval_status add_summary_metric(summary_metric_row *rows, size_t *count, const summary_metric_row *row,
                                          unsigned long line_no, isp_eval_error *err)
{
    size_t i;

    if (*count >= (size_t)ISP_EVAL_HTML_MAX_METRICS) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "too many metric lines (maximum %u)",
                         (unsigned)ISP_EVAL_HTML_MAX_METRICS);
    }
    for (i = 0u; i < *count; ++i) {
        if (strcmp(rows[i].id, row->id) == 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "duplicate metric id '%s'", row->id);
        }
    }
    rows[*count] = *row;
    ++(*count);
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Image summary.txt parsing                                                 */
/* ------------------------------------------------------------------------- */

enum image_key_index {
    IMG_K_CASE_ID = 0,
    IMG_K_MODULE,
    IMG_K_SCENE,
    IMG_K_PROVENANCE,
    IMG_K_DATA_NOTE,
    IMG_K_SOURCE_ID,
    IMG_K_SOURCE_FRAMES,
    IMG_K_EXPOSURE_GROUP,
    IMG_K_ARM_A_CONFIG,
    IMG_K_ARM_B_CONFIG,
    IMG_K_SWITCH_CONFIRMED,
    IMG_K_EVALUATOR_VERSION,
    IMG_K_CONTRACT_VERSION,
    IMG_K_VERDICT,
    IMG_K_VERDICT_REASON,
    IMG_K_SIDE_EFFECT,
    IMG_K_SIDE_EFFECT_NOTE,
    IMG_K_CROP_FRAME_OFFSET,
    IMG_K_COUNT
};

static const char *const k_image_key_names[IMG_K_COUNT] = {
    "case_id",           "module",          "scene",              "provenance",
    "data_note",         "source_id",       "source_frames",      "exposure_group",
    "arm_a_config",      "arm_b_config",    "switch_confirmed",   "evaluator_version",
    "contract_version",  "verdict",         "verdict_reason",     "side_effect",
    "side_effect_note",  "crop_frame_offset",
};

static bool split_key_value(const char *line, size_t len, text_slice *key, text_slice *value)
{
    size_t i;

    for (i = 0u; i + 1u < len; ++i) {
        if (line[i] == ':' && line[i + 1u] == ' ') {
            key->p = line;
            key->n = i;
            value->p = line + i + 2u;
            value->n = len - (i + 2u);
            return key->n > 0u;
        }
    }
    return false;
}

static bool is_roi_name(text_slice s)
{
    size_t i;

    if (s.n == 0u || s.n > 63u) {
        return false;
    }
    for (i = 0u; i < s.n; ++i) {
        char c = s.p[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
              c == '-')) {
            return false;
        }
    }
    return true;
}

static isp_eval_status store_summary_text(isp_eval_error *err, unsigned long line_no, const char *key,
                                          text_slice value, char *dst, size_t cap, bool require_nonempty)
{
    if (require_nonempty && value.n == 0u) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "%s must not be empty", key);
    }
    if (value.n >= cap) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "%s exceeds maximum length %lu", key,
                         (unsigned long)(cap - 1u));
    }
    if (!copy_slice_text(dst, cap, value)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "%s cannot be stored", key);
    }
    return ISP_EVAL_OK;
}

static bool valid_verdict(text_slice s)
{
    return slice_eq(s, "unverified") || slice_eq(s, "improved") || slice_eq(s, "no_significant_change") ||
           slice_eq(s, "improved_with_cost") || slice_eq(s, "worse");
}

static bool valid_side_effect(text_slice s)
{
    return slice_eq(s, "unmeasured") || slice_eq(s, "clean") || slice_eq(s, "cost");
}

static isp_eval_status parse_image_summary(const char *buf, size_t len, isp_eval_html_report *report,
                                           summary_metric_row *rows, size_t *row_count, isp_eval_error *err)
{
    enum { STATE_HEADER = 0, STATE_METRICS = 1, STATE_CROPS = 2 } state = STATE_HEADER;
    uint32_t seen = 0u;
    size_t pos = 0u;
    unsigned long line_no = 0u;
    bool metrics_seen = false;
    bool crops_seen = false;

    *row_count = 0u;
    while (pos < len) {
        size_t start = pos;
        size_t line_len;
        size_t i;
        const char *line;

        while (pos < len && buf[pos] != '\n') {
            ++pos;
        }
        line_len = pos - start;
        if (pos < len) {
            ++pos;
        }
        ++line_no;
        line = buf + start;
        if (line_len == 0u) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "empty line");
        }
        for (i = 0u; i < line_len; ++i) {
            unsigned char c = (unsigned char)line[i];
            if (c < 0x20u || c == 0x7Fu) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                 "forbidden control character in summary line");
            }
        }
        if (state == STATE_HEADER) {
            if (line_len == strlen("metrics:") && memcmp(line, "metrics:", line_len) == 0) {
                state = STATE_METRICS;
                metrics_seen = true;
                continue;
            }
            {
                text_slice key;
                text_slice value;
                if (!split_key_value(line, line_len, &key, &value)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed key/value line");
                }
                if (slice_eq(key, "case_id")) {
                    uint32_t bit = 1u << IMG_K_CASE_ID;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "duplicate key 'case_id'");
                    }
                    seen |= bit;
                    {
                        isp_eval_status st = store_summary_text(err, line_no, "case_id", value, report->case_id,
                                                                sizeof(report->case_id), true);
                        if (st != ISP_EVAL_OK) {
                            return st;
                        }
                    }
                } else if (slice_eq(key, "module")) {
                    uint32_t bit = 1u << IMG_K_MODULE;
                    char token[ISP_EVAL_NAME_MAX];
                    isp_eval_module module = ISP_EVAL_MODULE_UNKNOWN;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "duplicate key 'module'");
                    }
                    seen |= bit;
                    if (value.n == 0u || value.n >= sizeof(token) || !copy_slice_text(token, sizeof(token), value) ||
                        !isp_eval_module_from_name(token, &module) || module == ISP_EVAL_MODULE_UNKNOWN) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid or overlong module token");
                    }
                    if (!copy_slice_text(report->module, sizeof(report->module), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "module too long");
                    }
                } else if (slice_eq(key, "scene")) {
                    uint32_t bit = 1u << IMG_K_SCENE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "duplicate key 'scene'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "scene", value, report->scene, sizeof(report->scene), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "provenance")) {
                    uint32_t bit = 1u << IMG_K_PROVENANCE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'provenance'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "provenance", value, report->provenance,
                                            sizeof(report->provenance), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "data_note")) {
                    uint32_t bit = 1u << IMG_K_DATA_NOTE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'data_note'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "data_note", value, report->data_note,
                                            sizeof(report->data_note), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "source_id")) {
                    uint32_t bit = 1u << IMG_K_SOURCE_ID;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'source_id'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "source_id", value, report->source_id,
                                            sizeof(report->source_id), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "source_frames")) {
                    uint32_t bit = 1u << IMG_K_SOURCE_FRAMES;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'source_frames'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "source_frames", value, report->source_frames,
                                            sizeof(report->source_frames), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "exposure_group")) {
                    uint32_t bit = 1u << IMG_K_EXPOSURE_GROUP;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'exposure_group'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "exposure_group", value, report->exposure_group,
                                            sizeof(report->exposure_group), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "arm_a_config")) {
                    uint32_t bit = 1u << IMG_K_ARM_A_CONFIG;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'arm_a_config'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "arm_a_config", value, report->arm_a_config,
                                            sizeof(report->arm_a_config), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "arm_b_config")) {
                    uint32_t bit = 1u << IMG_K_ARM_B_CONFIG;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'arm_b_config'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "arm_b_config", value, report->arm_b_config,
                                            sizeof(report->arm_b_config), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "switch_confirmed")) {
                    uint32_t bit = 1u << IMG_K_SWITCH_CONFIRMED;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'switch_confirmed'");
                    }
                    seen |= bit;
                    if (!slice_eq(value, "yes") && !slice_eq(value, "no")) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid switch_confirmed (expected yes|no)");
                    }
                    if (!copy_slice_text(report->switch_confirmed, sizeof(report->switch_confirmed), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "switch_confirmed too long");
                    }
                } else if (slice_eq(key, "evaluator_version")) {
                    uint32_t bit = 1u << IMG_K_EVALUATOR_VERSION;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'evaluator_version'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "evaluator_version", value, report->evaluator_version,
                                            sizeof(report->evaluator_version), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "contract_version")) {
                    uint32_t bit = 1u << IMG_K_CONTRACT_VERSION;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'contract_version'");
                    }
                    seen |= bit;
                    if (!slice_eq(value, "1")) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "unsupported contract_version (expected 1)");
                    }
                    if (!copy_slice_text(report->contract_version, sizeof(report->contract_version), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "contract_version too long");
                    }
                } else if (slice_eq(key, "verdict")) {
                    uint32_t bit = 1u << IMG_K_VERDICT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'verdict'");
                    }
                    seen |= bit;
                    if (!valid_verdict(value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid verdict token");
                    }
                    if (!copy_slice_text(report->verdict, sizeof(report->verdict), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "verdict too long");
                    }
                } else if (slice_eq(key, "verdict_reason")) {
                    uint32_t bit = 1u << IMG_K_VERDICT_REASON;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'verdict_reason'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "verdict_reason", value, report->verdict_reason,
                                            sizeof(report->verdict_reason), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "side_effect")) {
                    uint32_t bit = 1u << IMG_K_SIDE_EFFECT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'side_effect'");
                    }
                    seen |= bit;
                    if (!valid_side_effect(value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid side_effect token");
                    }
                    if (!copy_slice_text(report->side_effect, sizeof(report->side_effect), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "side_effect too long");
                    }
                } else if (slice_eq(key, "side_effect_note")) {
                    uint32_t bit = 1u << IMG_K_SIDE_EFFECT_NOTE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'side_effect_note'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "side_effect_note", value, report->side_effect_note,
                                            sizeof(report->side_effect_note), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "crop_frame_offset")) {
                    uint32_t bit = 1u << IMG_K_CROP_FRAME_OFFSET;
                    uint64_t parsed = 0u;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'crop_frame_offset'");
                    }
                    seen |= bit;
                    if (!parse_unsigned_decimal(value, 4294967295u, &parsed)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid crop_frame_offset (expected u32 decimal)");
                    }
                    if (!copy_slice_text(report->crop_frame_offset, sizeof(report->crop_frame_offset), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "crop_frame_offset too long");
                    }
                } else {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "unknown or misplaced key in image summary");
                }
            }
        } else if (state == STATE_METRICS) {
            if (line_len == strlen("crops:") && memcmp(line, "crops:", line_len) == 0) {
                state = STATE_CROPS;
                crops_seen = true;
                continue;
            }
            if (line_len > strlen("metric: ") && memcmp(line, "metric: ", strlen("metric: ")) == 0) {
                summary_metric_row row;
                isp_eval_status st = parse_summary_metric_line(line, line_len, &row, line_no, err);
                if (st != ISP_EVAL_OK) {
                    return st;
                }
                st = add_summary_metric(rows, row_count, &row, line_no, err);
                if (st != ISP_EVAL_OK) {
                    return st;
                }
                continue;
            }
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "unexpected line in metrics section");
        } else {
            if (line_len > strlen("crop: ") && memcmp(line, "crop: ", strlen("crop: ")) == 0) {
                const char *p = line + strlen("crop: ");
                const char *end = line + line_len;
                const char *sp;
                text_slice roi;
                text_slice off_s;
                text_slice on_s;
                text_slice ab_s;
                text_slice diff_s;
                char expected[ISP_EVAL_HTML_REF_MAX];
                char roi_str[ISP_EVAL_NAME_MAX];
                isp_eval_html_crop_entry *entry;
                size_t k;
                int written;

                sp = slice_find(p, end, " ");
                if (sp == NULL) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed crop line");
                }
                roi.p = p;
                roi.n = (size_t)(sp - p);
                if (!is_roi_name(roi)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "invalid ROI name in crop line");
                }
                p = sp + 1u;
                sp = slice_find(p, end, " ");
                if (sp == NULL) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop line missing reference fields");
                }
                if ((size_t)(sp - p) < 4u || memcmp(p, "off=", 4u) != 0) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop line missing off reference");
                }
                off_s.p = p + 4u;
                off_s.n = (size_t)(sp - (p + 4u));
                p = sp + 1u;
                sp = slice_find(p, end, " ");
                if (sp == NULL || (size_t)(sp - p) < 3u || memcmp(p, "on=", 3u) != 0) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop line missing on reference");
                }
                on_s.p = p + 3u;
                on_s.n = (size_t)(sp - (p + 3u));
                p = sp + 1u;
                sp = slice_find(p, end, " ");
                if (sp == NULL || (size_t)(sp - p) < 3u || memcmp(p, "ab=", 3u) != 0) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop line missing ab reference");
                }
                ab_s.p = p + 3u;
                ab_s.n = (size_t)(sp - (p + 3u));
                p = sp + 1u;
                if ((size_t)(end - p) < 5u || memcmp(p, "diff=", 5u) != 0) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop line missing diff reference");
                }
                diff_s.p = p + 5u;
                diff_s.n = (size_t)(end - (p + 5u));
                if (slice_find(diff_s.p, end, " ") != NULL) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "unexpected trailing fields on crop line");
                }

                if (!copy_slice_text(roi_str, sizeof(roi_str), roi)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "ROI name too long");
                }
                for (k = 0u; k < report->crop_count; ++k) {
                    if (strcmp(report->crops[k].roi, roi_str) == 0) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate crop ROI '%s'", roi_str);
                    }
                }
                written = snprintf(expected, sizeof(expected), "crops/%s_off.ppm", roi_str);
                if (written < 0 || (size_t)written >= sizeof(expected) || !slice_eq(off_s, expected)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "invalid crop off reference (expected crops/<roi>_off.ppm)");
                }
                written = snprintf(expected, sizeof(expected), "crops/%s_on.ppm", roi_str);
                if (written < 0 || (size_t)written >= sizeof(expected) || !slice_eq(on_s, expected)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "invalid crop on reference (expected crops/<roi>_on.ppm)");
                }
                written = snprintf(expected, sizeof(expected), "crops/%s_ab.ppm", roi_str);
                if (written < 0 || (size_t)written >= sizeof(expected) || !slice_eq(ab_s, expected)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "invalid crop ab reference (expected crops/<roi>_ab.ppm)");
                }
                written = snprintf(expected, sizeof(expected), "crops/%s_diff.ppm", roi_str);
                if (written < 0 || (size_t)written >= sizeof(expected) || !slice_eq(diff_s, expected)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "invalid crop diff reference (expected crops/<roi>_diff.ppm)");
                }
                if (report->crop_count >= (size_t)ISP_EVAL_HTML_MAX_CROPS) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "too many crop entries (maximum %u)", (unsigned)ISP_EVAL_HTML_MAX_CROPS);
                }
                entry = isp_eval_html_report_add_crop(report, roi_str);
                if (entry == NULL) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "cannot add crop entry");
                }
                if (!copy_slice_text(entry->off_ref, sizeof(entry->off_ref), off_s) ||
                    !copy_slice_text(entry->on_ref, sizeof(entry->on_ref), on_s) ||
                    !copy_slice_text(entry->ab_ref, sizeof(entry->ab_ref), ab_s) ||
                    !copy_slice_text(entry->diff_ref, sizeof(entry->diff_ref), diff_s)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop reference path too long");
                }
                continue;
            }
            if (line_len > strlen("crop_error: ") && memcmp(line, "crop_error: ", strlen("crop_error: ")) == 0) {
                const char *rest = line + strlen("crop_error: ");
                size_t rest_len = line_len - strlen("crop_error: ");
                const char *sep = slice_find(rest, line + line_len, ": ");
                isp_eval_html_crop_error *entry;
                text_slice roi_s = {rest, 0u};
                text_slice reason_s;
                static const char *const k_global_prefixes[] = {
                    "ab_mismatch", "invalid_source_info", "source_info_mismatch", "crop_frame_out_of_range",
                    "crop_failed", "missing_roi",
                };
                bool split_roi = false;

                if (sep != NULL) {
                    text_slice candidate;
                    candidate.p = rest;
                    candidate.n = (size_t)(sep - rest);
                    if (is_roi_name(candidate) &&
                        !key_in_list(candidate, k_global_prefixes,
                                     sizeof(k_global_prefixes) / sizeof(k_global_prefixes[0]))) {
                        split_roi = true;
                        roi_s = candidate;
                        reason_s.p = sep + 2u;
                        reason_s.n = (size_t)((line + line_len) - (sep + 2u));
                    }
                }
                if (!split_roi) {
                    reason_s.p = rest;
                    reason_s.n = rest_len;
                }
                if (reason_s.n == 0u) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop_error reason must not be empty");
                }
                if (split_roi && roi_s.n >= (size_t)ISP_EVAL_NAME_MAX) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "crop_error ROI too long");
                }
                if (reason_s.n >= ISP_EVAL_REASON_MAX) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop_error reason exceeds maximum length");
                }
                if (report->crop_error_count >= (size_t)ISP_EVAL_HTML_MAX_CROP_ERRORS) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "too many crop_error entries (maximum %u)",
                                     (unsigned)ISP_EVAL_HTML_MAX_CROP_ERRORS);
                }
                entry = isp_eval_html_report_add_crop_error(report);
                if (entry == NULL) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "cannot add crop_error entry");
                }
                if (split_roi && !copy_slice_text(entry->roi, sizeof(entry->roi), roi_s)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "crop_error ROI too long");
                }
                if (!copy_slice_text(entry->reason, sizeof(entry->reason), reason_s)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "crop_error reason too long");
                }
                continue;
            }
            if (line_len >= strlen("note:") && memcmp(line, "note:", strlen("note:")) == 0) {
                /* Contract permits optional trailing `note:` supplementary lines. */
                continue;
            }
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "unexpected line in crops section");
        }
    }

    if (state != STATE_CROPS || !metrics_seen || !crops_seen) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "incomplete image summary (missing metrics: or crops: section)");
    }
    if (seen != ((1u << IMG_K_COUNT) - 1u)) {
        unsigned i;
        for (i = 0u; i < (unsigned)IMG_K_COUNT; ++i) {
            if ((seen & (1u << i)) == 0u) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                                 "incomplete image summary (missing required key '%s')", k_image_key_names[i]);
            }
        }
    }
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Trace summary.txt parsing                                                 */
/* ------------------------------------------------------------------------- */

enum trace_key_index {
    TR_K_TRACE_SCHEMA = 0,
    TR_K_MODULE,
    TR_K_TRACE_ID,
    TR_K_SOURCE,
    TR_K_DEVICE,
    TR_K_SCENE,
    TR_K_PROVENANCE,
    TR_K_DATA_NOTE,
    TR_K_TIME_BASIS,
    TR_K_SYNC_TOLERANCE_MS,
    TR_K_FRAME_COUNT,
    TR_K_EVENT_COUNT,
    TR_K_REFERENCE_COUNT,
    TR_K_LOG_FORMAT,
    TR_K_LOG_FORMAT_REASON,
    TR_K_CONTROLLED_AB,
    TR_K_CONTROLLED_AB_REASON,
    TR_K_HARDWARE_EVIDENCE,
    TR_K_HARDWARE_EVIDENCE_REASON,
    TR_K_SIDE_EFFECT,
    TR_K_SIDE_EFFECT_NOTE,
    TR_K_COUNT
};

static const char *const k_trace_key_names[TR_K_COUNT] = {
    "trace_schema",         "module",                "trace_id",          "source",
    "device",               "scene",                 "provenance",        "data_note",
    "time_basis",           "sync_tolerance_ms",     "frame_count",       "event_count",
    "reference_count",      "log_format",            "log_format_reason", "controlled_ab",
    "controlled_ab_reason", "hardware_evidence",     "hardware_evidence_reason",
    "side_effect",          "side_effect_note",
};

static bool valid_tri_state(text_slice s)
{
    return slice_eq(s, "yes") || slice_eq(s, "no") || slice_eq(s, "unknown");
}

static bool valid_reference_name(text_slice s)
{
    size_t i;

    if (s.n == 0u || s.n > 63u || s.p[0] == '.' || s.p[s.n - 1u] == '.') {
        return false;
    }
    for (i = 0u; i < s.n; ++i) {
        char c = s.p[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
              c == '-' || c == '.')) {
            return false;
        }
        if (c == '.' && i + 1u < s.n && s.p[i + 1u] == '.') {
            return false;
        }
    }
    return true;
}

static bool valid_log_format(text_slice s)
{
    return slice_eq(s, "valid") || slice_eq(s, "invalid") || slice_eq(s, "unverified");
}

static bool valid_controlled_ab(text_slice s)
{
    return slice_eq(s, "improved") || slice_eq(s, "no_significant_change") || slice_eq(s, "worse") ||
           slice_eq(s, "unverified");
}

static bool valid_hardware_evidence(text_slice s)
{
    return slice_eq(s, "confirmed") || slice_eq(s, "not_confirmed") || slice_eq(s, "contradicted") ||
           slice_eq(s, "unverified");
}

static isp_eval_status parse_reference_line(const char *line, size_t len, isp_eval_html_report *report,
                                            bool *none_seen, unsigned long line_no, isp_eval_error *err)
{
    const char *end = line + len;
    const char *p;
    const char *m;
    text_slice seg;
    isp_eval_html_reference tmp;
    size_t i;

    memset(&tmp, 0, sizeof(tmp));
    p = line + strlen("reference: ");
    if (slice_eq((text_slice){p, (size_t)(end - p)}, "(none)")) {
        if (*none_seen || report->reference_count > 0u) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "conflicting reference: (none) sentinel");
        }
        *none_seen = true;
        return ISP_EVAL_OK;
    }
    if (*none_seen) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "reference line conflicts with earlier reference: (none)");
    }
    /* name */
    m = slice_find(p, end, " | kind=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed reference line (missing kind)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!valid_reference_name(seg) || !copy_slice_text(tmp.name, sizeof(tmp.name), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "invalid or overlong reference name");
    }
    p = m + strlen(" | kind=");
    /* kind */
    m = slice_find(p, end, " | present=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing present)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (seg.n == 0u || !copy_slice_text(tmp.kind, sizeof(tmp.kind), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid or overlong reference kind");
    }
    p = m + strlen(" | present=");
    /* present */
    m = slice_find(p, end, " | valid=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing valid)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!valid_tri_state(seg) || !copy_slice_text(tmp.present, sizeof(tmp.present), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid reference present token");
    }
    p = m + strlen(" | valid=");
    /* valid */
    m = slice_find(p, end, " | independent=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing independent)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!valid_tri_state(seg) || !copy_slice_text(tmp.valid, sizeof(tmp.valid), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid reference valid token");
    }
    p = m + strlen(" | independent=");
    /* independent */
    m = slice_find(p, end, " | source=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing source)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!valid_tri_state(seg) || !copy_slice_text(tmp.independent, sizeof(tmp.independent), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid reference independent token");
    }
    p = m + strlen(" | source=");
    /* source */
    m = slice_find(p, end, " | value=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing value)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!copy_slice_text(tmp.source, sizeof(tmp.source), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "reference source exceeds maximum length");
    }
    p = m + strlen(" | value=");
    /* value */
    m = slice_find(p, end, " | unit=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing unit)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (slice_eq(seg, "n/a")) {
        tmp.has_value = false;
        if (!copy_slice_text(tmp.value, sizeof(tmp.value), seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "reference value text too long");
        }
    } else {
        if (!is_finite_decimal(seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid reference value");
        }
        tmp.has_value = true;
        if (!copy_slice_text(tmp.value, sizeof(tmp.value), seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "reference value text too long");
        }
    }
    p = m + strlen(" | unit=");
    /* unit */
    m = slice_find(p, end, " | time_ms=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing time_ms)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (!copy_slice_text(tmp.unit, sizeof(tmp.unit), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "reference unit exceeds maximum length");
    }
    p = m + strlen(" | time_ms=");
    /* time_ms */
    m = slice_find(p, end, " | missing_reason=");
    if (m == NULL) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "malformed reference line (missing missing_reason)");
    }
    seg.p = p;
    seg.n = (size_t)(m - p);
    if (slice_eq(seg, "n/a")) {
        tmp.has_time_ms = false;
        if (!copy_slice_text(tmp.time_ms, sizeof(tmp.time_ms), seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "reference time_ms text too long");
        }
    } else {
        if (!is_finite_decimal(seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "invalid reference time_ms");
        }
        tmp.has_time_ms = true;
        if (!copy_slice_text(tmp.time_ms, sizeof(tmp.time_ms), seg)) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "reference time_ms text too long");
        }
    }
    p = m + strlen(" | missing_reason=");
    /* missing_reason (rest of line) */
    seg.p = p;
    seg.n = (size_t)(end - p);
    if (!copy_slice_text(tmp.missing_reason, sizeof(tmp.missing_reason), seg)) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "reference missing_reason exceeds maximum length");
    }

    for (i = 0u; i < report->reference_count; ++i) {
        if (strcmp(report->references[i].name, tmp.name) == 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "duplicate reference name '%s'", tmp.name);
        }
    }
    if (report->reference_count >= (size_t)ISP_EVAL_HTML_MAX_REFERENCES) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                         "too many reference entries (maximum %u)", (unsigned)ISP_EVAL_HTML_MAX_REFERENCES);
    }
    {
        isp_eval_html_reference *entry = isp_eval_html_report_add_reference(report);
        if (entry == NULL) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "cannot add reference entry");
        }
        *entry = tmp;
    }
    return ISP_EVAL_OK;
}

static isp_eval_status parse_trace_summary(const char *buf, size_t len, isp_eval_html_report *report,
                                           summary_metric_row *rows, size_t *row_count, isp_eval_error *err)
{
    enum { STATE_HEADER = 0, STATE_REFERENCES = 1, STATE_POST_REFERENCES = 2, STATE_METRICS = 3 } state = STATE_HEADER;
    uint32_t seen = 0u;
    size_t pos = 0u;
    unsigned long line_no = 0u;
    bool references_seen = false;
    bool metrics_seen = false;
    bool missing_fields_seen = false;
    bool frame_ref_missing_seen = false;
    bool reference_none_seen = false;
    uint64_t reference_count_value = 0u;

    *row_count = 0u;
    while (pos < len) {
        size_t start = pos;
        size_t line_len;
        size_t i;
        const char *line;

        while (pos < len && buf[pos] != '\n') {
            ++pos;
        }
        line_len = pos - start;
        if (pos < len) {
            ++pos;
        }
        ++line_no;
        line = buf + start;
        if (line_len == 0u) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "empty line");
        }
        for (i = 0u; i < line_len; ++i) {
            unsigned char c = (unsigned char)line[i];
            if (c < 0x20u || c == 0x7Fu) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                 "forbidden control character in summary line");
            }
        }
        if (state == STATE_METRICS) {
            if (line_len > strlen("metric: ") && memcmp(line, "metric: ", strlen("metric: ")) == 0) {
                summary_metric_row row;
                isp_eval_status st = parse_summary_metric_line(line, line_len, &row, line_no, err);
                if (st != ISP_EVAL_OK) {
                    return st;
                }
                st = add_summary_metric(rows, row_count, &row, line_no, err);
                if (st != ISP_EVAL_OK) {
                    return st;
                }
                continue;
            }
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                             "unexpected line after metrics section");
        }
        if (state == STATE_REFERENCES) {
            if (line_len > strlen("reference: ") && memcmp(line, "reference: ", strlen("reference: ")) == 0) {
                isp_eval_status st = parse_reference_line(line, line_len, report, &reference_none_seen, line_no, err);
                if (st != ISP_EVAL_OK) {
                    return st;
                }
                continue;
            }
            if (line_len == strlen("metrics:") && memcmp(line, "metrics:", line_len) == 0) {
                state = STATE_METRICS;
                metrics_seen = true;
                continue;
            }
            /* Otherwise fall through to post-reference key handling below. */
            state = STATE_POST_REFERENCES;
        }
        if (state == STATE_HEADER || state == STATE_POST_REFERENCES) {
            if (line_len == strlen("references:") && memcmp(line, "references:", line_len) == 0) {
                if (state != STATE_HEADER || references_seen) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "misplaced or duplicate references section");
                }
                references_seen = true;
                state = STATE_REFERENCES;
                continue;
            }
            if (line_len == strlen("metrics:") && memcmp(line, "metrics:", line_len) == 0) {
                if (state != STATE_POST_REFERENCES || metrics_seen) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "misplaced or duplicate metrics section");
                }
                metrics_seen = true;
                state = STATE_METRICS;
                continue;
            }
            {
                text_slice key;
                text_slice value;
                if (!split_key_value(line, line_len, &key, &value)) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "malformed key/value line");
                }
                if (slice_eq(key, "missing_fields") || slice_eq(key, "frame_reference_missing")) {
                    bool is_missing_fields = slice_eq(key, "missing_fields");
                    uint32_t bit = 1u << (is_missing_fields ? TR_K_COUNT + 0 : TR_K_COUNT + 1);
                    if (state != STATE_POST_REFERENCES) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "key '%s' appears before references section", is_missing_fields
                                                                                          ? "missing_fields"
                                                                                          : "frame_reference_missing");
                    }
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "duplicate key '%s'",
                                         is_missing_fields ? "missing_fields" : "frame_reference_missing");
                    }
                    seen |= bit;
                    if (is_missing_fields) {
                        isp_eval_status st = store_summary_text(err, line_no, "missing_fields", value,
                                                                report->missing_fields,
                                                                sizeof(report->missing_fields), true);
                        if (st != ISP_EVAL_OK) {
                            return st;
                        }
                        missing_fields_seen = true;
                    } else {
                        isp_eval_status st = store_summary_text(err, line_no, "frame_reference_missing", value,
                                                                report->frame_reference_missing,
                                                                sizeof(report->frame_reference_missing), true);
                        if (st != ISP_EVAL_OK) {
                            return st;
                        }
                        frame_ref_missing_seen = true;
                    }
                    continue;
                }
                if (state != STATE_HEADER) {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "unknown or misplaced key after references section");
                }
                if (slice_eq(key, "trace_schema")) {
                    uint32_t bit = 1u << TR_K_TRACE_SCHEMA;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'trace_schema'");
                    }
                    seen |= bit;
                    if (!slice_eq(value, "1")) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "unsupported trace_schema (expected 1)");
                    }
                    if (!copy_slice_text(report->trace_schema, sizeof(report->trace_schema), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "trace_schema too long");
                    }
                } else if (slice_eq(key, "module")) {
                    uint32_t bit = 1u << TR_K_MODULE;
                    char token[ISP_EVAL_NAME_MAX];
                    isp_eval_trace_module module = ISP_EVAL_TRACE_MODULE_UNKNOWN;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'module'");
                    }
                    seen |= bit;
                    if (value.n == 0u || value.n >= sizeof(token) || !copy_slice_text(token, sizeof(token), value) ||
                        !isp_eval_trace_module_from_name(token, &module) ||
                        module == ISP_EVAL_TRACE_MODULE_UNKNOWN) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid or overlong trace module token");
                    }
                    if (!copy_slice_text(report->module, sizeof(report->module), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "module too long");
                    }
                } else if (slice_eq(key, "trace_id")) {
                    uint32_t bit = 1u << TR_K_TRACE_ID;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'trace_id'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "trace_id", value, report->case_id,
                                            sizeof(report->case_id), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "source")) {
                    uint32_t bit = 1u << TR_K_SOURCE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'source'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "source", value, report->trace_source,
                                            sizeof(report->trace_source), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "device")) {
                    uint32_t bit = 1u << TR_K_DEVICE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'device'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "device", value, report->device, sizeof(report->device),
                                            true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "scene")) {
                    uint32_t bit = 1u << TR_K_SCENE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'scene'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "scene", value, report->scene, sizeof(report->scene), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "provenance")) {
                    uint32_t bit = 1u << TR_K_PROVENANCE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'provenance'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "provenance", value, report->provenance,
                                            sizeof(report->provenance), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "data_note")) {
                    uint32_t bit = 1u << TR_K_DATA_NOTE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'data_note'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "data_note", value, report->data_note,
                                            sizeof(report->data_note), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "time_basis")) {
                    uint32_t bit = 1u << TR_K_TIME_BASIS;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'time_basis'");
                    }
                    seen |= bit;
                    if (!slice_eq(value, "relative_ms")) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid time_basis (expected relative_ms)");
                    }
                    if (!copy_slice_text(report->time_basis, sizeof(report->time_basis), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "time_basis too long");
                    }
                } else if (slice_eq(key, "sync_tolerance_ms")) {
                    uint32_t bit = 1u << TR_K_SYNC_TOLERANCE_MS;
                    uint64_t parsed = 0u;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'sync_tolerance_ms'");
                    }
                    seen |= bit;
                    if (!parse_unsigned_decimal(value, 4294967295u, &parsed)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid sync_tolerance_ms (expected u32 decimal)");
                    }
                    if (!copy_slice_text(report->sync_tolerance_ms, sizeof(report->sync_tolerance_ms), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "sync_tolerance_ms too long");
                    }
                } else if (slice_eq(key, "frame_count")) {
                    uint32_t bit = 1u << TR_K_FRAME_COUNT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'frame_count'");
                    }
                    seen |= bit;
                    if (!parse_unsigned_decimal(value, UINT64_MAX, NULL)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid frame_count (expected unsigned decimal)");
                    }
                    if (!copy_slice_text(report->frame_count, sizeof(report->frame_count), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "frame_count too long");
                    }
                } else if (slice_eq(key, "event_count")) {
                    uint32_t bit = 1u << TR_K_EVENT_COUNT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'event_count'");
                    }
                    seen |= bit;
                    if (!parse_unsigned_decimal(value, UINT64_MAX, NULL)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid event_count (expected unsigned decimal)");
                    }
                    if (!copy_slice_text(report->event_count, sizeof(report->event_count), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no, "event_count too long");
                    }
                } else if (slice_eq(key, "reference_count")) {
                    uint32_t bit = 1u << TR_K_REFERENCE_COUNT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'reference_count'");
                    }
                    seen |= bit;
                    if (!parse_unsigned_decimal(value, UINT64_MAX, &reference_count_value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid reference_count (expected unsigned decimal)");
                    }
                    if (!copy_slice_text(report->reference_count_text, sizeof(report->reference_count_text), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "reference_count too long");
                    }
                } else if (slice_eq(key, "log_format")) {
                    uint32_t bit = 1u << TR_K_LOG_FORMAT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'log_format'");
                    }
                    seen |= bit;
                    if (!valid_log_format(value) ||
                        !copy_slice_text(report->log_format, sizeof(report->log_format), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid log_format token");
                    }
                } else if (slice_eq(key, "log_format_reason")) {
                    uint32_t bit = 1u << TR_K_LOG_FORMAT_REASON;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'log_format_reason'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "log_format_reason", value, report->log_format_reason,
                                            sizeof(report->log_format_reason), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "controlled_ab")) {
                    uint32_t bit = 1u << TR_K_CONTROLLED_AB;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'controlled_ab'");
                    }
                    seen |= bit;
                    if (!valid_controlled_ab(value) ||
                        !copy_slice_text(report->controlled_ab, sizeof(report->controlled_ab), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid controlled_ab token");
                    }
                } else if (slice_eq(key, "controlled_ab_reason")) {
                    uint32_t bit = 1u << TR_K_CONTROLLED_AB_REASON;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'controlled_ab_reason'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "controlled_ab_reason", value, report->controlled_ab_reason,
                                            sizeof(report->controlled_ab_reason), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "hardware_evidence")) {
                    uint32_t bit = 1u << TR_K_HARDWARE_EVIDENCE;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'hardware_evidence'");
                    }
                    seen |= bit;
                    if (!valid_hardware_evidence(value) ||
                        !copy_slice_text(report->hardware_evidence, sizeof(report->hardware_evidence), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid hardware_evidence token");
                    }
                } else if (slice_eq(key, "hardware_evidence_reason")) {
                    uint32_t bit = 1u << TR_K_HARDWARE_EVIDENCE_REASON;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'hardware_evidence_reason'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "hardware_evidence_reason", value,
                                            report->hardware_evidence_reason,
                                            sizeof(report->hardware_evidence_reason), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else if (slice_eq(key, "side_effect")) {
                    uint32_t bit = 1u << TR_K_SIDE_EFFECT;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'side_effect'");
                    }
                    seen |= bit;
                    if (!valid_side_effect(value) ||
                        !copy_slice_text(report->side_effect, sizeof(report->side_effect), value)) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "invalid side_effect token");
                    }
                } else if (slice_eq(key, "side_effect_note")) {
                    uint32_t bit = 1u << TR_K_SIDE_EFFECT_NOTE;
                    isp_eval_status st;
                    if (seen & bit) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                         "duplicate key 'side_effect_note'");
                    }
                    seen |= bit;
                    st = store_summary_text(err, line_no, "side_effect_note", value, report->side_effect_note,
                                            sizeof(report->side_effect_note), true);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                } else {
                    return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", line_no,
                                     "unknown or misplaced key in trace summary");
                }
            }
        }
    }

    if (!metrics_seen || state != STATE_METRICS) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "incomplete trace summary (missing metrics: section)");
    }
    if (!references_seen) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "incomplete trace summary (missing references: section)");
    }
    if (!missing_fields_seen || !frame_ref_missing_seen) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "incomplete trace summary (missing missing_fields or frame_reference_missing)");
    }
    if (seen != (((1u << TR_K_COUNT) - 1u) | (1u << (TR_K_COUNT + 0)) | (1u << (TR_K_COUNT + 1)))) {
        unsigned i;
        for (i = 0u; i < (unsigned)TR_K_COUNT; ++i) {
            if ((seen & (1u << i)) == 0u) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                                 "incomplete trace summary (missing required key '%s')", k_trace_key_names[i]);
            }
        }
    }
    if ((uint64_t)report->reference_count != reference_count_value) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "summary.txt", 0u,
                         "reference_count value does not match reference lines");
    }
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* metrics.csv RFC4180 parsing and cross-validation                          */
/* ------------------------------------------------------------------------- */

typedef struct csv_metric_row {
    char module[ISP_EVAL_HTML_TEXT_MAX];
    char id[ISP_EVAL_METRIC_ID_MAX];
    char label[ISP_EVAL_LABEL_MAX];
    char role[24];
    char direction[24];
    char unit[ISP_EVAL_UNIT_MAX];
    char a[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char b[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char delta[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char valid[16];
    char reason[ISP_EVAL_REASON_MAX];
    size_t lens[11];
} csv_metric_row;

static const size_t k_csv_col_caps[11] = {
    ISP_EVAL_HTML_TEXT_MAX, /* module (summary module cap is NAME_MAX, this holds any token) */
    ISP_EVAL_METRIC_ID_MAX,
    ISP_EVAL_LABEL_MAX,
    24u,
    24u,
    ISP_EVAL_UNIT_MAX,
    ISP_EVAL_HTML_VALUE_TEXT_MAX,
    ISP_EVAL_HTML_VALUE_TEXT_MAX,
    ISP_EVAL_HTML_VALUE_TEXT_MAX,
    16u,
    ISP_EVAL_REASON_MAX,
};

static char *csv_row_column(csv_metric_row *row, int col)
{
    switch (col) {
    case 0:
        return row->module;
    case 1:
        return row->id;
    case 2:
        return row->label;
    case 3:
        return row->role;
    case 4:
        return row->direction;
    case 5:
        return row->unit;
    case 6:
        return row->a;
    case 7:
        return row->b;
    case 8:
        return row->delta;
    case 9:
        return row->valid;
    default:
        return row->reason;
    }
}

/* Returns 1 when record ended at newline/EOF, negative status on error. */
static isp_eval_status csv_parse_field(const char *buf, size_t total, size_t *pos, int col, csv_metric_row *row,
                                       unsigned long line_no, isp_eval_error *err)
{
    char *dst = csv_row_column(row, col);
    size_t cap = k_csv_col_caps[col];
    size_t len = 0u;
    size_t p = *pos;

    if (p >= total) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "unexpected end of file in record");
    }
    if (buf[p] == '"') {
        bool closed = false;
        ++p;
        while (p < total) {
            char c = buf[p];
            if (c == '"') {
                if (p + 1u < total && buf[p + 1u] == '"') {
                    if (len + 1u >= cap) {
                        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                         "column %d exceeds maximum field length", col + 1);
                    }
                    dst[len++] = '"';
                    p += 2u;
                    continue;
                }
                ++p;
                closed = true;
                break;
            }
            if (len + 1u >= cap) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "column %d exceeds maximum field length", col + 1);
            }
            dst[len++] = c;
            ++p;
        }
        if (!closed) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "unterminated quoted CSV field");
        }
        if (p < total && buf[p] != ',' && buf[p] != '\n') {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "unexpected character after closing CSV quote");
        }
    } else {
        while (p < total && buf[p] != ',' && buf[p] != '\n') {
            char c = buf[p];
            if (c == '\r') {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "carriage return outside quoted CSV field");
            }
            if (c == '"') {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "quote character inside unquoted CSV field");
            }
            if (len + 1u >= cap) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "column %d exceeds maximum field length", col + 1);
            }
            dst[len++] = c;
            ++p;
        }
    }
    dst[len] = '\0';
    row->lens[col] = len;
    *pos = p;
    if (p >= total) {
        if (col != 10) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "record has %d fields (expected 11)", col + 1);
        }
        return ISP_EVAL_OK;
    }
    if (buf[p] == ',') {
        if (col == 10) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "record has more than 11 fields");
        }
        *pos = p + 1u;
        if (*pos >= total) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "record ends after a comma (expected 11 fields)");
        }
        return ISP_EVAL_OK;
    }
    /* newline */
    if (col != 10) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "record has %d fields (expected 11)",
                         col + 1);
    }
    *pos = p + 1u;
    return ISP_EVAL_OK;
}

static isp_eval_status parse_csv_record(const char *buf, size_t total, size_t *pos, csv_metric_row *row,
                                        unsigned long line_no, isp_eval_error *err)
{
    int col;
    isp_eval_status st;

    memset(row, 0, sizeof(*row));
    for (col = 0; col < 11; ++col) {
        st = csv_parse_field(buf, total, pos, col, row, line_no, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (col < 10) {
            /* csv_parse_field at non-final column stops after comma,
             * otherwise it already reported an error for missing fields. */
            if (*pos > 0u && buf[*pos - 1u] != ',') {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "record has fewer than 11 fields");
            }
        }
    }
    return ISP_EVAL_OK;
}

static isp_eval_status parse_metrics_csv_and_crosscheck(const char *buf, size_t len, isp_eval_html_report *report,
                                                        const summary_metric_row *summary_rows, size_t summary_count,
                                                        isp_eval_error *err)
{
    static const char k_header[] =
        "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason";
    const size_t header_len = sizeof(k_header) - 1u;
    size_t pos;
    size_t row_count = 0u;
    unsigned long line_no = 1u;

    if (len < header_len || memcmp(buf, k_header, header_len) != 0) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", 1u,
                         "header does not match frozen 11-column metrics header");
    }
    if (len == header_len) {
        pos = len;
    } else if (buf[header_len] == '\n') {
        pos = header_len + 1u;
    } else {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", 1u,
                         "header is malformed or has extra columns/characters");
    }

    while (pos < len) {
        csv_metric_row row;
        const summary_metric_row *sum;
        bool valid;
        isp_eval_status st;
        isp_eval_html_metric *metric;
        size_t i;

        ++line_no;
        if (row_count >= (size_t)ISP_EVAL_HTML_MAX_METRICS) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "too many metric rows (maximum %u)", (unsigned)ISP_EVAL_HTML_MAX_METRICS);
        }
        if (buf[pos] == '\n') {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "empty CSV record");
        }
        st = parse_csv_record(buf, len, &pos, &row, line_no, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (row.module[0] == '\0' || strcmp(row.module, report->module) != 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "module column does not match summary module");
        }
        if (row.id[0] == '\0' || row.id[0] == '\0') {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "metric_id must not be empty");
        }
        if (row.label[0] == '\0') {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "metric label must not be empty");
        }
        if (!allowed_role((text_slice){row.role, row.lens[3]})) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "invalid metric role");
        }
        if (!allowed_direction((text_slice){row.direction, row.lens[4]})) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "invalid metric direction");
        }
        if (row.unit[0] == '\0') {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "metric unit must not be empty");
        }
        if (!slice_eq((text_slice){row.valid, row.lens[9]}, "true") &&
            !slice_eq((text_slice){row.valid, row.lens[9]}, "false")) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "invalid valid flag (expected true|false)");
        }
        valid = slice_eq((text_slice){row.valid, row.lens[9]}, "true");

        if (row_count >= summary_count) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "metric row count exceeds summary metric line count (%lu)",
                             (unsigned long)summary_count);
        }
        sum = &summary_rows[row_count];
        if (strcmp(row.id, sum->id) != 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "metric_id '%.64s' does not match summary metric_id '%s'", row.id, sum->id);
        }
        if (strcmp(row.role, sum->role) != 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "role does not match summary metric '%s'", sum->id);
        }
        if (strcmp(row.direction, sum->direction) != 0) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "direction does not match summary metric '%s'", sum->id);
        }
        if (valid != sum->valid) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                             "valid flag does not match summary metric '%s'", sum->id);
        }
        if (valid) {
            if (row.a[0] == '\0' || row.b[0] == '\0' || row.delta[0] == '\0') {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "valid metric '%s' must have numeric values", row.id);
            }
            if (!is_finite_decimal((text_slice){row.a, row.lens[6]}) ||
                !is_finite_decimal((text_slice){row.b, row.lens[7]}) ||
                !is_finite_decimal((text_slice){row.delta, row.lens[8]})) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "valid metric '%s' has malformed numeric value", row.id);
            }
            if (row.lens[10] != 0u) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "valid metric '%s' must have empty invalid_reason", row.id);
            }
            if (strcmp(row.a, sum->a) != 0 || strcmp(row.b, sum->b) != 0 || strcmp(row.delta, sum->delta) != 0) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "numeric values do not match summary metric '%s'", sum->id);
            }
        } else {
            if (row.lens[6] != 0u || row.lens[7] != 0u || row.lens[8] != 0u) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "invalid metric '%s' must have empty numeric columns", row.id);
            }
            if (row.lens[10] == 0u) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "invalid metric '%s' must have an invalid_reason", row.id);
            }
        }
        for (i = 0u; i < report->metric_count; ++i) {
            if (strcmp(report->metrics[i].id, row.id) == 0) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "duplicate metric id '%s'", row.id);
            }
        }
        metric = isp_eval_html_report_add_metric(report);
        if (metric == NULL) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "cannot add metric entry");
        }
        if (!copy_slice_text(metric->id, sizeof(metric->id), (text_slice){row.id, row.lens[1]}) ||
            !copy_slice_text(metric->label, sizeof(metric->label), (text_slice){row.label, row.lens[2]}) ||
            !copy_slice_text(metric->role, sizeof(metric->role), (text_slice){row.role, row.lens[3]}) ||
            !copy_slice_text(metric->direction, sizeof(metric->direction),
                             (text_slice){row.direction, row.lens[4]}) ||
            !copy_slice_text(metric->unit, sizeof(metric->unit), (text_slice){row.unit, row.lens[5]})) {
            return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "metric field exceeds maximum length");
        }
        metric->valid = valid;
        if (valid) {
            if (!copy_slice_text(metric->a_value, sizeof(metric->a_value), (text_slice){row.a, row.lens[6]}) ||
                !copy_slice_text(metric->b_value, sizeof(metric->b_value), (text_slice){row.b, row.lens[7]}) ||
                !copy_slice_text(metric->delta, sizeof(metric->delta), (text_slice){row.delta, row.lens[8]})) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no, "metric value too long");
            }
            metric->invalid_reason[0] = '\0';
        } else {
            metric->a_value[0] = '\0';
            metric->b_value[0] = '\0';
            metric->delta[0] = '\0';
            if (!copy_slice_text(metric->invalid_reason, sizeof(metric->invalid_reason),
                                 (text_slice){row.reason, row.lens[10]})) {
                return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", line_no,
                                 "invalid_reason exceeds maximum length");
            }
        }
        ++row_count;
    }

    if (row_count != summary_count) {
        return fail_line(err, ISP_EVAL_ERR_FORMAT, "metrics.csv", 0u,
                         "metric row count (%lu) does not match summary metric line count (%lu)",
                         (unsigned long)row_count, (unsigned long)summary_count);
    }
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Public entry point                                                        */
/* ------------------------------------------------------------------------- */

isp_eval_status isp_eval_html_parse_directory(const char *input_dir, isp_eval_html_report *out,
                                              isp_eval_error *err)
{
    isp_eval_status status;
    char *summary_buf = NULL;
    size_t summary_len = 0u;
    char *metrics_buf = NULL;
    size_t metrics_len = 0u;
    enum summary_kind kind = SUMMARY_KIND_UNKNOWN;
    summary_metric_row summary_rows[ISP_EVAL_HTML_MAX_METRICS];
    size_t summary_row_count = 0u;

    if (input_dir == NULL || input_dir[0] == '\0' || out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input_dir and out report are required");
    }
    isp_eval_html_report_init(out);

    status = read_input_file(input_dir, "summary.txt", (size_t)ISP_EVAL_HTML_MAX_SUMMARY_BYTES, &summary_buf,
                             &summary_len, err);
    if (status != ISP_EVAL_OK) {
        goto done;
    }
    status = detect_summary_kind(summary_buf, summary_len, &kind, err);
    if (status != ISP_EVAL_OK) {
        goto done;
    }
    if (kind == SUMMARY_KIND_IMAGE) {
        out->kind = ISP_EVAL_HTML_KIND_IMAGE_RUN;
        status = parse_image_summary(summary_buf, summary_len, out, summary_rows, &summary_row_count, err);
    } else {
        out->kind = ISP_EVAL_HTML_KIND_TRACE;
        status = parse_trace_summary(summary_buf, summary_len, out, summary_rows, &summary_row_count, err);
    }
    if (status != ISP_EVAL_OK) {
        goto done;
    }
    free(summary_buf);
    summary_buf = NULL;

    status = read_input_file(input_dir, "metrics.csv", (size_t)ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES, &metrics_buf,
                             &metrics_len, err);
    if (status != ISP_EVAL_OK) {
        goto done;
    }
    status = parse_metrics_csv_and_crosscheck(metrics_buf, metrics_len, out, summary_rows, summary_row_count, err);
    if (status != ISP_EVAL_OK) {
        goto done;
    }

done:
    free(summary_buf);
    free(metrics_buf);
    return status;
}
