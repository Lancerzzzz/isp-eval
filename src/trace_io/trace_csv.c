/*
 * Trace v1 per-frame CSV loader and semantic log-format checker.
 *
 * Structural/type/enum/version/header/row-length errors are input errors
 * (no report). Parseable semantic violations (metadata mismatch, timestamp
 * order, event references, config conflicts, duplicate keys) are collected in
 * owned->diag so the runner writes a report with log_format invalid/unverified.
 * Observation cells that are empty or invalid are treated as missing per
 * contract section 13.3 and recorded in missing_fields.
 */
#include "trace_io_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRACE_CSV_MAX_FIELDS (ISP_EVAL_TRACE_CSV_CORE_COLUMNS + ISP_EVAL_TRACE_MAX_VALUES)

enum core_column {
    COL_TRACE_SCHEMA = 0,
    COL_FRAME_INDEX,
    COL_TIME_MS,
    COL_ARM,
    COL_SOURCE,
    COL_DEVICE,
    COL_SCENE,
    COL_CONFIG_REQUESTED,
    COL_CONFIG_READBACK,
    COL_CONFIG_APPLIED,
    COL_EFFECTIVE,
    COL_READBACK_OK,
    COL_STABLE,
    COL_EVENT_ID,
    COL_EVENT_KIND,
    COL_EVENT_TIME_MS,
    COL_PERTURBATION,
    COL_REFERENCE_PRESENT,
    COL_REFERENCE_VALID,
    COL_REFERENCE_INDEPENDENT,
    COL_REFERENCE_MISSING,
    COL_MISSING_FIELDS
};

static isp_eval_status csv_fail(isp_eval_error *err, uint32_t line, const char *fmt, ...)
{
    char detail[180];
    va_list ap;

    detail[0] = '\0';
    va_start(ap, fmt);
    (void)vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    detail[sizeof(detail) - 1] = '\0';
    return trace_io_fail_line(err, ISP_EVAL_ERR_FORMAT, line, "%s", detail);
}

static isp_eval_status copy_csv_text(char *dst, size_t cap, const char *src, uint32_t line, const char *column,
                                     isp_eval_error *err)
{
    size_t len = strlen(src);

    if (len >= cap) {
        return csv_fail(err, line, "column '%s' exceeds maximum length %lu bytes", column,
                        (unsigned long)(cap - 1u));
    }
    memcpy(dst, src, len + 1u);
    return ISP_EVAL_OK;
}

static bool parse_tri_text(const char *text, isp_eval_trace_tri_state *out)
{
    if (strcmp(text, "yes") == 0) {
        *out = ISP_EVAL_TRACE_TRI_YES;
        return true;
    }
    if (strcmp(text, "no") == 0) {
        *out = ISP_EVAL_TRACE_TRI_NO;
        return true;
    }
    if (strcmp(text, "unknown") == 0) {
        *out = ISP_EVAL_TRACE_TRI_UNKNOWN;
        return true;
    }
    return false;
}

static isp_eval_status parse_csv_tri(const char *text, uint32_t line, const char *column,
                                     isp_eval_trace_tri_state *out, isp_eval_error *err)
{
    if (text[0] == '\0') {
        *out = ISP_EVAL_TRACE_TRI_UNKNOWN;
        return ISP_EVAL_OK;
    }
    if (!parse_tri_text(text, out)) {
        return csv_fail(err, line, "column '%s' has invalid value '%s' (expected yes|no|unknown)", column, text);
    }
    return ISP_EVAL_OK;
}

static bool missing_contains(const char *list, const char *name)
{
    const char *p = list;
    size_t name_len = strlen(name);

    while (*p != '\0') {
        const char *end = strchr(p, ';');
        size_t len = (end != NULL) ? (size_t)(end - p) : strlen(p);
        if (len == name_len && strncmp(p, name, len) == 0) {
            return true;
        }
        if (end == NULL) {
            break;
        }
        p = end + 1;
    }
    return false;
}

static isp_eval_status add_missing_field(isp_eval_trace_frame *frame, const char *name, uint32_t line,
                                         isp_eval_error *err)
{
    size_t cur;
    size_t add;

    if (name == NULL || name[0] == '\0') {
        return ISP_EVAL_OK;
    }
    if (missing_contains(frame->missing_fields, name)) {
        return ISP_EVAL_OK;
    }
    cur = strlen(frame->missing_fields);
    add = strlen(name);
    if (cur + (cur > 0u ? 1u : 0u) + add >= sizeof(frame->missing_fields)) {
        return csv_fail(err, line,
                        "missing_fields exceeds maximum length %lu while recording missing column '%s'",
                        (unsigned long)(sizeof(frame->missing_fields) - 1u), name);
    }
    if (cur > 0u) {
        frame->missing_fields[cur++] = ';';
    }
    memcpy(frame->missing_fields + cur, name, add + 1u);
    return ISP_EVAL_OK;
}

static isp_eval_status split_fields(char *line, size_t expected, char **fields, uint32_t line_no,
                                    isp_eval_error *err)
{
    size_t count = 1u;
    size_t idx = 0u;
    char *p;

    for (p = line; *p != '\0'; ++p) {
        if (*p == ',') {
            ++count;
        }
    }
    if (count != expected) {
        return csv_fail(err, line_no, "CSV row has %lu columns, expected %lu (22 core + %lu value columns)",
                        (unsigned long)count, (unsigned long)expected,
                        (unsigned long)(expected - ISP_EVAL_TRACE_CSV_CORE_COLUMNS));
    }
    fields[idx++] = line;
    for (p = line; *p != '\0'; ++p) {
        if (*p == ',') {
            *p = '\0';
            fields[idx++] = p + 1;
        }
    }
    return ISP_EVAL_OK;
}

static const isp_eval_trace_event *find_event(const isp_eval_trace_document *doc, const char *id)
{
    size_t i;

    for (i = 0; i < doc->event_count; ++i) {
        if (strcmp(doc->events[i].id, id) == 0) {
            return &doc->events[i];
        }
    }
    return NULL;
}

static isp_eval_status ensure_frame_capacity(trace_io_owned *owned, size_t needed, isp_eval_error *err)
{
    size_t new_cap = owned->frames_capacity;
    isp_eval_trace_frame *new_frames;
    uint32_t *new_lines;

    if (needed <= new_cap) {
        return ISP_EVAL_OK;
    }
    if (needed > (size_t)-1 / sizeof(isp_eval_trace_frame)) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "too many trace frame rows");
    }
    if (new_cap == 0u) {
        new_cap = 32u;
    }
    while (new_cap < needed) {
        if (new_cap > (size_t)-1 / 2u) {
            new_cap = needed;
            break;
        }
        new_cap *= 2u;
    }
    if (new_cap > (size_t)-1 / sizeof(uint32_t)) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "too many trace frame rows");
    }
    if (new_cap < needed) {
        new_cap = needed;
    }
    new_frames = (isp_eval_trace_frame *)realloc(owned->frames, new_cap * sizeof(isp_eval_trace_frame));
    if (new_frames == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory storing trace frames");
    }
    owned->frames = new_frames;
    new_lines = (uint32_t *)realloc(owned->frame_lines, new_cap * sizeof(uint32_t));
    if (new_lines == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory storing trace frame lines");
    }
    owned->frame_lines = new_lines;
    owned->frames_capacity = new_cap;
    return ISP_EVAL_OK;
}

typedef struct frame_order_key {
    char arm;
    uint64_t frame_index;
    uint32_t line;
} frame_order_key;

static int frame_order_key_cmp(const void *pa, const void *pb)
{
    const frame_order_key *a = (const frame_order_key *)pa;
    const frame_order_key *b = (const frame_order_key *)pb;

    if (a->arm != b->arm) {
        return (a->arm < b->arm) ? -1 : 1;
    }
    if (a->frame_index != b->frame_index) {
        return (a->frame_index < b->frame_index) ? -1 : 1;
    }
    if (a->line != b->line) {
        return (a->line < b->line) ? -1 : 1;
    }
    return 0;
}

static isp_eval_status check_duplicate_frames(trace_io_owned *owned, isp_eval_error *err)
{
    size_t count = owned->document.frame_count;
    frame_order_key *keys;
    size_t i;

    if (count < 2u) {
        return ISP_EVAL_OK;
    }
    if (count > (size_t)-1 / sizeof(frame_order_key)) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "too many trace frame rows");
    }
    keys = (frame_order_key *)malloc(count * sizeof(frame_order_key));
    if (keys == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory checking duplicate trace frames");
    }
    for (i = 0; i < count; ++i) {
        keys[i].arm = owned->frames[i].arm;
        keys[i].frame_index = owned->frames[i].frame_index;
        keys[i].line = owned->frame_lines[i];
    }
    qsort(keys, count, sizeof(frame_order_key), frame_order_key_cmp);
    for (i = 1u; i < count; ++i) {
        if (keys[i].arm == keys[i - 1u].arm && keys[i].frame_index == keys[i - 1u].frame_index) {
            trace_io_diag_invalid(&owned->diag, keys[i].line,
                                  "duplicate (arm, frame_index) = (%c, %llu) (first at line %lu)", keys[i].arm,
                                  (unsigned long long)keys[i].frame_index, (unsigned long)keys[i - 1u].line);
            break;
        }
    }
    free(keys);
    return ISP_EVAL_OK;
}

static isp_eval_status parse_data_row(trace_io_owned *owned, char **fields, uint32_t line,
                                      double last_time[2], bool have_last_time[2], isp_eval_error *err)
{
    isp_eval_trace_document *doc = &owned->document;
    isp_eval_trace_frame frame;
    isp_eval_status st;
    size_t i;
    char arm_state;
    const isp_eval_trace_arm_config *manifest_arm;

    memset(&frame, 0, sizeof(frame));

    /* trace_schema */
    {
        uint32_t schema = 0;
        if (!trace_io_parse_u32(fields[COL_TRACE_SCHEMA], &schema) ||
            schema != ISP_EVAL_TRACE_SCHEMA_VERSION) {
            return csv_fail(err, line, "column 'trace_schema' must be %u (got '%s')",
                            (unsigned)ISP_EVAL_TRACE_SCHEMA_VERSION, fields[COL_TRACE_SCHEMA]);
        }
    }
    /* frame_index */
    if (!trace_io_parse_u64(fields[COL_FRAME_INDEX], &frame.frame_index)) {
        return csv_fail(err, line, "column 'frame_index' must be a non-negative u64 decimal (got '%s')",
                        fields[COL_FRAME_INDEX]);
    }
    /* time_ms */
    if (fields[COL_TIME_MS][0] == '\0') {
        frame.time_valid = false;
        frame.time_ms = 0.0;
        trace_io_diag_unverified(&owned->diag, line, "column 'time_ms' is missing; timestamp validity/order "
                                                    "cannot be verified");
    } else if (!trace_io_parse_decimal(fields[COL_TIME_MS], &frame.time_ms)) {
        return csv_fail(err, line, "column 'time_ms' must be a finite decimal number (got '%s')",
                        fields[COL_TIME_MS]);
    } else {
        frame.time_valid = true;
    }
    /* arm */
    if (strcmp(fields[COL_ARM], "A") == 0) {
        frame.arm = 'A';
    } else if (strcmp(fields[COL_ARM], "B") == 0) {
        frame.arm = 'B';
    } else {
        return csv_fail(err, line, "column 'arm' must be A or B (got '%s')", fields[COL_ARM]);
    }
    arm_state = frame.arm;
    manifest_arm = (arm_state == 'A') ? &doc->arm_a : &doc->arm_b;

    /* source/device/scene: non-empty and consistent with manifest (semantic). */
    st = copy_csv_text(frame.source, sizeof(frame.source), fields[COL_SOURCE], line, "source", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = copy_csv_text(frame.device, sizeof(frame.device), fields[COL_DEVICE], line, "device", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = copy_csv_text(frame.scene, sizeof(frame.scene), fields[COL_SCENE], line, "scene", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (frame.source[0] == '\0') {
        trace_io_diag_invalid(&owned->diag, line, "column 'source' is empty");
    } else if (strcmp(frame.source, doc->source) != 0) {
        trace_io_diag_invalid(&owned->diag, line, "column 'source' '%s' does not match manifest source '%s'",
                              frame.source, doc->source);
    }
    if (frame.device[0] == '\0') {
        trace_io_diag_invalid(&owned->diag, line, "column 'device' is empty");
    } else if (strcmp(frame.device, doc->device) != 0) {
        trace_io_diag_invalid(&owned->diag, line, "column 'device' '%s' does not match manifest device '%s'",
                              frame.device, doc->device);
    }
    if (frame.scene[0] == '\0') {
        trace_io_diag_invalid(&owned->diag, line, "column 'scene' is empty");
    } else if (strcmp(frame.scene, doc->scene) != 0) {
        trace_io_diag_invalid(&owned->diag, line, "column 'scene' '%s' does not match manifest scene '%s'",
                              frame.scene, doc->scene);
    }

    /* missing_fields original value first, then append auto-detected missing fields. */
    st = copy_csv_text(frame.missing_fields, sizeof(frame.missing_fields), fields[COL_MISSING_FIELDS], line,
                       "missing_fields", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }

    /* config_requested/readback/applied (empty = legal missing evidence; conflict = format issue). */
    st = copy_csv_text(frame.config_requested, sizeof(frame.config_requested), fields[COL_CONFIG_REQUESTED], line,
                       "config_requested", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = copy_csv_text(frame.config_readback, sizeof(frame.config_readback), fields[COL_CONFIG_READBACK], line,
                       "config_readback", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = copy_csv_text(frame.config_applied, sizeof(frame.config_applied), fields[COL_CONFIG_APPLIED], line,
                       "config_applied", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (frame.config_requested[0] == '\0') {
        st = add_missing_field(&frame, "config_requested", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    } else if (manifest_arm->config_requested[0] != '\0' &&
               !trace_io_config_compatible(manifest_arm->config_requested, frame.config_requested)) {
        trace_io_diag_invalid(&owned->diag, line,
                              "column 'config_requested' '%s' conflicts with manifest arm_%c '%s'",
                              frame.config_requested, arm_state == 'A' ? 'a' : 'b',
                              manifest_arm->config_requested);
    }
    if (frame.config_readback[0] == '\0') {
        st = add_missing_field(&frame, "config_readback", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    } else if (manifest_arm->config_readback[0] != '\0' &&
               !trace_io_config_compatible(manifest_arm->config_readback, frame.config_readback)) {
        trace_io_diag_invalid(&owned->diag, line,
                              "column 'config_readback' '%s' conflicts with manifest arm_%c '%s'",
                              frame.config_readback, arm_state == 'A' ? 'a' : 'b',
                              manifest_arm->config_readback);
    }
    if (frame.config_applied[0] == '\0') {
        st = add_missing_field(&frame, "config_applied", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    } else if (manifest_arm->config_applied[0] != '\0' &&
               !trace_io_config_compatible(manifest_arm->config_applied, frame.config_applied)) {
        trace_io_diag_invalid(&owned->diag, line,
                              "column 'config_applied' '%s' conflicts with manifest arm_%c '%s'",
                              frame.config_applied, arm_state == 'A' ? 'a' : 'b', manifest_arm->config_applied);
    }

    st = parse_csv_tri(fields[COL_EFFECTIVE], line, "effective", &frame.effective, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (fields[COL_EFFECTIVE][0] == '\0') {
        st = add_missing_field(&frame, "effective", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    st = parse_csv_tri(fields[COL_READBACK_OK], line, "readback_ok", &frame.readback_ok, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (fields[COL_READBACK_OK][0] == '\0') {
        st = add_missing_field(&frame, "readback_ok", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    st = parse_csv_tri(fields[COL_STABLE], line, "stable", &frame.stable, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = parse_csv_tri(fields[COL_PERTURBATION], line, "perturbation", &frame.perturbation, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }

    /* Event reference fields. */
    {
        const char *event_id = fields[COL_EVENT_ID];
        const char *event_kind = fields[COL_EVENT_KIND];
        const char *event_time = fields[COL_EVENT_TIME_MS];
        bool has_event_time = (event_time[0] != '\0');
        double parsed_event_time = 0.0;

        st = copy_csv_text(frame.event_id, sizeof(frame.event_id), event_id, line, "event_id", err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        st = copy_csv_text(frame.event_kind, sizeof(frame.event_kind), event_kind, line, "event_kind", err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        if (has_event_time && !trace_io_parse_decimal(event_time, &parsed_event_time)) {
            return csv_fail(err, line, "column 'event_time_ms' must be a finite decimal number or empty (got '%s')",
                            event_time);
        }
        frame.event_time_valid = false;
        frame.event_time_ms = 0.0;
        if (frame.event_id[0] == '\0') {
            if (event_kind[0] != '\0' || has_event_time) {
                trace_io_diag_invalid(&owned->diag, line,
                                      "column 'event_kind'/'event_time_ms' set without 'event_id'");
            }
            frame.event_kind[0] = '\0';
        } else {
            const isp_eval_trace_event *ev = find_event(doc, frame.event_id);
            if (ev == NULL) {
                trace_io_diag_invalid(&owned->diag, line, "unknown event_id '%s'", frame.event_id);
                if (has_event_time) {
                    frame.event_time_valid = true;
                    frame.event_time_ms = parsed_event_time;
                }
            } else {
                if (event_kind[0] != '\0' && strcmp(event_kind, ev->kind) != 0) {
                    trace_io_diag_invalid(&owned->diag, line,
                                          "event_kind '%s' does not match manifest event '%s' kind '%s'", event_kind,
                                          ev->id, ev->kind);
                } else if (event_kind[0] == '\0') {
                    st = copy_csv_text(frame.event_kind, sizeof(frame.event_kind), ev->kind, line, "event_kind",
                                       err);
                    if (st != ISP_EVAL_OK) {
                        return st;
                    }
                }
                if (has_event_time) {
                    frame.event_time_valid = true;
                    frame.event_time_ms = parsed_event_time;
                    if (parsed_event_time != ev->time_ms) {
                        trace_io_diag_invalid(&owned->diag, line,
                                              "event_time_ms does not match manifest event '%s' time_ms", ev->id);
                    }
                } else {
                    frame.event_time_valid = true;
                    frame.event_time_ms = ev->time_ms;
                }
            }
        }
    }

    st = parse_csv_tri(fields[COL_REFERENCE_PRESENT], line, "reference_present", &frame.reference_present, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = parse_csv_tri(fields[COL_REFERENCE_VALID], line, "reference_valid", &frame.reference_valid, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = parse_csv_tri(fields[COL_REFERENCE_INDEPENDENT], line, "reference_independent",
                       &frame.reference_independent, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (fields[COL_REFERENCE_PRESENT][0] == '\0') {
        st = add_missing_field(&frame, "reference_present", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    if (fields[COL_REFERENCE_VALID][0] == '\0') {
        st = add_missing_field(&frame, "reference_valid", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    if (fields[COL_REFERENCE_INDEPENDENT][0] == '\0') {
        st = add_missing_field(&frame, "reference_independent", line, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    }
    if (frame.reference_present == ISP_EVAL_TRACE_TRI_NO &&
        (frame.reference_valid == ISP_EVAL_TRACE_TRI_YES ||
         frame.reference_independent == ISP_EVAL_TRACE_TRI_YES)) {
        trace_io_diag_invalid(&owned->diag, line,
                              "reference state conflict: present=no with valid/independent=yes");
    }
    st = copy_csv_text(frame.reference_missing, sizeof(frame.reference_missing), fields[COL_REFERENCE_MISSING],
                       line, "reference_missing", err);
    if (st != ISP_EVAL_OK) {
        return st;
    }

    /* Declared observation columns: finite decimal or empty; invalid/empty = missing. */
    for (i = 0; i < doc->value_count; ++i) {
        const char *cell = fields[ISP_EVAL_TRACE_CSV_CORE_COLUMNS + i];
        double parsed = 0.0;
        if (cell[0] != '\0' && trace_io_parse_decimal(cell, &parsed)) {
            frame.value_valid[i] = true;
            frame.values[i] = parsed;
        } else {
            frame.value_valid[i] = false;
            frame.values[i] = 0.0;
            st = add_missing_field(&frame, doc->values[i].name, line, err);
            if (st != ISP_EVAL_OK) {
                return st;
            }
        }
    }
    if (frame.time_valid) {
        int arm_idx = (frame.arm == 'A') ? 0 : 1;
        char arm_text = frame.arm;
        if (have_last_time[arm_idx] && frame.time_ms < last_time[arm_idx]) {
            trace_io_diag_invalid(&owned->diag, line,
                                  "time_ms %g decreases for arm %c (previous %g); timestamps must be non-decreasing",
                                  frame.time_ms, arm_text, last_time[arm_idx]);
        }
        last_time[arm_idx] = frame.time_ms;
        have_last_time[arm_idx] = true;
    }

    {
        size_t count = doc->frame_count;
        st = ensure_frame_capacity(owned, count + 1u, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
        owned->frames[count] = frame;
        owned->frame_lines[count] = line;
        owned->document.frame_count = count + 1u;
        owned->document.frames = owned->frames;
    }
    return ISP_EVAL_OK;
}

isp_eval_status trace_io_load_csv(trace_io_owned *owned, isp_eval_error *err)
{
    FILE *fp;
    trace_io_line_reader reader;
    trace_io_line_result lr;
    char detail[180];
    char expected_header[4096];
    char **fields = NULL;
    size_t expected_columns;
    double last_time[2] = {0.0, 0.0};
    bool have_last_time[2] = {false, false};
    isp_eval_status status = ISP_EVAL_OK;
    size_t i;

    if (owned == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG, "owned document is null");
    }
    if (trace_io_stat_is_dir(owned->frames_csv_abs) == 1) {
        return trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot open trace frames CSV: path is a directory '%s'",
                             owned->frames_csv_abs);
    }
    fp = fopen(owned->frames_csv_abs, "rb");
    if (fp == NULL) {
        return trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot open trace frames CSV '%s' (resolved from '%s')",
                             owned->frames_csv_abs, owned->document.frames_csv);
    }
    if (!trace_io_line_reader_init(&reader, fp, TRACE_IO_CSV_LINE_MAX)) {
        fclose(fp);
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory reading trace frames CSV");
    }
    expected_columns = (size_t)ISP_EVAL_TRACE_CSV_CORE_COLUMNS + owned->document.value_count;
    if (expected_columns > TRACE_CSV_MAX_FIELDS) {
        trace_io_line_reader_free(&reader);
        fclose(fp);
        return trace_io_fail(err, ISP_EVAL_ERR_INTERNAL, "internal column count overflow");
    }
    fields = (char **)malloc(expected_columns * sizeof(char *));
    if (fields == NULL) {
        trace_io_line_reader_free(&reader);
        fclose(fp);
        return trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory parsing trace frames CSV");
    }
    trace_io_format(expected_header, sizeof(expected_header), "%s", ISP_EVAL_TRACE_CSV_HEADER);
    for (i = 0; i < owned->document.value_count; ++i) {
        size_t used = strlen(expected_header);
        int written = snprintf(expected_header + used, sizeof(expected_header) - used, ",%s",
                               owned->document.values[i].name);
        if (written < 0 || (size_t)written >= sizeof(expected_header) - used) {
            free(fields);
            trace_io_line_reader_free(&reader);
            fclose(fp);
            return trace_io_fail(err, ISP_EVAL_ERR_INTERNAL, "internal CSV header overflow");
        }
    }

    lr = trace_io_line_reader_next(&reader, detail, sizeof(detail));
    if (lr == TRACE_IO_LINE_EOF) {
        status = csv_fail(err, 1u, "missing CSV header row");
        goto done;
    }
    if (lr == TRACE_IO_LINE_ERROR) {
        status = trace_io_fail_line(err, strncmp(detail, "read error", 10) == 0 ? ISP_EVAL_ERR_IO : ISP_EVAL_ERR_FORMAT,
                                    reader.line_no, "trace frames CSV: %s", detail);
        goto done;
    }
    if (strcmp(reader.buf, expected_header) != 0) {
        status = csv_fail(err, 1u,
                          "CSV header mismatch: expected the fixed 22 core columns in exact order, followed by "
                          "the [values] columns declared in the manifest");
        goto done;
    }

    for (;;) {
        lr = trace_io_line_reader_next(&reader, detail, sizeof(detail));
        if (lr == TRACE_IO_LINE_EOF) {
            break;
        }
        if (lr == TRACE_IO_LINE_ERROR) {
            status = trace_io_fail_line(err,
                                        strncmp(detail, "read error", 10) == 0 ? ISP_EVAL_ERR_IO : ISP_EVAL_ERR_FORMAT,
                                        reader.line_no, "trace frames CSV: %s", detail);
            goto done;
        }
        if (reader.buf[0] == '\0') {
            status = csv_fail(err, reader.line_no, "empty CSV row (expected %lu columns)",
                              (unsigned long)expected_columns);
            goto done;
        }
        status = split_fields(reader.buf, expected_columns, fields, reader.line_no, err);
        if (status != ISP_EVAL_OK) {
            goto done;
        }
        status = parse_data_row(owned, fields, reader.line_no, last_time, have_last_time, err);
        if (status != ISP_EVAL_OK) {
            goto done;
        }
    }

    owned->document.frames = owned->frames;
    if (owned->document.frame_count == 0u) {
        trace_io_diag_invalid(&owned->diag, 1u, "no_frame_rows: no frame rows after CSV header");
    }
    status = check_duplicate_frames(owned, err);

done:
    free(fields);
    trace_io_line_reader_free(&reader);
    if (fclose(fp) != 0 && status == ISP_EVAL_OK) {
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot close trace frames CSV '%s'", owned->frames_csv_abs);
    }
    return status;
}

void trace_io_owned_free(trace_io_owned *owned)
{
    if (owned == NULL) {
        return;
    }
    free(owned->frames);
    owned->frames = NULL;
    free(owned->frame_lines);
    owned->frame_lines = NULL;
    owned->document.frames = NULL;
    owned->document.frame_count = 0u;
}
