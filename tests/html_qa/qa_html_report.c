#include "qa_html_report.h"

#include "qa_html_util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void qa_set_err(char *err, size_t cap, const char *fmt, ...)
{
    va_list args;

    if (err == NULL || cap == 0u) {
        return;
    }
    va_start(args, fmt);
    (void)vsnprintf(err, cap, fmt, args);
    va_end(args);
}

static int qa_copy_text(char *dst, size_t cap, const char *src)
{
    size_t len;

    if (dst == NULL || cap == 0u || src == NULL) {
        return -1;
    }
    len = strlen(src);
    if (len >= cap) {
        return -1;
    }
    memcpy(dst, src, len + 1u);
    return 0;
}

const char *qa_report_key(const qa_report *report, const char *key)
{
    size_t i;

    if (report == NULL || key == NULL) {
        return NULL;
    }
    for (i = 0u; i < report->key_count; ++i) {
        if (strcmp(report->keys[i].key, key) == 0) {
            return report->keys[i].value;
        }
    }
    return NULL;
}

const char *qa_report_outcome(const qa_report *report)
{
    if (report == NULL) {
        return "";
    }
    if (report->kind == QA_HTML_KIND_TRACE) {
        const char *v = qa_report_key(report, "controlled_ab");
        return v != NULL ? v : "";
    }
    {
        const char *v = qa_report_key(report, "verdict");
        return v != NULL ? v : "";
    }
}

int qa_metric_delta_is_zero(const qa_metric *metric)
{
    char *end = NULL;
    double parsed;

    if (metric == NULL || metric->delta[0] == '\0') {
        return 0;
    }
    errno = 0;
    parsed = strtod(metric->delta, &end);
    if (errno != 0 || end == metric->delta || end == NULL || *end != '\0') {
        return 0;
    }
    return parsed == 0.0;
}

int qa_report_invalid_count(const qa_report *report)
{
    size_t i;
    int count = 0;

    if (report == NULL) {
        return 0;
    }
    for (i = 0u; i < report->metric_count; ++i) {
        if (!report->metrics[i].valid) {
            ++count;
        }
    }
    return count;
}

int qa_report_target_count(const qa_report *report)
{
    size_t i;
    int count = 0;

    if (report == NULL) {
        return 0;
    }
    for (i = 0u; i < report->metric_count; ++i) {
        if (strcmp(report->metrics[i].role, "target") == 0) {
            ++count;
        }
    }
    return count;
}

int qa_report_side_count(const qa_report *report)
{
    size_t i;
    int count = 0;

    if (report == NULL) {
        return 0;
    }
    for (i = 0u; i < report->metric_count; ++i) {
        if (strcmp(report->metrics[i].role, "side_effect") == 0) {
            ++count;
        }
    }
    return count;
}

int qa_report_shown_side_cards(const qa_report *report)
{
    size_t i;
    int count = 0;

    if (report == NULL) {
        return 0;
    }
    for (i = 0u; i < report->metric_count; ++i) {
        const qa_metric *m = &report->metrics[i];
        if (strcmp(m->role, "side_effect") == 0 &&
            (!m->valid || !qa_metric_delta_is_zero(m))) {
            ++count;
        }
    }
    return count;
}

const qa_metric *qa_report_first_target(const qa_report *report)
{
    size_t i;

    if (report == NULL) {
        return NULL;
    }
    for (i = 0u; i < report->metric_count; ++i) {
        if (strcmp(report->metrics[i].role, "target") == 0) {
            return &report->metrics[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* PPM P6 info                                                               */
/* ------------------------------------------------------------------------- */

static int qa_skip_ws(const char *data, size_t len, size_t *pos)
{
    size_t start = *pos;

    while (*pos < len && (data[*pos] == ' ' || data[*pos] == '\t' || data[*pos] == '\r' || data[*pos] == '\n')) {
        ++*pos;
    }
    return *pos > start ? 1 : 0;
}

static int qa_parse_token_uint(const char *data, size_t len, size_t *pos, unsigned int *value)
{
    unsigned long long acc = 0u;
    size_t digits = 0u;

    while (*pos < len && data[*pos] >= '0' && data[*pos] <= '9') {
        acc = acc * 10u + (unsigned long long)(data[*pos] - '0');
        if (acc > 0xFFFFFFFFFFull) {
            return 0;
        }
        ++digits;
        ++*pos;
    }
    if (digits == 0u || acc > 0xFFFFFFFFull) {
        return 0;
    }
    *value = (unsigned int)acc;
    return 1;
}

int qa_ppm_info(const char *path, unsigned int *width, unsigned int *height)
{
    char *data;
    size_t size;
    size_t pos = 0u;
    unsigned int w = 0u;
    unsigned int h = 0u;
    unsigned int maxval = 0u;
    unsigned long long expected;

    if (width == NULL || height == NULL || path == NULL) {
        return 0;
    }
    if (qa_read_file(path, &data, &size) != 0) {
        return 0;
    }
    if (size < 7u || data[0] != 'P' || data[1] != '6') {
        free(data);
        return 0;
    }
    pos = 2u;
    if (!qa_skip_ws(data, size, &pos)) {
        free(data);
        return 0;
    }
    if (!qa_parse_token_uint(data, size, &pos, &w) || !qa_skip_ws(data, size, &pos) ||
        !qa_parse_token_uint(data, size, &pos, &h) || !qa_skip_ws(data, size, &pos) ||
        !qa_parse_token_uint(data, size, &pos, &maxval)) {
        free(data);
        return 0;
    }
    if (maxval != 255u || pos >= size || !(data[pos] == ' ' || data[pos] == '\t' || data[pos] == '\r' ||
                                           data[pos] == '\n' || data[pos] == '\v' || data[pos] == '\f')) {
        free(data);
        return 0;
    }
    ++pos;
    if (w == 0u || h == 0u || w > 16384u || h > 16384u || (unsigned long long)w * (unsigned long long)h > 4194304ull) {
        free(data);
        return 0;
    }
    expected = (unsigned long long)pos + (unsigned long long)w * (unsigned long long)h * 3ull;
    if (expected != (unsigned long long)size) {
        free(data);
        return 0;
    }
    free(data);
    *width = w;
    *height = h;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* RFC4180 CSV parser                                                        */
/* ------------------------------------------------------------------------- */

typedef int (*qa_csv_row_fn)(void *ctx, char **fields, size_t field_count, char *err, size_t err_cap);

static int qa_csv_parse(const char *data, size_t len, qa_csv_row_fn row_fn, void *ctx, char *err, size_t err_cap)
{
    qa_buf fields[16];
    size_t field_count = 1u;
    size_t i = 0u;
    int in_quotes = 0;
    int at_field_start = 1;
    int row_has_content = 0;
    size_t k;
    int rc = 0;

    for (k = 0u; k < 16u; ++k) {
        qa_buf_init(&fields[k]);
    }
    if (qa_buf_append(&fields[0], "", 0u) != 0) {
        rc = -1;
    }
    while (rc == 0 && i < len) {
        char c = data[i];
        if (c == '\0') {
            qa_set_err(err, err_cap, "metrics.csv contains NUL byte");
            rc = -1;
            break;
        }
        if (in_quotes) {
            if (c == '"') {
                if (i + 1u < len && data[i + 1u] == '"') {
                    if (qa_buf_append(&fields[field_count - 1u], "\"", 1u) != 0) {
                        rc = -1;
                        break;
                    }
                    i += 2u;
                    continue;
                }
                in_quotes = 0;
                ++i;
                if (i < len && data[i] != ',' && data[i] != '\r' && data[i] != '\n') {
                    qa_set_err(err, err_cap, "malformed CSV quote at byte %lu", (unsigned long)i);
                    rc = -1;
                    break;
                }
                continue;
            }
            if (qa_buf_append(&fields[field_count - 1u], &c, 1u) != 0) {
                rc = -1;
                break;
            }
            if (c == '\n') {
                row_has_content = 1;
            }
            ++i;
            continue;
        }
        if (at_field_start && c == '"') {
            in_quotes = 1;
            at_field_start = 0;
            row_has_content = 1;
            ++i;
            continue;
        }
        at_field_start = 0;
        if (c == ',') {
            if (field_count >= 16u) {
                qa_set_err(err, err_cap, "metrics.csv has too many columns");
                rc = -1;
                break;
            }
            ++field_count;
            if (qa_buf_append(&fields[field_count - 1u], "", 0u) != 0) {
                rc = -1;
                break;
            }
            row_has_content = 1;
            at_field_start = 1;
            ++i;
            continue;
        }
        if (c == '\r' || c == '\n') {
            char *ptrs[16];
            if (c == '\r' && i + 1u < len && data[i + 1u] == '\n') {
                ++i;
            }
            ++i;
            if (!row_has_content && field_count == 1u && fields[0].len == 0u) {
                if (i >= len) {
                    break;
                }
                qa_set_err(err, err_cap, "metrics.csv has blank line at byte %lu", (unsigned long)i);
                rc = -1;
                break;
            }
            for (k = 0u; k < field_count; ++k) {
                ptrs[k] = fields[k].data != NULL ? fields[k].data : "";
            }
            if (row_fn(ctx, ptrs, field_count, err, err_cap) != 0) {
                rc = -1;
                break;
            }
            for (k = 0u; k < 16u; ++k) {
                fields[k].len = 0u;
                if (fields[k].data != NULL) {
                    fields[k].data[0] = '\0';
                }
            }
            field_count = 1u;
            at_field_start = 1;
            row_has_content = 0;
            continue;
        }
        if (qa_buf_append(&fields[field_count - 1u], &c, 1u) != 0) {
            rc = -1;
            break;
        }
        row_has_content = 1;
        ++i;
    }
    if (rc == 0 && in_quotes) {
        qa_set_err(err, err_cap, "metrics.csv has unterminated quoted field");
        rc = -1;
    }
    if (rc == 0 && row_has_content) {
        char *ptrs[16];
        for (k = 0u; k < field_count; ++k) {
            ptrs[k] = fields[k].data != NULL ? fields[k].data : "";
        }
        if (row_fn(ctx, ptrs, field_count, err, err_cap) != 0) {
            rc = -1;
        }
    }
    for (k = 0u; k < 16u; ++k) {
        qa_buf_free(&fields[k]);
    }
    return rc;
}

typedef struct qa_csv_ctx {
    qa_report *report;
    int saw_header;
    int saw_data;
} qa_csv_ctx;

static int qa_csv_row(void *vctx, char **fields, size_t field_count, char *err, size_t err_cap)
{
    qa_csv_ctx *ctx = (qa_csv_ctx *)vctx;
    qa_report *report = ctx->report;

    if (!ctx->saw_header) {
        static const char *const k_header[11] = {
            "module", "metric_id", "label", "role", "direction", "unit",
            "a_value", "b_value", "delta", "valid", "invalid_reason"
        };
        size_t i;
        if (field_count != 11u) {
            qa_set_err(err, err_cap, "metrics.csv header has %lu columns, expected 11",
                       (unsigned long)field_count);
            return -1;
        }
        for (i = 0u; i < 11u; ++i) {
            if (strcmp(fields[i], k_header[i]) != 0) {
                qa_set_err(err, err_cap, "metrics.csv header column %lu is [%s], expected [%s]",
                           (unsigned long)i, fields[i], k_header[i]);
                return -1;
            }
        }
        ctx->saw_header = 1;
        return 0;
    }
    if (field_count != 11u) {
        qa_set_err(err, err_cap, "metrics.csv data row has %lu columns, expected 11",
                   (unsigned long)field_count);
        return -1;
    }
    if (report->metric_count >= QA_REPORT_MAX_METRICS) {
        qa_set_err(err, err_cap, "too many metric rows");
        return -1;
    }
    {
        qa_metric *m = &report->metrics[report->metric_count];
        memset(m, 0, sizeof(*m));
        if (qa_copy_text(m->id, sizeof(m->id), fields[1]) != 0 ||
            qa_copy_text(m->label, sizeof(m->label), fields[2]) != 0 ||
            qa_copy_text(m->role, sizeof(m->role), fields[3]) != 0 ||
            qa_copy_text(m->direction, sizeof(m->direction), fields[4]) != 0 ||
            qa_copy_text(m->unit, sizeof(m->unit), fields[5]) != 0 ||
            qa_copy_text(m->a, sizeof(m->a), fields[6]) != 0 ||
            qa_copy_text(m->b, sizeof(m->b), fields[7]) != 0 ||
            qa_copy_text(m->delta, sizeof(m->delta), fields[8]) != 0 ||
            qa_copy_text(m->invalid_reason, sizeof(m->invalid_reason), fields[10]) != 0) {
            qa_set_err(err, err_cap, "metrics.csv field too long");
            return -1;
        }
        if (strcmp(fields[9], "true") == 0) {
            m->valid = 1;
        } else if (strcmp(fields[9], "false") == 0) {
            m->valid = 0;
        } else {
            qa_set_err(err, err_cap, "metrics.csv valid column [%s] is not true/false", fields[9]);
            return -1;
        }
        if (m->id[0] == '\0') {
            qa_set_err(err, err_cap, "metrics.csv empty metric_id");
            return -1;
        }
        report->metric_count++;
        ctx->saw_data = 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Summary parsing                                                           */
/* ------------------------------------------------------------------------- */

typedef struct qa_summary_metric {
    char id[64];
    char label[128];
    char role[24];
    char direction[24];
    char unit[64];
    char a[64];
    char b[64];
    char delta[64];
    char reason[300];
    int valid;
} qa_summary_metric;

static int qa_split_metric_line(char *line, qa_summary_metric *out, char *err, size_t err_cap)
{
    char *parts[16];
    size_t count = 0u;
    char *p = line;
    size_t i;
    int seen_role = 0;
    int seen_dir = 0;
    int seen_unit = 0;
    int seen_a = 0;
    int seen_b = 0;
    int seen_delta = 0;
    int seen_valid = 0;
    int seen_reason = 0;

    memset(out, 0, sizeof(*out));
    while (count < 16u) {
        char *sep = strstr(p, " | ");
        parts[count++] = p;
        if (sep == NULL) {
            break;
        }
        *sep = '\0';
        p = sep + 3;
    }
    if (count != 10u) {
        qa_set_err(err, err_cap, "summary metric line has %lu fields", (unsigned long)count);
        return -1;
    }
    if (strncmp(parts[0], "metric: ", 8u) != 0 ||
        qa_copy_text(out->id, sizeof(out->id), parts[0] + 8u) != 0 ||
        qa_copy_text(out->label, sizeof(out->label), parts[1]) != 0) {
        qa_set_err(err, err_cap, "malformed summary metric line");
        return -1;
    }
    for (i = 2u; i < 10u; ++i) {
        char *eq = strchr(parts[i], '=');
        if (eq == NULL) {
            qa_set_err(err, err_cap, "summary metric field lacks '='");
            return -1;
        }
        *eq = '\0';
        if (strcmp(parts[i], "role") == 0) {
            if (qa_copy_text(out->role, sizeof(out->role), eq + 1) != 0) { return -1; }
            seen_role = 1;
        } else if (strcmp(parts[i], "direction") == 0) {
            if (qa_copy_text(out->direction, sizeof(out->direction), eq + 1) != 0) { return -1; }
            seen_dir = 1;
        } else if (strcmp(parts[i], "unit") == 0) {
            if (qa_copy_text(out->unit, sizeof(out->unit), eq + 1) != 0) { return -1; }
            seen_unit = 1;
        } else if (strcmp(parts[i], "a") == 0) {
            const char *v = eq + 1;
            if (qa_copy_text(out->a, sizeof(out->a), strcmp(v, "n/a") == 0 ? "" : v) != 0) { return -1; }
            seen_a = 1;
        } else if (strcmp(parts[i], "b") == 0) {
            const char *v = eq + 1;
            if (qa_copy_text(out->b, sizeof(out->b), strcmp(v, "n/a") == 0 ? "" : v) != 0) { return -1; }
            seen_b = 1;
        } else if (strcmp(parts[i], "delta") == 0) {
            const char *v = eq + 1;
            if (qa_copy_text(out->delta, sizeof(out->delta), strcmp(v, "n/a") == 0 ? "" : v) != 0) { return -1; }
            seen_delta = 1;
        } else if (strcmp(parts[i], "valid") == 0) {
            if (strcmp(eq + 1, "true") == 0) {
                out->valid = 1;
            } else if (strcmp(eq + 1, "false") == 0) {
                out->valid = 0;
            } else {
                qa_set_err(err, err_cap, "summary metric valid field invalid");
                return -1;
            }
            seen_valid = 1;
        } else if (strcmp(parts[i], "reason") == 0) {
            const char *v = eq + 1;
            if (qa_copy_text(out->reason, sizeof(out->reason), strcmp(v, "-") == 0 ? "" : v) != 0) {
                return -1;
            }
            seen_reason = 1;
        } else {
            qa_set_err(err, err_cap, "unknown summary metric field [%s]", parts[i]);
            return -1;
        }
    }
    if (!seen_role || !seen_dir || !seen_unit || !seen_a || !seen_b || !seen_delta || !seen_valid ||
        !seen_reason) {
        qa_set_err(err, err_cap, "summary metric line missing field for %s", out->id);
        return -1;
    }
    return 0;
}

static int qa_parse_reference_line(char *line, qa_reference *ref, char *err, size_t err_cap)
{
    char *parts[16];
    size_t count = 0u;
    char *p = line;
    size_t i;

    memset(ref, 0, sizeof(*ref));
    while (count < 16u) {
        char *sep = strstr(p, " | ");
        parts[count++] = p;
        if (sep == NULL) {
            break;
        }
        *sep = '\0';
        p = sep + 3;
    }
    if (count < 2u || strncmp(parts[0], "reference: ", 11u) != 0) {
        qa_set_err(err, err_cap, "malformed reference line");
        return -1;
    }
    if (qa_copy_text(ref->name, sizeof(ref->name), parts[0] + 11u) != 0) {
        qa_set_err(err, err_cap, "reference name too long");
        return -1;
    }
    for (i = 1u; i < count; ++i) {
        char *eq = strchr(parts[i], '=');
        const char *key;
        const char *val;
        if (eq == NULL) {
            qa_set_err(err, err_cap, "reference field lacks '='");
            return -1;
        }
        *eq = '\0';
        key = parts[i];
        val = eq + 1;
        if (strcmp(key, "kind") == 0) {
            if (qa_copy_text(ref->kind, sizeof(ref->kind), val) != 0) { return -1; }
        } else if (strcmp(key, "present") == 0) {
            if (qa_copy_text(ref->present, sizeof(ref->present), val) != 0) { return -1; }
        } else if (strcmp(key, "valid") == 0) {
            if (qa_copy_text(ref->valid, sizeof(ref->valid), val) != 0) { return -1; }
        } else if (strcmp(key, "independent") == 0) {
            if (qa_copy_text(ref->independent, sizeof(ref->independent), val) != 0) { return -1; }
        } else if (strcmp(key, "source") == 0) {
            if (qa_copy_text(ref->source, sizeof(ref->source), val) != 0) { return -1; }
        } else if (strcmp(key, "value") == 0) {
            if (qa_copy_text(ref->value, sizeof(ref->value), val) != 0) { return -1; }
            ref->has_value = strcmp(val, "n/a") != 0 && val[0] != '\0';
        } else if (strcmp(key, "unit") == 0) {
            if (qa_copy_text(ref->unit, sizeof(ref->unit), val) != 0) { return -1; }
        } else if (strcmp(key, "time_ms") == 0) {
            if (qa_copy_text(ref->time_ms, sizeof(ref->time_ms), val) != 0) { return -1; }
            ref->has_time_ms = strcmp(val, "n/a") != 0 && val[0] != '\0';
        } else if (strcmp(key, "missing_reason") == 0) {
            if (qa_copy_text(ref->missing_reason, sizeof(ref->missing_reason), val) != 0) { return -1; }
        }
    }
    return 0;
}

static int qa_safe_crop_ref(const char *roi, const char *ref, int kind)
{
    char expected[192];
    static const char *const suffix[4] = {"_off.ppm", "_on.ppm", "_ab.ppm", "_diff.ppm"};

    if (roi == NULL || ref == NULL || strchr(ref, '\\') != NULL || strstr(ref, "..") != NULL) {
        return 0;
    }
    if (snprintf(expected, sizeof(expected), "crops/%s%s", roi, suffix[kind]) >= (int)sizeof(expected)) {
        return 0;
    }
    return strcmp(expected, ref) == 0;
}

static int qa_add_summary_key(qa_report *report, const char *key, const char *value, char *err, size_t err_cap)
{
    qa_key_value *kv;

    if (report->key_count >= QA_REPORT_MAX_KEYS) {
        qa_set_err(err, err_cap, "too many summary keys");
        return -1;
    }
    kv = &report->keys[report->key_count];
    memset(kv, 0, sizeof(*kv));
    if (qa_copy_text(kv->key, sizeof(kv->key), key) != 0 ||
        qa_copy_text(kv->value, sizeof(kv->value), value) != 0) {
        qa_set_err(err, err_cap, "summary field %s too long", key);
        return -1;
    }
    report->key_count++;
    return 0;
}

int qa_report_load(const char *dir, qa_report *out, char *err, size_t err_cap)
{
    char summary_path[QA_HTML_PATH_MAX];
    char metrics_path[QA_HTML_PATH_MAX];
    char *summary = NULL;
    char *metrics = NULL;
    size_t summary_size = 0u;
    size_t metrics_size = 0u;
    qa_summary_metric smetrics[QA_REPORT_MAX_METRICS];
    size_t smetric_count = 0u;
    size_t i;
    char *p;
    int has_image_keys = 0;
    int has_trace_keys = 0;
    qa_csv_ctx cctx;

    if (dir == NULL || out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    if (snprintf(out->dir, sizeof(out->dir), "%s", dir) >= (int)sizeof(out->dir)) {
        qa_set_err(err, err_cap, "report dir path too long");
        return -1;
    }
    if (qa_path_join(summary_path, sizeof(summary_path), dir, "summary.txt") != 0 ||
        qa_path_join(metrics_path, sizeof(metrics_path), dir, "metrics.csv") != 0) {
        qa_set_err(err, err_cap, "report path too long");
        return -1;
    }
    if (qa_read_file(summary_path, &summary, &summary_size) != 0) {
        qa_set_err(err, err_cap, "cannot read summary.txt");
        return -1;
    }
    if (qa_read_file(metrics_path, &metrics, &metrics_size) != 0) {
        qa_set_err(err, err_cap, "cannot read metrics.csv");
        free(summary);
        return -1;
    }
    (void)summary_size;
    (void)metrics_size;

    /* Parse summary.txt line by line in place. */
    p = summary;
    while (*p != '\0') {
        char *line = p;
        char *nl = strchr(p, '\n');
        char *cr;
        if (nl != NULL) {
            *nl = '\0';
            p = nl + 1;
        } else {
            p += strlen(p);
        }
        cr = strchr(line, '\r');
        if (cr != NULL) {
            *cr = '\0';
        }
        if (line[0] == '\0') {
            continue;
        }
        if (strncmp(line, "metric: ", 8u) == 0) {
            if (smetric_count >= QA_REPORT_MAX_METRICS) {
                qa_set_err(err, err_cap, "too many summary metrics");
                goto fail;
            }
            if (qa_split_metric_line(line, &smetrics[smetric_count], err, err_cap) != 0) {
                goto fail;
            }
            ++smetric_count;
        } else if (strncmp(line, "crop: ", 6u) == 0) {
            char *tokens[8];
            size_t nt = 0u;
            char *q = line + 6u;
            qa_crop *crop;
            if (out->crop_count >= QA_REPORT_MAX_CROPS) {
                qa_set_err(err, err_cap, "too many crops");
                goto fail;
            }
            while (*q != '\0' && nt < 8u) {
                char *start;
                while (*q == ' ' || *q == '\t') {
                    ++q;
                }
                if (*q == '\0') {
                    break;
                }
                start = q;
                while (*q != '\0' && *q != ' ' && *q != '\t') {
                    ++q;
                }
                if (*q != '\0') {
                    *q++ = '\0';
                }
                tokens[nt++] = start;
            }
            if (nt != 5u) {
                qa_set_err(err, err_cap, "malformed crop line");
                goto fail;
            }
            crop = &out->crops[out->crop_count];
            memset(crop, 0, sizeof(*crop));
            if (qa_copy_text(crop->roi, sizeof(crop->roi), tokens[0]) != 0) {
                qa_set_err(err, err_cap, "crop ROI too long");
                goto fail;
            }
            for (i = 0u; i < 4u; ++i) {
                static const char *const keys[4] = {"off=", "on=", "ab=", "diff="};
                if (strncmp(tokens[1u + i], keys[i], strlen(keys[i])) != 0) {
                    qa_set_err(err, err_cap, "crop token %lu malformed", (unsigned long)i);
                    goto fail;
                }
                if (qa_copy_text(crop->refs[i], sizeof(crop->refs[i]), tokens[1u + i] + strlen(keys[i])) != 0) {
                    qa_set_err(err, err_cap, "crop ref too long");
                    goto fail;
                }
            }
            for (i = 0u; i < 4u; ++i) {
                char full[QA_HTML_PATH_MAX];
                unsigned int w = 0u;
                unsigned int h = 0u;
                if (qa_safe_crop_ref(crop->roi, crop->refs[i], (int)i) &&
                    qa_path_join(full, sizeof(full), dir, crop->refs[i]) == 0 &&
                    qa_ppm_info(full, &w, &h)) {
                    crop->available[i] = 1;
                    crop->width[i] = w;
                    crop->height[i] = h;
                }
            }
            out->crop_count++;
        } else if (strncmp(line, "crop_error: ", 12u) == 0) {
            if (out->crop_error_count >= QA_REPORT_MAX_CROP_ERRORS) {
                qa_set_err(err, err_cap, "too many crop_error lines");
                goto fail;
            }
            if (qa_copy_text(out->crop_errors[out->crop_error_count], sizeof(out->crop_errors[0]),
                             line + 12u) != 0) {
                qa_set_err(err, err_cap, "crop_error too long");
                goto fail;
            }
            out->crop_error_count++;
        } else if (strncmp(line, "reference: ", 11u) == 0) {
            if (strcmp(line, "reference: (none)") == 0) {
                continue;
            }
            if (out->reference_count >= QA_REPORT_MAX_REFS) {
                qa_set_err(err, err_cap, "too many references");
                goto fail;
            }
            if (qa_parse_reference_line(line, &out->references[out->reference_count], err, err_cap) != 0) {
                goto fail;
            }
            out->reference_count++;
        } else if (strcmp(line, "metrics:") == 0 || strcmp(line, "crops:") == 0 ||
                   strcmp(line, "references:") == 0) {
            continue;
        } else {
            char *colon = strchr(line, ':');
            if (colon != NULL) {
                char *value = colon + 1;
                *colon = '\0';
                if (*value == ' ') {
                    ++value;
                }
                if (qa_add_summary_key(out, line, value, err, err_cap) != 0) {
                    goto fail;
                }
                if (strcmp(line, "trace_id") == 0 || strcmp(line, "trace_schema") == 0 ||
                    strcmp(line, "log_format") == 0) {
                    has_trace_keys = 1;
                }
                if (strcmp(line, "case_id") == 0 || strcmp(line, "verdict") == 0) {
                    has_image_keys = 1;
                }
            }
        }
    }
    if (has_image_keys && !has_trace_keys) {
        out->kind = QA_HTML_KIND_IMAGE;
    } else if (has_trace_keys && !has_image_keys) {
        out->kind = QA_HTML_KIND_TRACE;
    } else {
        qa_set_err(err, err_cap, "cannot identify report kind (image=%d trace=%d)", has_image_keys, has_trace_keys);
        goto fail;
    }

    memset(&cctx, 0, sizeof(cctx));
    cctx.report = out;
    out->metric_count = 0u;
    if (qa_csv_parse(metrics, metrics_size, qa_csv_row, &cctx, err, err_cap) != 0) {
        goto fail;
    }
    if (!cctx.saw_header) {
        qa_set_err(err, err_cap, "metrics.csv header missing");
        goto fail;
    }
    if (smetric_count != out->metric_count) {
        qa_set_err(err, err_cap, "metric count mismatch summary=%lu csv=%lu", (unsigned long)smetric_count,
                   (unsigned long)out->metric_count);
        goto fail;
    }
    for (i = 0u; i < smetric_count; ++i) {
        qa_metric *m = &out->metrics[i];
        const qa_summary_metric *s = &smetrics[i];
        if (strcmp(m->id, s->id) != 0 || strcmp(m->role, s->role) != 0 ||
            strcmp(m->direction, s->direction) != 0 || strcmp(m->label, s->label) != 0 ||
            strcmp(m->unit, s->unit) != 0 || m->valid != s->valid ||
            strcmp(m->a, s->a) != 0 || strcmp(m->b, s->b) != 0 || strcmp(m->delta, s->delta) != 0 ||
            strcmp(m->invalid_reason, s->reason) != 0) {
            qa_set_err(err, err_cap, "summary/metrics.csv mismatch at metric %s", m->id);
            goto fail;
        }
        if (m->valid) {
            if (m->a[0] == '\0' || m->b[0] == '\0' || m->delta[0] == '\0') {
                qa_set_err(err, err_cap, "valid metric %s lacks values", m->id);
                goto fail;
            }
        } else if (m->a[0] != '\0' || m->b[0] != '\0' || m->delta[0] != '\0' ||
                   m->invalid_reason[0] == '\0') {
            qa_set_err(err, err_cap, "invalid metric %s has values or empty reason", m->id);
            goto fail;
        }
    }
    free(summary);
    free(metrics);
    return 0;

fail:
    free(summary);
    free(metrics);
    return -1;
}
