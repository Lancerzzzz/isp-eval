#include "qa_trace_suite.h"

#include "qa_trace_model.h"
#include "qa_trace_report.h"
#include "qa_trace_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*qt_row_editor)(qt_csv_fields *fields, const qt_csv_fields *header, size_t row_index, void *ctx);

static int qt_read_lines(const char *path, qt_lines *lines, char *err, size_t err_size)
{
    char *text = NULL;
    if (qt_read_text(path, &text, NULL, err, err_size) != 0) {
        return -1;
    }
    if (qt_lines_from_text(text, lines) != 0) {
        free(text);
        return -1;
    }
    free(text);
    return 0;
}

static int qt_write_lines(const char *path, const qt_lines *lines, char *err, size_t err_size)
{
    qt_buf buf;
    int rc;
    if (qt_lines_to_text(lines, &buf) != 0) {
        return -1;
    }
    rc = qt_write_text(path, buf.data != NULL ? buf.data : "", err, err_size);
    qt_buf_free(&buf);
    return rc;
}

static int qt_edit_csv_file(const char *csv_path, qt_row_editor fn, void *ctx, int *out_edits, char *err,
                            size_t err_size)
{
    qt_lines lines;
    qt_csv_fields header;
    size_t i;
    int edits = 0;

    if (qt_read_lines(csv_path, &lines, err, err_size) != 0) {
        return -1;
    }
    if (lines.count == 0u || qt_csv_parse_line(lines.items[0], &header) != 0) {
        qt_lines_free(&lines);
        return -1;
    }
    for (i = 1u; i < lines.count; ++i) {
        qt_csv_fields fields;
        int rc;
        if (qt_csv_parse_line(lines.items[i], &fields) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        rc = fn(&fields, &header, i - 1u, ctx);
        if (rc < 0) {
            qt_lines_free(&lines);
            return -1;
        }
        if (rc > 0) {
            qt_buf formatted;
            if (qt_csv_format_line(&fields, &formatted) != 0 ||
                qt_lines_set(&lines, i, formatted.data != NULL ? formatted.data : "") != 0) {
                qt_buf_free(&formatted);
                qt_lines_free(&lines);
                return -1;
            }
            qt_buf_free(&formatted);
            ++edits;
        }
    }
    if (qt_write_lines(csv_path, &lines, err, err_size) != 0) {
        qt_lines_free(&lines);
        return -1;
    }
    qt_lines_free(&lines);
    if (out_edits != NULL) {
        *out_edits = edits;
    }
    return 0;
}

static int qt_cell_set(qt_csv_fields *fields, const qt_csv_fields *header, const char *name, const char *value)
{
    int col = qt_csv_col_index(header, name);
    if (col < 0 || (size_t)col >= fields->count) {
        return -1;
    }
    if (strlen(value) >= sizeof(fields->fields[0])) {
        return -1;
    }
    (void)snprintf(fields->fields[col], sizeof(fields->fields[col]), "%s", value);
    return 0;
}

typedef struct qt_set_cells_ctx {
    const char *arm; /* NULL = all rows */
    const char *names[8];
    const char *values[8];
    size_t count;
    int stable_yes;
} qt_set_cells_ctx;

static int qt_set_cells_cb(qt_csv_fields *fields, const qt_csv_fields *header, size_t row_index, void *vctx)
{
    qt_set_cells_ctx *ctx = (qt_set_cells_ctx *)vctx;
    int arm_col = qt_csv_col_index(header, "arm");
    size_t i;
    int changed = 0;
    (void)row_index;
    if (arm_col < 0 || (size_t)arm_col >= fields->count) {
        return -1;
    }
    if (ctx->arm != NULL && strcmp(fields->fields[arm_col], ctx->arm) != 0) {
        return 0;
    }
    for (i = 0u; i < ctx->count; ++i) {
        int col = qt_csv_col_index(header, ctx->names[i]);
        if (col < 0 || (size_t)col >= fields->count) {
            return -1;
        }
        if (strcmp(fields->fields[col], ctx->values[i]) != 0) {
            if (qt_cell_set(fields, header, ctx->names[i], ctx->values[i]) != 0) {
                return -1;
            }
            changed = 1;
        }
    }
    if (ctx->stable_yes) {
        int scol = qt_csv_col_index(header, "stable");
        if (scol < 0 || (size_t)scol >= fields->count) {
            return -1;
        }
        if (strcmp(fields->fields[scol], "yes") != 0) {
            if (qt_cell_set(fields, header, "stable", "yes") != 0) {
                return -1;
            }
            changed = 1;
        }
    }
    return changed;
}

typedef struct qt_value_ctx {
    const qt_family_expect *family;
    const char *value; /* "nan", "inf", "" */
    const char *side_value; /* optional override for side-effect column */
    int targets_only;
} qt_value_ctx;

static int qt_value_cb(qt_csv_fields *fields, const qt_csv_fields *header, size_t row_index, void *vctx)
{
    qt_value_ctx *ctx = (qt_value_ctx *)vctx;
    int arm_col = qt_csv_col_index(header, "arm");
    size_t i;
    int changed = 0;
    (void)row_index;
    if (arm_col < 0 || (size_t)arm_col >= fields->count) {
        return -1;
    }
    if (strcmp(fields->fields[arm_col], "B") != 0) {
        return 0;
    }
    if (qt_family_has_raw_inputs(ctx->family)) {
        size_t input_count = 0u;
        const qt_input_column *inputs = qt_family_input_columns(ctx->family, &input_count);
        for (i = 0u; i < input_count; ++i) {
            int col = qt_csv_col_index(header, inputs[i].name);
            if (col < 0 || (size_t)col >= fields->count) {
                return -1;
            }
            if (qt_cell_set(fields, header, inputs[i].name, ctx->value) != 0) {
                return -1;
            }
            changed = 1;
        }
        return changed;
    }
    for (i = 0u; i < ctx->family->target_count; ++i) {
        int col = qt_csv_col_index(header, ctx->family->targets[i].id);
        if (col < 0 || (size_t)col >= fields->count) {
            return -1;
        }
        if (qt_cell_set(fields, header, ctx->family->targets[i].id, ctx->value) != 0) {
            return -1;
        }
        changed = 1;
    }
    if (!ctx->targets_only && ctx->family->has_side_effect_metric) {
        const char *sv = ctx->side_value != NULL ? ctx->side_value : ctx->value;
        int col = qt_csv_col_index(header, ctx->family->side_effect.id);
        if (col < 0 || (size_t)col >= fields->count) {
            return -1;
        }
        if (qt_cell_set(fields, header, ctx->family->side_effect.id, sv) != 0) {
            return -1;
        }
        changed = 1;
    }
    return changed;
}

typedef struct qt_worse_ctx {
    const qt_family_expect *family;
    double a_val[4];
    double b_val[4];
    size_t row_seen[2];
} qt_worse_ctx;

/* Domain-valid raw observation script for stable-but-target-failed copies. */
static int qt_raw_fail_value(const qt_family_expect *family, const char *col, int is_b, size_t row_idx,
                             double *out)
{
    double a = 0.0;
    double b = 0.0;
    size_t idx = row_idx < 10u ? row_idx : 9u;
    if (strcmp(family->token, "ae_stats") == 0) {
        if (strcmp(col, "ae_stats_reported_luma") == 0 || strcmp(col, "ae_stats_observed_luma") == 0) {
            a = 120.0;
            b = 40.0;
        } else if (strcmp(col, "ae_stats_latency_ms") == 0) {
            a = 100.0;
            b = 300.0;
        } else if (strcmp(col, "ae_stats_clip_pct") == 0) {
            a = b = 0.0;
        } else {
            return 0;
        }
    } else if (strcmp(family->token, "ae_control") == 0) {
        if (strcmp(col, "ae_control_luma") != 0) {
            return 0;
        }
        a = 128.0;
        b = idx >= 8u ? 128.0 : 100.0;
    } else if (strcmp(family->token, "ae_flicker") == 0) {
        if (strcmp(col, "ae_flicker_band_luma") == 0) {
            a = b = 100.0;
        } else if (strcmp(col, "ae_flicker_stripe_delta") == 0) {
            a = 10.0;
            b = 60.0;
        } else if (strcmp(col, "ae_flicker_update_latency_ms") == 0) {
            a = 100.0;
            b = 300.0;
        } else if (strcmp(col, "ae_flicker_underexposure_pct") == 0) {
            a = b = 5.0;
        } else {
            return 0;
        }
    } else if (strcmp(family->token, "ae_policy") == 0) {
        if (strcmp(col, "ae_policy_subject_luma") == 0) {
            a = 120.0;
            b = idx >= 8u ? 120.0 : 80.0;
        } else if (strcmp(col, "ae_policy_highlight_luma") == 0) {
            a = b = 180.0;
        } else if (strcmp(col, "ae_policy_highlight_clip_pct") == 0) {
            a = b = 5.0;
        } else {
            return 0;
        }
    } else if (strcmp(family->token, "awb_control") == 0) {
        static const double kb_post[8] = {8.0, 8.0, 8.0, 8.0, 8.0, 8.0, 2.0, 1.0};
        if (strcmp(col, "awb_chroma_error") != 0) {
            return 0;
        }
        a = idx >= 2u ? 1.0 : 14.0;
        b = idx < 2u ? 14.0 : kb_post[idx - 2u];
    } else if (strcmp(family->token, "af_query") == 0) {
        if (strcmp(col, "af_query_request_ms") == 0) {
            a = b = 1000.0;
        } else if (strcmp(col, "af_query_response_ms") == 0) {
            a = 1050.0;
            b = 1400.0;
        } else if (strcmp(col, "af_position_reported_steps") == 0) {
            a = 420.0;
            b = 470.0;
        } else if (strcmp(col, "af_motor_position_steps") == 0) {
            a = b = 420.0;
        } else {
            return 0;
        }
    } else if (strcmp(family->token, "af_window") == 0) {
        if (strcmp(col, "af_window_start_steps") == 0) {
            a = b = 300.0;
        } else if (strcmp(col, "af_window_end_steps") == 0) {
            a = b = 520.0;
        } else if (strcmp(col, "af_window_in_peak") == 0) {
            a = 0.9;
            b = 0.2;
        } else if (strcmp(col, "af_window_total_peak") == 0 ||
                   strcmp(col, "af_window_total_energy") == 0) {
            a = b = 1.0;
        } else if (strcmp(col, "af_window_out_energy") == 0) {
            a = b = 0.05;
        } else {
            return 0;
        }
    } else if (strcmp(family->token, "af_search") == 0) {
        static const double kb_near[5] = {280.0, 270.0, 265.0, 260.0, 252.0};
        static const double kb_far[3] = {700.0, 680.0, 652.0};
        if (strcmp(col, "af_motor_position_steps") != 0) {
            return 0;
        }
        if (idx < 2u) {
            a = 250.0;
            b = 300.0 - (double)idx * 10.0;
        } else if (idx <= 6u) {
            a = 250.0;
            b = kb_near[idx - 2u];
        } else {
            a = 650.0;
            b = kb_far[idx - 7u];
        }
    } else {
        return 0;
    }
    *out = is_b ? b : a;
    return 1;
}

static int qt_target_worse_cb(qt_csv_fields *fields, const qt_csv_fields *header, size_t row_index, void *vctx)
{
    qt_worse_ctx *ctx = (qt_worse_ctx *)vctx;
    int arm_col = qt_csv_col_index(header, "arm");
    int scol = qt_csv_col_index(header, "stable");
    size_t i;
    int changed = 0;
    char num[64];
    int arm_is_b;
    (void)row_index;
    if (arm_col < 0 || scol < 0 || (size_t)arm_col >= fields->count || (size_t)scol >= fields->count) {
        return -1;
    }
    if (strcmp(fields->fields[scol], "yes") != 0) {
        if (qt_cell_set(fields, header, "stable", "yes") != 0) {
            return -1;
        }
        changed = 1;
    }
    if (strcmp(fields->fields[arm_col], "A") != 0 && strcmp(fields->fields[arm_col], "B") != 0) {
        return -1;
    }
    arm_is_b = strcmp(fields->fields[arm_col], "B") == 0;
    if (qt_family_has_raw_inputs(ctx->family)) {
        size_t input_count = 0u;
        const qt_input_column *inputs = qt_family_input_columns(ctx->family, &input_count);
        size_t row_idx = ctx->row_seen[arm_is_b ? 1 : 0];
        for (i = 0u; i < input_count; ++i) {
            double value = 0.0;
            if (!qt_raw_fail_value(ctx->family, inputs[i].name, arm_is_b, row_idx, &value)) {
                return -1;
            }
            (void)snprintf(num, sizeof(num), "%.10g", value);
            if (qt_cell_set(fields, header, inputs[i].name, num) != 0) {
                return -1;
            }
            changed = 1;
        }
        ++ctx->row_seen[arm_is_b ? 1 : 0];
        return changed;
    }
    for (i = 0u; i < ctx->family->target_count; ++i) {
        double value = strcmp(fields->fields[arm_col], "A") == 0 ? ctx->a_val[i] : ctx->b_val[i];
        (void)snprintf(num, sizeof(num), "%.10g", value);
        if (qt_cell_set(fields, header, ctx->family->targets[i].id, num) != 0) {
            return -1;
        }
        changed = 1;
    }
    return changed;
}

/* Construct a domain-valid target-failed pair (A normal, B worse) so the
 * negative tests module gating rather than invalid value domains. */
static void qt_target_failed_values(const qt_family_expect *family, size_t idx, double *a_out, double *b_out)
{
    const qt_metric_expect *mx = &family->targets[idx];
    double a = 1.0;
    double b = 0.0;

    if (strcmp(mx->unit, "flag") == 0) {
        if (strcmp(mx->id, "bypass_readback_confirm_flag") == 0 ||
            strcmp(mx->id, "iq_load_confirm_flag") == 0 ||
            strcmp(mx->id, "calibration_match_flag") == 0) {
            /* readiness gates must stay satisfied; other targets fail */
            a = 1.0;
            b = 1.0;
        } else {
            a = 1.0;
            b = 0.0;
        }
    } else if (strcmp(mx->unit, "code8") == 0) {
        a = 10.0;
        b = 80.0;
    } else if (strcmp(mx->unit, "ms") == 0) {
        a = 100.0;
        b = 500.0;
    } else if (strcmp(mx->unit, "%") == 0) {
        a = 10.0;
        b = 60.0;
    } else if (strcmp(mx->unit, "ratio") == 0) {
        if (mx->direction == QT_DIR_LOWER_IS_BETTER) {
            a = 0.1;
            b = 0.8;
        } else {
            a = 0.8;
            b = 0.1;
        }
    } else if (strcmp(mx->unit, "steps") == 0) {
        a = 1.0;
        b = 20.0;
    } else {
        a = 0.0;
        b = 8.0;
    }
    *a_out = a;
    *b_out = b;
}

typedef struct qt_align_ctx {
    const qt_model *model;
} qt_align_ctx;

static int qt_align_cb(qt_csv_fields *fields, const qt_csv_fields *header, size_t row_index, void *vctx)
{
    qt_align_ctx *actx = (qt_align_ctx *)vctx;
    int ev_col = qt_csv_col_index(header, "event_id");
    int scol = qt_csv_col_index(header, "stable");
    char num[64];
    size_t i;
    int changed = 0;
    (void)row_index;
    if (ev_col < 0 || scol < 0 || (size_t)ev_col >= fields->count || (size_t)scol >= fields->count) {
        return -1;
    }
    if (strcmp(fields->fields[scol], "yes") != 0) {
        if (qt_cell_set(fields, header, "stable", "yes") != 0) {
            return -1;
        }
        changed = 1;
    }
    if (fields->fields[ev_col][0] != '\0') {
        for (i = 0u; i < actx->model->manifest.event_count; ++i) {
            if (strcmp(actx->model->manifest.events[i].id, fields->fields[ev_col]) == 0) {
                (void)snprintf(num, sizeof(num), "%.10g",
                               actx->model->manifest.events[i].time_ms + 100000.0);
                if (qt_cell_set(fields, header, "event_time_ms", num) != 0) {
                    return -1;
                }
                changed = 1;
                break;
            }
        }
    }
    return changed;
}

static int qt_find_case_manifest(const char *samples_dir, const char *case_name, char *case_dir,
                                 char *manifest_path, char *err, size_t err_size)
{
    char paths[4][QT_PATH_MAX];
    size_t count = 0u;
    int found;

    found = qt_find_dir_by_name(samples_dir, case_name, case_dir, QT_PATH_MAX, err, err_size);
    if (found != 1) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "expected directory '%s' not found under '%s'", case_name,
                           samples_dir);
        }
        return -1;
    }
    if (qt_find_manifests(case_dir, paths, 4u, &count, err, err_size) != 0) {
        return -1;
    }
    if (count != 1u) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "case '%s' has %lu .ini manifests, expected 1", case_name,
                           (unsigned long)count);
        }
        return -1;
    }
    memcpy(manifest_path, paths[0], strlen(paths[0]) + 1u);
    return 0;
}

static void qt_manifest_edit_set(qt_lines *lines, const char *section, const char *key, const char *value,
                                 qa_ctx *ctx, const char *label)
{
    int rc = qt_ini_set_value(lines, section, key, value);
    QA_CHECK(ctx, rc == 0, "%s: failed to set [%s] %s=%s", label, section, key, value);
}

static int qt_rewrite_csv_with_rows(qt_lines *lines, const qt_csv_fields *header, const size_t *keep_indices,
                                    size_t keep_count, const double *new_times, const char **perturbations,
                                    const char **new_stables, const double *event_times)
{
    qt_lines out;
    size_t i;

    qt_lines_init(&out);
    if (qt_lines_insert(&out, 0u, lines->items[0]) != 0) {
        qt_lines_free(&out);
        return -1;
    }
    for (i = 0u; i < keep_count; ++i) {
        qt_csv_fields fields;
        qt_buf formatted;
        char num[64];
        if (qt_csv_parse_line(lines->items[keep_indices[i]], &fields) != 0) {
            qt_lines_free(&out);
            return -1;
        }
        if (new_times != NULL) {
            (void)snprintf(num, sizeof(num), "%.10g", new_times[i]);
            if (qt_cell_set(&fields, header, "time_ms", num) != 0) {
                qt_lines_free(&out);
                return -1;
            }
        }
        if (perturbations != NULL && perturbations[i] != NULL) {
            if (qt_cell_set(&fields, header, "perturbation", perturbations[i]) != 0) {
                qt_lines_free(&out);
                return -1;
            }
        }
        if (new_stables != NULL && new_stables[i] != NULL) {
            if (qt_cell_set(&fields, header, "stable", new_stables[i]) != 0) {
                qt_lines_free(&out);
                return -1;
            }
        }
        if (event_times != NULL) {
            (void)snprintf(num, sizeof(num), "%.10g", event_times[i]);
            if (qt_cell_set(&fields, header, "event_time_ms", num) != 0) {
                qt_lines_free(&out);
                return -1;
            }
        }
        if (qt_csv_format_line(&fields, &formatted) != 0 ||
            qt_lines_insert(&out, out.count, formatted.data != NULL ? formatted.data : "") != 0) {
            qt_buf_free(&formatted);
            qt_lines_free(&out);
            return -1;
        }
        qt_buf_free(&formatted);
    }
    qt_lines_free(lines);
    *lines = out;
    return 0;
}

static int qt_mutate_case(qa_ctx *ctx, const qt_family_expect *family, const char *neg_name,
                          const char *manifest_path, const qt_model *model, char *err, size_t err_size)
{
    qt_lines manifest_lines;
    size_t i;
    char label[160];

    (void)snprintf(label, sizeof(label), "mutate %s", neg_name);
    if (strcmp(neg_name, "neg_manifest_nonfinite") == 0) {
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        {
            char sec[128];
            (void)snprintf(sec, sizeof(sec), "event.%s", model->manifest.events[0].id);
            qt_manifest_edit_set(&manifest_lines, sec, "time_ms", "nan", ctx, label);
        }
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_no_events") == 0) {
        int removed;
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        removed = qt_ini_remove_sections_prefix(&manifest_lines, "event.");
        QA_CHECK(ctx, removed > 0, "%s: no event sections removed", label);
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_wrong_time_basis") == 0) {
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        qt_manifest_edit_set(&manifest_lines, "trace", "time_basis", "absolute_ms", ctx, label);
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_bad_header") == 0) {
        qt_lines lines;
        qt_csv_fields header;
        qt_buf formatted;
        if (qt_read_lines(model->csv_path, &lines, err, err_size) != 0) {
            return -1;
        }
        if (qt_csv_parse_line(lines.items[0], &header) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        {
            int col = qt_csv_col_index(&header, "time_ms");
            QA_CHECK(ctx, col >= 0, "%s: header time_ms missing", label);
            if (col >= 0) {
                (void)snprintf(header.fields[col], sizeof(header.fields[col]), "time_ms_bad");
            }
        }
        if (qt_csv_format_line(&header, &formatted) != 0 ||
            qt_lines_set(&lines, 0u, formatted.data) != 0) {
            qt_buf_free(&formatted);
            qt_lines_free(&lines);
            return -1;
        }
        qt_buf_free(&formatted);
        if (qt_write_lines(model->csv_path, &lines, err, err_size) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        qt_lines_free(&lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_bad_column_count") == 0) {
        qt_lines lines;
        qt_csv_fields fields;
        qt_buf formatted;
        if (qt_read_lines(model->csv_path, &lines, err, err_size) != 0) {
            return -1;
        }
        if (lines.count < 2u || qt_csv_parse_line(lines.items[1], &fields) != 0 || fields.count == 0u) {
            qt_lines_free(&lines);
            return -1;
        }
        --fields.count;
        if (qt_csv_format_line(&fields, &formatted) != 0 ||
            qt_lines_set(&lines, 1u, formatted.data) != 0) {
            qt_buf_free(&formatted);
            qt_lines_free(&lines);
            return -1;
        }
        qt_buf_free(&formatted);
        if (qt_write_lines(model->csv_path, &lines, err, err_size) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        qt_lines_free(&lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_ref_missing_reason_required") == 0) {
        const char *section = family->required_reference;
        qt_set_cells_ctx sc;
        int edits = 0;
        if (section == NULL) {
            return 0;
        }
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        qt_manifest_edit_set(&manifest_lines, section, "present", "no", ctx, label);
        qt_manifest_edit_set(&manifest_lines, section, "valid", "no", ctx, label);
        qt_manifest_edit_set(&manifest_lines, section, "missing_reason", "", ctx, label);
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        memset(&sc, 0, sizeof(sc));
        sc.arm = NULL;
        sc.names[0] = "reference_present";
        sc.values[0] = "no";
        sc.names[1] = "reference_valid";
        sc.values[1] = "no";
        sc.names[2] = "reference_independent";
        sc.values[2] = "no";
        sc.names[3] = "reference_missing";
        sc.values[3] = "";
        sc.count = 4u;
        if (qt_edit_csv_file(model->csv_path, qt_set_cells_cb, &sc, &edits, err, err_size) != 0) {
            return -1;
        }
        return 0;
    }

    if (strcmp(neg_name, "neg_value_nonfinite") == 0 || strcmp(neg_name, "neg_missing_values") == 0) {
        qt_value_ctx vc;
        int edits = 0;
        vc.side_value = NULL;
        vc.family = family;
        if (strcmp(neg_name, "neg_value_nonfinite") == 0) {
            vc.value = "nan";
            vc.side_value = "inf";
            vc.targets_only = 0;
        } else {
            vc.value = "";
            vc.targets_only = 1;
        }
        if (qt_edit_csv_file(model->csv_path, qt_value_cb, &vc, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        return 0;
    }
    if (strcmp(neg_name, "neg_out_of_order_time") == 0) {
        qt_lines lines;
        qt_csv_fields header;
        qt_csv_fields first;
        qt_csv_fields last;
        qt_buf formatted;
        double t0 = 0.0;
        char num[64];
        if (qt_read_lines(model->csv_path, &lines, err, err_size) != 0) {
            return -1;
        }
        if (lines.count < 3u || qt_csv_parse_line(lines.items[0], &header) != 0 ||
            qt_csv_parse_line(lines.items[1], &first) != 0 ||
            qt_csv_parse_line(lines.items[lines.count - 1u], &last) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        {
            int tcol = qt_csv_col_index(&header, "time_ms");
            if (tcol < 0 || (size_t)tcol >= first.count ||
                !qt_parse_double_strict(first.fields[tcol], &t0)) {
                qt_lines_free(&lines);
                return -1;
            }
        }
        (void)snprintf(num, sizeof(num), "%.10g", t0 - 10.0);
        if (qt_cell_set(&last, &header, "time_ms", num) != 0 ||
            qt_csv_format_line(&last, &formatted) != 0 ||
            qt_lines_set(&lines, lines.count - 1u, formatted.data) != 0) {
            qt_buf_free(&formatted);
            qt_lines_free(&lines);
            return -1;
        }
        qt_buf_free(&formatted);
        if (qt_write_lines(model->csv_path, &lines, err, err_size) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        qt_lines_free(&lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_duplicate_arm_frame") == 0) {
        qt_lines lines;
        size_t i;
        int last_b = -1;
        qt_csv_fields header;
        qt_csv_fields fields;
        int arm_col;
        if (qt_read_lines(model->csv_path, &lines, err, err_size) != 0) {
            return -1;
        }
        if (lines.count < 2u || qt_csv_parse_line(lines.items[0], &header) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        arm_col = qt_csv_col_index(&header, "arm");
        for (i = 1u; i < lines.count; ++i) {
            if (qt_csv_parse_line(lines.items[i], &fields) != 0 || arm_col < 0) {
                qt_lines_free(&lines);
                return -1;
            }
            if ((size_t)arm_col < fields.count && strcmp(fields.fields[arm_col], "B") == 0) {
                last_b = (int)i;
            }
        }
        QA_CHECK(ctx, last_b >= 0, "%s: no B row to duplicate", label);
        if (last_b < 0 || qt_lines_insert(&lines, lines.count, lines.items[last_b]) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        if (qt_write_lines(model->csv_path, &lines, err, err_size) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        qt_lines_free(&lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_scene_mismatch") == 0 || strcmp(neg_name, "neg_unknown_event_ref") == 0 ||
        strcmp(neg_name, "neg_missing_fields") == 0) {
        qt_set_cells_ctx sc;
        int edits = 0;
        memset(&sc, 0, sizeof(sc));
        if (strcmp(neg_name, "neg_scene_mismatch") == 0) {
            sc.arm = NULL;
            sc.names[0] = "scene";
            sc.values[0] = "qa_scene_mismatch";
            sc.count = 1u;
        } else if (strcmp(neg_name, "neg_unknown_event_ref") == 0) {
            sc.arm = NULL;
            sc.names[0] = "event_id";
            sc.values[0] = "qa_unknown_event";
            sc.count = 1u;
        } else {
            sc.arm = "B";
            sc.names[0] = "missing_fields";
            sc.values[0] = family->targets[0].id;
            sc.count = 1u;
        }
        if (qt_edit_csv_file(model->csv_path, qt_set_cells_cb, &sc, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        /* scene/event mutations should touch only one row to stay targeted. */
        if (strcmp(neg_name, "neg_scene_mismatch") == 0 || strcmp(neg_name, "neg_unknown_event_ref") == 0) {
            /* Keep this simple: all rows now mismatch; still a parseable format violation. */
        }
        return 0;
    }
    if (strcmp(neg_name, "neg_ineffective") == 0 || strcmp(neg_name, "neg_readback_conflict") == 0 ||
        strcmp(neg_name, "neg_hardware_unknown") == 0) {
        qt_set_cells_ctx sc;
        int edits = 0;
        const char *rb;
        const char *app;
        const char *eff;
        const char *rbok;
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        if (strcmp(neg_name, "neg_ineffective") == 0) {
            rb = "none";
            app = "none";
            eff = "no";
            rbok = "no";
        } else if (strcmp(neg_name, "neg_readback_conflict") == 0) {
            rb = model->manifest.arm_cfg[1][1];
            app = "qa_applied_mismatch";
            eff = "yes";
            rbok = "yes";
        } else {
            rb = "unknown";
            app = "unknown";
            eff = "unknown";
            rbok = "unknown";
        }
        qt_manifest_edit_set(&manifest_lines, "arm_b", "config_readback", rb, ctx, label);
        qt_manifest_edit_set(&manifest_lines, "arm_b", "config_applied", app, ctx, label);
        qt_manifest_edit_set(&manifest_lines, "arm_b", "effective", eff, ctx, label);
        qt_manifest_edit_set(&manifest_lines, "arm_b", "readback_ok", rbok, ctx, label);
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        memset(&sc, 0, sizeof(sc));
        sc.arm = "B";
        sc.names[0] = "config_readback";
        sc.values[0] = rb;
        sc.names[1] = "config_applied";
        sc.values[1] = app;
        sc.names[2] = "effective";
        sc.values[2] = eff;
        sc.names[3] = "readback_ok";
        sc.values[3] = rbok;
        sc.count = 4u;
        if (qt_edit_csv_file(model->csv_path, qt_set_cells_cb, &sc, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        return 0;
    }
    if (strcmp(neg_name, "neg_stable_target_failed") == 0) {
        qt_worse_ctx wc;
        size_t i;
        int edits = 0;
        memset(&wc, 0, sizeof(wc));
        wc.family = family;
        for (i = 0u; i < family->target_count; ++i) {
            qt_target_failed_values(family, i, &wc.a_val[i], &wc.b_val[i]);
        }
        if (qt_edit_csv_file(model->csv_path, qt_target_worse_cb, &wc, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        return 0;
    }
    if (strcmp(neg_name, "neg_stable_event_unaligned") == 0) {
        qt_align_ctx ac;
        int edits = 0;
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        for (i = 0u; i < model->manifest.event_count; ++i) {
            char sec[128];
            char num[64];
            (void)snprintf(sec, sizeof(sec), "event.%s", model->manifest.events[i].id);
            (void)snprintf(num, sizeof(num), "%.10g", model->manifest.events[i].time_ms + 100000.0);
            qt_manifest_edit_set(&manifest_lines, sec, "time_ms", num, ctx, label);
        }
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        ac.model = model;
        if (qt_edit_csv_file(model->csv_path, qt_align_cb, &ac, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        return 0;
    }
    if (strcmp(neg_name, "neg_short_log") == 0) {
        qt_lines lines;
        qt_csv_fields header;
        size_t first_a = 0u;
        size_t first_b = 0u;
        int have_a = 0;
        int have_b = 0;
        size_t keep[2];
        double new_times[2];
        const char *perts[2];
        double pre_time;
        double tol = model->manifest.has_sync_tolerance ? (double)model->manifest.sync_tolerance_ms : 0.0;
        double event_time = model->manifest.event_count > 0u && model->manifest.events[0].time_valid
                                ? model->manifest.events[0].time_ms
                                : 1000.0;
        size_t i;
        pre_time = event_time - tol - 100.0;
        if (qt_read_lines(model->csv_path, &lines, err, err_size) != 0) {
            return -1;
        }
        if (lines.count < 3u || qt_csv_parse_line(lines.items[0], &header) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        for (i = 1u; i < lines.count; ++i) {
            qt_csv_fields f;
            int arm_col;
            if (qt_csv_parse_line(lines.items[i], &f) != 0) {
                qt_lines_free(&lines);
                return -1;
            }
            arm_col = qt_csv_col_index(&header, "arm");
            if (arm_col < 0 || (size_t)arm_col >= f.count) {
                qt_lines_free(&lines);
                return -1;
            }
            if (strcmp(f.fields[arm_col], "A") == 0 && !have_a) {
                first_a = i;
                have_a = 1;
            } else if (strcmp(f.fields[arm_col], "B") == 0 && !have_b) {
                first_b = i;
                have_b = 1;
            }
        }
        if (!have_a || !have_b) {
            qt_lines_free(&lines);
            return -1;
        }
        if (first_a < first_b) {
            keep[0] = first_a;
            keep[1] = first_b;
        } else {
            keep[0] = first_b;
            keep[1] = first_a;
        }
        new_times[0] = pre_time;
        new_times[1] = pre_time;
        perts[0] = "no";
        perts[1] = "no";
        if (qt_rewrite_csv_with_rows(&lines, &header, keep, 2u, new_times, perts, NULL, NULL) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        if (qt_write_lines(model->csv_path, &lines, err, err_size) != 0) {
            qt_lines_free(&lines);
            return -1;
        }
        qt_lines_free(&lines);
        return 0;
    }
    if (strcmp(neg_name, "neg_missing_reference") == 0 ||
        strcmp(neg_name, "neg_invalid_reference") == 0 ||
        strcmp(neg_name, "neg_nonindependent_reference") == 0 ||
        strcmp(neg_name, "neg_ref_missing_reason_note") == 0) {
        const char *section = family->required_reference;
        const char *marker;
        qt_set_cells_ctx sc;
        int edits = 0;
        if (section == NULL) {
            return 0;
        }
        if (qt_read_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            return -1;
        }
        memset(&sc, 0, sizeof(sc));
        sc.arm = NULL;
        if (strcmp(neg_name, "neg_missing_reference") == 0) {
            int removed = qt_ini_remove_section(&manifest_lines, section);
            QA_CHECK(ctx, removed == 1, "%s: reference section %s not removed", label, section);
            sc.names[0] = "reference_present";
            sc.values[0] = "no";
            sc.names[1] = "reference_valid";
            sc.values[1] = "no";
            sc.names[2] = "reference_independent";
            sc.values[2] = "no";
            sc.names[3] = "reference_missing";
            sc.values[3] = "qa_missing_reference";
            sc.count = 4u;
        } else if (strcmp(neg_name, "neg_invalid_reference") == 0) {
            marker = "qa_invalid_reference";
            qt_manifest_edit_set(&manifest_lines, section, "present", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "valid", "no", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "independent", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "missing_reason", marker, ctx, label);
            sc.names[0] = "reference_present";
            sc.values[0] = "yes";
            sc.names[1] = "reference_valid";
            sc.values[1] = "no";
            sc.names[2] = "reference_independent";
            sc.values[2] = "yes";
            sc.names[3] = "reference_missing";
            sc.values[3] = marker;
            sc.count = 4u;
        } else if (strcmp(neg_name, "neg_nonindependent_reference") == 0) {
            marker = "qa_non_independent_reference";
            qt_manifest_edit_set(&manifest_lines, section, "present", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "valid", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "independent", "no", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "missing_reason", marker, ctx, label);
            sc.names[0] = "reference_present";
            sc.values[0] = "yes";
            sc.names[1] = "reference_valid";
            sc.values[1] = "yes";
            sc.names[2] = "reference_independent";
            sc.values[2] = "no";
            sc.names[3] = "reference_missing";
            sc.values[3] = marker;
            sc.count = 4u;
        } else {
            marker = "qa_missing_reason_marker";
            qt_manifest_edit_set(&manifest_lines, section, "present", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "valid", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "independent", "yes", ctx, label);
            qt_manifest_edit_set(&manifest_lines, section, "missing_reason", marker, ctx, label);
            sc.names[0] = "reference_present";
            sc.values[0] = "yes";
            sc.names[1] = "reference_valid";
            sc.values[1] = "yes";
            sc.names[2] = "reference_independent";
            sc.values[2] = "yes";
            sc.names[3] = "reference_missing";
            sc.values[3] = marker;
            sc.count = 4u;
        }
        if (qt_write_lines(manifest_path, &manifest_lines, err, err_size) != 0) {
            qt_lines_free(&manifest_lines);
            return -1;
        }
        qt_lines_free(&manifest_lines);
        if (qt_edit_csv_file(model->csv_path, qt_set_cells_cb, &sc, &edits, err, err_size) != 0) {
            return -1;
        }
        QA_CHECK(ctx, edits > 0, "%s: no rows edited", label);
        return 0;
    }
    (void)label;
    return -1;
}

static int qt_negative_is_input_error(const char *neg_name)
{
    return strcmp(neg_name, "neg_bad_header") == 0 || strcmp(neg_name, "neg_bad_column_count") == 0 ||
           strcmp(neg_name, "neg_manifest_nonfinite") == 0 || strcmp(neg_name, "neg_no_events") == 0 ||
           strcmp(neg_name, "neg_wrong_time_basis") == 0 ||
           strcmp(neg_name, "neg_ref_missing_reason_required") == 0;
}

static int qt_negative_is_format_violation(const char *neg_name)
{
    return strcmp(neg_name, "neg_out_of_order_time") == 0 ||
           strcmp(neg_name, "neg_duplicate_arm_frame") == 0 ||
           strcmp(neg_name, "neg_scene_mismatch") == 0 ||
           strcmp(neg_name, "neg_unknown_event_ref") == 0;
}

static int qt_negative_is_ref_case(const char *neg_name)
{
    return strcmp(neg_name, "neg_missing_reference") == 0 ||
           strcmp(neg_name, "neg_invalid_reference") == 0 ||
           strcmp(neg_name, "neg_nonindependent_reference") == 0 ||
           strcmp(neg_name, "neg_ref_missing_reason_note") == 0 ||
           strcmp(neg_name, "neg_ref_missing_reason_required") == 0;
}

static void qt_check_ref_reason(qa_ctx *ctx, const char *label, const qt_report *report,
                                const qt_family_expect *family, const char *neg_name)
{
    const char *suffix = family->required_reference;
    const char *dot = suffix != NULL ? strchr(suffix, '.') : NULL;
    const char *reason = report->summary.controlled_ab_reason;
    const char *all = report->summary_text != NULL ? report->summary_text : "";
    if (dot != NULL) {
        suffix = dot + 1;
    }
    if (suffix == NULL) {
        return;
    }
    /* The contract requires the missing/invalid reference state to be
     * preserved in the report (references:/frame_reference_missing lines or
     * reason text); trace_io may surface a per-frame marker instead of the
     * manifest reference name, so accept either the name or the test marker
     * actually written into the mutated frames. */
    QA_CHECK(ctx, qt_str_contains(all, suffix) || qt_str_contains(all, "qa_missing_reference") ||
                      qt_str_contains(all, "qa_invalid_reference") ||
                      qt_str_contains(all, "qa_non_independent_reference") ||
                      qt_str_contains(all, "qa_missing_reason_marker") ||
                      qt_str_contains(all, "frame_reference_"),
             "%s: report does not preserve reference name/missing marker '%s' (reason=%s)", label, suffix,
             reason);
    if (strcmp(neg_name, "neg_missing_reference") == 0) {
        QA_CHECK(ctx, qt_str_contains(all, "missing") || qt_str_contains(all, "unavailable") ||
                          qt_str_contains(all, "absent") || qt_str_contains(all, "not_present"),
                 "%s: missing reference status not explained (reason=%s)", label, reason);
    } else if (strcmp(neg_name, "neg_invalid_reference") == 0) {
        QA_CHECK(ctx, qt_str_contains(all, "invalid") || qt_str_contains(all, "qa_invalid_reference"),
                 "%s: invalid reference status not preserved (reason=%s)", label, reason);
    } else if (strcmp(neg_name, "neg_nonindependent_reference") == 0) {
        QA_CHECK(ctx, qt_str_contains(all, "independ") ||
                          qt_str_contains(all, "qa_non_independent_reference"),
                 "%s: non-independent reference status not preserved (reason=%s)", label, reason);
    } else if (strcmp(neg_name, "neg_ref_missing_reason_note") == 0) {
        QA_CHECK(ctx, qt_str_contains(all, "qa_missing_reason_marker") ||
                          qt_str_contains(all, "reason") || qt_str_contains(all, "missing_reason"),
                 "%s: non-empty missing_reason not preserved (reason=%s)", label, reason);
    }
}

static const char *qt_required_ref_suffix(const qt_family_expect *family)
{
    const char *dot;
    if (family == NULL || family->required_reference == NULL) {
        return NULL;
    }
    dot = strchr(family->required_reference, '.');
    return dot != NULL ? dot + 1 : family->required_reference;
}

static void qt_check_positive_ref_state(qa_ctx *ctx, const char *label, const qt_report *report,
                                        const qt_family_expect *family, const qt_facts *facts)
{
    const char *suffix = qt_required_ref_suffix(family);
    const char *all;
    if (suffix == NULL || facts->refs_ok) {
        return;
    }
    all = report->summary_text != NULL ? report->summary_text : "";
    QA_CHECK(ctx, qt_str_contains(all, suffix) || qt_str_contains(all, "frame_reference_") ||
                     qt_str_contains(all, "references:"),
             "%s: missing/invalid reference status must preserve reference name/state '%s' (summary=%s)",
             label, suffix, all);
    QA_CHECK(ctx, qt_str_contains(all, "missing") || qt_str_contains(all, "invalid") ||
                     qt_str_contains(all, "independ") || qt_str_contains(all, "unavailable") ||
                     qt_str_contains(all, "not_present") || qt_str_contains(all, "reason"),
             "%s: missing/invalid reference state not explained (summary=%s)", label, all);
}

static int qt_validate_positive_fixture(qa_ctx *ctx, const qt_family_expect *family, qt_behavior behavior,
                                        const qt_model *model, const qt_facts *facts)
{
    const char *label = family->token;
    const qt_case_expect *ce = qt_case_expectation(family, behavior);
    int anomaly;
    int insufficient;

    QA_CHECK(ctx, ce != NULL, "%s: missing frozen case expectation", label);
    if (ce == NULL) {
        return -1;
    }
    QA_CHECK(ctx, strcmp(model->manifest.module_token, family->token) == 0,
             "%s/%s: manifest module '%s' mismatch", label, qt_behavior_name(behavior),
             model->manifest.module_token);
    QA_CHECK(ctx, strcmp(model->manifest.provenance, "synthetic_selfcheck") == 0,
             "%s/%s: provenance '%s' must be synthetic_selfcheck", label, qt_behavior_name(behavior),
             model->manifest.provenance);
    QA_CHECK(ctx, facts->log_format_valid, "%s/%s: generated fixture is not valid log format: %s", label,
             qt_behavior_name(behavior), facts->log_format_reason);
    /* Coordinator ruling: every synthetic_selfcheck case reports hardware_evidence=unverified. */
    QA_CHECK(ctx, facts->hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
             "%s/%s: synthetic hardware_evidence must derive unverified (got %s)", label,
             qt_behavior_name(behavior), isp_eval_trace_hw_outcome_name(facts->hardware_evidence));
    QA_CHECK(ctx, facts->controlled_ab == ce->controlled_ab,
             "%s/%s: input facts controlled_ab=%s != frozen matrix %s", label, qt_behavior_name(behavior),
             isp_eval_trace_effect_outcome_name(facts->controlled_ab),
             isp_eval_trace_effect_outcome_name(ce->controlled_ab));
    if (ce->side_mode == QT_SIDE_FIXED) {
        QA_CHECK(ctx, facts->side_effect == ce->side_effect,
                 "%s/%s: input facts side_effect=%s != frozen matrix %s", label, qt_behavior_name(behavior),
                 isp_eval_side_effect_name(facts->side_effect), isp_eval_side_effect_name(ce->side_effect));
    }
    if (behavior == QT_BEHAVIOR_NORMAL) {
        QA_CHECK(ctx, facts->required_columns_ok, "%s: normal fixture missing metrics: %s", label,
                 facts->required_columns_reason);
        QA_CHECK(ctx, facts->refs_ok, "%s: normal fixture required reference invalid: %s", label,
                 facts->refs_reason);
        QA_CHECK(ctx, !facts->missing_fields_any && !facts->missing_values_any,
                 "%s: normal fixture has missing fields/values", label);
        QA_CHECK(ctx, facts->alignment_ok && facts->has_effect_window,
                 "%s: normal fixture not event-relative-time aligned: %s", label, facts->alignment_reason);
        if (family->family_class != QT_CLASS_DUMMY) {
            QA_CHECK(ctx, facts->execution_hw == ISP_EVAL_TRACE_HW_CONFIRMED,
                     "%s: normal fixture execution/readback evidence not complete/consistent (got %s, %s)",
                     label, isp_eval_trace_hw_outcome_name(facts->execution_hw), facts->hardware_reason);
        } else {
            QA_CHECK(ctx, facts->target_values_ok[0] && facts->target_column_present[0],
                     "%s: dummy normal fixture lacks finite capability marker value", label);
        }
    } else if (behavior == QT_BEHAVIOR_SIDEFX) {
        if (strcmp(family->token, "bypass") == 0) {
            QA_CHECK(ctx, facts->execution_hw == ISP_EVAL_TRACE_HW_CONTRADICTED ||
                              facts->execution_hw == ISP_EVAL_TRACE_HW_NOT_CONFIRMED,
                     "%s: S02 sidefx must encode readback/applied mismatch or ineffective execution (execution_hw=%s)", label,
                     isp_eval_trace_hw_outcome_name(facts->execution_hw));
        } else if (family->family_class == QT_CLASS_CONTROLLED_AB) {
            QA_CHECK(ctx, facts->execution_hw == ISP_EVAL_TRACE_HW_CONFIRMED,
                     "%s: controlled sidefx fixture execution evidence must stay consistent (got %s)", label,
                     isp_eval_trace_hw_outcome_name(facts->execution_hw));
        } else {
            anomaly = facts->execution_hw != ISP_EVAL_TRACE_HW_CONFIRMED ||
                      facts->side_effect == ISP_EVAL_SIDE_EFFECT_COST || !facts->refs_ok ||
                      facts->missing_fields_any || facts->missing_values_any ||
                      facts->target_worse_count > 0;
            QA_CHECK(ctx, anomaly,
                     "%s: sidefx anomaly fixture shows neither malformed/inconsistent execution nor "
                     "side-effect cost (exec=%s side=%s)",
                     label, isp_eval_trace_hw_outcome_name(facts->execution_hw),
                     isp_eval_side_effect_name(facts->side_effect));
        }
    } else {
        if (strcmp(family->token, "bypass") == 0) {
            insufficient = !facts->refs_ok || facts->missing_fields_any || facts->missing_values_any;
            QA_CHECK(ctx, insufficient,
                     "%s: S02 nochange must encode missing independent evidence (refs_ok=%d)", label,
                     facts->refs_ok);
        } else if (family->family_class == QT_CLASS_CONTROLLED_AB) {
            QA_CHECK(ctx, facts->refs_ok && facts->required_columns_ok &&
                              !facts->missing_fields_any && !facts->missing_values_any &&
                              facts->alignment_ok && facts->has_effect_window &&
                              facts->execution_hw == ISP_EVAL_TRACE_HW_CONFIRMED,
                     "%s: nochange fixture must be a complete valid no-change observation", label);
        } else {
            insufficient = !facts->refs_ok || facts->missing_fields_any || facts->missing_values_any ||
                           facts->execution_hw != ISP_EVAL_TRACE_HW_CONFIRMED;
            QA_CHECK(ctx, insufficient,
                     "%s: nochange fixture must encode insufficient evidence (refs_ok=%d exec=%s)", label,
                     facts->refs_ok, isp_eval_trace_hw_outcome_name(facts->execution_hw));
        }
    }
    return 0;
}

static int qt_validate_positive_report(qa_ctx *ctx, const qt_family_expect *family, qt_behavior behavior,
                                       const char *report_dir, const qt_model *model, const qt_facts *facts)
{
    qt_report *report = NULL;
    char err[256];
    char label[160];
    int strict_metrics;
    int require_improvement;
    int require_nochange;
    int require_worse;
    int require_sidefx_cost;
    int require_sidefx_clean;
    size_t i;
    int all_targets_ok = 1;
    const qt_case_expect *ce = qt_case_expectation(family, behavior);
    const char *expected_side;

    (void)snprintf(label, sizeof(label), "qa_trace.%s/%s", family->token, qt_behavior_name(behavior));
    if (ce == NULL) {
        QA_CHECK(ctx, 0, "%s: missing frozen case expectation", label);
        return -1;
    }
    err[0] = '\0';
    if (qt_report_load(report_dir, &report, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot load report: %s", label, err);
        return -1;
    }
    if (qt_report_validate_structure(report, family->token, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: report structure invalid: %s", label, err);
    }
    if (qt_report_validate_metadata(report, model, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: report metadata mismatch: %s", label, err);
    }
    QA_CHECK(ctx, strcmp(report->summary.log_format, "valid") == 0,
             "%s: log_format '%s' expected valid", label, report->summary.log_format);
    QA_CHECK(ctx, strcmp(report->summary.controlled_ab,
                         isp_eval_trace_effect_outcome_name(ce->controlled_ab)) == 0,
             "%s: controlled_ab '%s' expected '%s'", label, report->summary.controlled_ab,
             isp_eval_trace_effect_outcome_name(ce->controlled_ab));
    QA_CHECK(ctx, strcmp(report->summary.hardware_evidence,
                         "unverified") == 0,
             "%s: synthetic hardware_evidence '%s' expected unverified", label,
             report->summary.hardware_evidence);
    expected_side = isp_eval_side_effect_name(ce->side_mode == QT_SIDE_FIXED ? ce->side_effect
                                                                             : facts->side_effect);
    QA_CHECK(ctx, strcmp(report->summary.side_effect, expected_side) == 0,
             "%s: side_effect '%s' expected '%s'", label, report->summary.side_effect, expected_side);
    if (family->family_class == QT_CLASS_DUMMY) {
        QA_CHECK(ctx, qt_str_contains(report->summary.controlled_ab_reason, "capability_only_unverified"),
                 "%s: DUMMY controlled_ab_reason must contain capability_only_unverified (got '%s')", label,
                 report->summary.controlled_ab_reason);
    }
    qt_check_positive_ref_state(ctx, label, report, family, facts);
    for (i = 0u; i < family->target_count; ++i) {
        if (!facts->target_values_ok[i]) {
            all_targets_ok = 0;
        }
    }
    strict_metrics = facts->log_format_valid && facts->required_columns_ok && facts->refs_ok &&
                     !facts->missing_values_any && !facts->missing_fields_any && all_targets_ok &&
                     (!family->has_side_effect_metric || facts->sidefx_values_ok) &&
                     (family->family_class == QT_CLASS_DUMMY ||
                      facts->execution_hw == ISP_EVAL_TRACE_HW_CONFIRMED);
    require_improvement = ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED;
    require_nochange = ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
    require_worse = ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE;
    require_sidefx_cost = ce->side_mode == QT_SIDE_FIXED && family->has_side_effect_metric &&
                          ce->side_effect == ISP_EVAL_SIDE_EFFECT_COST;
    require_sidefx_clean = ce->side_mode == QT_SIDE_FIXED && family->has_side_effect_metric &&
                           ce->side_effect == ISP_EVAL_SIDE_EFFECT_CLEAN;
    err[0] = '\0';
    if (qt_report_check_semantics(report, family, facts, strict_metrics, require_improvement,
                                  require_nochange, require_worse, require_sidefx_cost, require_sidefx_clean,
                                  err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: report metric semantics failed: %s", label, err);
    } else {
        QA_CHECK(ctx, 1, "%s semantics ok", label);
    }
    qt_report_free(report);
    return 0;
}

static int qt_validate_positive_case(qa_ctx *ctx, const qt_family_expect *family, qt_behavior behavior,
                                     const char *cli_exe, const char *manifest_path, const char *report_dir)
{
    qt_model *model = NULL;
    qt_facts facts;
    char err[256];
    char label[160];
    int rc;

    (void)snprintf(label, sizeof(label), "qa_trace.%s/%s", family->token, qt_behavior_name(behavior));
    err[0] = '\0';
    if (qt_model_load(manifest_path, &model, err, sizeof(err)) != 0 || model == NULL) {
        QA_CHECK(ctx, 0, "%s: cannot load fixture manifest: %s", label, err);
        return -1;
    }
    qt_model_derive_facts(model, family, &facts);
    qt_validate_positive_fixture(ctx, family, behavior, model, &facts);
    if (qt_remove_tree(report_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot clean report dir: %s", label, err);
        qt_model_free(model);
        return -1;
    }
    rc = qt_run_trace_cli(cli_exe, manifest_path, report_dir, err, sizeof(err));
    QA_CHECK(ctx, rc == 0, "%s: CLI exit=%d expected 0 (%s)", label, rc, err);
    if (rc == 0) {
        qt_validate_positive_report(ctx, family, behavior, report_dir, model, &facts);
    }
    qt_model_free(model);
    return rc == 0 ? 0 : -1;
}

static int qt_validate_negative_case(qa_ctx *ctx, const qt_family_expect *family, const char *neg_name,
                                     const char *cli_exe, const char *manifest_path, const char *report_dir)
{
    qt_model *model = NULL;
    qt_report *report = NULL;
    qt_facts facts;
    char err[256];
    char label[200];
    int input_error = qt_negative_is_input_error(neg_name);
    int format_violation = qt_negative_is_format_violation(neg_name);
    int rc;

    (void)snprintf(label, sizeof(label), "qa_trace.%s/%s", family->token, neg_name);
    err[0] = '\0';
    if (qt_remove_tree(report_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot clean report dir: %s", label, err);
        return -1;
    }
    rc = qt_run_trace_cli(cli_exe, manifest_path, report_dir, err, sizeof(err));
    if (input_error) {
        char summary_path[QT_PATH_MAX];
        char csv_path[QT_PATH_MAX];
        char crops_path[QT_PATH_MAX];
        QA_CHECK(ctx, rc == 3, "%s: exit=%d expected 3", label, rc);
        (void)qt_path_join(summary_path, sizeof(summary_path), report_dir, "summary.txt");
        (void)qt_path_join(csv_path, sizeof(csv_path), report_dir, "metrics.csv");
        (void)qt_path_join(crops_path, sizeof(crops_path), report_dir, "crops");
        QA_CHECK(ctx, !qt_file_exists(summary_path), "%s: summary.txt written on input error", label);
        QA_CHECK(ctx, !qt_file_exists(csv_path), "%s: metrics.csv written on input error", label);
        QA_CHECK(ctx, !qt_dir_exists(crops_path), "%s: crops dir created on input error", label);
        return 0;
    }
    QA_CHECK(ctx, rc == 0, "%s: exit=%d expected 0 with report", label, rc);
    if (rc != 0) {
        return -1;
    }
    if (qt_model_load(manifest_path, &model, err, sizeof(err)) != 0 || model == NULL) {
        QA_CHECK(ctx, 0, "%s: cannot load mutated manifest: %s", label, err);
        return -1;
    }
    qt_model_derive_facts(model, family, &facts);
    if (format_violation) {
        QA_CHECK(ctx, !facts.log_format_valid, "%s: mutation unexpectedly kept log_format valid", label);
    } else {
        QA_CHECK(ctx, facts.log_format_valid, "%s: semantic mutation must remain parseable/valid format: %s",
                 label, facts.log_format_reason);
    }
    err[0] = '\0';
    if (qt_report_load(report_dir, &report, err, sizeof(err)) != 0 || report == NULL) {
        QA_CHECK(ctx, 0, "%s: cannot load report: %s", label, err);
        qt_model_free(model);
        return -1;
    }
    if (qt_report_validate_structure(report, family->token, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: report structure invalid: %s", label, err);
    }
    if (qt_report_validate_metadata(report, model, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: report metadata mismatch: %s", label, err);
    }
    if (format_violation) {
        QA_CHECK(ctx, strcmp(report->summary.log_format, "invalid") == 0 ||
                          strcmp(report->summary.log_format, "unverified") == 0,
                 "%s: log_format '%s' expected invalid|unverified", label, report->summary.log_format);
    } else {
        QA_CHECK(ctx, strcmp(report->summary.log_format,
                             isp_eval_trace_format_outcome_name(facts.log_format)) == 0,
                 "%s: log_format '%s' expected '%s'", label, report->summary.log_format,
                 isp_eval_trace_format_outcome_name(facts.log_format));
    }
    QA_CHECK(ctx, strcmp(report->summary.controlled_ab,
                         isp_eval_trace_effect_outcome_name(facts.controlled_ab)) == 0,
             "%s: controlled_ab '%s' expected '%s'", label, report->summary.controlled_ab,
             isp_eval_trace_effect_outcome_name(facts.controlled_ab));
    QA_CHECK(ctx, strcmp(report->summary.hardware_evidence,
                         isp_eval_trace_hw_outcome_name(facts.hardware_evidence)) == 0,
             "%s: hardware_evidence '%s' expected '%s'", label, report->summary.hardware_evidence,
             isp_eval_trace_hw_outcome_name(facts.hardware_evidence));
    if (family->family_class == QT_CLASS_DUMMY) {
        QA_CHECK(ctx, strcmp(report->summary.side_effect, "unmeasured") == 0,
                 "%s: DUMMY side_effect must be unmeasured (got '%s')", label, report->summary.side_effect);
        if (!format_violation) {
            QA_CHECK(ctx, qt_str_contains(report->summary.controlled_ab_reason, "capability_only_unverified"),
                     "%s: DUMMY controlled_ab_reason must contain capability_only_unverified (got '%s')",
                     label, report->summary.controlled_ab_reason);
        }
    }
    if (qt_negative_is_ref_case(neg_name) && !input_error) {
        qt_check_ref_reason(ctx, label, report, family, neg_name);
    }
    if (strcmp(neg_name, "neg_value_nonfinite") == 0 || strcmp(neg_name, "neg_missing_values") == 0) {
        QA_CHECK(ctx, facts.bad_value_any || facts.missing_values_any,
                 "%s: fixture facts did not record missing/illegal value", label);
        QA_CHECK(ctx, strcmp(report->summary.controlled_ab, "unverified") == 0,
                 "%s: missing/non-finite value must yield controlled_ab=unverified", label);
    }
    if (strcmp(neg_name, "neg_missing_fields") == 0) {
        QA_CHECK(ctx, facts.missing_fields_any, "%s: fixture missing_fields not recorded", label);
        QA_CHECK(ctx, !facts.log_format_valid || facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
                 "%s: non-empty missing_fields must not yield an effect", label);
    }
    if (strcmp(neg_name, "neg_stable_target_failed") == 0 && family->family_class == QT_CLASS_CONTROLLED_AB) {
        QA_CHECK(ctx, facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE,
                 "%s: mutated target facts expected worse (got %s)", label,
                 isp_eval_trace_effect_outcome_name(facts.controlled_ab));
    }
    if (strcmp(neg_name, "neg_stable_event_unaligned") == 0) {
        QA_CHECK(ctx, facts.log_format_valid && !facts.alignment_ok,
                 "%s: unaligned mutation should keep format valid and break alignment", label);
        QA_CHECK(ctx, facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
                 "%s: unaligned event must not yield effect", label);
    }
    if (strcmp(neg_name, "neg_ineffective") == 0 && family->family_class != QT_CLASS_DUMMY) {
        QA_CHECK(ctx, facts.execution_hw == ISP_EVAL_TRACE_HW_NOT_CONFIRMED,
                 "%s: ineffective mutation expected logical execution not_confirmed (got %s)", label,
                 isp_eval_trace_hw_outcome_name(facts.execution_hw));
        QA_CHECK(ctx, facts.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
                 "%s: synthetic hardware_evidence must stay unverified", label);
    }
    if (strcmp(neg_name, "neg_readback_conflict") == 0 && family->family_class != QT_CLASS_DUMMY) {
        QA_CHECK(ctx, facts.execution_hw == ISP_EVAL_TRACE_HW_CONTRADICTED,
                 "%s: conflict mutation expected logical execution contradicted (got %s)", label,
                 isp_eval_trace_hw_outcome_name(facts.execution_hw));
        QA_CHECK(ctx, facts.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
                 "%s: synthetic hardware_evidence must stay unverified", label);
    }
    if (strcmp(neg_name, "neg_hardware_unknown") == 0) {
        QA_CHECK(ctx, facts.execution_hw == ISP_EVAL_TRACE_HW_UNVERIFIED,
                 "%s: unknown hardware evidence must derive logical execution unverified", label);
        QA_CHECK(ctx, facts.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
                 "%s: synthetic hardware_evidence must stay unverified", label);
    }
    if (strcmp(neg_name, "neg_short_log") == 0) {
        QA_CHECK(ctx, facts.log_format_valid && !facts.has_effect_window,
                 "%s: short log should keep format valid without effect window", label);
        QA_CHECK(ctx, facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
                 "%s: short log must not yield effect", label);
    }
    if (qt_negative_is_ref_case(neg_name) && !input_error && family->family_class != QT_CLASS_DUMMY) {
        QA_CHECK(ctx, facts.log_format_valid && !facts.refs_ok &&
                          facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
                 "%s: reference negative facts incorrect (format=%d refs=%d ctrl=%s)", label,
                 facts.log_format_valid, facts.refs_ok,
                 isp_eval_trace_effect_outcome_name(facts.controlled_ab));
        QA_CHECK(ctx, facts.execution_hw == ISP_EVAL_TRACE_HW_CONFIRMED,
                 "%s: missing/invalid independent reference must not alter readback/applied/effective fields (got %s)",
                 label, isp_eval_trace_hw_outcome_name(facts.execution_hw));
        QA_CHECK(ctx, facts.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
                 "%s: synthetic hardware_evidence must stay unverified", label);
    }
    {
        int strict = 0;
        int req_imp = 0;
        int req_nochg = 0;
        int req_worse = (!format_violation && family->family_class == QT_CLASS_CONTROLLED_AB &&
                         facts.controlled_ab == ISP_EVAL_TRACE_EFFECT_WORSE);
        /* When log_format != valid, trace_io does not invoke the evaluator and
         * the report may legitimately carry an empty metrics list; required
         * metric/role checks apply only to reports that evaluated the module. */
        if (facts.log_format_valid) {
            err[0] = '\0';
            if (qt_report_check_semantics(report, family, &facts, strict, req_imp, req_nochg, req_worse, 0,
                                          0, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: report metric semantics failed: %s", label, err);
            }
        }
    }
    qt_report_free(report);
    qt_model_free(model);
    return 0;
}

int qt_run_module_suite(const qt_family_expect *family, const char *cli_exe, const char *synth_exe,
                        const char *work_dir)
{
    qa_ctx ctx;
    char label[160];
    char samples_dir[QT_PATH_MAX];
    char err[256];
    size_t fi;
    size_t vi;
    size_t neg_i;

    if (family == NULL || cli_exe == NULL || synth_exe == NULL || work_dir == NULL) {
        return 2;
    }
    (void)snprintf(label, sizeof(label), "qa_trace.%s", family->token);
    qa_ctx_init(&ctx, label);
    err[0] = '\0';
    if (qt_fresh_dir(work_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot prepare work dir '%s': %s", label, work_dir, err);
        return qa_ctx_finish(&ctx);
    }
    {
        char reports_dir[QT_PATH_MAX];
        if (qt_path_join(reports_dir, sizeof(reports_dir), work_dir, "reports") != 0 ||
            qt_ensure_dir(reports_dir, err, sizeof(err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: cannot create reports parent dir: %s", label, err);
            return qa_ctx_finish(&ctx);
        }
    }
    if (qt_path_join(samples_dir, sizeof(samples_dir), work_dir, "samples") != 0) {
        QA_CHECK(&ctx, 0, "%s: path too long", label);
        return qa_ctx_finish(&ctx);
    }
    if (qt_run_generator(synth_exe, samples_dir, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: isp_eval_synth_trace failed: %s", label, err);
        return qa_ctx_finish(&ctx);
    }

    /* Generator completeness: every family has synthetic_<token>, _sidefx, _nochange dirs. */
    for (fi = 0u; fi < (size_t)QT_FAMILY_COUNT; ++fi) {
        const qt_family_expect *f = &qt_families(NULL)[fi];
        for (vi = 0u; vi < (size_t)QT_BEHAVIOR_COUNT; ++vi) {
            char dir_name[128];
            char found_dir[QT_PATH_MAX];
            int found;
            (void)snprintf(dir_name, sizeof(dir_name), "synthetic_%s%s", f->token,
                           qt_behavior_suffix((qt_behavior)vi));
            err[0] = '\0';
            found = qt_find_dir_by_name(samples_dir, dir_name, found_dir, sizeof(found_dir), err, sizeof(err));
            QA_CHECK(&ctx, found == 1, "%s: generator missing directory %s (%s)", label, dir_name, err);
        }
    }

    for (vi = 0u; vi < (size_t)QT_BEHAVIOR_COUNT; ++vi) {
        qt_behavior behavior = (qt_behavior)vi;
        char case_name[128];
        char case_dir[QT_PATH_MAX];
        char manifest_path[QT_PATH_MAX];
        char report_dir[QT_PATH_MAX];
        (void)snprintf(case_name, sizeof(case_name), "synthetic_%s%s", family->token,
                       qt_behavior_suffix(behavior));
        err[0] = '\0';
        if (qt_find_case_manifest(samples_dir, case_name, case_dir, manifest_path, err, sizeof(err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: %s", label, err);
            continue;
        }
        if (qt_path_join(report_dir, sizeof(report_dir), work_dir, "reports") != 0 ||
            qt_path_join(report_dir, sizeof(report_dir), report_dir, case_name) != 0) {
            QA_CHECK(&ctx, 0, "%s: report path too long", label);
            continue;
        }
        (void)qt_validate_positive_case(&ctx, family, behavior, cli_exe, manifest_path, report_dir);
    }

    {
        char base_name[128];
        char base_dir[QT_PATH_MAX];
        char base_manifest[QT_PATH_MAX];
        (void)snprintf(base_name, sizeof(base_name), "synthetic_%s", family->token);
        err[0] = '\0';
        if (qt_find_case_manifest(samples_dir, base_name, base_dir, base_manifest, err, sizeof(err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: base case unavailable for negatives: %s", label, err);
            return qa_ctx_finish(&ctx);
        }
        for (neg_i = 0u; neg_i < qt_negative_count_for_family(family); ++neg_i) {
            const char *neg_name = qt_negative_name_for_family(family, neg_i);
            char neg_dir[QT_PATH_MAX];
            char neg_case_dir[QT_PATH_MAX];
            char neg_manifest[QT_PATH_MAX];
            char neg_report[QT_PATH_MAX];
            char paths[4][QT_PATH_MAX];
            size_t count = 0u;
            qt_model *model = NULL;
            err[0] = '\0';
            if (qt_path_join(neg_dir, sizeof(neg_dir), work_dir, "neg") != 0 ||
                qt_path_join(neg_dir, sizeof(neg_dir), neg_dir, neg_name) != 0 ||
                qt_path_join(neg_case_dir, sizeof(neg_case_dir), neg_dir, "case") != 0 ||
                qt_path_join(neg_manifest, sizeof(neg_manifest), neg_case_dir, "manifest.ini") != 0 ||
                qt_path_join(neg_report, sizeof(neg_report), neg_dir, "report") != 0) {
                QA_CHECK(&ctx, 0, "%s: negative path too long", label);
                continue;
            }
            if (qt_remove_tree(neg_dir, err, sizeof(err)) != 0 ||
                qt_copy_dir(base_dir, neg_case_dir, err, sizeof(err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: cannot copy base case for %s: %s", label, neg_name, err);
                continue;
            }
            if (qt_find_manifests(neg_case_dir, paths, 4u, &count, err, sizeof(err)) != 0 || count != 1u) {
                QA_CHECK(&ctx, 0, "%s: copied neg case has wrong manifest count for %s", label, neg_name);
                continue;
            }
            memcpy(neg_manifest, paths[0], strlen(paths[0]) + 1u);
            if (qt_model_load(neg_manifest, &model, err, sizeof(err)) != 0 || model == NULL) {
                QA_CHECK(&ctx, 0, "%s: cannot load base model for %s: %s", label, neg_name, err);
                continue;
            }
            if (qt_mutate_case(&ctx, family, neg_name, neg_manifest, model, err, sizeof(err)) != 0) {
                QA_CHECK(&ctx, 0, "%s: mutation %s failed: %s", label, neg_name, err);
                qt_model_free(model);
                continue;
            }
            qt_model_free(model);
            (void)qt_validate_negative_case(&ctx, family, neg_name, cli_exe, neg_manifest, neg_report);
        }
    }
    return qa_ctx_finish(&ctx);
}
