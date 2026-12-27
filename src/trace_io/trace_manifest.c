/*
 * Trace schema-1 manifest parser (INI style, UTF-8/ASCII, bounded lines).
 *
 * Structural/syntax/type/enum/range errors are input errors (no report).
 * Semantic reference declaration conflicts are recorded in owned->diag and
 * produce a report with log_format invalid, matching the contract split.
 */
#include "trace_io_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRACE_KEY_COUNT 11
#define ARM_KEY_COUNT 5
#define EVENT_KEY_COUNT 4
#define REF_KEY_COUNT 10
#define VALUES_KEY_COUNT 2
#define MAX_KEY_SLOTS 11

enum section_kind {
    SEC_NONE = 0,
    SEC_TRACE,
    SEC_ARM_A,
    SEC_ARM_B,
    SEC_EVENT,
    SEC_REFERENCE,
    SEC_VALUES
};

static const char *const k_trace_keys[TRACE_KEY_COUNT] = {
    "trace_schema", "module",     "trace_id",         "source",  "device", "scene",
    "provenance",   "time_basis", "sync_tolerance_ms", "frames_csv", "description"};
static const char *const k_arm_keys[ARM_KEY_COUNT] = {
    "config_requested", "config_readback", "config_applied", "effective", "readback_ok"};
static const char *const k_event_keys[EVENT_KEY_COUNT] = {"kind", "time_ms", "arm", "description"};
static const char *const k_ref_keys[REF_KEY_COUNT] = {"kind",      "present", "valid",     "independent", "source",
                                                      "value",     "expected", "unit",     "time_ms",
                                                      "missing_reason"};
static const char *const k_values_keys[VALUES_KEY_COUNT] = {"columns", "units"};
static const char *const k_event_kinds[] = {"perturbation", "stimulus", "restore", "settle",
                                            "capability",   "query",    "reference"};
static const char *const k_core_columns[ISP_EVAL_TRACE_CSV_CORE_COLUMNS] = {
    "trace_schema",  "frame_index",  "time_ms",   "arm",      "source",     "device",
    "scene",         "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
    "stable",        "event_id",     "event_kind", "event_time_ms", "perturbation", "reference_present",
    "reference_valid", "reference_independent", "reference_missing", "missing_fields"};

typedef struct manifest_ctx {
    trace_io_owned *owned;
    enum section_kind sec;
    uint32_t sec_line;
    char sec_label[128];
    bool seen_key[MAX_KEY_SLOTS];
    uint32_t key_line[MAX_KEY_SLOTS];
    int current_event;
    int current_ref;
    bool seen_trace;
    bool seen_arm_a;
    bool seen_arm_b;
    bool seen_values;
    bool has_columns;
    bool has_units;
    uint32_t columns_line;
    uint32_t units_line;
    char columns_raw[TRACE_IO_MANIFEST_LINE_MAX];
    char units_raw[TRACE_IO_MANIFEST_LINE_MAX];
} manifest_ctx;

static bool ascii_ieq(const char *a, const char *b)
{
    size_t i = 0;

    for (;;) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (unsigned char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (unsigned char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
        if (ca == '\0') {
            return true;
        }
        ++i;
    }
}

static int key_index(enum section_kind kind, const char *key)
{
    const char *const *names = NULL;
    int count = 0;
    int i;

    switch (kind) {
    case SEC_TRACE:
        names = k_trace_keys;
        count = TRACE_KEY_COUNT;
        break;
    case SEC_ARM_A:
    case SEC_ARM_B:
        names = k_arm_keys;
        count = ARM_KEY_COUNT;
        break;
    case SEC_EVENT:
        names = k_event_keys;
        count = EVENT_KEY_COUNT;
        break;
    case SEC_REFERENCE:
        names = k_ref_keys;
        count = REF_KEY_COUNT;
        break;
    case SEC_VALUES:
        names = k_values_keys;
        count = VALUES_KEY_COUNT;
        break;
    default:
        return -1;
    }
    for (i = 0; i < count; ++i) {
        if (strcmp(names[i], key) == 0) {
            return i;
        }
    }
    return -1;
}

static const char *key_name(enum section_kind kind, int idx)
{
    switch (kind) {
    case SEC_TRACE:
        return idx >= 0 && idx < TRACE_KEY_COUNT ? k_trace_keys[idx] : "?";
    case SEC_ARM_A:
    case SEC_ARM_B:
        return idx >= 0 && idx < ARM_KEY_COUNT ? k_arm_keys[idx] : "?";
    case SEC_EVENT:
        return idx >= 0 && idx < EVENT_KEY_COUNT ? k_event_keys[idx] : "?";
    case SEC_REFERENCE:
        return idx >= 0 && idx < REF_KEY_COUNT ? k_ref_keys[idx] : "?";
    case SEC_VALUES:
        return idx >= 0 && idx < VALUES_KEY_COUNT ? k_values_keys[idx] : "?";
    default:
        return "?";
    }
}

static isp_eval_status mark_key(manifest_ctx *ctx, const char *key, int idx, uint32_t line, isp_eval_error *err)
{
    if (idx < 0 || idx >= MAX_KEY_SLOTS) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_INTERNAL, line, "internal key index overflow");
    }
    if (ctx->seen_key[idx]) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate key '%s' in [%s]", key,
                                  ctx->sec_label);
    }
    ctx->seen_key[idx] = true;
    ctx->key_line[idx] = line;
    return ISP_EVAL_OK;
}

static isp_eval_status copy_manifest_text(char *dst, size_t cap, const char *value, const char *field,
                                          bool require_nonempty, uint32_t line, isp_eval_error *err)
{
    size_t len = strlen(value);

    if (len >= cap) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                  "[%s] %s exceeds maximum length %lu", field, field, (unsigned long)(cap - 1u));
    }
    if (require_nonempty && len == 0u) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[%s] %s must not be empty", field, field);
    }
    memcpy(dst, value, len + 1u);
    return ISP_EVAL_OK;
}

static bool parse_tri_state(const char *text, bool allow_unknown, isp_eval_trace_tri_state *out)
{
    if (strcmp(text, "yes") == 0) {
        *out = ISP_EVAL_TRACE_TRI_YES;
        return true;
    }
    if (strcmp(text, "no") == 0) {
        *out = ISP_EVAL_TRACE_TRI_NO;
        return true;
    }
    if (allow_unknown && strcmp(text, "unknown") == 0) {
        *out = ISP_EVAL_TRACE_TRI_UNKNOWN;
        return true;
    }
    return false;
}

static bool parse_event_kind(const char *text)
{
    size_t i;

    for (i = 0; i < sizeof(k_event_kinds) / sizeof(k_event_kinds[0]); ++i) {
        if (strcmp(k_event_kinds[i], text) == 0) {
            return true;
        }
    }
    return false;
}

static bool valid_id_suffix(const char *text)
{
    size_t len;
    size_t i;

    if (text == NULL || text[0] == '\0') {
        return false;
    }
    len = strlen(text);
    if (len >= ISP_EVAL_NAME_MAX) {
        return false;
    }
    for (i = 0; i < len; ++i) {
        char c = text[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                  c == '-' || c == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static bool safe_relative_path_shape(const char *value, char *why, size_t why_cap)
{
    size_t len;
    size_t i;
    size_t comp_start = 0;
    bool any_comp = false;

    why[0] = '\0';
    if (value == NULL || value[0] == '\0') {
        trace_io_format(why, why_cap, "must not be empty");
        return false;
    }
    len = strlen(value);
    if (len >= ISP_EVAL_PATH_MAX) {
        trace_io_format(why, why_cap, "exceeds maximum length %lu", (unsigned long)(ISP_EVAL_PATH_MAX - 1u));
        return false;
    }
    if (value[0] == '/' || value[0] == '\\') {
        trace_io_format(why, why_cap, "must be a relative path, not absolute");
        return false;
    }
    if (len >= 2u && ((value[0] >= 'A' && value[0] <= 'Z') || (value[0] >= 'a' && value[0] <= 'z')) &&
        value[1] == ':') {
        trace_io_format(why, why_cap, "must be a relative path without drive prefix");
        return false;
    }
    for (i = 0; i <= len; ++i) {
        char c = (i < len) ? value[i] : '/';
        if (c == '/') {
            size_t comp_len = i - comp_start;
            const char *comp = value + comp_start;
            size_t j;

            if (comp_len == 0u) {
                trace_io_format(why, why_cap, "must not contain empty path components");
                return false;
            }
            if ((comp_len == 1u && comp[0] == '.') ||
                (comp_len == 2u && comp[0] == '.' && comp[1] == '.')) {
                trace_io_format(why, why_cap, "must not contain '.' or '..' path components");
                return false;
            }
            if (comp[comp_len - 1u] == '.' || comp[comp_len - 1u] == ' ') {
                trace_io_format(why, why_cap, "path component must not end with '.' or space");
                return false;
            }
            for (j = 0; j < comp_len; ++j) {
                unsigned char uc = (unsigned char)comp[j];
                if (uc == '\\' || uc == ':' || uc == '*' || uc == '?' || uc == '<' || uc == '>' || uc == '|' ||
                    uc == '"' || uc < 0x20u || uc == 0x7Fu) {
                    trace_io_format(why, why_cap, "contains unsafe character '%c'", (char)(uc < 0x20u ? '?' : uc));
                    return false;
                }
            }
            any_comp = true;
            comp_start = i + 1u;
        }
    }
    if (!any_comp) {
        trace_io_format(why, why_cap, "must contain a file name");
        return false;
    }
    if (value[len - 1u] == '/') {
        trace_io_format(why, why_cap, "must not end with '/'");
        return false;
    }
    return true;
}

static isp_eval_status resolve_frames_csv(manifest_ctx *ctx, const char *value, uint32_t line, isp_eval_error *err)
{
    trace_io_owned *owned = ctx->owned;
    char why[128];
    char combined[ISP_EVAL_PATH_MAX];
    size_t dir_len;
    size_t val_len;
    isp_eval_error local_err;
    isp_eval_status status;

    if (!safe_relative_path_shape(value, why, sizeof(why))) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[trace] frames_csv %s (got '%s')", why, value);
    }
    if (strlen(value) >= sizeof(owned->document.frames_csv)) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[trace] frames_csv exceeds maximum length");
    }
    dir_len = strlen(owned->manifest_dir);
    val_len = strlen(value);
    if (dir_len + val_len + 1u >= sizeof(combined)) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                  "[trace] frames_csv resolved path exceeds maximum length %lu",
                                  (unsigned long)(ISP_EVAL_PATH_MAX - 1u));
    }
    memcpy(combined, owned->manifest_dir, dir_len);
    if (dir_len == 0u || owned->manifest_dir[dir_len - 1u] != '/') {
        combined[dir_len++] = '/';
    }
    memcpy(combined + dir_len, value, val_len + 1u);
    isp_eval_error_clear(&local_err);
    if (!trace_io_path_canonicalize(combined, owned->frames_csv_abs, sizeof(owned->frames_csv_abs), &local_err)) {
        status = local_err.status != ISP_EVAL_OK ? local_err.status : ISP_EVAL_ERR_IO;
        return trace_io_fail_line(err, status, line, "[trace] frames_csv: %s", local_err.message);
    }
    memcpy(owned->document.frames_csv, value, val_len + 1u);
    return ISP_EVAL_OK;
}

static isp_eval_status finish_reference(manifest_ctx *ctx, isp_eval_error *err)
{
    isp_eval_trace_reference *ref = &ctx->owned->document.references[ctx->current_ref];
    bool needs_reason;

    if (!ctx->seen_key[0] || !ctx->seen_key[1] || !ctx->seen_key[2] || !ctx->seen_key[3] || !ctx->seen_key[4]) {
        static const int base[] = {0, 1, 2, 3, 4};
        size_t i;
        for (i = 0; i < sizeof(base) / sizeof(base[0]); ++i) {
            if (!ctx->seen_key[base[i]]) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                          "[%s] missing required key '%s'", ctx->sec_label,
                                          key_name(SEC_REFERENCE, base[i]));
            }
        }
    }
    needs_reason = (ref->present != ISP_EVAL_TRACE_TRI_YES) || (ref->valid != ISP_EVAL_TRACE_TRI_YES);
    if (needs_reason) {
        if (!ctx->seen_key[9]) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                      "[%s] missing required key 'missing_reason' (present!=yes or valid!=yes)",
                                      ctx->sec_label);
        }
        if (ref->missing_reason[0] == '\0') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->key_line[9],
                                      "[%s] missing_reason must not be empty when present!=yes or valid!=yes",
                                      ctx->sec_label);
        }
    }
    if (ref->has_value) {
        if (!ctx->seen_key[7]) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                      "[%s] missing required key 'unit' when value is set", ctx->sec_label);
        }
        if (ref->unit[0] == '\0') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->key_line[7],
                                      "[%s] unit must not be empty when value is set", ctx->sec_label);
        }
    }
    if (ref->present != ISP_EVAL_TRACE_TRI_YES &&
        (ref->valid == ISP_EVAL_TRACE_TRI_YES || ref->independent == ISP_EVAL_TRACE_TRI_YES)) {
        trace_io_diag_invalid(&ctx->owned->diag, ctx->sec_line,
                              "[%s] declares present=no with valid=yes or independent=yes", ctx->sec_label);
    }
    return ISP_EVAL_OK;
}

static isp_eval_status parse_values_section(manifest_ctx *ctx, isp_eval_error *err)
{
    trace_io_owned *owned = ctx->owned;
    char units[ISP_EVAL_TRACE_MAX_VALUES][ISP_EVAL_UNIT_MAX];
    size_t unit_count = 0;
    size_t column_count = 0;
    size_t i;
    char *p;

    if (!ctx->has_columns) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                  "[values] missing required key 'columns'");
    }
    if (!ctx->has_units) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line, "[values] missing required key 'units'");
    }

    p = ctx->columns_raw;
    if (p[0] == '\0') {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                  "[values] columns must not be empty");
    }
    for (;;) {
        char *start = p;
        char *item;
        size_t len;
        size_t j;
        bool had_comma;

        while (*p != '\0' && *p != ',') {
            ++p;
        }
        had_comma = (*p == ',');
        if (had_comma) {
            *p++ = '\0';
        }
        if (*start == '\0') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                      "[values] columns contains an empty item");
        }
        item = start;
        trace_io_trim(&item);
        len = strlen(item);
        if (len == 0u) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                      "[values] columns contains an empty item");
        }
        if (len >= ISP_EVAL_NAME_MAX) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                      "[values] column name exceeds maximum length %lu",
                                      (unsigned long)(ISP_EVAL_NAME_MAX - 1u));
        }
        if (!((item[0] >= 'A' && item[0] <= 'Z') || (item[0] >= 'a' && item[0] <= 'z') || item[0] == '_')) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                      "[values] column '%s' must match [A-Za-z_][A-Za-z0-9_]*", item);
        }
        for (j = 1; j < len; ++j) {
            char c = item[j];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                          "[values] column '%s' must match [A-Za-z_][A-Za-z0-9_]*", item);
            }
        }
        for (j = 0; j < (size_t)ISP_EVAL_TRACE_CSV_CORE_COLUMNS; ++j) {
            if (ascii_ieq(item, k_core_columns[j])) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                          "[values] column '%s' conflicts with core CSV column", item);
            }
        }
        for (j = 0; j < column_count; ++j) {
            if (ascii_ieq(item, owned->document.values[j].name)) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                          "[values] duplicate column '%s'", item);
            }
        }
        if (column_count >= (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                      "[values] declares more than %u columns",
                                      (unsigned)ISP_EVAL_TRACE_MAX_VALUES);
        }
        memcpy(owned->document.values[column_count].name, item, len + 1u);
        ++column_count;
        if (!had_comma) {
            break;
        }
    }
    if (column_count == 0u) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->columns_line,
                                  "[values] columns must not be empty");
    }

    p = ctx->units_raw;
    if (p[0] == '\0') {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                  "[values] units must not be empty");
    }
    for (;;) {
        char *start = p;
        char *item;
        size_t len;
        bool had_comma;

        while (*p != '\0' && *p != ',') {
            ++p;
        }
        had_comma = (*p == ',');
        if (had_comma) {
            *p++ = '\0';
        }
        if (*start == '\0') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                      "[values] units contains an empty item");
        }
        item = start;
        trace_io_trim(&item);
        len = strlen(item);
        if (len == 0u) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                      "[values] units contains an empty item");
        }
        if (len >= ISP_EVAL_UNIT_MAX) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                      "[values] unit exceeds maximum length %lu",
                                      (unsigned long)(ISP_EVAL_UNIT_MAX - 1u));
        }
        if (unit_count >= (size_t)ISP_EVAL_TRACE_MAX_VALUES) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                      "[values] declares more than %u units",
                                      (unsigned)ISP_EVAL_TRACE_MAX_VALUES);
        }
        memcpy(units[unit_count], item, len + 1u);
        ++unit_count;
        if (!had_comma) {
            break;
        }
    }
    if (unit_count != column_count) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->units_line,
                                  "[values] units count %lu does not match columns count %lu",
                                  (unsigned long)unit_count, (unsigned long)column_count);
    }
    for (i = 0; i < column_count; ++i) {
        memcpy(owned->document.values[i].unit, units[i], strlen(units[i]) + 1u);
    }
    owned->document.value_count = column_count;
    return ISP_EVAL_OK;
}

static isp_eval_status finish_current_section(manifest_ctx *ctx, isp_eval_error *err)
{
    int i;
    int required_end = 0;

    if (ctx->sec == SEC_NONE) {
        return ISP_EVAL_OK;
    }
    switch (ctx->sec) {
    case SEC_TRACE:
        for (i = 0; i < 10; ++i) {
            if (!ctx->seen_key[i]) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                          "[trace] missing required key '%s'", key_name(SEC_TRACE, i));
            }
        }
        break;
    case SEC_ARM_A:
    case SEC_ARM_B:
    case SEC_EVENT:
        required_end = (ctx->sec == SEC_EVENT) ? 3 : ARM_KEY_COUNT;
        for (i = 0; i < required_end; ++i) {
            if (!ctx->seen_key[i]) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, ctx->sec_line,
                                          "[%s] missing required key '%s'", ctx->sec_label,
                                          key_name(ctx->sec, i));
            }
        }
        break;
    case SEC_REFERENCE:
        return finish_reference(ctx, err);
    case SEC_VALUES:
        return parse_values_section(ctx, err);
    default:
        break;
    }
    return ISP_EVAL_OK;
}

static isp_eval_status open_section(manifest_ctx *ctx, const char *name, uint32_t line, isp_eval_error *err)
{
    trace_io_owned *owned = ctx->owned;
    isp_eval_status status;
    size_t i;

    status = finish_current_section(ctx, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    memset(ctx->seen_key, 0, sizeof(ctx->seen_key));
    memset(ctx->key_line, 0, sizeof(ctx->key_line));
    ctx->has_columns = false;
    ctx->has_units = false;
    ctx->columns_raw[0] = '\0';
    ctx->units_raw[0] = '\0';
    ctx->current_event = -1;
    ctx->current_ref = -1;
    ctx->sec_line = line;
    trace_io_format(ctx->sec_label, sizeof(ctx->sec_label), "%s", name);

    if (strcmp(name, "trace") == 0) {
        if (ctx->seen_trace) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate section [trace]");
        }
        ctx->seen_trace = true;
        ctx->sec = SEC_TRACE;
        return ISP_EVAL_OK;
    }
    if (strcmp(name, "arm_a") == 0 || strcmp(name, "arm_b") == 0) {
        bool is_a = strcmp(name, "arm_a") == 0;
        if (is_a ? ctx->seen_arm_a : ctx->seen_arm_b) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate section [%s]", name);
        }
        if (is_a) {
            ctx->seen_arm_a = true;
            ctx->sec = SEC_ARM_A;
        } else {
            ctx->seen_arm_b = true;
            ctx->sec = SEC_ARM_B;
        }
        return ISP_EVAL_OK;
    }
    if (strcmp(name, "values") == 0) {
        if (ctx->seen_values) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate section [values]");
        }
        ctx->seen_values = true;
        ctx->sec = SEC_VALUES;
        return ISP_EVAL_OK;
    }
    if (strncmp(name, "event.", 6) == 0) {
        const char *id = name + 6;
        if (!valid_id_suffix(id)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "invalid event section id (allowed [A-Za-z0-9_.-], 1..63 chars)");
        }
        for (i = 0; i < owned->document.event_count; ++i) {
            if (strcmp(owned->document.events[i].id, id) == 0) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate section [event.%s]", id);
            }
        }
        if (owned->document.event_count >= (size_t)ISP_EVAL_TRACE_MAX_EVENTS) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "too many [event.<id>] sections (maximum %u)",
                                      (unsigned)ISP_EVAL_TRACE_MAX_EVENTS);
        }
        ctx->current_event = (int)owned->document.event_count;
        memset(&owned->document.events[ctx->current_event], 0, sizeof(owned->document.events[0]));
        memcpy(owned->document.events[ctx->current_event].id, id, strlen(id) + 1u);
        owned->document.event_count++;
        ctx->sec = SEC_EVENT;
        return ISP_EVAL_OK;
    }
    if (strncmp(name, "reference.", 10) == 0) {
        const char *bare = name + 10;
        size_t bare_len = strlen(bare);

        if (bare_len == 0u) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "empty reference section name in [%s] (expected [reference.<name>])", name);
        }
        if (!valid_id_suffix(bare)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "invalid reference section name (allowed [A-Za-z0-9_.-], 1..63 chars after "
                                      "reference.)");
        }
        if (strcmp(bare, "reference") == 0 || strncmp(bare, "reference.", 10) == 0) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "ambiguous reference section [%s]: strip the legal 'reference.' prefix "
                                      "exactly once and use a bare name",
                                      name);
        }
        if (bare[0] == '.' || bare[bare_len - 1u] == '.' || strstr(bare, "..") != NULL) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "ambiguous reference section [%s]: malformed '.' placement in bare name",
                                      name);
        }
        for (i = 0; i < owned->document.reference_count; ++i) {
            if (strcmp(owned->document.references[i].name, bare) == 0) {
                return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "duplicate section [%s]", name);
            }
        }
        if (owned->document.reference_count >= (size_t)ISP_EVAL_TRACE_MAX_REFERENCES) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "too many [reference.<name>] sections (maximum %u)",
                                      (unsigned)ISP_EVAL_TRACE_MAX_REFERENCES);
        }
        ctx->current_ref = (int)owned->document.reference_count;
        memset(&owned->document.references[ctx->current_ref], 0, sizeof(owned->document.references[0]));
        memcpy(owned->document.references[ctx->current_ref].name, bare, bare_len + 1u);
        owned->document.reference_count++;
        ctx->sec = SEC_REFERENCE;
        return ISP_EVAL_OK;
    }
    return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "unknown section [%s]", name);
}

static isp_eval_status handle_trace_key(manifest_ctx *ctx, int idx, const char *key, const char *value,
                                        uint32_t line, isp_eval_error *err)
{
    trace_io_owned *owned = ctx->owned;
    isp_eval_trace_document *doc = &owned->document;

    switch (idx) {
    case 0: {
        uint32_t schema = 0;
        if (!trace_io_parse_u32(value, &schema) || schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[trace] trace_schema must be %u (got '%s')",
                                      (unsigned)ISP_EVAL_TRACE_SCHEMA_VERSION, value);
        }
        doc->trace_schema = ISP_EVAL_TRACE_SCHEMA_VERSION;
        return ISP_EVAL_OK;
    }
    case 1:
        if (!isp_eval_trace_module_from_name(value, &doc->module)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[trace] invalid module token '%s'", value);
        }
        return ISP_EVAL_OK;
    case 2:
        return copy_manifest_text(doc->trace_id, sizeof(doc->trace_id), value, "trace_id", true, line, err);
    case 3:
        return copy_manifest_text(doc->source, sizeof(doc->source), value, "source", true, line, err);
    case 4:
        return copy_manifest_text(doc->device, sizeof(doc->device), value, "device", true, line, err);
    case 5:
        return copy_manifest_text(doc->scene, sizeof(doc->scene), value, "scene", true, line, err);
    case 6:
        return copy_manifest_text(doc->provenance, sizeof(doc->provenance), value, "provenance", true, line, err);
    case 7:
        if (strcmp(value, ISP_EVAL_TRACE_TIME_BASIS) != 0) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[trace] time_basis must be '%s' (got '%s')",
                                      ISP_EVAL_TRACE_TIME_BASIS, value);
        }
        memcpy(doc->time_basis, value, strlen(value) + 1u);
        return ISP_EVAL_OK;
    case 8: {
        uint32_t tolerance = 0;
        if (!trace_io_parse_u32(value, &tolerance)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[trace] sync_tolerance_ms must be a non-negative u32 decimal (got '%s')",
                                      value);
        }
        doc->sync_tolerance_ms = tolerance;
        return ISP_EVAL_OK;
    }
    case 9:
        return resolve_frames_csv(ctx, value, line, err);
    case 10:
        return copy_manifest_text(doc->description, sizeof(doc->description), value, "description", false, line,
                                  err);
    default:
        (void)key;
        return ISP_EVAL_OK;
    }
}

static isp_eval_status handle_arm_key(manifest_ctx *ctx, int idx, const char *value, uint32_t line,
                                      isp_eval_error *err)
{
    isp_eval_trace_arm_config *arm =
        (ctx->sec == SEC_ARM_A) ? &ctx->owned->document.arm_a : &ctx->owned->document.arm_b;
    isp_eval_trace_tri_state state;
    char field[64];

    trace_io_format(field, sizeof(field), "%s.%s", ctx->sec_label, key_name(ctx->sec, idx));
    switch (idx) {
    case 0:
        return copy_manifest_text(arm->config_requested, sizeof(arm->config_requested), value, field, true, line,
                                  err);
    case 1:
        return copy_manifest_text(arm->config_readback, sizeof(arm->config_readback), value, field, true, line,
                                  err);
    case 2:
        return copy_manifest_text(arm->config_applied, sizeof(arm->config_applied), value, field, true, line, err);
    case 3:
        if (!parse_tri_state(value, true, &state)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid effective '%s' (expected yes|no|unknown)", ctx->sec_label, value);
        }
        arm->effective = state;
        return ISP_EVAL_OK;
    case 4:
        if (!parse_tri_state(value, true, &state)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid readback_ok '%s' (expected yes|no|unknown)", ctx->sec_label,
                                      value);
        }
        arm->readback_ok = state;
        return ISP_EVAL_OK;
    default:
        return ISP_EVAL_OK;
    }
}

static isp_eval_status handle_event_key(manifest_ctx *ctx, int idx, const char *value, uint32_t line,
                                        isp_eval_error *err)
{
    isp_eval_trace_event *ev = &ctx->owned->document.events[ctx->current_event];

    switch (idx) {
    case 0:
        if (!parse_event_kind(value)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid event kind '%s' (expected perturbation|stimulus|restore|"
                                      "settle|capability|query|reference)",
                                      ctx->sec_label, value);
        }
        memcpy(ev->kind, value, strlen(value) + 1u);
        return ISP_EVAL_OK;
    case 1: {
        double time = 0.0;
        if (!trace_io_parse_decimal(value, &time)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] time_ms must be a finite decimal number (got '%s')", ctx->sec_label,
                                      value);
        }
        ev->time_ms = time;
        ev->time_valid = true;
        return ISP_EVAL_OK;
    }
    case 2:
        if (strcmp(value, "A") == 0 || strcmp(value, "B") == 0 || strcmp(value, "both") == 0 ||
            strcmp(value, "none") == 0) {
            memcpy(ev->arm, value, strlen(value) + 1u);
            return ISP_EVAL_OK;
        }
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                  "[%s] invalid arm '%s' (expected A|B|both|none)", ctx->sec_label, value);
    case 3:
        return copy_manifest_text(ev->description, sizeof(ev->description), value, ctx->sec_label, false, line,
                                  err);
    default:
        return ISP_EVAL_OK;
    }
}

static isp_eval_status handle_reference_key(manifest_ctx *ctx, int idx, const char *value, uint32_t line,
                                            isp_eval_error *err)
{
    isp_eval_trace_reference *ref = &ctx->owned->document.references[ctx->current_ref];
    isp_eval_trace_tri_state state;
    double number = 0.0;

    switch (idx) {
    case 0:
        return copy_manifest_text(ref->kind, sizeof(ref->kind), value, ctx->sec_label, true, line, err);
    case 1:
        if (!parse_tri_state(value, false, &state)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid present '%s' (expected yes|no)", ctx->sec_label, value);
        }
        ref->present = state;
        return ISP_EVAL_OK;
    case 2:
        if (!parse_tri_state(value, true, &state)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid valid '%s' (expected yes|no|unknown)", ctx->sec_label, value);
        }
        ref->valid = state;
        return ISP_EVAL_OK;
    case 3:
        if (!parse_tri_state(value, true, &state)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] invalid independent '%s' (expected yes|no|unknown)", ctx->sec_label,
                                      value);
        }
        ref->independent = state;
        return ISP_EVAL_OK;
    case 4:
        return copy_manifest_text(ref->source, sizeof(ref->source), value, ctx->sec_label, true, line, err);
    case 5:
        if (value[0] == '\0') {
            ref->has_value = false;
            ref->value = 0.0;
            return ISP_EVAL_OK;
        }
        if (!trace_io_parse_decimal(value, &number)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] value must be a finite decimal number (got '%s')", ctx->sec_label,
                                      value);
        }
        ref->has_value = true;
        ref->value = number;
        return ISP_EVAL_OK;
    case 6:
        return copy_manifest_text(ref->expected, sizeof(ref->expected), value, ctx->sec_label, false, line, err);
    case 7:
        return copy_manifest_text(ref->unit, sizeof(ref->unit), value, ctx->sec_label, false, line, err);
    case 8:
        if (value[0] == '\0') {
            ref->has_time_ms = false;
            ref->time_ms = 0.0;
            return ISP_EVAL_OK;
        }
        if (!trace_io_parse_decimal(value, &number)) {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line,
                                      "[%s] time_ms must be a finite decimal number (got '%s')", ctx->sec_label,
                                      value);
        }
        ref->has_time_ms = true;
        ref->time_ms = number;
        return ISP_EVAL_OK;
    case 9:
        return copy_manifest_text(ref->missing_reason, sizeof(ref->missing_reason), value, ctx->sec_label, false,
                                  line, err);
    default:
        return ISP_EVAL_OK;
    }
}

static isp_eval_status handle_values_key(manifest_ctx *ctx, int idx, const char *value, uint32_t line,
                                         isp_eval_error *err)
{
    size_t len = strlen(value);

    if (len >= sizeof(ctx->columns_raw)) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "[values] %s exceeds maximum line length",
                                  key_name(SEC_VALUES, idx));
    }
    if (idx == 0) {
        memcpy(ctx->columns_raw, value, len + 1u);
        ctx->has_columns = true;
        ctx->columns_line = line;
    } else {
        memcpy(ctx->units_raw, value, len + 1u);
        ctx->has_units = true;
        ctx->units_line = line;
    }
    return ISP_EVAL_OK;
}

static isp_eval_status handle_key(manifest_ctx *ctx, const char *key, const char *value, uint32_t line,
                                  isp_eval_error *err)
{
    int idx;
    isp_eval_status status;

    if (ctx->sec == SEC_NONE) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "key/value outside any section");
    }
    idx = key_index(ctx->sec, key);
    if (idx < 0) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line, "unknown key '%s' in [%s]", key,
                                  ctx->sec_label);
    }
    status = mark_key(ctx, key, idx, line, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    switch (ctx->sec) {
    case SEC_TRACE:
        return handle_trace_key(ctx, idx, key, value, line, err);
    case SEC_ARM_A:
    case SEC_ARM_B:
        return handle_arm_key(ctx, idx, value, line, err);
    case SEC_EVENT:
        return handle_event_key(ctx, idx, value, line, err);
    case SEC_REFERENCE:
        return handle_reference_key(ctx, idx, value, line, err);
    case SEC_VALUES:
        return handle_values_key(ctx, idx, value, line, err);
    default:
        return ISP_EVAL_OK;
    }
}

static isp_eval_status parse_section_header(manifest_ctx *ctx, char *line, uint32_t line_no,
                                            isp_eval_error *err)
{
    size_t len = strlen(line);
    char name[160];
    size_t i;
    size_t name_len;

    if (len < 2u || line[len - 1u] != ']') {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line_no, "malformed section header (missing ']')");
    }
    name_len = len - 2u;
    if (name_len == 0u) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line_no, "empty section name");
    }
    if (name_len >= sizeof(name)) {
        return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line_no, "section name exceeds maximum length");
    }
    for (i = 0; i < name_len; ++i) {
        char c = line[1u + i];
        if (c == '[' || c == ']') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line_no, "section name contains bracket");
        }
        if (c == ' ' || c == '\t') {
            return trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, line_no, "section name contains whitespace");
        }
    }
    memcpy(name, line + 1u, name_len);
    name[name_len] = '\0';
    return open_section(ctx, name, line_no, err);
}

static isp_eval_status derive_manifest_dir(const char *abs_path, char *dir, size_t cap, isp_eval_error *err)
{
    const char *slash = strrchr(abs_path, '/');
    size_t len;

    if (slash == NULL) {
        dir[0] = '\0';
        return ISP_EVAL_OK;
    }
    len = (size_t)(slash - abs_path) + 1u;
    if (len >= cap) {
        return trace_io_fail(err, ISP_EVAL_ERR_IO, "trace manifest directory path is too long");
    }
    memcpy(dir, abs_path, len);
    dir[len] = '\0';
    return ISP_EVAL_OK;
}

isp_eval_status trace_io_load_manifest(const char *manifest_path, trace_io_owned *owned, isp_eval_error *err)
{
    FILE *fp;
    manifest_ctx ctx;
    trace_io_line_reader reader;
    isp_eval_status status = ISP_EVAL_OK;
    trace_io_line_result lr;
    char read_detail[180];
    uint32_t eof_line;

    if (owned == NULL || manifest_path == NULL || manifest_path[0] == '\0') {
        return trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG, "manifest path is required");
    }
    memset(owned, 0, sizeof(*owned));
    if (trace_io_stat_is_dir(manifest_path) == 1) {
        return trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot open trace manifest: path is a directory '%s'",
                             manifest_path);
    }
    fp = fopen(manifest_path, "rb");
    if (fp == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot open trace manifest '%s'", manifest_path);
    }
    if (!trace_io_path_canonicalize(manifest_path, owned->manifest_abs, sizeof(owned->manifest_abs), err)) {
        status = (err != NULL && err->status != ISP_EVAL_OK) ? err->status : ISP_EVAL_ERR_IO;
        fclose(fp);
        return status;
    }
    status = derive_manifest_dir(owned->manifest_abs, owned->manifest_dir, sizeof(owned->manifest_dir), err);
    if (status != ISP_EVAL_OK) {
        fclose(fp);
        return status;
    }
    if (!trace_io_line_reader_init(&reader, fp, TRACE_IO_MANIFEST_LINE_MAX)) {
        fclose(fp);
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory reading trace manifest");
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.owned = owned;
    ctx.sec = SEC_NONE;
    ctx.current_event = -1;
    ctx.current_ref = -1;

    read_detail[0] = '\0';
    while ((lr = trace_io_line_reader_next(&reader, read_detail, sizeof(read_detail))) == TRACE_IO_LINE_OK) {
        char *line = reader.buf;
        char *trimmed = line;

        trace_io_trim(&trimmed);
        if (trimmed[0] == '\0' || trimmed[0] == '#') {
            continue;
        }
        if (trimmed[0] == '[') {
            status = parse_section_header(&ctx, trimmed, reader.line_no, err);
            if (status != ISP_EVAL_OK) {
                break;
            }
            continue;
        }
        {
            char *eq = strchr(trimmed, '=');
            char *key;
            char *value;

            if (eq == NULL) {
                status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, reader.line_no,
                                            "expected 'key = value' or '[section]'");
                break;
            }
            *eq = '\0';
            key = trimmed;
            value = eq + 1;
            trace_io_trim(&key);
            trace_io_trim(&value);
            if (key[0] == '\0') {
                status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, reader.line_no, "empty key name");
                break;
            }
            if (strpbrk(key, " \t") != NULL) {
                status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, reader.line_no, "invalid key name '%s'",
                                            key);
                break;
            }
            status = handle_key(&ctx, key, value, reader.line_no, err);
            if (status != ISP_EVAL_OK) {
                break;
            }
            continue;
        }
    }
    if (lr == TRACE_IO_LINE_ERROR && status == ISP_EVAL_OK) {
        isp_eval_status read_status =
            (strncmp(read_detail, "read error", 10) == 0) ? ISP_EVAL_ERR_IO : ISP_EVAL_ERR_MANIFEST;
        status = trace_io_fail_line(err, read_status, reader.line_no, "trace manifest: %s",
                                    read_detail[0] != '\0' ? read_detail : "read error");
    }
    eof_line = reader.line_no > 0u ? reader.line_no : 1u;
    trace_io_line_reader_free(&reader);
    if (status == ISP_EVAL_OK) {
        status = finish_current_section(&ctx, err);
    }
    if (status == ISP_EVAL_OK && !ctx.seen_trace) {
        status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, eof_line, "missing required section [trace]");
    }
    if (status == ISP_EVAL_OK && !ctx.seen_arm_a) {
        status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, eof_line, "missing required section [arm_a]");
    }
    if (status == ISP_EVAL_OK && !ctx.seen_arm_b) {
        status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, eof_line, "missing required section [arm_b]");
    }
    if (status == ISP_EVAL_OK && owned->document.event_count == 0u) {
        status = trace_io_fail_line(err, ISP_EVAL_ERR_MANIFEST, eof_line,
                                    "at least one [event.<id>] section is required");
    }
    if (fclose(fp) != 0 && status == ISP_EVAL_OK) {
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot close trace manifest '%s'", manifest_path);
    }
    return status;
}
