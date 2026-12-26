#include "qa_trace_model.h"
#include "qa_trace_util.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void qt_copy_str(char *dst, size_t cap, const char *src)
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

static int qt_ini_get_into(const char *text, const char *section, const char *key, char *out, size_t cap)
{
    if (out != NULL && cap > 0u) {
        out[0] = '\0';
    }
    return qt_ini_get_value(text, section, key, out, cap);
}

static qt_tri qt_parse_tri(const char *s)
{
    if (s == NULL || s[0] == '\0') {
        return QT_TRI_INVALID;
    }
    if (strcmp(s, "yes") == 0) {
        return QT_TRI_YES;
    }
    if (strcmp(s, "no") == 0) {
        return QT_TRI_NO;
    }
    if (strcmp(s, "unknown") == 0) {
        return QT_TRI_UNKNOWN;
    }
    return QT_TRI_INVALID;
}

static int qt_split_csv_list(const char *text, char items[][64], size_t max_items, size_t *out_count)
{
    const char *p = text != NULL ? text : "";
    size_t count = 0u;

    *out_count = 0u;
    while (*p != '\0') {
        const char *comma = strchr(p, ',');
        size_t len = comma != NULL ? (size_t)(comma - p) : strlen(p);
        char item[128];
        if (len >= sizeof(item)) {
            return -1;
        }
        memcpy(item, p, len);
        item[len] = '\0';
        qt_trim(item);
        if (item[0] != '\0') {
            if (count >= max_items || strlen(item) >= 64u) {
                return -1;
            }
            memcpy(items[count], item, strlen(item) + 1u);
            ++count;
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    *out_count = count;
    return 0;
}

static int qt_find_manifest_event(const qt_model *model, const char *id, int *out_index)
{
    size_t i;
    for (i = 0u; i < model->manifest.event_count; ++i) {
        if (strcmp(model->manifest.events[i].id, id) == 0) {
            if (out_index != NULL) {
                *out_index = (int)i;
            }
            return 1;
        }
    }
    return 0;
}

static int qt_header_col_index(const qt_csv_model *csv, const char *name)
{
    size_t i;
    if (csv == NULL || !csv->header_parsed || name == NULL) {
        return -1;
    }
    for (i = 0u; i < csv->col_count; ++i) {
        if (strcmp(csv->header[i], name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int qt_model_load(const char *manifest_path, qt_model **out, char *err, size_t err_size)
{
    qt_model *model;
    qt_lines lines;
    char dir[QT_PATH_MAX];
    char section_names[64][QT_INI_NAME_MAX];
    size_t section_count = 0u;
    size_t i;

    if (out != NULL) {
        *out = NULL;
    }
    if (manifest_path == NULL || out == NULL) {
        return -1;
    }
    model = (qt_model *)calloc(1u, sizeof(*model));
    if (model == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "out of memory");
        }
        return -1;
    }
    qt_copy_str(model->manifest_path, sizeof(model->manifest_path), manifest_path);
    if (qt_read_text(manifest_path, &model->manifest_text, NULL, err, err_size) != 0) {
        free(model);
        return -1;
    }
    if (qt_ini_section_names(model->manifest_text, section_names, 64u, &section_count) != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot parse manifest section list");
        }
        qt_model_free(model);
        return -1;
    }
    for (i = 0u; i < section_count; ++i) {
        if (strcmp(section_names[i], "trace") == 0) {
            model->manifest.has_trace_section = 1;
        } else if (strcmp(section_names[i], "arm_a") == 0) {
            model->manifest.arm_exists[0] = 1;
        } else if (strcmp(section_names[i], "arm_b") == 0) {
            model->manifest.arm_exists[1] = 1;
        } else if (strcmp(section_names[i], "values") == 0) {
            model->manifest.has_values_section = 1;
        }
    }

    {
        char val[1024];
        const char *sec = "trace";
        if (qt_ini_get_into(model->manifest_text, sec, "trace_schema", val, sizeof(val)) > 0) {
            uint64_t parsed = 0u;
            model->manifest.has_trace_schema = 1;
            if (qt_parse_u64_strict(val, &parsed)) {
                model->manifest.trace_schema = parsed;
            }
        }
        (void)qt_ini_get_into(model->manifest_text, sec, "module", model->manifest.module_token,
                              sizeof(model->manifest.module_token));
        (void)qt_ini_get_into(model->manifest_text, sec, "trace_id", model->manifest.trace_id,
                              sizeof(model->manifest.trace_id));
        (void)qt_ini_get_into(model->manifest_text, sec, "source", model->manifest.source,
                              sizeof(model->manifest.source));
        (void)qt_ini_get_into(model->manifest_text, sec, "device", model->manifest.device,
                              sizeof(model->manifest.device));
        (void)qt_ini_get_into(model->manifest_text, sec, "scene", model->manifest.scene,
                              sizeof(model->manifest.scene));
        (void)qt_ini_get_into(model->manifest_text, sec, "provenance", model->manifest.provenance,
                              sizeof(model->manifest.provenance));
        (void)qt_ini_get_into(model->manifest_text, sec, "time_basis", model->manifest.time_basis,
                              sizeof(model->manifest.time_basis));
        char tol[64];
        if (qt_ini_get_into(model->manifest_text, sec, "sync_tolerance_ms", tol, sizeof(tol)) > 0) {
            uint64_t parsed = 0u;
            if (qt_parse_u64_strict(tol, &parsed)) {
                model->manifest.has_sync_tolerance = 1;
                model->manifest.sync_tolerance_ms = parsed;
            }
        }
        (void)qt_ini_get_into(model->manifest_text, sec, "frames_csv", model->manifest.frames_csv,
                              sizeof(model->manifest.frames_csv));
        (void)qt_ini_get_into(model->manifest_text, sec, "description", model->manifest.description,
                              sizeof(model->manifest.description));
    }

    {
        static const char *const arm_sections[2] = {"arm_a", "arm_b"};
        static const char *const arm_keys[5] = {"config_requested", "config_readback", "config_applied",
                                                "effective", "readback_ok"};
        int a;
        int k;
        for (a = 0; a < 2; ++a) {
            for (k = 0; k < 5; ++k) {
                (void)qt_ini_get_into(model->manifest_text, arm_sections[a], arm_keys[k],
                                      model->manifest.arm_cfg[a][k], sizeof(model->manifest.arm_cfg[a][k]));
            }
        }
    }

    for (i = 0u; i < section_count; ++i) {
        if (strncmp(section_names[i], "event.", 6u) == 0) {
            const char *id = section_names[i] + 6;
            char sec[QT_INI_NAME_MAX + 8u];
            char kind[64];
            char time_text[64];
            char arm[8];
            if (model->manifest.event_count >= QT_MAX_EVENTS) {
                if (err != NULL && err_size > 0u) {
                    (void)snprintf(err, err_size, "too many manifest events");
                }
                qt_model_free(model);
                return -1;
            }
            (void)snprintf(sec, sizeof(sec), "event.%s", id);
            qt_copy_str(model->manifest.events[model->manifest.event_count].id,
                        sizeof(model->manifest.events[0].id), id);
            (void)qt_ini_get_into(model->manifest_text, sec, "kind", kind, sizeof(kind));
            qt_copy_str(model->manifest.events[model->manifest.event_count].kind,
                        sizeof(model->manifest.events[0].kind), kind);
            (void)qt_ini_get_into(model->manifest_text, sec, "arm", arm, sizeof(arm));
            qt_copy_str(model->manifest.events[model->manifest.event_count].arm,
                        sizeof(model->manifest.events[0].arm), arm);
            if (qt_ini_get_into(model->manifest_text, sec, "time_ms", time_text, sizeof(time_text)) > 0) {
                double parsed = 0.0;
                model->manifest.events[model->manifest.event_count].has_time = 1;
                if (qt_parse_double_strict(time_text, &parsed)) {
                    model->manifest.events[model->manifest.event_count].time_valid = 1;
                    model->manifest.events[model->manifest.event_count].time_ms = parsed;
                }
            }
            ++model->manifest.event_count;
        } else if (strncmp(section_names[i], "reference.", 10u) == 0) {
            const char *name = section_names[i] + 10;
            char sec[QT_INI_NAME_MAX + 12u];
            char temp[1024];
            if (model->manifest.ref_count >= QT_MAX_REFS) {
                if (err != NULL && err_size > 0u) {
                    (void)snprintf(err, err_size, "too many manifest references");
                }
                qt_model_free(model);
                return -1;
            }
            (void)snprintf(sec, sizeof(sec), "reference.%s", name);
            {
                size_t ri = model->manifest.ref_count;
                qt_copy_str(model->manifest.refs[ri].name, sizeof(model->manifest.refs[ri].name), name);
                (void)qt_ini_get_into(model->manifest_text, sec, "kind", temp, sizeof(temp));
                qt_copy_str(model->manifest.refs[ri].kind, sizeof(model->manifest.refs[ri].kind), temp);
                (void)qt_ini_get_into(model->manifest_text, sec, "present", temp, sizeof(temp));
                model->manifest.refs[ri].present = qt_parse_tri(temp);
                (void)qt_ini_get_into(model->manifest_text, sec, "valid", temp, sizeof(temp));
                model->manifest.refs[ri].valid = qt_parse_tri(temp);
                (void)qt_ini_get_into(model->manifest_text, sec, "independent", temp, sizeof(temp));
                model->manifest.refs[ri].independent = qt_parse_tri(temp);
                (void)qt_ini_get_into(model->manifest_text, sec, "source", temp, sizeof(temp));
                qt_copy_str(model->manifest.refs[ri].source, sizeof(model->manifest.refs[ri].source), temp);
                if (qt_ini_get_into(model->manifest_text, sec, "value", temp, sizeof(temp)) > 0 &&
                    temp[0] != '\0') {
                    double parsed = 0.0;
                    model->manifest.refs[ri].has_value = 1;
                    model->manifest.refs[ri].value_valid = qt_parse_double_strict(temp, &parsed);
                    model->manifest.refs[ri].value = parsed;
                }
                (void)qt_ini_get_into(model->manifest_text, sec, "expected", temp, sizeof(temp));
                qt_copy_str(model->manifest.refs[ri].expected, sizeof(model->manifest.refs[ri].expected), temp);
                (void)qt_ini_get_into(model->manifest_text, sec, "unit", temp, sizeof(temp));
                qt_copy_str(model->manifest.refs[ri].unit, sizeof(model->manifest.refs[ri].unit), temp);
                if (qt_ini_get_into(model->manifest_text, sec, "time_ms", temp, sizeof(temp)) > 0 &&
                    temp[0] != '\0') {
                    double parsed = 0.0;
                    model->manifest.refs[ri].has_time = 1;
                    model->manifest.refs[ri].time_valid = qt_parse_double_strict(temp, &parsed);
                    model->manifest.refs[ri].time_ms = parsed;
                }
                (void)qt_ini_get_into(model->manifest_text, sec, "missing_reason", temp, sizeof(temp));
                qt_copy_str(model->manifest.refs[ri].missing_reason,
                            sizeof(model->manifest.refs[ri].missing_reason), temp);
                ++model->manifest.ref_count;
            }
        }
    }

    if (model->manifest.has_values_section) {
        char cols[1024];
        char units[1024];
        char col_items[QT_MAX_VALUES][64];
        char unit_items[QT_MAX_VALUES][64];
        size_t col_count = 0u;
        size_t unit_count = 0u;
        (void)qt_ini_get_into(model->manifest_text, "values", "columns", cols, sizeof(cols));
        (void)qt_ini_get_into(model->manifest_text, "values", "units", units, sizeof(units));
        if (qt_split_csv_list(cols, col_items, QT_MAX_VALUES, &col_count) != 0 ||
            qt_split_csv_list(units, unit_items, QT_MAX_VALUES, &unit_count) != 0) {
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "cannot parse [values] columns/units");
            }
            qt_model_free(model);
            return -1;
        }
        model->manifest.value_count = col_count;
        model->manifest.value_unit_count = unit_count;
        for (i = 0u; i < col_count; ++i) {
            qt_copy_str(model->manifest.values[i].name, sizeof(model->manifest.values[i].name), col_items[i]);
            if (i < unit_count) {
                qt_copy_str(model->manifest.values[i].unit, sizeof(model->manifest.values[i].unit),
                            unit_items[i]);
            } else {
                model->manifest.values[i].unit[0] = '\0';
            }
        }
    }

    if (model->manifest.frames_csv[0] != '\0' && qt_path_is_safe_relative(model->manifest.frames_csv)) {
        if (qt_dirname(manifest_path, dir, sizeof(dir)) != 0 ||
            qt_path_join(model->csv_path, sizeof(model->csv_path), dir, model->manifest.frames_csv) != 0) {
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "cannot resolve frames_csv path");
            }
            qt_model_free(model);
            return -1;
        }
    } else {
        model->csv_path[0] = '\0';
    }
    if (model->csv_path[0] != '\0' && qt_file_exists(model->csv_path)) {
        if (qt_read_text(model->csv_path, &model->csv_text, NULL, err, err_size) != 0) {
            qt_model_free(model);
            return -1;
        }
    }

    if (model->csv_text != NULL) {
        size_t line_count = 0u;
        if (qt_lines_from_text(model->csv_text, &lines) != 0) {
            qt_model_free(model);
            return -1;
        }
        line_count = lines.count;
        if (line_count > 0u) {
            qt_csv_fields header;
            if (qt_csv_parse_line(lines.items[0], &header) == 0) {
                model->csv.header_parsed = 1;
                model->csv.col_count = header.count > QT_MAX_COLUMNS ? QT_MAX_COLUMNS : header.count;
                for (i = 0u; i < model->csv.col_count; ++i) {
                    qt_copy_str(model->csv.header[i], sizeof(model->csv.header[i]), header.fields[i]);
                }
            }
            if (line_count > 1u) {
                size_t row_total = line_count - 1u;
                size_t r;
                if (row_total > QT_MAX_ROWS) {
                    row_total = QT_MAX_ROWS;
                }
                model->csv.rows = (qt_frame *)calloc(row_total, sizeof(qt_frame));
                if (model->csv.rows == NULL) {
                    qt_lines_free(&lines);
                    qt_model_free(model);
                    return -1;
                }
                model->csv.row_count = row_total;
                for (r = 0u; r < row_total; ++r) {
                    qt_frame *fr = &model->csv.rows[r];
                    qt_csv_fields fields;
                    size_t v;
                    if (qt_csv_parse_line(lines.items[r + 1u], &fields) != 0) {
                        fr->parse_ok = 0;
                        continue;
                    }
                    fr->parse_ok = 1;
                    fr->field_count = fields.count;
#define QT_COPY_COL(idx_, dst_)                                                                        \
    do {                                                                                               \
        if ((idx_) < fields.count) {                                                                   \
            qt_copy_str((dst_), sizeof(dst_), fields.fields[(idx_)]);                                  \
        }                                                                                              \
    } while (0)
                    QT_COPY_COL(0u, fr->trace_schema);
                    QT_COPY_COL(1u, fr->frame_index_text);
                    QT_COPY_COL(2u, fr->time_ms_text);
                    QT_COPY_COL(3u, fr->arm);
                    QT_COPY_COL(4u, fr->source);
                    QT_COPY_COL(5u, fr->device);
                    QT_COPY_COL(6u, fr->scene);
                    QT_COPY_COL(7u, fr->config_requested);
                    QT_COPY_COL(8u, fr->config_readback);
                    QT_COPY_COL(9u, fr->config_applied);
                    QT_COPY_COL(10u, fr->effective);
                    QT_COPY_COL(11u, fr->readback_ok);
                    QT_COPY_COL(12u, fr->stable);
                    QT_COPY_COL(13u, fr->event_id);
                    QT_COPY_COL(14u, fr->event_kind);
                    QT_COPY_COL(15u, fr->event_time_ms_text);
                    QT_COPY_COL(16u, fr->perturbation);
                    QT_COPY_COL(17u, fr->reference_present);
                    QT_COPY_COL(18u, fr->reference_valid);
                    QT_COPY_COL(19u, fr->reference_independent);
                    QT_COPY_COL(20u, fr->reference_missing);
                    QT_COPY_COL(21u, fr->missing_fields);
#undef QT_COPY_COL
                    fr->frame_index_ok = qt_parse_u64_strict(fr->frame_index_text, &fr->frame_index);
                    fr->time_ok = qt_parse_double_strict(fr->time_ms_text, &fr->time_ms);
                    fr->event_time_ok = qt_parse_double_strict(fr->event_time_ms_text, &fr->event_time_ms);
                    for (v = 0u; v < model->manifest.value_count && v < (size_t)QT_MAX_VALUES; ++v) {
                        int col = qt_header_col_index(&model->csv, model->manifest.values[v].name);
                        if (col >= 0 && (size_t)col < fields.count) {
                            const char *cell = fields.fields[col];
                            if (cell[0] == '\0') {
                                fr->value_valid[v] = 0;
                                fr->value_bad[v] = 0;
                            } else {
                                double parsed = 0.0;
                                if (qt_parse_double_strict(cell, &parsed)) {
                                    fr->value_valid[v] = 1;
                                    fr->value_bad[v] = 0;
                                    fr->values[v] = parsed;
                                } else {
                                    fr->value_valid[v] = 0;
                                    fr->value_bad[v] = 1;
                                }
                            }
                        }
                    }
                }
            }
        }
        qt_lines_free(&lines);
    }
    *out = model;
    return 0;
}

void qt_model_free(qt_model *model)
{
    if (model == NULL) {
        return;
    }
    free(model->manifest_text);
    free(model->csv_text);
    free(model->csv.rows);
    free(model);
}

int qt_model_find_value_column(const qt_model *model, const char *id, int *manifest_index, int *csv_index,
                               char *unit_out, size_t unit_out_size)
{
    int mi = -1;
    int ci = -1;
    size_t i;

    if (manifest_index != NULL) {
        *manifest_index = -1;
    }
    if (csv_index != NULL) {
        *csv_index = -1;
    }
    if (unit_out != NULL && unit_out_size > 0u) {
        unit_out[0] = '\0';
    }
    if (model == NULL || id == NULL || id[0] == '\0') {
        return 0;
    }
    for (i = 0u; i < model->manifest.value_count && i < (size_t)QT_MAX_VALUES; ++i) {
        if (strcmp(model->manifest.values[i].name, id) == 0) {
            mi = (int)i;
            if (unit_out != NULL && unit_out_size > 0u) {
                qt_copy_str(unit_out, unit_out_size, model->manifest.values[i].unit);
            }
            break;
        }
    }
    ci = qt_header_col_index(&model->csv, id);
    if (manifest_index != NULL) {
        *manifest_index = mi;
    }
    if (csv_index != NULL) {
        *csv_index = ci;
    }
    return mi >= 0 && ci >= 0;
}

static int qt_safe_column_name(const char *name)
{
    static const char *const core[] = {
        "trace_schema", "frame_index", "time_ms", "arm", "source", "device", "scene",
        "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
        "stable", "event_id", "event_kind", "event_time_ms", "perturbation", "reference_present",
        "reference_valid", "reference_independent", "reference_missing", "missing_fields"};
    const char *p;
    size_t i;

    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    if (!(isalpha((unsigned char)name[0]) || name[0] == '_')) {
        return 0;
    }
    for (p = name; *p != '\0'; ++p) {
        if (!(isalnum((unsigned char)*p) || *p == '_')) {
            return 0;
        }
    }
    for (i = 0u; i < sizeof(core) / sizeof(core[0]); ++i) {
        if (strcmp(name, core[i]) == 0) {
            return 0;
        }
    }
    return 1;
}

static int qt_log_fail(char *reason, size_t reason_size, const char *fmt, ...)
{
    va_list args;
    if (reason != NULL && reason_size > 0u) {
        va_start(args, fmt);
        (void)vsnprintf(reason, reason_size, fmt, args);
        va_end(args);
    }
    return 0;
}

static int qt_config_compatible(const char *a, const char *b)
{
    if (a == NULL || b == NULL || a[0] == '\0' || b[0] == '\0') {
        return 1;
    }
    if (strcmp(a, b) == 0) {
        return 1;
    }
    if (strstr(a, b) != NULL || strstr(b, a) != NULL) {
        return 1;
    }
    return 0;
}

static int qt_config_conflict(const char *a, const char *b)
{
    if (a == NULL || b == NULL || a[0] == '\0' || b[0] == '\0') {
        return 0;
    }
    if (strcmp(a, b) == 0) {
        return 0;
    }
    if (strstr(a, b) != NULL || strstr(b, a) != NULL) {
        return 0;
    }
    return 1;
}

int qt_model_log_format(const qt_model *model, char *reason, size_t reason_size)
{
    static const char *const core_header[22] = {
        "trace_schema", "frame_index", "time_ms", "arm", "source", "device", "scene",
        "config_requested", "config_readback", "config_applied", "effective", "readback_ok",
        "stable", "event_id", "event_kind", "event_time_ms", "perturbation", "reference_present",
        "reference_valid", "reference_independent", "reference_missing", "missing_fields"};
    static const char *const event_kinds[] = {"perturbation", "stimulus", "restore",
                                              "settle", "capability", "query", "reference"};
    static const char *const event_arms[] = {"A", "B", "both", "none"};
    const qt_manifest *m;
    size_t i;
    size_t j;
    double prev_time = 0.0;
    int have_prev_time = 0;

    if (reason != NULL && reason_size > 0u) {
        reason[0] = '\0';
    }
    if (model == NULL) {
        return qt_log_fail(reason, reason_size, "null model");
    }
    m = &model->manifest;
    if (!m->has_trace_section) {
        return qt_log_fail(reason, reason_size, "missing [trace] section");
    }
    if (!m->has_trace_schema || m->trace_schema != 1u) {
        return qt_log_fail(reason, reason_size, "trace_schema must be 1");
    }
    {
        isp_eval_trace_module parsed = ISP_EVAL_TRACE_MODULE_UNKNOWN;
        if (!isp_eval_trace_module_from_name(m->module_token, &parsed)) {
            return qt_log_fail(reason, reason_size, "unknown trace module '%s'", m->module_token);
        }
    }
    if (m->trace_id[0] == '\0' || m->source[0] == '\0' || m->device[0] == '\0' || m->scene[0] == '\0' ||
        m->provenance[0] == '\0') {
        return qt_log_fail(reason, reason_size, "empty required trace metadata");
    }
    if (strcmp(m->time_basis, "relative_ms") != 0) {
        return qt_log_fail(reason, reason_size, "time_basis must be relative_ms");
    }
    if (!m->has_sync_tolerance) {
        return qt_log_fail(reason, reason_size, "sync_tolerance_ms missing or non-u32");
    }
    if (!qt_path_is_safe_relative(m->frames_csv)) {
        return qt_log_fail(reason, reason_size, "frames_csv must be a safe relative path");
    }
    for (i = 0u; i < 2u; ++i) {
        const char *eff;
        const char *rb;
        if (!m->arm_exists[i]) {
            return qt_log_fail(reason, reason_size, "missing [arm_%c] section", i == 0u ? 'a' : 'b');
        }
        if (m->arm_cfg[i][0][0] == '\0' || m->arm_cfg[i][1][0] == '\0' || m->arm_cfg[i][2][0] == '\0') {
            return qt_log_fail(reason, reason_size, "arm_%c missing config field", i == 0u ? 'a' : 'b');
        }
        eff = m->arm_cfg[i][3];
        rb = m->arm_cfg[i][4];
        if (qt_parse_tri(eff) == QT_TRI_INVALID || qt_parse_tri(rb) == QT_TRI_INVALID) {
            return qt_log_fail(reason, reason_size, "arm_%c effective/readback_ok invalid", i == 0u ? 'a' : 'b');
        }
    }
    if (m->event_count == 0u) {
        return qt_log_fail(reason, reason_size, "at least one [event.<id>] is required");
    }
    for (i = 0u; i < m->event_count; ++i) {
        const char *kind = m->events[i].kind;
        int kind_ok = 0;
        int arm_ok = 0;
        if (m->events[i].id[0] == '\0') {
            return qt_log_fail(reason, reason_size, "empty event id");
        }
        for (j = 0u; j < sizeof(event_kinds) / sizeof(event_kinds[0]); ++j) {
            if (strcmp(kind, event_kinds[j]) == 0) {
                kind_ok = 1;
            }
        }
        for (j = 0u; j < sizeof(event_arms) / sizeof(event_arms[0]); ++j) {
            if (strcmp(m->events[i].arm, event_arms[j]) == 0) {
                arm_ok = 1;
            }
        }
        if (!kind_ok) {
            return qt_log_fail(reason, reason_size, "event.%s invalid kind", m->events[i].id);
        }
        if (!m->events[i].has_time || !m->events[i].time_valid) {
            return qt_log_fail(reason, reason_size, "event.%s invalid time_ms", m->events[i].id);
        }
        if (!arm_ok) {
            return qt_log_fail(reason, reason_size, "event.%s invalid arm", m->events[i].id);
        }
        for (j = i + 1u; j < m->event_count; ++j) {
            if (strcmp(m->events[i].id, m->events[j].id) == 0) {
                return qt_log_fail(reason, reason_size, "duplicate event id");
            }
        }
    }
    for (i = 0u; i < m->ref_count; ++i) {
        const char *name = m->refs[i].name;
        if (name[0] == '\0' || m->refs[i].kind[0] == '\0' || m->refs[i].source[0] == '\0') {
            return qt_log_fail(reason, reason_size, "reference.%s missing required field", name);
        }
        if (m->refs[i].present != QT_TRI_YES && m->refs[i].present != QT_TRI_NO) {
            return qt_log_fail(reason, reason_size, "reference.%s present must be yes|no", name);
        }
        if (m->refs[i].valid == QT_TRI_INVALID || m->refs[i].independent == QT_TRI_INVALID) {
            return qt_log_fail(reason, reason_size, "reference.%s invalid tri-state", name);
        }
        if (m->refs[i].has_value && !m->refs[i].value_valid) {
            return qt_log_fail(reason, reason_size, "reference.%s non-finite value", name);
        }
        if (m->refs[i].has_value && m->refs[i].unit[0] == '\0') {
            return qt_log_fail(reason, reason_size, "reference.%s missing unit", name);
        }
        if (m->refs[i].has_time && !m->refs[i].time_valid) {
            return qt_log_fail(reason, reason_size, "reference.%s non-finite time_ms", name);
        }
        if ((m->refs[i].present != QT_TRI_YES || m->refs[i].valid != QT_TRI_YES) &&
            m->refs[i].missing_reason[0] == '\0') {
            return qt_log_fail(reason, reason_size, "reference.%s missing_reason required", name);
        }
        for (j = i + 1u; j < m->ref_count; ++j) {
            if (strcmp(m->refs[i].name, m->refs[j].name) == 0) {
                return qt_log_fail(reason, reason_size, "duplicate reference name");
            }
        }
    }
    if (m->has_values_section) {
        if (m->value_count == 0u) {
            return qt_log_fail(reason, reason_size, "empty [values] columns");
        }
        if (m->value_unit_count != m->value_count) {
            return qt_log_fail(reason, reason_size, "[values] units count mismatch");
        }
        for (i = 0u; i < m->value_count; ++i) {
            if (!qt_safe_column_name(m->values[i].name)) {
                return qt_log_fail(reason, reason_size, "unsafe/duplicate value column '%s'",
                                   m->values[i].name);
            }
            if (m->values[i].unit[0] == '\0') {
                return qt_log_fail(reason, reason_size, "empty value unit for '%s'", m->values[i].name);
            }
            for (j = i + 1u; j < m->value_count; ++j) {
                if (strcmp(m->values[i].name, m->values[j].name) == 0) {
                    return qt_log_fail(reason, reason_size, "duplicate value column '%s'", m->values[i].name);
                }
            }
        }
    }
    if (!model->csv.header_parsed) {
        return qt_log_fail(reason, reason_size, "CSV header unparsable");
    }
    if (model->csv.col_count != 22u + m->value_count) {
        return qt_log_fail(reason, reason_size, "CSV column count %lu != expected %lu",
                           (unsigned long)model->csv.col_count, (unsigned long)(22u + m->value_count));
    }
    for (i = 0u; i < 22u; ++i) {
        if (strcmp(model->csv.header[i], core_header[i]) != 0) {
            return qt_log_fail(reason, reason_size, "CSV core header column %lu mismatch", (unsigned long)i);
        }
    }
    for (i = 0u; i < m->value_count; ++i) {
        if (strcmp(model->csv.header[22u + i], m->values[i].name) != 0) {
            return qt_log_fail(reason, reason_size, "CSV value column %lu mismatch", (unsigned long)i);
        }
    }
    if (model->csv.row_count == 0u) {
        return qt_log_fail(reason, reason_size, "CSV has no frame rows");
    }
    for (i = 0u; i < model->csv.row_count; ++i) {
        const qt_frame *fr = &model->csv.rows[i];
        int arm_index;
        const char *cfg_fields_row[3];
        const char *cfg_fields_man[3];
        int k;
        if (!fr->parse_ok) {
            return qt_log_fail(reason, reason_size, "row %lu unparsable", (unsigned long)(i + 2u));
        }
        if (fr->field_count != model->csv.col_count) {
            return qt_log_fail(reason, reason_size, "row %lu has %lu fields expected %lu",
                               (unsigned long)(i + 2u), (unsigned long)fr->field_count,
                               (unsigned long)model->csv.col_count);
        }
        {
            uint64_t schema = 0u;
            if (!qt_parse_u64_strict(fr->trace_schema, &schema) || schema != 1u) {
                return qt_log_fail(reason, reason_size, "row %lu trace_schema != 1", (unsigned long)(i + 2u));
            }
        }
        if (!fr->frame_index_ok) {
            return qt_log_fail(reason, reason_size, "row %lu invalid frame_index", (unsigned long)(i + 2u));
        }
        if (!fr->time_ok) {
            return qt_log_fail(reason, reason_size, "row %lu invalid/non-finite time_ms", (unsigned long)(i + 2u));
        }
        if (strcmp(fr->arm, "A") == 0) {
            arm_index = 0;
        } else if (strcmp(fr->arm, "B") == 0) {
            arm_index = 1;
        } else {
            return qt_log_fail(reason, reason_size, "row %lu arm must be A|B", (unsigned long)(i + 2u));
        }
        if (strcmp(fr->source, m->source) != 0 || strcmp(fr->device, m->device) != 0 ||
            strcmp(fr->scene, m->scene) != 0) {
            return qt_log_fail(reason, reason_size, "row %lu source/device/scene mismatch", (unsigned long)(i + 2u));
        }
        if (fr->config_requested[0] == '\0' || fr->config_readback[0] == '\0' ||
            fr->config_applied[0] == '\0') {
            return qt_log_fail(reason, reason_size, "row %lu empty config field", (unsigned long)(i + 2u));
        }
        cfg_fields_row[0] = fr->config_requested;
        cfg_fields_row[1] = fr->config_readback;
        cfg_fields_row[2] = fr->config_applied;
        cfg_fields_man[0] = m->arm_cfg[arm_index][0];
        cfg_fields_man[1] = m->arm_cfg[arm_index][1];
        cfg_fields_man[2] = m->arm_cfg[arm_index][2];
        for (k = 0; k < 3; ++k) {
            if (!qt_config_compatible(cfg_fields_man[k], cfg_fields_row[k])) {
                return qt_log_fail(reason, reason_size, "row %lu config conflicts with arm metadata",
                                   (unsigned long)(i + 2u));
            }
        }
        if (qt_parse_tri(fr->effective) == QT_TRI_INVALID || qt_parse_tri(fr->readback_ok) == QT_TRI_INVALID ||
            qt_parse_tri(fr->stable) == QT_TRI_INVALID || qt_parse_tri(fr->perturbation) == QT_TRI_INVALID ||
            qt_parse_tri(fr->reference_present) == QT_TRI_INVALID ||
            qt_parse_tri(fr->reference_valid) == QT_TRI_INVALID ||
            qt_parse_tri(fr->reference_independent) == QT_TRI_INVALID) {
            return qt_log_fail(reason, reason_size, "row %lu invalid tri-state token", (unsigned long)(i + 2u));
        }
        if (fr->event_id[0] != '\0' || fr->event_kind[0] != '\0' || fr->event_time_ms_text[0] != '\0') {
            int ev_idx = -1;
            if (fr->event_id[0] == '\0') {
                return qt_log_fail(reason, reason_size, "row %lu event_kind/time without event_id",
                                   (unsigned long)(i + 2u));
            }
            if (!qt_find_manifest_event(model, fr->event_id, &ev_idx)) {
                return qt_log_fail(reason, reason_size, "row %lu unknown event_id '%s'",
                                   (unsigned long)(i + 2u), fr->event_id);
            }
            if (fr->event_kind[0] != '\0' && strcmp(fr->event_kind, m->events[ev_idx].kind) != 0) {
                return qt_log_fail(reason, reason_size, "row %lu event_kind mismatch", (unsigned long)(i + 2u));
            }
            if (fr->event_time_ms_text[0] != '\0') {
                if (!fr->event_time_ok || qt_abs_d(fr->event_time_ms - m->events[ev_idx].time_ms) > 1e-6) {
                    return qt_log_fail(reason, reason_size, "row %lu event_time_ms mismatch",
                                       (unsigned long)(i + 2u));
                }
            }
        }
        if (have_prev_time && fr->time_ms < prev_time) {
            return qt_log_fail(reason, reason_size, "row %lu time_ms out of order", (unsigned long)(i + 2u));
        }
        prev_time = fr->time_ms;
        have_prev_time = 1;
        for (j = 0u; j < i; ++j) {
            if (strcmp(model->csv.rows[j].arm, fr->arm) == 0 &&
                model->csv.rows[j].frame_index_ok && fr->frame_index_ok &&
                model->csv.rows[j].frame_index == fr->frame_index) {
                return qt_log_fail(reason, reason_size, "duplicate (arm,frame_index) at row %lu",
                                   (unsigned long)(i + 2u));
            }
        }
    }
    if (reason != NULL && reason_size > 0u) {
        (void)snprintf(reason, reason_size, "ok");
    }
    return 1;
}

static void qt_facts_reason(char *dst, size_t cap, const char *text)
{
    qt_copy_str(dst, cap, text);
}

static int qt_compare_improvement(double a, double b, qt_direction dir)
{
    double eps = 1e-9 * (1.0 + qt_abs_d(a) + qt_abs_d(b));
    if (dir == QT_DIR_LOWER_IS_BETTER) {
        if (b < a - eps) {
            return 1;
        }
        if (b > a + eps) {
            return -1;
        }
        return 0;
    }
    if (dir == QT_DIR_HIGHER_IS_BETTER) {
        if (b > a + eps) {
            return 1;
        }
        if (b < a - eps) {
            return -1;
        }
        return 0;
    }
    return 0;
}

static int qt_required_columns(const qt_model *model, const qt_family_expect *family, char *reason,
                               size_t reason_size)
{
    size_t i;
    size_t input_count = 0u;
    const qt_input_column *inputs = qt_family_input_columns(family, &input_count);
    if (inputs != NULL && input_count > 0u) {
        for (i = 0u; i < input_count; ++i) {
            int mi = -1;
            int ci = -1;
            char unit[64];
            if (!qt_model_find_value_column(model, inputs[i].name, &mi, &ci, unit, sizeof(unit))) {
                if (reason != NULL && reason_size > 0u) {
                    (void)snprintf(reason, reason_size, "missing_value_column:%s", inputs[i].name);
                }
                return 0;
            }
            if (strcmp(unit, inputs[i].unit) != 0) {
                if (reason != NULL && reason_size > 0u) {
                    (void)snprintf(reason, reason_size, "unit_mismatch:%s:%s!=%s", inputs[i].name, unit,
                                   inputs[i].unit);
                }
                return 0;
            }
        }
        if (reason != NULL && reason_size > 0u) {
            (void)snprintf(reason, reason_size, "ok");
        }
        return 1;
    }
    for (i = 0u; i < family->target_count; ++i) {
        const qt_metric_expect *mx = &family->targets[i];
        int mi = -1;
        int ci = -1;
        char unit[64];
        if (!qt_model_find_value_column(model, mx->id, &mi, &ci, unit, sizeof(unit))) {
            if (reason != NULL && reason_size > 0u) {
                (void)snprintf(reason, reason_size, "missing_value_column:%s", mx->id);
            }
            return 0;
        }
        if (strcmp(unit, mx->unit) != 0) {
            if (reason != NULL && reason_size > 0u) {
                (void)snprintf(reason, reason_size, "unit_mismatch:%s:%s!=%s", mx->id, unit, mx->unit);
            }
            return 0;
        }
    }
    if (family->has_side_effect_metric) {
        const qt_metric_expect *mx = &family->side_effect;
        int mi = -1;
        int ci = -1;
        char unit[64];
        if (!qt_model_find_value_column(model, mx->id, &mi, &ci, unit, sizeof(unit))) {
            if (reason != NULL && reason_size > 0u) {
                (void)snprintf(reason, reason_size, "missing_value_column:%s", mx->id);
            }
            return 0;
        }
        if (strcmp(unit, mx->unit) != 0) {
            if (reason != NULL && reason_size > 0u) {
                (void)snprintf(reason, reason_size, "unit_mismatch:%s:%s!=%s", mx->id, unit, mx->unit);
            }
            return 0;
        }
    }
    if (reason != NULL && reason_size > 0u) {
        (void)snprintf(reason, reason_size, "ok");
    }
    return 1;
}

static int qt_refs_check(const qt_model *model, const qt_family_expect *family, qt_facts *facts)
{
    const char *suffix;
    const char *dot;
    size_t i;
    int found = 0;

    facts->refs_ok = 1;
    facts->row_ref_ok = 1;
    facts->refs_reason[0] = '\0';
    if (family->required_reference == NULL) {
        qt_facts_reason(facts->refs_reason, sizeof(facts->refs_reason), "no_required_reference");
        return 1;
    }
    dot = strchr(family->required_reference, '.');
    suffix = dot != NULL ? dot + 1 : family->required_reference;
    for (i = 0u; i < model->manifest.ref_count; ++i) {
        const qt_ref_def *ref = &model->manifest.refs[i];
        if (strcmp(ref->name, suffix) != 0) {
            continue;
        }
        found = 1;
        if (ref->present != QT_TRI_YES) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_present_not_yes:%s", suffix);
            break;
        }
        if (ref->valid != QT_TRI_YES) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_invalid:%s", suffix);
            break;
        }
        if (ref->independent != QT_TRI_YES) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_not_independent:%s", suffix);
            break;
        }
        if (ref->missing_reason[0] != '\0') {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_missing_reason:%s:%s",
                           suffix, ref->missing_reason);
            break;
        }
        if (ref->source[0] == '\0' || (!ref->has_value && ref->expected[0] == '\0')) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_insufficient_detail:%s",
                           suffix);
            break;
        }
        if (ref->has_value && (!ref->value_valid || ref->unit[0] == '\0')) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_value_unit_invalid:%s",
                           suffix);
            break;
        }
        if (ref->has_time && !ref->time_valid) {
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "reference_time_invalid:%s", suffix);
            break;
        }
    }
    if (!found) {
        facts->refs_ok = 0;
        (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason), "missing_reference:%s", suffix);
    }
    for (i = 0u; i < model->csv.row_count && facts->refs_ok; ++i) {
        const qt_frame *fr = &model->csv.rows[i];
        if (qt_parse_tri(fr->reference_present) != QT_TRI_YES ||
            qt_parse_tri(fr->reference_valid) != QT_TRI_YES ||
            qt_parse_tri(fr->reference_independent) != QT_TRI_YES || fr->reference_missing[0] != '\0') {
            facts->row_ref_ok = 0;
            facts->refs_ok = 0;
            (void)snprintf(facts->refs_reason, sizeof(facts->refs_reason),
                           "row_reference_unavailable:%s", suffix);
            break;
        }
    }
    return facts->refs_ok;
}

static void qt_check_alignment(const qt_model *model, qt_facts *facts)
{
    double tol = model->manifest.has_sync_tolerance ? (double)model->manifest.sync_tolerance_ms : 0.0;
    size_t e;
    size_t r;

    facts->alignment_ok = 0;
    facts->has_effect_window = 0;
    facts->alignment_reason[0] = '\0';
    for (e = 0u; e < model->manifest.event_count; ++e) {
        const qt_event_def *ev = &model->manifest.events[e];
        int a_aligned = 0;
        int b_aligned = 0;
        int a_effect = 0;
        int b_effect = 0;
        if (!ev->time_valid) {
            continue;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            double diff;
            if (!fr->time_ok || !fr->parse_ok) {
                continue;
            }
            diff = qt_abs_d(fr->time_ms - ev->time_ms);
            if (diff > tol + 1e-9) {
                continue;
            }
            if (fr->event_id[0] != '\0' && strcmp(fr->event_id, ev->id) != 0) {
                continue;
            }
            if (strcmp(fr->arm, "A") == 0) {
                a_aligned = 1;
                if (strcmp(fr->perturbation, "yes") == 0 || fr->time_ms >= ev->time_ms - 1e-9) {
                    a_effect = 1;
                }
            } else if (strcmp(fr->arm, "B") == 0) {
                b_aligned = 1;
                if (strcmp(fr->perturbation, "yes") == 0 || fr->time_ms >= ev->time_ms - 1e-9) {
                    b_effect = 1;
                }
            }
        }
        if (a_aligned && b_aligned) {
            facts->alignment_ok = 1;
        }
        if (a_effect && b_effect) {
            facts->has_effect_window = 1;
        }
    }
    if (!facts->alignment_ok) {
        qt_facts_reason(facts->alignment_reason, sizeof(facts->alignment_reason),
                        "event_relative_time_not_aligned");
    } else if (!facts->has_effect_window) {
        qt_facts_reason(facts->alignment_reason, sizeof(facts->alignment_reason),
                        "no_post_event_effect_window");
    } else {
        qt_facts_reason(facts->alignment_reason, sizeof(facts->alignment_reason), "ok");
    }
}

static int qt_text_unknown_or_empty(const char *s)
{
    return s == NULL || s[0] == '\0' || strcmp(s, "unknown") == 0;
}

static void qt_check_hardware(const qt_model *model, qt_facts *facts)
{
    static const char *const arm_labels[2] = {"A", "B"};
    int a;
    size_t r;
    int any_conflict = 0;
    int any_explicit_no = 0;
    int any_missing = 0;
    int any_rows_missing = 0;

    facts->hardware_reason[0] = '\0';
    if (!facts->log_format_valid) {
        facts->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason), "log_format_not_valid");
        return;
    }
    for (a = 0; a < 2; ++a) {
        const char *m_eff = model->manifest.arm_cfg[a][3];
        const char *m_rbok = model->manifest.arm_cfg[a][4];
        const char *m_rb = model->manifest.arm_cfg[a][1];
        const char *m_app = model->manifest.arm_cfg[a][2];
        int seen_yes = 0;
        int seen_no = 0;
        int seen_unknown = 0;
        int arm_missing = 0;
        int row_count = 0;

        if (qt_config_conflict(m_rb, m_app)) {
            any_conflict = 1;
        }
        if (strcmp(m_eff, "yes") == 0 && strcmp(m_rbok, "no") == 0) {
            any_conflict = 1;
        }
        if (qt_parse_tri(m_eff) == QT_TRI_YES) {
            seen_yes = 1;
        } else if (qt_parse_tri(m_eff) == QT_TRI_NO) {
            seen_no = 1;
        } else if (qt_parse_tri(m_eff) == QT_TRI_UNKNOWN) {
            seen_unknown = 1;
        } else {
            arm_missing = 1;
        }
        if (qt_parse_tri(m_rbok) == QT_TRI_YES) {
            seen_yes = 1;
        } else if (qt_parse_tri(m_rbok) == QT_TRI_NO) {
            seen_no = 1;
        } else if (qt_parse_tri(m_rbok) == QT_TRI_UNKNOWN) {
            seen_unknown = 1;
        } else {
            arm_missing = 1;
        }
        if (qt_text_unknown_or_empty(m_rb) || qt_text_unknown_or_empty(m_app) ||
            qt_text_unknown_or_empty(model->manifest.arm_cfg[a][0])) {
            arm_missing = 1;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            const char *eff;
            const char *rbok;
            if (strcmp(fr->arm, arm_labels[a]) != 0) {
                continue;
            }
            ++row_count;
            eff = fr->effective;
            rbok = fr->readback_ok;
            if (qt_config_conflict(fr->config_readback, fr->config_applied)) {
                any_conflict = 1;
            }
            if (strcmp(eff, "yes") == 0 && strcmp(rbok, "no") == 0) {
                any_conflict = 1;
            }
            if (qt_parse_tri(eff) == QT_TRI_YES) {
                seen_yes = 1;
            } else if (qt_parse_tri(eff) == QT_TRI_NO) {
                seen_no = 1;
            } else if (qt_parse_tri(eff) == QT_TRI_UNKNOWN) {
                seen_unknown = 1;
            } else {
                arm_missing = 1;
            }
            if (qt_parse_tri(rbok) == QT_TRI_YES) {
                seen_yes = 1;
            } else if (qt_parse_tri(rbok) == QT_TRI_NO) {
                seen_no = 1;
            } else if (qt_parse_tri(rbok) == QT_TRI_UNKNOWN) {
                seen_unknown = 1;
            } else {
                arm_missing = 1;
            }
            if (qt_text_unknown_or_empty(fr->config_requested) ||
                qt_text_unknown_or_empty(fr->config_readback) ||
                qt_text_unknown_or_empty(fr->config_applied)) {
                arm_missing = 1;
            }
        }
        if (row_count == 0) {
            any_rows_missing = 1;
        }
        if (seen_yes && seen_no) {
            any_conflict = 1;
        }
        if (seen_unknown) {
            arm_missing = 1;
        }
        if (seen_no) {
            any_explicit_no = 1;
        }
        if (arm_missing) {
            any_missing = 1;
        }
    }
    if (any_conflict) {
        facts->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason),
                        "readback_applied_effective_contradiction");
        return;
    }
    if (any_explicit_no && !any_missing && !any_rows_missing) {
        facts->hardware_evidence = ISP_EVAL_TRACE_HW_NOT_CONFIRMED;
        qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason), "explicitly_not_effective");
        return;
    }
    if (any_missing || any_rows_missing) {
        facts->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason),
                        "missing_effective_readback_applied_evidence");
        return;
    }
    if (!facts->alignment_ok || !facts->has_effect_window) {
        facts->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason),
                        facts->alignment_reason[0] != '\0' ? facts->alignment_reason
                                                           : "event_time_not_aligned");
        return;
    }
    facts->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    qt_facts_reason(facts->hardware_reason, sizeof(facts->hardware_reason),
                    "readback_applied_effective_aligned");
}

#define QT_RAW_MAX_COLS 8
#define QT_RAW_MAX_ROWS 512

typedef struct qt_raw_cols {
    const qt_model *model;
    const qt_family_expect *family;
    const qt_input_column *inputs;
    size_t count;
    int mi[QT_RAW_MAX_COLS];
} qt_raw_cols;

static int qt_raw_load(const qt_model *model, const qt_family_expect *family, qt_raw_cols *rc)
{
    size_t i;
    memset(rc, 0, sizeof(*rc));
    rc->model = model;
    rc->family = family;
    rc->inputs = qt_family_input_columns(family, &rc->count);
    if (rc->inputs == NULL || rc->count == 0u || rc->count > (size_t)QT_RAW_MAX_COLS) {
        return 0;
    }
    for (i = 0u; i < rc->count; ++i) {
        int ci = -1;
        char unit[64];
        if (!qt_model_find_value_column(model, rc->inputs[i].name, &rc->mi[i], &ci, unit, sizeof(unit))) {
            return 0;
        }
        if (strcmp(unit, rc->inputs[i].unit) != 0) {
            return 0;
        }
    }
    return 1;
}

static int qt_raw_col_index(const qt_raw_cols *rc, const char *name)
{
    size_t i;
    for (i = 0u; i < rc->count; ++i) {
        if (strcmp(rc->inputs[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int qt_raw_get(const qt_raw_cols *rc, const qt_frame *fr, const char *name, double *out)
{
    int idx = qt_raw_col_index(rc, name);
    if (idx < 0 || fr == NULL || !fr->value_valid[rc->mi[idx]]) {
        return 0;
    }
    *out = fr->values[rc->mi[idx]];
    return 1;
}

static int qt_raw_all_valid(const qt_raw_cols *rc, qt_facts *facts)
{
    const qt_model *m = rc->model;
    size_t r;
    size_t c;
    int all_ok = 1;
    for (r = 0u; r < m->csv.row_count; ++r) {
        const qt_frame *fr = &m->csv.rows[r];
        for (c = 0u; c < rc->count; ++c) {
            int mi = rc->mi[c];
            if (!fr->value_valid[mi]) {
                if (fr->value_bad[mi]) {
                    facts->bad_value_any = 1;
                }
                all_ok = 0;
            }
        }
    }
    if (!all_ok) {
        facts->missing_values_any = 1;
    }
    return all_ok;
}

static int qt_collect_arm_rows(const qt_model *model, const int *selected, const qt_frame *arm_rows[2][QT_RAW_MAX_ROWS],
                               size_t arm_count[2])
{
    size_t r;
    memset(arm_count, 0, sizeof(size_t) * 2u);
    for (r = 0u; r < model->csv.row_count; ++r) {
        const qt_frame *fr = &model->csv.rows[r];
        int arm;
        if (selected != NULL && !selected[r]) {
            continue;
        }
        if (strcmp(fr->arm, "A") == 0) {
            arm = 0;
        } else if (strcmp(fr->arm, "B") == 0) {
            arm = 1;
        } else {
            return 0;
        }
        if (!fr->time_ok || arm_count[arm] >= (size_t)QT_RAW_MAX_ROWS) {
            return 0;
        }
        arm_rows[arm][arm_count[arm]++] = fr;
    }
    return arm_count[0] > 0u && arm_count[1] > 0u;
}

static int qt_find_event_both(const qt_model *model, const char *kind1, const char *kind2, const char *id_part,
                              double *time_out, char *id_out, size_t id_cap)
{
    size_t i;
    for (i = 0u; i < model->manifest.event_count; ++i) {
        const qt_event_def *ev = &model->manifest.events[i];
        int kind_ok = (strcmp(ev->kind, kind1) == 0) || (kind2 != NULL && strcmp(ev->kind, kind2) == 0);
        if (!kind_ok || strcmp(ev->arm, "both") != 0 || !ev->time_valid) {
            continue;
        }
        if (id_part != NULL) {
            char lower_id[64];
            char lower_part[64];
            size_t k;
            for (k = 0u; ev->id[k] != '\0' && k + 1u < sizeof(lower_id); ++k) {
                lower_id[k] = (char)tolower((unsigned char)ev->id[k]);
            }
            lower_id[k] = '\0';
            for (k = 0u; id_part[k] != '\0' && k + 1u < sizeof(lower_part); ++k) {
                lower_part[k] = (char)tolower((unsigned char)id_part[k]);
            }
            lower_part[k] = '\0';
            if (strstr(lower_id, lower_part) == NULL) {
                continue;
            }
        }
        if (time_out != NULL) {
            *time_out = ev->time_ms;
        }
        if (id_out != NULL && id_cap > 0u) {
            qt_copy_str(id_out, id_cap, ev->id);
        }
        return 1;
    }
    return 0;
}

static int qt_ref_value(const qt_model *model, const char *suffix, double *out)
{
    size_t i;
    for (i = 0u; i < model->manifest.ref_count; ++i) {
        const qt_ref_def *ref = &model->manifest.refs[i];
        if (strcmp(ref->name, suffix) == 0 && ref->has_value && ref->value_valid) {
            if (out != NULL) {
                *out = ref->value;
            }
            return 1;
        }
    }
    return 0;
}

static int qt_ref_expected(const qt_model *model, const char *suffix, char *out, size_t cap)
{
    size_t i;
    for (i = 0u; i < model->manifest.ref_count; ++i) {
        const qt_ref_def *ref = &model->manifest.refs[i];
        if (strcmp(ref->name, suffix) == 0 && ref->expected[0] != '\0') {
            qt_copy_str(out, cap, ref->expected);
            return 1;
        }
    }
    return 0;
}

static int qt_raw_find_row_event_matches(const qt_model *model, const qt_frame *fr)
{
    size_t e;
    for (e = 0u; e < model->manifest.event_count; ++e) {
        const qt_event_def *ev = &model->manifest.events[e];
        if (strcmp(ev->id, fr->event_id) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Returns 1 when every required target metric was computed validly. */
static int qt_raw_derive_family(const qt_model *model, const qt_family_expect *family, const int *selected,
                                qt_facts *out)
{
    const qt_frame *arms_rows[2][QT_RAW_MAX_ROWS];
    size_t arm_count[2] = {0u, 0u};
    qt_raw_cols rc;
    double va[4] = {0.0};
    double vb[4] = {0.0};
    int ok[4] = {0, 0, 0, 0};
    double side_a = 0.0;
    double side_b = 0.0;
    int side_ok = 1;
    int force_cost = 0;
    double event_time = 0.0;
    char event_id[64] = "";
    double ref_val = 0.0;
    size_t i;

    memset(out->target_values_ok, 0, sizeof(out->target_values_ok));
    out->sidefx_values_ok = 0;
    out->sidefx_column_present = 1;
    out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    out->target_column_present[0] = 1;
    for (i = 0u; i < family->target_count; ++i) {
        out->target_column_present[i] = 1;
    }
    if (!qt_raw_load(model, family, &rc)) {
        out->missing_values_any = 1;
        return 0;
    }
    if (!qt_raw_all_valid(&rc, out)) {
        return 0;
    }

    if (strcmp(family->token, "ae_stats") == 0) {
        double rep, obs, lat, clip;
        double sum_err[2] = {0.0, 0.0};
        double sum_lat[2] = {0.0, 0.0};
        double sum_clip[2] = {0.0, 0.0};
        size_t cnt[2] = {0u, 0u};
        size_t r;
        if (!qt_ref_value(model, "target_luma", &ref_val)) {
            return 0;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            int arm = strcmp(fr->arm, "A") == 0 ? 0 : 1;
            if (!qt_raw_get(&rc, fr, "ae_stats_reported_luma", &rep) ||
                !qt_raw_get(&rc, fr, "ae_stats_observed_luma", &obs) ||
                !qt_raw_get(&rc, fr, "ae_stats_latency_ms", &lat) ||
                !qt_raw_get(&rc, fr, "ae_stats_clip_pct", &clip)) {
                return 0;
            }
            if (obs < 0.0 || obs > 255.0 || rep < 0.0 || rep > 255.0 || lat < 0.0 || clip < 0.0 ||
                clip > 100.0 || qt_abs_d(rep - obs) > 4.0 + 1e-9) {
                return 0;
            }
            if (selected != NULL && !selected[r]) {
                continue;
            }
            sum_err[arm] += qt_abs_d(obs - ref_val);
            sum_lat[arm] += lat;
            sum_clip[arm] += clip;
            ++cnt[arm];
        }
        if (cnt[0] == 0u || cnt[1] == 0u) {
            return 0;
        }
        va[0] = sum_err[0] / (double)cnt[0];
        vb[0] = sum_err[1] / (double)cnt[1];
        va[1] = sum_lat[0] / (double)cnt[0];
        vb[1] = sum_lat[1] / (double)cnt[1];
        side_a = sum_clip[0] / (double)cnt[0];
        side_b = sum_clip[1] / (double)cnt[1];
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "ae_control") == 0) {
        double luma;
        double err[2][QT_RAW_MAX_ROWS];
        size_t cnt[2] = {0u, 0u};
        double settle[2] = {0.0, 0.0};
        int osc[2] = {0, 0};
        int arm;
        if (!qt_ref_value(model, "target_luma", &ref_val)) {
            return 0;
        }
        if (!qt_find_event_both(model, "perturbation", "stimulus", NULL, &event_time, NULL, 0u)) {
            return 0;
        }
        if (!qt_collect_arm_rows(model, selected, arms_rows, arm_count)) {
            return 0;
        }
        for (arm = 0; arm < 2; ++arm) {
            int last_sign = 0;
            for (i = 0u; i < arm_count[arm]; ++i) {
                const qt_frame *fr = arms_rows[arm][i];
                if (!qt_raw_get(&rc, fr, "ae_control_luma", &luma) || luma < 0.0 || luma > 255.0) {
                    return 0;
                }
                err[arm][i] = qt_abs_d(luma - ref_val);
            }
            for (i = 0u; i < arm_count[arm]; ++i) {
                if (arm == 0) {
                    va[1] += err[arm][i];
                } else {
                    vb[1] += err[arm][i];
                }
            }
            cnt[arm] = arm_count[arm];
            {
                int found = 0;
                for (i = 0u; i + 1u < arm_count[arm]; ++i) {
                    if (err[arm][i] <= 8.0 + 1e-9 && err[arm][i + 1u] <= 8.0 + 1e-9) {
                        settle[arm] = arms_rows[arm][i]->time_ms - event_time;
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    return 0;
                }
            }
            for (i = 0u; i < arm_count[arm]; ++i) {
                int sign = 0;
                if (err[arm][i] >= 4.0 - 1e-9) {
                    double lv = 0.0;
                    (void)qt_raw_get(&rc, arms_rows[arm][i], "ae_control_luma", &lv);
                    sign = lv > ref_val ? 1 : -1;
                    if (last_sign != 0 && sign != last_sign) {
                        ++osc[arm];
                    }
                    last_sign = sign;
                }
            }
            if (cnt[arm] == 0u) {
                return 0;
            }
        }
        va[1] /= (double)cnt[0];
        vb[1] /= (double)cnt[1];
        va[0] = settle[0];
        vb[0] = settle[1];
        side_a = (double)osc[0];
        side_b = (double)osc[1];
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "ae_flicker") == 0) {
        double band, stripe, lat, under;
        double mean_band[2] = {0.0, 0.0};
        double min_band[2] = {0.0, 0.0};
        double max_band[2] = {0.0, 0.0};
        double mean_stripe[2] = {0.0, 0.0};
        double mean_lat[2] = {0.0, 0.0};
        double mean_under[2] = {0.0, 0.0};
        size_t cnt[2] = {0u, 0u};
        size_t r;
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            int arm = strcmp(fr->arm, "A") == 0 ? 0 : 1;
            if (selected != NULL && !selected[r]) {
                continue;
            }
            if (!qt_raw_get(&rc, fr, "ae_flicker_band_luma", &band) ||
                !qt_raw_get(&rc, fr, "ae_flicker_stripe_delta", &stripe) ||
                !qt_raw_get(&rc, fr, "ae_flicker_update_latency_ms", &lat) ||
                !qt_raw_get(&rc, fr, "ae_flicker_underexposure_pct", &under)) {
                return 0;
            }
            if (band < 0.0 || band > 255.0 || stripe < 0.0 || stripe > 255.0 || lat < 0.0 || under < 0.0 ||
                under > 100.0) {
                return 0;
            }
            if (cnt[arm] == 0u) {
                min_band[arm] = max_band[arm] = band;
            } else {
                if (band < min_band[arm]) {
                    min_band[arm] = band;
                }
                if (band > max_band[arm]) {
                    max_band[arm] = band;
                }
            }
            mean_band[arm] += band;
            mean_stripe[arm] += stripe;
            mean_lat[arm] += lat;
            mean_under[arm] += under;
            ++cnt[arm];
        }
        if (cnt[0] == 0u || cnt[1] == 0u) {
            return 0;
        }
        for (i = 0u; i < 2u; ++i) {
            double temporal, stripe_pct;
            mean_band[i] /= (double)cnt[i];
            mean_stripe[i] /= (double)cnt[i];
            mean_lat[i] /= (double)cnt[i];
            mean_under[i] /= (double)cnt[i];
            if (mean_band[i] < 4.0 || mean_band[i] <= 0.0) {
                return 0;
            }
            temporal = (max_band[i] - min_band[i]) / mean_band[i] * 100.0;
            stripe_pct = mean_stripe[i] / mean_band[i] * 100.0;
            if (i == 0u) {
                va[0] = temporal > stripe_pct ? temporal : stripe_pct;
                va[1] = mean_lat[i];
            } else {
                vb[0] = temporal > stripe_pct ? temporal : stripe_pct;
                vb[1] = mean_lat[i];
            }
        }
        side_a = mean_under[0];
        side_b = mean_under[1];
        if (mean_band[0] - mean_band[1] >= 8.0 - 1e-9 && mean_band[0] > 0.0 &&
            (mean_band[0] - mean_band[1]) / mean_band[0] >= 0.10 - 1e-12) {
            force_cost = 1;
        }
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "ae_policy") == 0) {
        double subject, highlight, clip;
        double err[2][QT_RAW_MAX_ROWS];
        size_t cnt[2] = {0u, 0u};
        double settle[2] = {0.0, 0.0};
        double mean_highlight[2] = {0.0, 0.0};
        double mean_clip[2] = {0.0, 0.0};
        int arm;
        if (!qt_ref_value(model, "target_luma", &ref_val)) {
            return 0;
        }
        if (!qt_find_event_both(model, "perturbation", "stimulus", NULL, &event_time, NULL, 0u)) {
            return 0;
        }
        if (!qt_collect_arm_rows(model, selected, arms_rows, arm_count)) {
            return 0;
        }
        for (arm = 0; arm < 2; ++arm) {
            int found = 0;
            for (i = 0u; i < arm_count[arm]; ++i) {
                const qt_frame *fr = arms_rows[arm][i];
                if (!qt_raw_get(&rc, fr, "ae_policy_subject_luma", &subject) ||
                    !qt_raw_get(&rc, fr, "ae_policy_highlight_luma", &highlight) ||
                    !qt_raw_get(&rc, fr, "ae_policy_highlight_clip_pct", &clip)) {
                    return 0;
                }
                if (subject < 0.0 || subject > 255.0 || highlight < 0.0 || highlight > 255.0 || clip < 0.0 ||
                    clip > 100.0) {
                    return 0;
                }
                err[arm][i] = qt_abs_d(subject - ref_val);
                if (arm == 0) {
                    va[0] += err[arm][i];
                } else {
                    vb[0] += err[arm][i];
                }
                mean_highlight[arm] += highlight;
                mean_clip[arm] += clip;
                ++cnt[arm];
            }
            for (i = 0u; i + 1u < arm_count[arm]; ++i) {
                if (err[arm][i] <= 8.0 + 1e-9 && err[arm][i + 1u] <= 8.0 + 1e-9) {
                    settle[arm] = arms_rows[arm][i]->time_ms - event_time;
                    found = 1;
                    break;
                }
            }
            if (!found) {
                return 0;
            }
        }
        va[0] /= (double)cnt[0];
        vb[0] /= (double)cnt[1];
        va[1] = settle[0];
        vb[1] = settle[1];
        mean_highlight[0] /= (double)cnt[0];
        mean_highlight[1] /= (double)cnt[1];
        mean_clip[0] /= (double)cnt[0];
        mean_clip[1] /= (double)cnt[1];
        side_a = mean_clip[0];
        side_b = mean_clip[1];
        if (mean_highlight[0] - mean_highlight[1] >= 8.0 - 1e-9 && mean_highlight[0] > 0.0 &&
            (mean_highlight[0] - mean_highlight[1]) / mean_highlight[0] >= 0.10 - 1e-12) {
            force_cost = 1;
        }
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "awb_control") == 0) {
        double chroma;
        double series[2][QT_RAW_MAX_ROWS];
        size_t cnt[2] = {0u, 0u};
        double settle[2] = {0.0, 0.0};
        int osc[2] = {0, 0};
        int arm;
        if (!qt_find_event_both(model, "perturbation", "stimulus", NULL, &event_time, NULL, 0u)) {
            return 0;
        }
        if (!qt_collect_arm_rows(model, selected, arms_rows, arm_count)) {
            return 0;
        }
        for (arm = 0; arm < 2; ++arm) {
            int found = 0;
            int last_sign = 0;
            for (i = 0u; i < arm_count[arm]; ++i) {
                if (!qt_raw_get(&rc, arms_rows[arm][i], "awb_chroma_error", &chroma) || chroma < 0.0 ||
                    chroma > 255.0) {
                    return 0;
                }
                series[arm][i] = chroma;
                if (arm == 0) {
                    va[1] += chroma;
                } else {
                    vb[1] += chroma;
                }
                ++cnt[arm];
            }
            for (i = 0u; i < arm_count[arm]; ++i) {
                size_t j;
                int all_locked = 1;
                if (arm_count[arm] - i < 2u) {
                    continue;
                }
                for (j = i; j < arm_count[arm]; ++j) {
                    if (series[arm][j] > 3.0 + 1e-9) {
                        all_locked = 0;
                        break;
                    }
                }
                if (all_locked) {
                    settle[arm] = arms_rows[arm][i]->time_ms - event_time;
                    found = 1;
                    break;
                }
            }
            if (!found) {
                return 0;
            }
            for (i = 1u; i < arm_count[arm]; ++i) {
                double delta = series[arm][i] - series[arm][i - 1u];
                int sign;
                if (qt_abs_d(delta) < 0.5 - 1e-9) {
                    continue;
                }
                sign = delta > 0.0 ? 1 : -1;
                if (last_sign != 0 && sign != last_sign) {
                    ++osc[arm];
                }
                last_sign = sign;
            }
        }
        va[1] /= (double)cnt[0];
        vb[1] /= (double)cnt[1];
        va[0] = settle[0];
        vb[0] = settle[1];
        side_a = (double)osc[0];
        side_b = (double)osc[1];
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "af_query") == 0) {
        double req, resp, reported, motor;
        double sum_lat[2] = {0.0, 0.0};
        double sum_err[2] = {0.0, 0.0};
        size_t cnt[2] = {0u, 0u};
        int moves[2] = {0, 0};
        size_t r;
        double tol = model->manifest.has_sync_tolerance ? (double)model->manifest.sync_tolerance_ms : 0.0;
        if (!qt_ref_value(model, "af_target", &ref_val)) {
            return 0;
        }
        if (!qt_find_event_both(model, "query", NULL, NULL, &event_time, event_id, sizeof(event_id))) {
            return 0;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            int arm = strcmp(fr->arm, "A") == 0 ? 0 : 1;
            int aligned;
            if (!qt_raw_get(&rc, fr, "af_query_request_ms", &req) ||
                !qt_raw_get(&rc, fr, "af_query_response_ms", &resp) ||
                !qt_raw_get(&rc, fr, "af_position_reported_steps", &reported) ||
                !qt_raw_get(&rc, fr, "af_motor_position_steps", &motor)) {
                return 0;
            }
            if (resp < req - 1e-9) {
                return 0;
            }
            aligned = qt_abs_d(fr->time_ms - event_time) <= tol + 1e-9 &&
                      (fr->event_id[0] == '\0' || strcmp(fr->event_id, event_id) == 0) &&
                      (fr->event_kind[0] == '\0' || strcmp(fr->event_kind, "query") == 0);
            if (aligned) {
                if (qt_abs_d(motor - ref_val) > 2.0 + 1e-9) {
                    return 0;
                }
                sum_lat[arm] += resp - req;
                sum_err[arm] += qt_abs_d(reported - motor);
                ++cnt[arm];
            }
        }
        if (cnt[0] == 0u || cnt[1] == 0u) {
            return 0;
        }
        va[0] = sum_lat[0] / (double)cnt[0];
        vb[0] = sum_lat[1] / (double)cnt[1];
        va[1] = sum_err[0] / (double)cnt[0];
        vb[1] = sum_err[1] / (double)cnt[1];
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            int arm = strcmp(fr->arm, "A") == 0 ? 0 : 1;
            if (fr->frame_index == 0u) {
                continue;
            }
            /* look back to previous row of same arm */
            {
                size_t p;
                int found_prev = 0;
                const qt_frame *prev = NULL;
                for (p = r; p > 0u; --p) {
                    if (strcmp(model->csv.rows[p - 1u].arm, fr->arm) == 0) {
                        prev = &model->csv.rows[p - 1u];
                        found_prev = 1;
                        break;
                    }
                }
                if (found_prev && prev != NULL) {
                    double prev_motor = 0.0;
                    if (!qt_raw_get(&rc, prev, "af_motor_position_steps", &prev_motor) ||
                        !qt_raw_get(&rc, fr, "af_motor_position_steps", &motor)) {
                        return 0;
                    }
                    if (qt_abs_d(motor - prev_motor) > 0.5 + 1e-9) {
                        int explained = strcmp(fr->perturbation, "yes") == 0 ||
                                        strcmp(prev->perturbation, "yes") == 0;
                        size_t e;
                        for (e = 0u; e < model->manifest.event_count; ++e) {
                            const qt_event_def *ev = &model->manifest.events[e];
                            int arm_ok = strcmp(ev->arm, "both") == 0 || strcmp(ev->arm, arm == 0 ? "A" : "B") == 0;
                            if (arm_ok && (strcmp(ev->kind, "perturbation") == 0 ||
                                           strcmp(ev->kind, "stimulus") == 0 ||
                                           strcmp(ev->kind, "restore") == 0) &&
                                ev->time_valid && ev->time_ms >= prev->time_ms - 1e-9 &&
                                ev->time_ms <= fr->time_ms + 1e-9) {
                                explained = 1;
                            }
                        }
                        if (!explained) {
                            ++moves[arm];
                        }
                    }
                }
            }
        }
        side_a = (double)moves[0];
        side_b = (double)moves[1];
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "af_window") == 0) {
        const qt_frame *resp_rows[2] = {NULL, NULL};
        double win_start[2] = {0.0, 0.0};
        double win_end[2] = {0.0, 0.0};
        double tol = model->manifest.has_sync_tolerance ? (double)model->manifest.sync_tolerance_ms : 0.0;
        size_t r;
        if (!qt_ref_value(model, "af_target", &ref_val)) {
            return 0;
        }
        if (!qt_find_event_both(model, "perturbation", "stimulus", NULL, &event_time, NULL, 0u)) {
            return 0;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            int arm = strcmp(fr->arm, "A") == 0 ? 0 : 1;
            if (!fr->time_ok || fr->time_ms < event_time - 1e-9 || fr->time_ms > event_time + tol + 1e-9) {
                continue;
            }
            if (fr->event_id[0] != '\0' && !qt_raw_find_row_event_matches(model, fr)) {
                continue;
            }
            if (resp_rows[arm] == NULL || fr->time_ms < resp_rows[arm]->time_ms) {
                resp_rows[arm] = fr;
            }
        }
        if (resp_rows[0] == NULL || resp_rows[1] == NULL) {
            return 0;
        }
        for (i = 0u; i < 2u; ++i) {
            double start, end, in_peak, total_peak, out_energy, total_energy;
            const qt_frame *fr = resp_rows[i];
            if (!qt_raw_get(&rc, fr, "af_window_start_steps", &start) ||
                !qt_raw_get(&rc, fr, "af_window_end_steps", &end) ||
                !qt_raw_get(&rc, fr, "af_window_in_peak", &in_peak) ||
                !qt_raw_get(&rc, fr, "af_window_total_peak", &total_peak) ||
                !qt_raw_get(&rc, fr, "af_window_out_energy", &out_energy) ||
                !qt_raw_get(&rc, fr, "af_window_total_energy", &total_energy)) {
                return 0;
            }
            if (end - start <= 1e-9 || ref_val < start - 1e-9 || ref_val > end + 1e-9 || in_peak < 0.0 ||
                total_peak <= 1e-9 || in_peak > total_peak + 1e-9 || out_energy < 0.0 ||
                total_energy <= 1e-9 || out_energy > total_energy + 1e-9) {
                return 0;
            }
            win_start[i] = start;
            win_end[i] = end;
            if (i == 0u) {
                va[0] = in_peak / total_peak;
                va[1] = fr->time_ms - event_time;
                side_a = out_energy / total_energy;
            } else {
                vb[0] = in_peak / total_peak;
                vb[1] = fr->time_ms - event_time;
                side_b = out_energy / total_energy;
            }
        }
        if (qt_abs_d(win_start[0] - win_start[1]) > 1e-9 || qt_abs_d(win_end[0] - win_end[1]) > 1e-9) {
            return 0;
        }
        ok[0] = ok[1] = 1;
    } else if (strcmp(family->token, "af_search") == 0) {
        char expected_text[256];
        double near_steps = 0.0;
        double far_steps = 0.0;
        double near_time = 0.0;
        double far_time = 0.0;
        double focus_time[2] = {0.0, 0.0};
        double focus_error[2] = {0.0, 0.0};
        int hunting[2] = {0, 0};
        double tol = model->manifest.has_sync_tolerance ? (double)model->manifest.sync_tolerance_ms : 0.0;
        double phase_targets[2];
        double phase_times[2];
        int arm;
        if (!qt_ref_expected(model, "af_target", expected_text, sizeof(expected_text)) ||
            sscanf(expected_text, "near_steps=%lf far_steps=%lf", &near_steps, &far_steps) != 2) {
            return 0;
        }
        if (!qt_find_event_both(model, "perturbation", "stimulus", "near", &near_time, NULL, 0u) ||
            !qt_find_event_both(model, "perturbation", "stimulus", "far", &far_time, NULL, 0u) ||
            qt_abs_d(near_time - far_time) <= 1e-9) {
            return 0;
        }
        phase_targets[0] = near_time < far_time ? near_steps : far_steps;
        phase_times[0] = near_time < far_time ? near_time : far_time;
        phase_targets[1] = near_time < far_time ? far_steps : near_steps;
        phase_times[1] = near_time < far_time ? far_time : near_time;
        if (!qt_collect_arm_rows(model, NULL, arms_rows, arm_count)) {
            return 0;
        }
        for (arm = 0; arm < 2; ++arm) {
            int ph;
            for (ph = 0; ph < 2; ++ph) {
                const qt_frame *phase_rows[QT_RAW_MAX_ROWS];
                double phase_pos[QT_RAW_MAX_ROWS];
                size_t pcount = 0u;
                int conv_idx = -1;
                int last_sign = 0;
                int was_locked = 0;
                double prev_pos = 0.0;
                for (i = 0u; i < arm_count[arm]; ++i) {
                    const qt_frame *fr = arms_rows[arm][i];
                    int in_phase = (ph == 0)
                                       ? (fr->time_ms >= phase_times[0] - 1e-9 && fr->time_ms < phase_times[1] - 1e-9)
                                       : (fr->time_ms >= phase_times[1] - 1e-9);
                    double pos;
                    if (!in_phase) {
                        continue;
                    }
                    if (!qt_raw_get(&rc, fr, "af_motor_position_steps", &pos) || pcount >= (size_t)QT_RAW_MAX_ROWS) {
                        return 0;
                    }
                    phase_rows[pcount] = fr;
                    phase_pos[pcount] = pos;
                    ++pcount;
                }
                if (pcount == 0u || phase_rows[0]->time_ms - phase_times[ph] > tol + 1e-9) {
                    return 0;
                }
                if (qt_abs_d(phase_pos[pcount - 1u] - phase_targets[ph]) > 2.0 + 1e-9) {
                    return 0;
                }
                for (i = pcount; i > 0u; --i) {
                    if (qt_abs_d(phase_pos[i - 1u] - phase_targets[ph]) <= 2.0 + 1e-9) {
                        conv_idx = (int)(i - 1u);
                    } else {
                        break;
                    }
                }
                if (conv_idx < 0) {
                    return 0;
                }
                {
                    double ft = phase_rows[conv_idx]->time_ms - phase_times[ph];
                    double residual = qt_abs_d(phase_pos[pcount - 1u] - phase_targets[ph]);
                    if (ft > focus_time[arm]) {
                        focus_time[arm] = ft;
                    }
                    if (residual > focus_error[arm]) {
                        focus_error[arm] = residual;
                    }
                }
                for (i = 0u; i < pcount; ++i) {
                    int locked = qt_abs_d(phase_pos[i] - phase_targets[ph]) <= 2.0 + 1e-9;
                    if (locked && !was_locked) {
                        was_locked = 1;
                    } else if (!locked && was_locked) {
                        ++hunting[arm];
                        was_locked = 0;
                    }
                    if (i > 0u) {
                        double delta = phase_pos[i] - prev_pos;
                        if (qt_abs_d(delta) > 0.5 + 1e-9) {
                            int sign = delta > 0.0 ? 1 : -1;
                            if (last_sign != 0 && sign != last_sign) {
                                ++hunting[arm];
                            }
                            last_sign = sign;
                        }
                    }
                    prev_pos = phase_pos[i];
                }
            }
        }
        va[0] = focus_time[0];
        vb[0] = focus_time[1];
        va[1] = focus_error[0];
        vb[1] = focus_error[1];
        side_a = (double)hunting[0];
        side_b = (double)hunting[1];
        ok[0] = ok[1] = 1;
    } else {
        return 0;
    }

    {
        int all_ok = 1;
        for (i = 0u; i < family->target_count; ++i) {
            if (!ok[i]) {
                all_ok = 0;
                out->target_values_ok[i] = 0;
                out->missing_values_any = 1;
                continue;
            }
            out->target_values_ok[i] = 1;
            out->target_a[i] = va[i];
            out->target_b[i] = vb[i];
            {
                int cmp = qt_compare_improvement(va[i], vb[i], family->targets[i].direction);
                if (cmp > 0) {
                    ++out->target_improved_count;
                } else if (cmp < 0) {
                    ++out->target_worse_count;
                } else {
                    ++out->target_equal_count;
                }
            }
        }
        out->target_outcome_known = all_ok && !out->missing_values_any;
        if (!all_ok) {
            side_ok = 0;
        }
    }
    if (side_ok && family->has_side_effect_metric) {
        int cmp = qt_compare_improvement(side_a, side_b, family->side_effect.direction);
        out->sidefx_values_ok = 1;
        out->sidefx_a = side_a;
        out->sidefx_b = side_b;
        if (cmp < 0 || force_cost) {
            out->side_effect = ISP_EVAL_SIDE_EFFECT_COST;
            out->sidefx_worse = 1;
            qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "side_effect_cost");
        } else {
            out->side_effect = ISP_EVAL_SIDE_EFFECT_CLEAN;
            qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "side_effect_clean");
        }
    } else {
        out->sidefx_values_ok = 0;
        out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason),
                        "side_effect_value_missing");
    }
    return out->target_outcome_known;
}

void qt_model_derive_facts(const qt_model *model, const qt_family_expect *family, qt_facts *out)
{
    size_t i;
    size_t r;
    int *selected;
    double sum_a[4] = {0.0};
    double sum_b[4] = {0.0};
    size_t count_a[4] = {0u};
    size_t count_b[4] = {0u};

    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->log_format = ISP_EVAL_TRACE_FORMAT_UNVERIFIED;
    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    out->execution_hw = ISP_EVAL_TRACE_HW_UNVERIFIED;
    out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    if (model == NULL || family == NULL) {
        qt_facts_reason(out->log_format_reason, sizeof(out->log_format_reason), "null_model");
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "null_model");
        qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason), "null_model");
        return;
    }
    out->log_format_valid = qt_model_log_format(model, out->log_format_reason, sizeof(out->log_format_reason));
    out->log_format = out->log_format_valid ? ISP_EVAL_TRACE_FORMAT_VALID : ISP_EVAL_TRACE_FORMAT_INVALID;

    out->required_columns_ok = qt_required_columns(model, family, out->required_columns_reason,
                                                   sizeof(out->required_columns_reason));
    (void)qt_refs_check(model, family, out);
    qt_check_alignment(model, out);

    for (r = 0u; r < model->csv.row_count; ++r) {
        if (model->csv.rows[r].missing_fields[0] != '\0') {
            char trimmed[256];
            qt_copy_str(trimmed, sizeof(trimmed), model->csv.rows[r].missing_fields);
            qt_trim(trimmed);
            if (trimmed[0] != '\0') {
                out->missing_fields_any = 1;
            }
        }
    }

    selected = (int *)calloc(model->csv.row_count > 0u ? model->csv.row_count : 1u, sizeof(int));
    if (selected == NULL) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "out_of_memory");
        qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason), "out_of_memory");
        return;
    }
    {
        int a_yes = 0;
        int b_yes = 0;
        for (r = 0u; r < model->csv.row_count; ++r) {
            if (strcmp(model->csv.rows[r].perturbation, "yes") == 0) {
                if (strcmp(model->csv.rows[r].arm, "A") == 0) {
                    a_yes = 1;
                } else if (strcmp(model->csv.rows[r].arm, "B") == 0) {
                    b_yes = 1;
                }
            }
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            if (a_yes && b_yes) {
                selected[r] = strcmp(model->csv.rows[r].perturbation, "yes") == 0 ? 1 : 0;
            } else {
                selected[r] = 1;
            }
        }
    }

    if (qt_family_has_raw_inputs(family)) {
        (void)qt_raw_derive_family(model, family, selected, out);
    } else {
    for (i = 0u; i < family->target_count; ++i) {
        const qt_metric_expect *mx = &family->targets[i];
        int mi = -1;
        int ci = -1;
        char unit[64];
        int present = qt_model_find_value_column(model, mx->id, &mi, &ci, unit, sizeof(unit)) &&
                      strcmp(unit, mx->unit) == 0;
        int values_ok = 1;
        out->target_column_present[i] = present;
        if (!present) {
            values_ok = 0;
            out->missing_values_any = 1;
            out->target_values_ok[i] = 0;
            continue;
        }
        for (r = 0u; r < model->csv.row_count; ++r) {
            const qt_frame *fr = &model->csv.rows[r];
            if (!selected[r]) {
                continue;
            }
            if (!fr->value_valid[mi]) {
                values_ok = 0;
                if (fr->value_bad[mi]) {
                    out->bad_value_any = 1;
                }
                continue;
            }
            if (strcmp(fr->arm, "A") == 0) {
                sum_a[i] += fr->values[mi];
                ++count_a[i];
            } else if (strcmp(fr->arm, "B") == 0) {
                sum_b[i] += fr->values[mi];
                ++count_b[i];
            } else {
                values_ok = 0;
            }
        }
        if (count_a[i] == 0u || count_b[i] == 0u) {
            values_ok = 0;
        }
        if (!values_ok) {
            out->missing_values_any = 1;
            out->target_values_ok[i] = 0;
            continue;
        }
        out->target_values_ok[i] = 1;
        out->target_a[i] = sum_a[i] / (double)count_a[i];
        out->target_b[i] = sum_b[i] / (double)count_b[i];
        {
            int cmp = qt_compare_improvement(out->target_a[i], out->target_b[i], mx->direction);
            if (cmp > 0) {
                ++out->target_improved_count;
            } else if (cmp < 0) {
                ++out->target_worse_count;
            } else {
                ++out->target_equal_count;
            }
        }
    }
    if (out->missing_values_any) {
        out->target_outcome_known = 0;
    } else {
        out->target_outcome_known = 1;
    }

    if (family->family_class == QT_CLASS_DUMMY) {
        out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        out->sidefx_column_present = 0;
        out->sidefx_values_ok = 0;
        qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "dummy_no_quality_side_effect");
    } else if (!family->has_side_effect_metric) {
        out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        out->sidefx_column_present = 0;
        out->sidefx_values_ok = 0;
        qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "no_side_effect_metric");
    } else {
        const qt_metric_expect *mx = &family->side_effect;
        int mi = -1;
        int ci = -1;
        char unit[64];
        int present = qt_model_find_value_column(model, mx->id, &mi, &ci, unit, sizeof(unit)) &&
                      strcmp(unit, mx->unit) == 0;
        int values_ok = 1;
        double sa = 0.0;
        double sb = 0.0;
        size_t ca = 0u;
        size_t cb = 0u;
        out->sidefx_column_present = present;
        if (!present) {
            values_ok = 0;
        } else {
            for (r = 0u; r < model->csv.row_count; ++r) {
                const qt_frame *fr = &model->csv.rows[r];
                if (!selected[r]) {
                    continue;
                }
                if (!fr->value_valid[mi]) {
                    values_ok = 0;
                    if (fr->value_bad[mi]) {
                        out->bad_value_any = 1;
                    }
                    continue;
                }
                if (strcmp(fr->arm, "A") == 0) {
                    sa += fr->values[mi];
                    ++ca;
                } else if (strcmp(fr->arm, "B") == 0) {
                    sb += fr->values[mi];
                    ++cb;
                } else {
                    values_ok = 0;
                }
            }
            if (ca == 0u || cb == 0u) {
                values_ok = 0;
            }
        }
        if (!values_ok) {
            out->side_effect = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
            out->sidefx_values_ok = 0;
            qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason),
                            "side_effect_value_missing");
        } else {
            int cmp;
            out->sidefx_values_ok = 1;
            out->sidefx_a = sa / (double)ca;
            out->sidefx_b = sb / (double)cb;
            cmp = qt_compare_improvement(out->sidefx_a, out->sidefx_b, mx->direction);
            if (cmp < 0) {
                out->side_effect = ISP_EVAL_SIDE_EFFECT_COST;
                out->sidefx_worse = 1;
                qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "side_effect_cost");
            } else {
                out->side_effect = ISP_EVAL_SIDE_EFFECT_CLEAN;
                qt_facts_reason(out->side_effect_reason, sizeof(out->side_effect_reason), "side_effect_clean");
            }
        }
    }
    }
    free(selected);

    if (!out->log_format_valid) {
        out->execution_hw = ISP_EVAL_TRACE_HW_UNVERIFIED;
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason), "log_format_not_valid");
    } else if (family->family_class == QT_CLASS_DUMMY) {
        qt_check_hardware(model, out);
        out->execution_hw = out->hardware_evidence;
        out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason), "capability_only_unverified");
    } else {
        qt_check_hardware(model, out);
        out->execution_hw = out->hardware_evidence;
        if ((family->family_class == QT_CLASS_CAPABILITY ||
             family->family_class == QT_CLASS_STATE_STATS) &&
            !out->refs_ok && out->hardware_evidence == ISP_EVAL_TRACE_HW_CONFIRMED) {
            out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
            if (out->refs_reason[0] != '\0') {
                (void)snprintf(out->hardware_reason, sizeof(out->hardware_reason),
                               "required_reference_unavailable:%s", out->refs_reason);
            } else {
                qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason),
                                "required_reference_unavailable");
            }
        }
        if (strcmp(model->manifest.provenance, "synthetic_selfcheck") == 0) {
            /*
             * Coordinator ruling: every synthetic_selfcheck fixture must
             * report hardware_evidence=unverified (valid syntax still passes
             * log_format). execution_hw above keeps the independent
             * effective/readback/applied consistency gate for controlled_ab;
             * synthetic hardware_evidence is never treated as real execution
             * proof and never disables all controlled_ab conclusions.
             */
            out->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
            if ((family->family_class == QT_CLASS_CAPABILITY ||
                 family->family_class == QT_CLASS_STATE_STATS) &&
                !out->refs_ok && out->refs_reason[0] != '\0') {
                (void)snprintf(out->hardware_reason, sizeof(out->hardware_reason),
                               "synthetic_selfcheck_hardware_evidence_unverified:%s", out->refs_reason);
            } else {
                qt_facts_reason(out->hardware_reason, sizeof(out->hardware_reason),
                                "synthetic_selfcheck_hardware_evidence_unverified");
            }
        }
    }

    out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    out->controlled_reason[0] = '\0';
    if (family->family_class == QT_CLASS_DUMMY) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "capability_only_unverified");
    } else if (family->family_class != QT_CLASS_CONTROLLED_AB) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason),
                        "controlled_ab_not_applicable");
    } else if (!out->log_format_valid) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "log_format_not_valid");
    } else if (!out->refs_ok) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), out->refs_reason);
    } else if (!out->alignment_ok || !out->has_effect_window) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), out->alignment_reason);
    } else if (out->missing_fields_any) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "missing_fields_present");
    } else if (!out->required_columns_ok || out->missing_values_any || !out->target_outcome_known) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "missing_critical_values");
    } else if (out->execution_hw != ISP_EVAL_TRACE_HW_CONFIRMED) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason),
                        "execution_evidence_not_confirmed");
    } else if (out->side_effect == ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "side_effect_unmeasured");
    } else if (out->target_worse_count > 0 && out->target_improved_count == 0) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_WORSE;
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "target_outcome_worse");
    } else if (out->target_improved_count > 0 && out->target_worse_count == 0) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "target_improved");
    } else if (out->target_improved_count == 0 && out->target_worse_count == 0 &&
               out->target_equal_count == (int)family->target_count) {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "target_no_significant_change");
    } else {
        out->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
        qt_facts_reason(out->controlled_reason, sizeof(out->controlled_reason), "target_outcome_ambiguous");
    }
}

const qt_metric_expect *qt_facts_metric(const qt_family_expect *family, const char *id)
{
    return qt_family_find_metric(family, id);
}
