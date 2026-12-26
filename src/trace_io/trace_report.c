/*
 * Trace report writer: summary.txt and metrics.csv (same metric CSV schema
 * and RFC4180 escaping as the image report, no crops). Creates a single
 * output directory level, refuses to overwrite any input file, and removes
 * partial report files (and a newly created empty output directory) on
 * failure.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "trace_io_internal.h"

#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/report.h"
#include "isp_eval/types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

typedef enum path_kind {
    PATH_MISSING = 0,
    PATH_DIR = 1,
    PATH_OTHER = 2
} path_kind;

static int platform_mkdir(const char *path)
{
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

static int platform_rmdir(const char *path)
{
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

static int platform_stat_is_dir(const char *path)
{
#ifdef _WIN32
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

static path_kind probe_path(const char *path)
{
    int result = platform_stat_is_dir(path);

    if (result < 0) {
        return PATH_MISSING;
    }
    return result != 0 ? PATH_DIR : PATH_OTHER;
}

static char *join_path(const char *base, const char *leaf)
{
    size_t base_len = strlen(base);
    size_t leaf_len = strlen(leaf);
    bool need_sep = !(base_len > 0 && (base[base_len - 1] == '/' || base[base_len - 1] == '\\'));
    size_t total;
    char *out;

    if (base_len > (size_t)-1 - leaf_len - 2u) {
        return NULL;
    }
    total = base_len + leaf_len + (need_sep ? 1u : 0u) + 1u;
    out = (char *)malloc(total);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, base, base_len);
    if (need_sep) {
        out[base_len++] = '/';
    }
    memcpy(out + base_len, leaf, leaf_len + 1u);
    return out;
}

/* ------------------------------------------------------------------------- */
/* Text / metric formatting helpers                                          */
/* ------------------------------------------------------------------------- */

static bool write_lit(FILE *f, const char *text)
{
    return fputs(text, f) != EOF;
}

static bool write_sanitized_fixed(FILE *f, const char *text, size_t max_bytes)
{
    size_t i;

    for (i = 0; i < max_bytes; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\0') {
            return true;
        }
        if (c < 0x20u || c == 0x7Fu) {
            c = ' ';
        }
        if (fputc((int)c, f) == EOF) {
            return false;
        }
    }
    return true;
}

static bool write_sanitized_cstr(FILE *f, const char *text)
{
    while (*text != '\0') {
        unsigned char c = (unsigned char)*text++;
        if (c < 0x20u || c == 0x7Fu) {
            c = ' ';
        }
        if (fputc((int)c, f) == EOF) {
            return false;
        }
    }
    return true;
}

static bool write_kv_fixed(FILE *f, const char *key, const char *value, size_t capacity)
{
    return write_lit(f, key) && write_lit(f, ": ") && write_sanitized_fixed(f, value, capacity) &&
           write_lit(f, "\n");
}

static bool write_kv_cstr(FILE *f, const char *key, const char *value)
{
    return write_lit(f, key) && write_lit(f, ": ") && write_sanitized_cstr(f, value) && write_lit(f, "\n");
}

static void format_number(char *buf, size_t cap, double value)
{
    int written = snprintf(buf, cap, "%.6g", value);
    size_t i;

    if (written < 0 || (size_t)written >= cap) {
        if (cap >= 3) {
            buf[0] = 'n';
            buf[1] = 'a';
            buf[2] = '\0';
        } else if (cap > 0) {
            buf[0] = '\0';
        }
        return;
    }
    for (i = 0; buf[i] != '\0'; ++i) {
        if (buf[i] == ',') {
            buf[i] = '.';
        }
    }
}

static bool write_metric_summary_line(FILE *f, const isp_eval_metric_result *metric)
{
    char num_a[32];
    char num_b[32];
    char num_d[32];
    bool ok = true;

    num_a[0] = '\0';
    num_b[0] = '\0';
    num_d[0] = '\0';
    if (metric->valid) {
        format_number(num_a, sizeof(num_a), metric->a_value);
        format_number(num_b, sizeof(num_b), metric->b_value);
        format_number(num_d, sizeof(num_d), metric->b_value - metric->a_value);
    }
    ok = ok && write_lit(f, "metric: ");
    ok = ok && write_sanitized_fixed(f, metric->id, sizeof(metric->id));
    ok = ok && write_lit(f, " | ");
    ok = ok && write_sanitized_fixed(f, metric->label, sizeof(metric->label));
    ok = ok && write_lit(f, " | role=");
    ok = ok && write_lit(f, isp_eval_metric_role_name(metric->role));
    ok = ok && write_lit(f, " | direction=");
    ok = ok && write_lit(f, isp_eval_direction_name(metric->direction));
    ok = ok && write_lit(f, " | unit=");
    ok = ok && write_sanitized_fixed(f, metric->unit, sizeof(metric->unit));
    ok = ok && write_lit(f, " | a=");
    ok = ok && write_lit(f, metric->valid ? num_a : "n/a");
    ok = ok && write_lit(f, " | b=");
    ok = ok && write_lit(f, metric->valid ? num_b : "n/a");
    ok = ok && write_lit(f, " | delta=");
    ok = ok && write_lit(f, metric->valid ? num_d : "n/a");
    ok = ok && write_lit(f, " | valid=");
    ok = ok && write_lit(f, metric->valid ? "true" : "false");
    ok = ok && write_lit(f, " | reason=");
    if (!metric->valid && metric->invalid_reason[0] != '\0') {
        ok = ok && write_sanitized_fixed(f, metric->invalid_reason, sizeof(metric->invalid_reason));
    } else {
        ok = ok && write_lit(f, "-");
    }
    ok = ok && write_lit(f, "\n");
    return ok;
}

static const char *trace_data_note(const char *provenance)
{
    if (provenance != NULL && strcmp(provenance, "device_record") == 0) {
        return "user-supplied device/log record; local log consistency check only, not independent hardware "
               "acceptance or real-device quality validation";
    }
    if (provenance != NULL && strcmp(provenance, "synthetic_selfcheck") == 0) {
        return "synthetic self-check only; does not validate a real ISP or real-device image quality, and is not "
               "hardware acceptance or a real device record";
    }
    return "custom/unspecified provenance; local log consistency check only, not hardware acceptance or "
           "real-device quality validation";
}

static void append_unique_token(char *dst, size_t cap, const char *token)
{
    size_t cur = strlen(dst);
    size_t add = strlen(token);
    const char *p = dst;
    size_t token_len = add;

    if (add == 0u) {
        return;
    }
    while (*p != '\0') {
        const char *end = strchr(p, ';');
        size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
        if (len == token_len && strncmp(p, token, len) == 0) {
            return;
        }
        if (end == NULL) {
            break;
        }
        p = end + 1;
    }
    if (cur + (cur > 0u ? 1u : 0u) + add + 1u > cap) {
        return;
    }
    if (cur > 0u) {
        dst[cur++] = ';';
    }
    memcpy(dst + cur, token, add + 1u);
}

static void aggregate_missing_fields(const trace_io_owned *owned, char *out, size_t cap)
{
    size_t i;

    out[0] = '\0';
    for (i = 0; i < owned->document.frame_count; ++i) {
        const char *p = owned->document.frames[i].missing_fields;
        while (*p != '\0') {
            const char *end = strchr(p, ';');
            size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
            char token[ISP_EVAL_REASON_MAX];
            if (len > 0u && len < sizeof(token)) {
                memcpy(token, p, len);
                token[len] = '\0';
                append_unique_token(out, cap, token);
            }
            if (end == NULL) {
                break;
            }
            p = end + 1;
        }
    }
}

static void aggregate_reference_missing(const trace_io_owned *owned, char *out, size_t cap)
{
    size_t i;

    out[0] = '\0';
    for (i = 0; i < owned->document.frame_count; ++i) {
        const char *value = owned->document.frames[i].reference_missing;
        if (value[0] != '\0') {
            append_unique_token(out, cap, value);
        }
    }
}

static bool write_reference_line(FILE *f, const isp_eval_trace_reference *ref)
{
    char num[32];
    bool ok = true;

    ok = ok && write_lit(f, "reference: ");
    ok = ok && write_sanitized_fixed(f, ref->name, sizeof(ref->name));
    ok = ok && write_lit(f, " | kind=");
    ok = ok && write_sanitized_fixed(f, ref->kind, sizeof(ref->kind));
    ok = ok && write_lit(f, " | present=");
    ok = ok && write_lit(f, isp_eval_trace_tri_state_name(ref->present));
    ok = ok && write_lit(f, " | valid=");
    ok = ok && write_lit(f, isp_eval_trace_tri_state_name(ref->valid));
    ok = ok && write_lit(f, " | independent=");
    ok = ok && write_lit(f, isp_eval_trace_tri_state_name(ref->independent));
    ok = ok && write_lit(f, " | source=");
    ok = ok && write_sanitized_fixed(f, ref->source, sizeof(ref->source));
    ok = ok && write_lit(f, " | value=");
    if (ref->has_value) {
        format_number(num, sizeof(num), ref->value);
        ok = ok && write_lit(f, num);
    } else {
        ok = ok && write_lit(f, "n/a");
    }
    ok = ok && write_lit(f, " | unit=");
    if (ref->unit[0] != '\0') {
        ok = ok && write_sanitized_fixed(f, ref->unit, sizeof(ref->unit));
    } else {
        ok = ok && write_lit(f, "-");
    }
    ok = ok && write_lit(f, " | time_ms=");
    if (ref->has_time_ms) {
        format_number(num, sizeof(num), ref->time_ms);
        ok = ok && write_lit(f, num);
    } else {
        ok = ok && write_lit(f, "n/a");
    }
    ok = ok && write_lit(f, " | missing_reason=");
    if (ref->missing_reason[0] != '\0') {
        ok = ok && write_sanitized_fixed(f, ref->missing_reason, sizeof(ref->missing_reason));
    } else {
        ok = ok && write_lit(f, "-");
    }
    ok = ok && write_lit(f, "\n");
    return ok;
}

static bool write_summary(FILE *f, const trace_io_owned *owned, const isp_eval_trace_result *result)
{
    const isp_eval_trace_document *doc = &owned->document;
    char num[64];
    char missing_aggregate[1024];
    char ref_missing_aggregate[1024];
    size_t i;
    bool ok = true;

    (void)snprintf(num, sizeof(num), "%u", (unsigned)doc->trace_schema);
    ok = ok && write_kv_cstr(f, "trace_schema", num);
    ok = ok && write_kv_cstr(f, "module", isp_eval_trace_module_name(doc->module));
    ok = ok && write_kv_fixed(f, "trace_id", doc->trace_id, sizeof(doc->trace_id));
    ok = ok && write_kv_fixed(f, "source", doc->source, sizeof(doc->source));
    ok = ok && write_kv_fixed(f, "device", doc->device, sizeof(doc->device));
    ok = ok && write_kv_fixed(f, "scene", doc->scene, sizeof(doc->scene));
    ok = ok && write_kv_fixed(f, "provenance", doc->provenance, sizeof(doc->provenance));
    ok = ok && write_kv_cstr(f, "data_note", trace_data_note(doc->provenance));
    ok = ok && write_kv_cstr(f, "time_basis", doc->time_basis);
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)doc->sync_tolerance_ms);
    ok = ok && write_kv_cstr(f, "sync_tolerance_ms", num);
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)doc->frame_count);
    ok = ok && write_kv_cstr(f, "frame_count", num);
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)doc->event_count);
    ok = ok && write_kv_cstr(f, "event_count", num);
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)doc->reference_count);
    ok = ok && write_kv_cstr(f, "reference_count", num);

    ok = ok && write_kv_cstr(f, "log_format", isp_eval_trace_format_outcome_name(result->log_format));
    ok = ok && write_kv_fixed(f, "log_format_reason", result->log_format_reason,
                              sizeof(result->log_format_reason));
    ok = ok && write_kv_cstr(f, "controlled_ab", isp_eval_trace_effect_outcome_name(result->controlled_ab));
    ok = ok && write_kv_fixed(f, "controlled_ab_reason", result->controlled_ab_reason,
                              sizeof(result->controlled_ab_reason));
    ok = ok && write_kv_cstr(f, "hardware_evidence",
                             isp_eval_trace_hw_outcome_name(result->hardware_evidence));
    ok = ok && write_kv_fixed(f, "hardware_evidence_reason", result->hardware_evidence_reason,
                              sizeof(result->hardware_evidence_reason));
    ok = ok && write_kv_cstr(f, "side_effect", isp_eval_side_effect_name(result->side_effect_status));
    ok = ok && write_kv_fixed(f, "side_effect_note", result->side_effect_note, sizeof(result->side_effect_note));

    ok = ok && write_lit(f, "references:\n");
    if (doc->reference_count == 0u) {
        ok = ok && write_lit(f, "reference: (none)\n");
    } else {
        for (i = 0; i < doc->reference_count; ++i) {
            ok = ok && write_reference_line(f, &doc->references[i]);
        }
    }
    aggregate_missing_fields(owned, missing_aggregate, sizeof(missing_aggregate));
    ok = ok && write_kv_cstr(f, "missing_fields", missing_aggregate[0] != '\0' ? missing_aggregate : "-");
    aggregate_reference_missing(owned, ref_missing_aggregate, sizeof(ref_missing_aggregate));
    ok = ok && write_kv_cstr(f, "frame_reference_missing",
                             ref_missing_aggregate[0] != '\0' ? ref_missing_aggregate : "-");

    ok = ok && write_lit(f, "metrics:\n");
    for (i = 0; i < result->metric_count && i < (size_t)ISP_EVAL_MAX_METRICS; ++i) {
        ok = ok && write_metric_summary_line(f, &result->metrics[i]);
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* metrics.csv                                                               */
/* ------------------------------------------------------------------------- */

static bool csv_write_field(FILE *f, const char *text)
{
    const char *p;
    bool needs_quotes = false;

    for (p = text; *p != '\0'; ++p) {
        if (*p == ',' || *p == '"' || *p == '\r' || *p == '\n') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return fputs(text, f) != EOF;
    }
    if (fputc('"', f) == EOF) {
        return false;
    }
    for (p = text; *p != '\0'; ++p) {
        if (*p == '"') {
            if (fputc('"', f) == EOF || fputc('"', f) == EOF) {
                return false;
            }
        } else if (fputc((int)(unsigned char)*p, f) == EOF) {
            return false;
        }
    }
    return fputc('"', f) != EOF;
}

static bool csv_write_field_comma(FILE *f, const char *text)
{
    return csv_write_field(f, text) && fputc(',', f) != EOF;
}

static bool write_metrics_csv(FILE *f, const trace_io_owned *owned, const isp_eval_trace_result *result)
{
    const char *module_token = isp_eval_trace_module_name(owned->document.module);
    size_t i;
    bool ok = write_lit(
        f, "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n");

    for (i = 0; ok && i < result->metric_count && i < (size_t)ISP_EVAL_MAX_METRICS; ++i) {
        const isp_eval_metric_result *metric = &result->metrics[i];
        char num_a[32];
        char num_b[32];
        char num_d[32];

        num_a[0] = '\0';
        num_b[0] = '\0';
        num_d[0] = '\0';
        if (metric->valid) {
            format_number(num_a, sizeof(num_a), metric->a_value);
            format_number(num_b, sizeof(num_b), metric->b_value);
            format_number(num_d, sizeof(num_d), metric->b_value - metric->a_value);
        }
        ok = ok && csv_write_field_comma(f, module_token);
        ok = ok && csv_write_field_comma(f, metric->id);
        ok = ok && csv_write_field_comma(f, metric->label);
        ok = ok && csv_write_field_comma(f, isp_eval_metric_role_name(metric->role));
        ok = ok && csv_write_field_comma(f, isp_eval_direction_name(metric->direction));
        ok = ok && csv_write_field_comma(f, metric->unit);
        ok = ok && csv_write_field_comma(f, metric->valid ? num_a : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? num_b : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? num_d : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? "true" : "false");
        ok = ok && csv_write_field(f, metric->valid ? "" : metric->invalid_reason);
        ok = ok && fputc('\n', f) != EOF;
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Public report entry point                                                 */
/* ------------------------------------------------------------------------- */

static isp_eval_status remove_created_dir(bool created, const char *out_dir)
{
    if (created && out_dir != NULL) {
        (void)platform_rmdir(out_dir);
    }
    return ISP_EVAL_OK;
}

static bool input_collision(const char *path, const trace_io_owned *owned)
{
    return trace_io_paths_equal(path, owned->manifest_abs) ||
           trace_io_paths_equal(path, owned->frames_csv_abs);
}

isp_eval_status trace_io_write_report(const trace_io_owned *owned, const isp_eval_trace_result *result,
                                      const char *out_dir, isp_eval_error *err)
{
    char out_abs[ISP_EVAL_PATH_MAX];
    char *summary_path = NULL;
    char *metrics_path = NULL;
    isp_eval_status status = ISP_EVAL_OK;
    path_kind kind;
    bool created_dir = false;
    FILE *f = NULL;
    bool write_ok;

    if (owned == NULL || result == NULL || out_dir == NULL || out_dir[0] == '\0') {
        return trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG, "output directory is required");
    }
    if (!trace_io_path_canonicalize(out_dir, out_abs, sizeof(out_abs), err)) {
        return (err != NULL && err->status != ISP_EVAL_OK) ? err->status : ISP_EVAL_ERR_IO;
    }
    summary_path = join_path(out_abs, ISP_EVAL_REPORT_SUMMARY_FILE);
    metrics_path = join_path(out_abs, ISP_EVAL_REPORT_METRICS_FILE);
    if (summary_path == NULL || metrics_path == NULL) {
        status = trace_io_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating report paths");
        goto done;
    }
    if (input_collision(out_abs, owned)) {
        status = trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG,
                               "refusing to use input file path as output directory '%s'", out_dir);
        goto done;
    }
    if (input_collision(summary_path, owned)) {
        status = trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG,
                               "refusing to overwrite input file with report summary.txt");
        goto done;
    }
    if (input_collision(metrics_path, owned)) {
        status = trace_io_fail(err, ISP_EVAL_ERR_INVALID_ARG,
                               "refusing to overwrite input file with report metrics.csv");
        goto done;
    }

    kind = probe_path(out_abs);
    if (kind == PATH_OTHER) {
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "output path exists and is not a directory '%s'", out_dir);
        goto done;
    }
    if (kind == PATH_MISSING) {
        if (platform_mkdir(out_abs) != 0 && probe_path(out_abs) != PATH_DIR) {
            status = trace_io_fail(err, ISP_EVAL_ERR_IO,
                                   "cannot create output directory '%s' (parent must exist)", out_dir);
            goto done;
        }
        created_dir = true;
    }
    if (probe_path(summary_path) == PATH_DIR) {
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "report path '%s' exists and is a directory", summary_path);
        goto done;
    }
    if (probe_path(metrics_path) == PATH_DIR) {
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "report path '%s' exists and is a directory", metrics_path);
        goto done;
    }

    f = fopen(summary_path, "wb");
    if (f == NULL) {
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot write summary.txt in '%s'", out_dir);
        goto done;
    }
    write_ok = write_summary(f, owned, result);
    if (fclose(f) != 0) {
        write_ok = false;
    }
    f = NULL;
    if (!write_ok) {
        (void)remove(summary_path);
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot write summary.txt in '%s'", out_dir);
        goto done;
    }

    f = fopen(metrics_path, "wb");
    if (f == NULL) {
        (void)remove(summary_path);
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot write metrics.csv in '%s'", out_dir);
        goto done;
    }
    write_ok = write_metrics_csv(f, owned, result);
    if (fclose(f) != 0) {
        write_ok = false;
    }
    f = NULL;
    if (!write_ok) {
        (void)remove(metrics_path);
        (void)remove(summary_path);
        (void)remove_created_dir(created_dir, out_abs);
        status = trace_io_fail(err, ISP_EVAL_ERR_IO, "cannot write metrics.csv in '%s'", out_dir);
        goto done;
    }

    status = ISP_EVAL_OK;

done:
    if (f != NULL) {
        (void)fclose(f);
    }
    free(summary_path);
    free(metrics_path);
    return status;
}
