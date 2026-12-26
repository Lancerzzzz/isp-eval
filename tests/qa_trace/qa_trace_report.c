#include "qa_trace_report.h"
#include "qa_trace_util.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void qt_rep_copy(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
}

static int qt_rep_err(char *err, size_t err_size, const char *fmt, ...)
{
    va_list args;
    if (err != NULL && err_size > 0u) {
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
    return -1;
}

static int qt_rep_approx(double a, double b)
{
    double tol = 2e-4 * (1.0 + qt_abs_d(a) + qt_abs_d(b)) + 1e-5;
    return qt_abs_d(a - b) <= tol;
}

static int qt_parse_summary_metric(const char *line, qt_report_metric *out, char *err, size_t err_size)
{
    char parts[10][512];
    const char *p = line + 8;
    size_t i;
    const char *v;

    memset(out, 0, sizeof(*out));
    if (strncmp(line, "metric: ", 8) != 0) {
        return qt_rep_err(err, err_size, "malformed summary metric line");
    }
    for (i = 0u; i < 9u; ++i) {
        const char *sep = strstr(p, " | ");
        size_t len;
        if (sep == NULL) {
            return qt_rep_err(err, err_size, "summary metric line missing field separator");
        }
        len = (size_t)(sep - p);
        if (len >= sizeof(parts[0])) {
            return qt_rep_err(err, err_size, "summary metric field too long");
        }
        memcpy(parts[i], p, len);
        parts[i][len] = '\0';
        p = sep + 3;
    }
    if (strlen(p) >= sizeof(parts[9])) {
        return qt_rep_err(err, err_size, "summary metric field too long");
    }
    memcpy(parts[9], p, strlen(p) + 1u);
    if (strncmp(parts[2], "role=", 5) != 0 || strncmp(parts[3], "direction=", 10) != 0 ||
        strncmp(parts[4], "unit=", 5) != 0 || strncmp(parts[5], "a=", 2) != 0 ||
        strncmp(parts[6], "b=", 2) != 0 || strncmp(parts[7], "delta=", 6) != 0 ||
        strncmp(parts[8], "valid=", 6) != 0 || strncmp(parts[9], "reason=", 7) != 0) {
        return qt_rep_err(err, err_size, "summary metric line bad key prefixes");
    }
    qt_rep_copy(out->id, sizeof(out->id), parts[0]);
    qt_rep_copy(out->label, sizeof(out->label), parts[1]);
    qt_rep_copy(out->role, sizeof(out->role), parts[2] + 5);
    qt_rep_copy(out->direction, sizeof(out->direction), parts[3] + 10);
    qt_rep_copy(out->unit, sizeof(out->unit), parts[4] + 5);
    if (out->id[0] == '\0' || out->label[0] == '\0' || out->unit[0] == '\0') {
        return qt_rep_err(err, err_size, "summary metric empty id/label/unit");
    }
    if (strcmp(out->role, "target") != 0 && strcmp(out->role, "side_effect") != 0) {
        return qt_rep_err(err, err_size, "summary metric invalid role '%s'", out->role);
    }
    if (strcmp(out->direction, "lower_is_better") != 0 &&
        strcmp(out->direction, "higher_is_better") != 0 && strcmp(out->direction, "none") != 0) {
        return qt_rep_err(err, err_size, "summary metric invalid direction '%s'", out->direction);
    }
    v = parts[8] + 6;
    if (strcmp(v, "true") == 0) {
        out->valid = 1;
    } else if (strcmp(v, "false") == 0) {
        out->valid = 0;
    } else {
        return qt_rep_err(err, err_size, "summary metric invalid valid token '%s'", v);
    }
    qt_rep_copy(out->invalid_reason, sizeof(out->invalid_reason), parts[9] + 7);
    if (out->valid) {
        if (!qt_parse_double_strict(parts[5] + 2, &out->a_value) ||
            !qt_parse_double_strict(parts[6] + 2, &out->b_value) ||
            !qt_parse_double_strict(parts[7] + 6, &out->delta)) {
            return qt_rep_err(err, err_size, "summary metric '%s' non-finite valid number", out->id);
        }
        if (strcmp(out->invalid_reason, "-") != 0) {
            return qt_rep_err(err, err_size, "summary metric '%s' valid row must have reason=-", out->id);
        }
        out->invalid_reason[0] = '\0';
        if (!qt_rep_approx(out->delta, out->b_value - out->a_value)) {
            return qt_rep_err(err, err_size, "summary metric '%s' delta != b-a", out->id);
        }
    } else {
        if (strcmp(parts[5] + 2, "n/a") != 0 || strcmp(parts[6] + 2, "n/a") != 0 ||
            strcmp(parts[7] + 6, "n/a") != 0) {
            return qt_rep_err(err, err_size, "summary metric '%s' invalid row has numeric value", out->id);
        }
        if (out->invalid_reason[0] == '\0' || strcmp(out->invalid_reason, "-") == 0) {
            return qt_rep_err(err, err_size, "summary metric '%s' invalid row missing reason", out->id);
        }
    }
    return 0;
}

static int qt_report_parse_summary(qt_report *report, char *err, size_t err_size)
{
    qt_lines lines;
    size_t i;

    if (qt_lines_from_text(report->summary_text, &lines) != 0) {
        return qt_rep_err(err, err_size, "cannot split summary.txt lines");
    }
    for (i = 0u; i < lines.count; ++i) {
        const char *line = lines.items[i];
        char work[1024];
        char *colon;
        char *value;
        qt_report_metric metric;
        if (line[0] == '\0') {
            continue;
        }
        if (strncmp(line, "metric: ", 8) == 0) {
            if (qt_parse_summary_metric(line, &metric, err, err_size) != 0) {
                qt_lines_free(&lines);
                return -1;
            }
            if (report->summary.metric_count >= (size_t)QT_MAX_METRIC_ROWS) {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "too many summary metrics");
            }
            report->summary.metrics[report->summary.metric_count++] = metric;
            continue;
        }
        if (strlen(line) >= sizeof(work)) {
            qt_lines_free(&lines);
            return qt_rep_err(err, err_size, "summary line too long");
        }
        memcpy(work, line, strlen(line) + 1u);
        colon = strchr(work, ':');
        if (colon == NULL) {
            qt_lines_free(&lines);
            return qt_rep_err(err, err_size, "summary line missing ':'");
        }
        *colon = '\0';
        value = colon + 1;
        qt_trim(work);
        while (*value == ' ' || *value == '\t') {
            ++value;
        }
        qt_trim(value);
        if (strcmp(work, "metrics") == 0) {
            report->summary.has_metrics_section = 1;
        } else if (strcmp(work, "trace_schema") == 0) {
            qt_rep_copy(report->summary.trace_schema, sizeof(report->summary.trace_schema), value);
            report->summary.has_trace_schema = 1;
        } else if (strcmp(work, "module") == 0) {
            qt_rep_copy(report->summary.module, sizeof(report->summary.module), value);
            report->summary.has_module = 1;
        } else if (strcmp(work, "trace_id") == 0) {
            qt_rep_copy(report->summary.trace_id, sizeof(report->summary.trace_id), value);
            report->summary.has_trace_id = 1;
        } else if (strcmp(work, "source") == 0) {
            qt_rep_copy(report->summary.source, sizeof(report->summary.source), value);
            report->summary.has_source = 1;
        } else if (strcmp(work, "device") == 0) {
            qt_rep_copy(report->summary.device, sizeof(report->summary.device), value);
            report->summary.has_device = 1;
        } else if (strcmp(work, "scene") == 0) {
            qt_rep_copy(report->summary.scene, sizeof(report->summary.scene), value);
            report->summary.has_scene = 1;
        } else if (strcmp(work, "provenance") == 0) {
            qt_rep_copy(report->summary.provenance, sizeof(report->summary.provenance), value);
            report->summary.has_provenance = 1;
        } else if (strcmp(work, "log_format") == 0) {
            qt_rep_copy(report->summary.log_format, sizeof(report->summary.log_format), value);
            report->summary.has_log_format = 1;
        } else if (strcmp(work, "log_format_reason") == 0) {
            qt_rep_copy(report->summary.log_format_reason, sizeof(report->summary.log_format_reason), value);
            report->summary.has_log_format_reason = 1;
        } else if (strcmp(work, "controlled_ab") == 0) {
            qt_rep_copy(report->summary.controlled_ab, sizeof(report->summary.controlled_ab), value);
            report->summary.has_controlled_ab = 1;
        } else if (strcmp(work, "controlled_ab_reason") == 0) {
            qt_rep_copy(report->summary.controlled_ab_reason, sizeof(report->summary.controlled_ab_reason),
                        value);
            report->summary.has_controlled_ab_reason = 1;
        } else if (strcmp(work, "hardware_evidence") == 0) {
            qt_rep_copy(report->summary.hardware_evidence, sizeof(report->summary.hardware_evidence), value);
            report->summary.has_hardware_evidence = 1;
        } else if (strcmp(work, "hardware_evidence_reason") == 0) {
            qt_rep_copy(report->summary.hardware_evidence_reason,
                        sizeof(report->summary.hardware_evidence_reason), value);
            report->summary.has_hardware_evidence_reason = 1;
        } else if (strcmp(work, "side_effect") == 0) {
            qt_rep_copy(report->summary.side_effect, sizeof(report->summary.side_effect), value);
            report->summary.has_side_effect = 1;
        } else if (strcmp(work, "side_effect_note") == 0) {
            qt_rep_copy(report->summary.side_effect_note, sizeof(report->summary.side_effect_note), value);
            report->summary.has_side_effect_note = 1;
        } else if (strcmp(work, "verdict") == 0) {
            qt_rep_copy(report->summary.verdict, sizeof(report->summary.verdict), value);
            report->summary.has_verdict = 1;
        }
    }
    qt_lines_free(&lines);
    return 0;
}

static int qt_report_parse_csv(qt_report *report, char *err, size_t err_size)
{
    qt_lines lines;
    size_t i;

    if (qt_lines_from_text(report->csv_text, &lines) != 0) {
        return qt_rep_err(err, err_size, "cannot split metrics.csv lines");
    }
    if (lines.count == 0u) {
        qt_lines_free(&lines);
        return qt_rep_err(err, err_size, "metrics.csv empty");
    }
    if (strcmp(lines.items[0],
               "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason") != 0) {
        qt_lines_free(&lines);
        return qt_rep_err(err, err_size, "metrics.csv header mismatch");
    }
    report->csv_header_ok = 1;
    if (lines.count - 1u > (size_t)QT_MAX_METRIC_ROWS) {
        qt_lines_free(&lines);
        return qt_rep_err(err, err_size, "metrics.csv too many rows");
    }
    for (i = 1u; i < lines.count; ++i) {
        qt_csv_fields fields;
        qt_report_metric metric;
        size_t row = report->csv_row_count;
        if (qt_csv_parse_line(lines.items[i], &fields) != 0 || fields.count != 11u) {
            qt_lines_free(&lines);
            return qt_rep_err(err, err_size, "metrics.csv row %lu has wrong column count",
                              (unsigned long)i);
        }
        memset(&metric, 0, sizeof(metric));
        qt_rep_copy(report->csv_modules[row], sizeof(report->csv_modules[row]), fields.fields[0]);
        qt_rep_copy(metric.id, sizeof(metric.id), fields.fields[1]);
        qt_rep_copy(metric.label, sizeof(metric.label), fields.fields[2]);
        qt_rep_copy(metric.role, sizeof(metric.role), fields.fields[3]);
        qt_rep_copy(metric.direction, sizeof(metric.direction), fields.fields[4]);
        qt_rep_copy(metric.unit, sizeof(metric.unit), fields.fields[5]);
        if (strcmp(fields.fields[9], "true") == 0) {
            metric.valid = 1;
        } else if (strcmp(fields.fields[9], "false") == 0) {
            metric.valid = 0;
        } else {
            qt_lines_free(&lines);
            return qt_rep_err(err, err_size, "metrics.csv row %lu invalid valid token", (unsigned long)i);
        }
        qt_rep_copy(metric.invalid_reason, sizeof(metric.invalid_reason), fields.fields[10]);
        if (metric.valid) {
            if (!qt_parse_double_strict(fields.fields[6], &metric.a_value) ||
                !qt_parse_double_strict(fields.fields[7], &metric.b_value) ||
                !qt_parse_double_strict(fields.fields[8], &metric.delta)) {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "metrics.csv row %lu non-finite valid number",
                                  (unsigned long)i);
            }
            if (metric.invalid_reason[0] != '\0') {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "metrics.csv row %lu valid row has reason",
                                  (unsigned long)i);
            }
            if (!qt_rep_approx(metric.delta, metric.b_value - metric.a_value)) {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "metrics.csv row %lu delta != b-a", (unsigned long)i);
            }
        } else {
            if (fields.fields[6][0] != '\0' || fields.fields[7][0] != '\0' || fields.fields[8][0] != '\0') {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "metrics.csv row %lu invalid row has numbers",
                                  (unsigned long)i);
            }
            if (metric.invalid_reason[0] == '\0') {
                qt_lines_free(&lines);
                return qt_rep_err(err, err_size, "metrics.csv row %lu invalid row missing reason",
                                  (unsigned long)i);
            }
        }
        if (metric.id[0] == '\0' || metric.label[0] == '\0' || metric.unit[0] == '\0') {
            qt_lines_free(&lines);
            return qt_rep_err(err, err_size, "metrics.csv row %lu empty id/label/unit", (unsigned long)i);
        }
        report->csv_rows[row] = metric;
        report->csv_row_count = row + 1u;
    }
    report->csv_parse_ok = 1;
    qt_lines_free(&lines);
    return 0;
}

int qt_report_load(const char *report_dir, qt_report **out, char *err, size_t err_size)
{
    qt_report *report;
    char summary_path[QT_PATH_MAX];
    char csv_path[QT_PATH_MAX];

    if (out != NULL) {
        *out = NULL;
    }
    if (report_dir == NULL || out == NULL) {
        return -1;
    }
    report = (qt_report *)calloc(1u, sizeof(*report));
    if (report == NULL) {
        return qt_rep_err(err, err_size, "out of memory");
    }
    qt_rep_copy(report->report_dir, sizeof(report->report_dir), report_dir);
    if (qt_path_join(summary_path, sizeof(summary_path), report_dir, "summary.txt") != 0 ||
        qt_path_join(csv_path, sizeof(csv_path), report_dir, "metrics.csv") != 0) {
        free(report);
        return qt_rep_err(err, err_size, "report path too long");
    }
    if (!qt_file_exists(summary_path) || !qt_file_exists(csv_path)) {
        free(report);
        return qt_rep_err(err, err_size, "summary.txt or metrics.csv missing");
    }
    if (qt_read_text(summary_path, &report->summary_text, &report->summary_len, err, err_size) != 0 ||
        qt_read_text(csv_path, &report->csv_text, &report->csv_len, err, err_size) != 0) {
        qt_report_free(report);
        return -1;
    }
    report->summary_has_nul =
        memchr(report->summary_text, '\0', report->summary_len) != NULL &&
        (size_t)(strlen(report->summary_text)) != report->summary_len;
    report->summary_has_cr = memchr(report->summary_text, '\r', report->summary_len) != NULL;
    report->summary_has_bom = report->summary_len >= 3u &&
                              (unsigned char)report->summary_text[0] == 0xEFu &&
                              (unsigned char)report->summary_text[1] == 0xBBu &&
                              (unsigned char)report->summary_text[2] == 0xBFu;
    report->csv_has_nul = memchr(report->csv_text, '\0', report->csv_len) != NULL &&
                          (size_t)(strlen(report->csv_text)) != report->csv_len;
    report->csv_has_cr = memchr(report->csv_text, '\r', report->csv_len) != NULL;
    report->csv_has_bom = report->csv_len >= 3u && (unsigned char)report->csv_text[0] == 0xEFu &&
                          (unsigned char)report->csv_text[1] == 0xBBu &&
                          (unsigned char)report->csv_text[2] == 0xBFu;
    if (qt_report_parse_summary(report, err, err_size) != 0 ||
        qt_report_parse_csv(report, err, err_size) != 0) {
        qt_report_free(report);
        return -1;
    }
    *out = report;
    return 0;
}

void qt_report_free(qt_report *report)
{
    if (report == NULL) {
        return;
    }
    free(report->summary_text);
    free(report->csv_text);
    free(report);
}

static int qt_report_has_ppm(const char *report_dir)
{
    DIR *dir = opendir(report_dir);
    struct dirent *entry;
    int found = 0;

    if (dir == NULL) {
        return 0;
    }
    while ((entry = readdir(dir)) != NULL) {
        size_t len = strlen(entry->d_name);
        char path[QT_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qt_path_join(path, sizeof(path), report_dir, entry->d_name) != 0) {
            continue;
        }
        if (stat(path, &st) != 0) {
            continue;
        }
        if ((st.st_mode & S_IFDIR) != 0) {
            if (strcmp(entry->d_name, "crops") == 0) {
                found = 1;
                break;
            }
        } else if (len >= 4u && strcmp(entry->d_name + len - 4u, ".ppm") == 0) {
            found = 1;
            break;
        }
    }
    closedir(dir);
    return found;
}

int qt_report_validate_structure(const qt_report *report, const char *expected_token, char *err, size_t err_size)
{
    size_t i;

    if (report == NULL || expected_token == NULL) {
        return qt_rep_err(err, err_size, "null report/token");
    }
    if (report->summary_has_nul || report->csv_has_nul) {
        return qt_rep_err(err, err_size, "report contains NUL bytes");
    }
    if (report->summary_has_cr || report->csv_has_cr) {
        return qt_rep_err(err, err_size, "report must use LF newlines only");
    }
    if (report->summary_has_bom || report->csv_has_bom) {
        return qt_rep_err(err, err_size, "report must not contain UTF-8 BOM");
    }
    if (!report->summary.has_trace_schema || strcmp(report->summary.trace_schema, "1") != 0 ||
        !report->summary.has_module || !report->summary.has_trace_id || !report->summary.has_source ||
        !report->summary.has_device || !report->summary.has_scene || !report->summary.has_provenance ||
        !report->summary.has_log_format || !report->summary.has_log_format_reason ||
        !report->summary.has_controlled_ab || !report->summary.has_controlled_ab_reason ||
        !report->summary.has_hardware_evidence || !report->summary.has_hardware_evidence_reason ||
        !report->summary.has_side_effect || !report->summary.has_side_effect_note ||
        !report->summary.has_metrics_section) {
        return qt_rep_err(err, err_size, "summary.txt missing a required trace key");
    }
    if (report->summary.trace_id[0] == '\0' || report->summary.source[0] == '\0' ||
        report->summary.device[0] == '\0' || report->summary.scene[0] == '\0' ||
        report->summary.provenance[0] == '\0' || report->summary.log_format_reason[0] == '\0' ||
        report->summary.controlled_ab_reason[0] == '\0' ||
        report->summary.hardware_evidence_reason[0] == '\0') {
        return qt_rep_err(err, err_size, "summary.txt empty required metadata/reason");
    }
    if (strcmp(report->summary.log_format, "valid") != 0 &&
        strcmp(report->summary.log_format, "invalid") != 0 &&
        strcmp(report->summary.log_format, "unverified") != 0) {
        return qt_rep_err(err, err_size, "summary log_format invalid token '%s'", report->summary.log_format);
    }
    if (strcmp(report->summary.controlled_ab, "improved") != 0 &&
        strcmp(report->summary.controlled_ab, "no_significant_change") != 0 &&
        strcmp(report->summary.controlled_ab, "worse") != 0 &&
        strcmp(report->summary.controlled_ab, "unverified") != 0) {
        return qt_rep_err(err, err_size, "summary controlled_ab invalid token '%s'", report->summary.controlled_ab);
    }
    if (strcmp(report->summary.hardware_evidence, "confirmed") != 0 &&
        strcmp(report->summary.hardware_evidence, "not_confirmed") != 0 &&
        strcmp(report->summary.hardware_evidence, "contradicted") != 0 &&
        strcmp(report->summary.hardware_evidence, "unverified") != 0) {
        return qt_rep_err(err, err_size, "summary hardware_evidence invalid token '%s'",
                          report->summary.hardware_evidence);
    }
    if (strcmp(report->summary.side_effect, "unmeasured") != 0 &&
        strcmp(report->summary.side_effect, "clean") != 0 &&
        strcmp(report->summary.side_effect, "cost") != 0) {
        return qt_rep_err(err, err_size, "summary side_effect invalid token '%s'", report->summary.side_effect);
    }
    if (strcmp(report->summary.side_effect, "unmeasured") != 0 &&
        report->summary.side_effect_note[0] == '\0') {
        return qt_rep_err(err, err_size, "measured side_effect requires non-empty note");
    }
    if (report->summary.has_verdict && qt_str_contains(report->summary.verdict, "improved")) {
        return qt_rep_err(err, err_size, "summary collapses conclusions into verdict=improved");
    }
    if (!report->summary.has_log_format || strcmp(report->summary.log_format, "valid") != 0) {
        if (strcmp(report->summary.controlled_ab, "unverified") != 0 ||
            strcmp(report->summary.hardware_evidence, "unverified") != 0) {
            return qt_rep_err(err, err_size,
                              "log_format != valid requires controlled_ab=unverified and hardware_evidence=unverified");
        }
    }
    if (report->summary.metric_count == 0u && strcmp(report->summary.log_format, "valid") == 0) {
        return qt_rep_err(err, err_size, "summary.txt has no metric lines for log_format=valid");
    }
    for (i = 0u; i < report->summary.metric_count; ++i) {
        size_t j;
        const qt_report_metric *sm = &report->summary.metrics[i];
        for (j = i + 1u; j < report->summary.metric_count; ++j) {
            if (strcmp(sm->id, report->summary.metrics[j].id) == 0) {
                return qt_rep_err(err, err_size, "duplicate summary metric id '%s'", sm->id);
            }
        }
    }
    if (!report->csv_header_ok || !report->csv_parse_ok) {
        return qt_rep_err(err, err_size, "metrics.csv header/parse invalid");
    }
    if (report->csv_row_count != report->summary.metric_count) {
        return qt_rep_err(err, err_size, "metrics.csv row count %lu != summary metric count %lu",
                          (unsigned long)report->csv_row_count, (unsigned long)report->summary.metric_count);
    }
    for (i = 0u; i < report->summary.metric_count; ++i) {
        const qt_report_metric *sm = &report->summary.metrics[i];
        const qt_report_metric *cm = &report->csv_rows[i];
        if (strcmp(report->csv_modules[i], expected_token) != 0) {
            return qt_rep_err(err, err_size, "metrics.csv row %lu module '%s' != token '%s'",
                              (unsigned long)(i + 1u), report->csv_modules[i], expected_token);
        }
        if (strcmp(sm->id, cm->id) != 0 || strcmp(sm->label, cm->label) != 0 ||
            strcmp(sm->role, cm->role) != 0 || strcmp(sm->direction, cm->direction) != 0 ||
            strcmp(sm->unit, cm->unit) != 0 || sm->valid != cm->valid ||
            strcmp(sm->invalid_reason, cm->invalid_reason) != 0) {
            return qt_rep_err(err, err_size, "metrics.csv row %lu disagrees with summary metric '%s'",
                              (unsigned long)(i + 1u), sm->id);
        }
        if (sm->valid && (!qt_rep_approx(sm->a_value, cm->a_value) ||
                          !qt_rep_approx(sm->b_value, cm->b_value) ||
                          !qt_rep_approx(sm->delta, cm->delta))) {
            return qt_rep_err(err, err_size, "metrics.csv row %lu numeric values disagree with summary metric '%s'",
                              (unsigned long)(i + 1u), sm->id);
        }
    }
    if (qt_report_has_ppm(report->report_dir)) {
        return qt_rep_err(err, err_size, "trace report must not create crops/ or PPM files");
    }
    return 0;
}

int qt_report_validate_metadata(const qt_report *report, const qt_model *model, char *err, size_t err_size)
{
    if (report == NULL || model == NULL) {
        return qt_rep_err(err, err_size, "null report/model");
    }
    if (strcmp(report->summary.module, model->manifest.module_token) != 0 ||
        strcmp(report->summary.trace_id, model->manifest.trace_id) != 0 ||
        strcmp(report->summary.source, model->manifest.source) != 0 ||
        strcmp(report->summary.device, model->manifest.device) != 0 ||
        strcmp(report->summary.scene, model->manifest.scene) != 0 ||
        strcmp(report->summary.provenance, model->manifest.provenance) != 0) {
        return qt_rep_err(err, err_size, "summary metadata disagrees with manifest");
    }
    if (strcmp(model->manifest.provenance, "synthetic_selfcheck") == 0) {
        if (qt_str_contains(report->summary_text, "real device ISP output comparison") ||
            qt_str_contains(report->summary_text, "provenance: real_device")) {
            return qt_rep_err(err, err_size, "synthetic trace report claims real-device output comparison");
        }
    }
    return 0;
}

const qt_report_metric *qt_report_find_metric(const qt_report *report, const char *id)
{
    size_t i;
    if (report == NULL || id == NULL) {
        return NULL;
    }
    for (i = 0u; i < report->summary.metric_count; ++i) {
        if (strcmp(report->summary.metrics[i].id, id) == 0) {
            return &report->summary.metrics[i];
        }
    }
    return NULL;
}

const qt_report_metric *qt_report_find_csv_metric(const qt_report *report, const char *id)
{
    size_t i;
    if (report == NULL || id == NULL) {
        return NULL;
    }
    for (i = 0u; i < report->csv_row_count; ++i) {
        if (strcmp(report->csv_rows[i].id, id) == 0) {
            return &report->csv_rows[i];
        }
    }
    return NULL;
}

static int qt_metric_moves(const qt_report_metric *metric, qt_direction dir, int *out_cmp)
{
    double a;
    double b;
    double eps;
    if (metric == NULL || !metric->valid) {
        return 0;
    }
    a = metric->a_value;
    b = metric->b_value;
    eps = 1e-9 * (1.0 + qt_abs_d(a) + qt_abs_d(b));
    if (dir == QT_DIR_LOWER_IS_BETTER) {
        *out_cmp = b < a - eps ? 1 : (b > a + eps ? -1 : 0);
    } else if (dir == QT_DIR_HIGHER_IS_BETTER) {
        *out_cmp = b > a + eps ? 1 : (b < a - eps ? -1 : 0);
    } else {
        *out_cmp = 0;
    }
    return 1;
}

int qt_report_check_semantics(const qt_report *report, const qt_family_expect *family, const qt_facts *facts,
                              int strict_valid_metrics, int require_improvement, int require_nochange,
                              int require_worse, int require_sidefx_cost, int require_sidefx_clean, char *err,
                              size_t err_size)
{
    size_t i;
    int any_target_valid = 0;
    int any_improved = 0;
    int any_worse = 0;
    int any_failed_arithmetic = 0;

    if (report == NULL || family == NULL || facts == NULL) {
        return qt_rep_err(err, err_size, "null report/family/facts");
    }
    for (i = 0u; i < family->target_count; ++i) {
        const qt_metric_expect *mx = &family->targets[i];
        const qt_report_metric *sm = qt_report_find_metric(report, mx->id);
        const qt_report_metric *cm = qt_report_find_csv_metric(report, mx->id);
        int cmp = 0;
        if (sm == NULL || cm == NULL) {
            return qt_rep_err(err, err_size, "missing required target metric '%s'", mx->id);
        }
        if (strcmp(sm->role, "target") != 0 || strcmp(sm->unit, mx->unit) != 0) {
            return qt_rep_err(err, err_size, "target metric '%s' role/unit mismatch (got %s/%s want target/%s)",
                              mx->id, sm->role, sm->unit, mx->unit);
        }
        /* direction is a report metadata token (contract freezes id/role/unit;
         * capability/diagnostic flags may legitimately report 'none'). */
        if (strict_valid_metrics) {
            if (!sm->valid) {
                return qt_rep_err(err, err_size, "target metric '%s' should be valid (reason=%s)", mx->id,
                                  sm->invalid_reason);
            }
        } else if (!facts->target_values_ok[i] && sm->valid) {
            return qt_rep_err(err, err_size,
                              "target metric '%s' marked valid despite missing/non-finite input values",
                              mx->id);
        }
        if (sm->valid) {
            any_target_valid = 1;
            if (!qt_metric_moves(sm, mx->direction, &cmp)) {
                any_failed_arithmetic = 1;
            }
            if (cmp > 0) {
                ++any_improved;
            } else if (cmp < 0) {
                ++any_worse;
            }
            if (require_nochange) {
                double eps = 1e-6 * (1.0 + qt_abs_d(sm->a_value) + qt_abs_d(sm->b_value));
                if (qt_abs_d(sm->delta) > eps) {
                    return qt_rep_err(err, err_size,
                                      "target metric '%s' delta=%g not zero for nochange conclusion", mx->id,
                                      sm->delta);
                }
            }
        }
    }
    if (any_failed_arithmetic) {
        return qt_rep_err(err, err_size, "target metric movement arithmetic failed");
    }
    if (require_improvement) {
        if (!any_target_valid || any_improved == 0) {
            return qt_rep_err(err, err_size, "no valid target metric moves in improvement direction");
        }
        if (any_worse > 0) {
            return qt_rep_err(err, err_size, "a valid target metric worsens despite improved conclusion");
        }
    }
    if (require_nochange) {
        if (!any_target_valid) {
            return qt_rep_err(err, err_size, "no valid target metric for no_significant_change");
        }
    }
    if (require_worse) {
        if (!any_target_valid || any_worse == 0) {
            return qt_rep_err(err, err_size, "no valid target metric moves worse");
        }
        if (any_improved > 0) {
            return qt_rep_err(err, err_size, "a valid target metric improves despite worse conclusion");
        }
    }
    if (family->has_side_effect_metric) {
        const qt_metric_expect *mx = &family->side_effect;
        const qt_report_metric *sm = qt_report_find_metric(report, mx->id);
        const qt_report_metric *cm = qt_report_find_csv_metric(report, mx->id);
        const char *exp_dir = qt_direction_name(mx->direction);
        int cmp = 0;
        if (sm == NULL || cm == NULL) {
            return qt_rep_err(err, err_size, "missing required side_effect metric '%s'", mx->id);
        }
        if (strcmp(sm->role, "side_effect") != 0 || strcmp(sm->unit, mx->unit) != 0) {
            return qt_rep_err(err, err_size, "side_effect metric '%s' role/unit mismatch", mx->id);
        }
        if (strict_valid_metrics && !sm->valid) {
            return qt_rep_err(err, err_size, "side_effect metric '%s' should be valid (reason=%s)", mx->id,
                              sm->invalid_reason);
        }
        if (!facts->sidefx_values_ok && sm->valid) {
            return qt_rep_err(err, err_size,
                              "side_effect metric '%s' marked valid despite missing/non-finite input values",
                              mx->id);
        }
        if (sm->valid) {
            (void)qt_metric_moves(sm, mx->direction, &cmp);
            if (require_sidefx_cost) {
                if (cmp >= 0) {
                    return qt_rep_err(err, err_size,
                                      "side_effect metric '%s' does not show cost (a=%g b=%g dir=%s)", mx->id,
                                      sm->a_value, sm->b_value, exp_dir);
                }
            }
            if (require_sidefx_clean && cmp < 0) {
                return qt_rep_err(err, err_size,
                                  "side_effect metric '%s' shows cost despite clean side_effect", mx->id);
            }
        } else if (require_sidefx_cost || require_sidefx_clean) {
            return qt_rep_err(err, err_size, "side_effect metric '%s' invalid for measured side_effect", mx->id);
        }
    } else {
        for (i = 0u; i < report->summary.metric_count; ++i) {
            if (strcmp(report->summary.metrics[i].role, "side_effect") == 0) {
                return qt_rep_err(err, err_size, "DUMMY/capability-only family reported side_effect metric '%s'",
                                  report->summary.metrics[i].id);
            }
        }
    }
    return 0;
}

int qt_report_text_contains(const qt_report *report, const char *needle)
{
    if (report == NULL || needle == NULL || report->summary_text == NULL) {
        return 0;
    }
    return strstr(report->summary_text, needle) != NULL;
}
