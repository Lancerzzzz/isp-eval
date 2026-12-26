#include "qa_render_report.h"

#include "qa_render_features.h"
#include "qa_render_util.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QR_LINE_MAX 2048
#define QR_MAX_METRICS 16
#define QR_MAX_ROIS 16
#define QR_CSV_FIELDS 11
#define QR_CSV_FIELD_MAX 512
#define QR_MAX_CSV_ROWS 20
#define QR_METRIC_FIELD_MAX 512

typedef struct qr_metric {
    char id[ISP_EVAL_METRIC_ID_MAX];
    char label[128];
    char role[16];
    char direction[24];
    char unit[32];
    char a[64];
    char b[64];
    char delta[64];
    char reason[256];
    int valid;
} qr_metric;

typedef struct qr_summary {
    char case_id[64];
    char module[64];
    char scene[64];
    char provenance[32];
    char data_note[256];
    char source_id[128];
    char source_frames[128];
    char exposure_group[128];
    char arm_a_config[256];
    char arm_b_config[256];
    char switch_confirmed[8];
    char evaluator_version[128];
    char contract_version[8];
    char verdict[32];
    char verdict_reason[256];
    char side_effect[16];
    char side_effect_note[256];
    char crop_frame_offset[16];
    qr_metric metrics[QR_MAX_METRICS];
    size_t metric_count;
    char crop_lines[QR_MAX_ROIS][512];
    size_t crop_line_count;
    char crop_errors[QR_MAX_ROIS][256];
    size_t crop_error_count;
    size_t note_count;
} qr_summary;

typedef struct qr_csv_row {
    char fields[QR_CSV_FIELDS][QR_CSV_FIELD_MAX];
    int field_count;
} qr_csv_row;

static double qr_abs_d(double v)
{
    return v < 0.0 ? -v : v;
}

static int qr_parse_double_strict(const char *text, double *out)
{
    char *endp = NULL;
    double value;
    if (text == NULL || text[0] == '\0' || strchr(text, '%') != NULL) {
        return 0;
    }
    if (text[0] == ' ' || text[0] == '\t' || text[0] == '\r' || text[0] == '\n') {
        return 0;
    }
    value = strtod(text, &endp);
    if (endp == text || endp == NULL || *endp != '\0') {
        return 0;
    }
    if (!(value == value) || value < -DBL_MAX || value > DBL_MAX) {
        return 0;
    }
    if (out != NULL) {
        *out = value;
    }
    return 1;
}

static void qr_store_value(qa_ctx *ctx, const char *test, const char *field, const char *src, char *dst,
                           size_t cap)
{
    size_t len = strlen(src);
    if (len >= cap) {
        QA_CHECK(ctx, 0, "%s: %s value too long (%lu bytes)", test, field, (unsigned long)len);
        if (cap > 0u) {
            dst[0] = '\0';
        }
        return;
    }
    memcpy(dst, src, len + 1u);
}

static int qr_next_line(const char **cursor, const char *end, char *out, size_t out_size)
{
    const char *p = *cursor;
    const char *nl;
    size_t len;
    if (p >= end) {
        return 0;
    }
    nl = (const char *)memchr(p, '\n', (size_t)(end - p));
    len = nl != NULL ? (size_t)(nl - p) : (size_t)(end - p);
    if (len >= out_size) {
        return -1;
    }
    memcpy(out, p, len);
    out[len] = '\0';
    *cursor = nl != NULL ? nl + 1 : end;
    return 1;
}

static int qr_split_metric_parts(const char *line, char parts[10][QR_METRIC_FIELD_MAX])
{
    const char *p;
    size_t i;
    if (!qa_str_starts_with(line, "metric: ")) {
        return 0;
    }
    p = line + 8;
    for (i = 0; i < 9u; ++i) {
        const char *sep = strstr(p, " | ");
        size_t len;
        if (sep == NULL) {
            return 0;
        }
        len = (size_t)(sep - p);
        if (len >= QR_METRIC_FIELD_MAX) {
            return 0;
        }
        memcpy(parts[i], p, len);
        parts[i][len] = '\0';
        p = sep + 3;
    }
    if (strlen(p) >= QR_METRIC_FIELD_MAX) {
        return 0;
    }
    memcpy(parts[9], p, strlen(p) + 1u);
    return 1;
}

static int qr_parse_metric_line(qa_ctx *ctx, const char *test, const char *line, qr_metric *out)
{
    char parts[10][QR_METRIC_FIELD_MAX];
    const char *v;
    double a, b, delta;
    memset(out, 0, sizeof(*out));
    if (!qr_split_metric_parts(line, parts)) {
        QA_CHECK(ctx, 0, "%s: malformed summary metric line: %s", test, line);
        return -1;
    }
    qr_store_value(ctx, test, "metric.id", parts[0], out->id, sizeof(out->id));
    qr_store_value(ctx, test, "metric.label", parts[1], out->label, sizeof(out->label));
    if (!qa_str_starts_with(parts[2], "role=") || !qa_str_starts_with(parts[3], "direction=") ||
        !qa_str_starts_with(parts[4], "unit=") || !qa_str_starts_with(parts[5], "a=") ||
        !qa_str_starts_with(parts[6], "b=") || !qa_str_starts_with(parts[7], "delta=") ||
        !qa_str_starts_with(parts[8], "valid=") || !qa_str_starts_with(parts[9], "reason=")) {
        QA_CHECK(ctx, 0, "%s: summary metric line has bad field prefix: %s", test, line);
        return -1;
    }
    qr_store_value(ctx, test, "metric.role", parts[2] + 5, out->role, sizeof(out->role));
    qr_store_value(ctx, test, "metric.direction", parts[3] + 10, out->direction, sizeof(out->direction));
    qr_store_value(ctx, test, "metric.unit", parts[4] + 5, out->unit, sizeof(out->unit));
    qr_store_value(ctx, test, "metric.a", parts[5] + 2, out->a, sizeof(out->a));
    qr_store_value(ctx, test, "metric.b", parts[6] + 2, out->b, sizeof(out->b));
    qr_store_value(ctx, test, "metric.delta", parts[7] + 6, out->delta, sizeof(out->delta));
    v = parts[8] + 6;
    if (strcmp(v, "true") == 0) {
        out->valid = 1;
    } else if (strcmp(v, "false") == 0) {
        out->valid = 0;
    } else {
        QA_CHECK(ctx, 0, "%s: summary metric valid token='%s'", test, v);
        return -1;
    }
    qr_store_value(ctx, test, "metric.reason", parts[9] + 7, out->reason, sizeof(out->reason));
    QA_CHECK(ctx, strcmp(out->role, "target") == 0 || strcmp(out->role, "side_effect") == 0,
             "%s: metric %s invalid role '%s'", test, out->id, out->role);
    QA_CHECK(ctx, strcmp(out->direction, "higher_is_better") == 0 ||
                     strcmp(out->direction, "lower_is_better") == 0 || strcmp(out->direction, "none") == 0,
             "%s: metric %s invalid direction '%s'", test, out->id, out->direction);
    QA_CHECK(ctx, out->id[0] != '\0' && out->label[0] != '\0' && out->unit[0] != '\0',
             "%s: metric has empty id/label/unit", test);
    if (out->valid) {
        int a_ok = qr_parse_double_strict(out->a, &a);
        int b_ok = qr_parse_double_strict(out->b, &b);
        int d_ok = qr_parse_double_strict(out->delta, &delta);
        QA_CHECK(ctx, a_ok, "%s: metric %s valid a='%s' not numeric", test, out->id, out->a);
        QA_CHECK(ctx, b_ok, "%s: metric %s valid b='%s' not numeric", test, out->id, out->b);
        QA_CHECK(ctx, d_ok, "%s: metric %s valid delta='%s' not numeric", test, out->id, out->delta);
        QA_CHECK(ctx, strcmp(out->reason, "-") == 0, "%s: valid metric %s summary reason='%s' expected '-'",
                 test, out->id, out->reason);
        if (a_ok && b_ok && d_ok) {
            QA_CHECK(ctx, qr_abs_d(delta - (b - a)) <= 1e-4 * (1.0 + qr_abs_d(a) + qr_abs_d(b)),
                     "%s: metric %s delta=%.6g != b-a=%.6g", test, out->id, delta, b - a);
        }
    } else {
        QA_CHECK(ctx, strcmp(out->a, "n/a") == 0 && strcmp(out->b, "n/a") == 0 &&
                         strcmp(out->delta, "n/a") == 0,
                 "%s: invalid metric %s should print n/a values, got a=%s b=%s delta=%s", test, out->id,
                 out->a, out->b, out->delta);
        QA_CHECK(ctx, out->reason[0] != '\0' && strcmp(out->reason, "-") != 0,
                 "%s: invalid metric %s missing reason (got '%s')", test, out->id, out->reason);
    }
    return 0;
}

static int qr_parse_summary(qa_ctx *ctx, const char *test, const char *path, qr_summary *out)
{
    static const char *const key_prefixes[18] = {
        "case_id: ",         "module: ",           "scene: ",          "provenance: ",
        "data_note: ",       "source_id: ",        "source_frames: ",  "exposure_group: ",
        "arm_a_config: ",    "arm_b_config: ",     "switch_confirmed: ", "evaluator_version: ",
        "contract_version: ", "verdict: ",         "verdict_reason: ", "side_effect: ",
        "side_effect_note: ", "crop_frame_offset: ",
    };
    unsigned char *data = NULL;
    size_t size = 0;
    char err[256];
    const char *cur, *end;
    int line_index = 0, state = 0;
    char line[QR_LINE_MAX];

    memset(out, 0, sizeof(*out));
    err[0] = '\0';
    if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read %s", test, path);
        return -1;
    }
    if (size == 0u || size > 1024u * 1024u) {
        QA_CHECK(ctx, 0, "%s: summary.txt size %lu out of range", test, (unsigned long)size);
        free(data);
        return -1;
    }
    if (memchr(data, '\0', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: summary.txt contains NUL", test);
    }
    if (memchr(data, '\r', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: summary.txt contains CR (contract requires LF)", test);
    }
    cur = (const char *)data;
    end = cur + size;
    while (1) {
        int rr = qr_next_line(&cur, end, line, sizeof(line));
        if (rr == 0) {
            break;
        }
        if (rr < 0) {
            QA_CHECK(ctx, 0, "%s: summary line %d exceeds %lu bytes", test, line_index + 1,
                     (unsigned long)(sizeof(line) - 1u));
            break;
        }
        if (line_index < 18) {
            const char *prefix = key_prefixes[line_index];
            size_t plen = strlen(prefix);
            QA_CHECK(ctx, strncmp(line, prefix, plen) == 0,
                     "%s: summary line %d expected prefix '%s' got '%s'", test, line_index + 1, prefix, line);
            if (strncmp(line, prefix, plen) == 0) {
                const char *val = line + plen;
                switch (line_index) {
                case 0: qr_store_value(ctx, test, "case_id", val, out->case_id, sizeof(out->case_id)); break;
                case 1: qr_store_value(ctx, test, "module", val, out->module, sizeof(out->module)); break;
                case 2: qr_store_value(ctx, test, "scene", val, out->scene, sizeof(out->scene)); break;
                case 3: qr_store_value(ctx, test, "provenance", val, out->provenance, sizeof(out->provenance)); break;
                case 4: qr_store_value(ctx, test, "data_note", val, out->data_note, sizeof(out->data_note)); break;
                case 5: qr_store_value(ctx, test, "source_id", val, out->source_id, sizeof(out->source_id)); break;
                case 6: qr_store_value(ctx, test, "source_frames", val, out->source_frames, sizeof(out->source_frames)); break;
                case 7: qr_store_value(ctx, test, "exposure_group", val, out->exposure_group, sizeof(out->exposure_group)); break;
                case 8: qr_store_value(ctx, test, "arm_a_config", val, out->arm_a_config, sizeof(out->arm_a_config)); break;
                case 9: qr_store_value(ctx, test, "arm_b_config", val, out->arm_b_config, sizeof(out->arm_b_config)); break;
                case 10: qr_store_value(ctx, test, "switch_confirmed", val, out->switch_confirmed, sizeof(out->switch_confirmed)); break;
                case 11: qr_store_value(ctx, test, "evaluator_version", val, out->evaluator_version, sizeof(out->evaluator_version)); break;
                case 12: qr_store_value(ctx, test, "contract_version", val, out->contract_version, sizeof(out->contract_version)); break;
                case 13: qr_store_value(ctx, test, "verdict", val, out->verdict, sizeof(out->verdict)); break;
                case 14: qr_store_value(ctx, test, "verdict_reason", val, out->verdict_reason, sizeof(out->verdict_reason)); break;
                case 15: qr_store_value(ctx, test, "side_effect", val, out->side_effect, sizeof(out->side_effect)); break;
                case 16: qr_store_value(ctx, test, "side_effect_note", val, out->side_effect_note, sizeof(out->side_effect_note)); break;
                case 17: qr_store_value(ctx, test, "crop_frame_offset", val, out->crop_frame_offset, sizeof(out->crop_frame_offset)); break;
                default: break;
                }
            }
        } else if (state == 0) {
            QA_CHECK(ctx, strcmp(line, "metrics:") == 0, "%s: expected 'metrics:' after 18 header lines, got '%s'",
                     test, line);
            if (strcmp(line, "metrics:") != 0) {
                free(data);
                return -1;
            }
            state = 1;
        } else if (state == 1) {
            if (strcmp(line, "crops:") == 0) {
                state = 2;
            } else if (qa_str_starts_with(line, "metric: ")) {
                if (out->metric_count >= (size_t)QR_MAX_METRICS) {
                    QA_CHECK(ctx, 0, "%s: more than %d metrics in summary", test, QR_MAX_METRICS);
                } else {
                    (void)qr_parse_metric_line(ctx, test, line, &out->metrics[out->metric_count]);
                    ++out->metric_count;
                }
            } else {
                QA_CHECK(ctx, 0, "%s: unexpected summary line in metrics section: '%s'", test, line);
                free(data);
                return -1;
            }
        } else {
            if (qa_str_starts_with(line, "crop: ")) {
                if (out->crop_line_count >= (size_t)QR_MAX_ROIS) {
                    QA_CHECK(ctx, 0, "%s: too many crop lines in summary", test);
                } else {
                    qr_store_value(ctx, test, "crop_line", line, out->crop_lines[out->crop_line_count],
                                   sizeof(out->crop_lines[0]));
                    ++out->crop_line_count;
                }
            } else if (qa_str_starts_with(line, "crop_error: ")) {
                const char *reason = line + 12;
                QA_CHECK(ctx, reason[0] != '\0', "%s: empty crop_error reason", test);
                if (out->crop_error_count < (size_t)QR_MAX_ROIS) {
                    qr_store_value(ctx, test, "crop_error", reason, out->crop_errors[out->crop_error_count],
                                   sizeof(out->crop_errors[0]));
                }
                ++out->crop_error_count;
            } else if (qa_str_starts_with(line, "note: ")) {
                ++out->note_count;
            } else {
                QA_CHECK(ctx, 0, "%s: unexpected summary line after crops: '%s'", test, line);
                free(data);
                return -1;
            }
        }
        ++line_index;
    }
    free(data);
    QA_CHECK(ctx, line_index >= 19 && state == 2, "%s: summary incomplete (lines=%d state=%d)", test,
             line_index, state);
    if (state != 2) {
        return -1;
    }
    {
        size_t i, j;
        for (i = 0; i < out->metric_count; ++i) {
            for (j = i + 1u; j < out->metric_count; ++j) {
                QA_CHECK(ctx, strcmp(out->metrics[i].id, out->metrics[j].id) != 0,
                         "%s: duplicate metric id '%s' in summary", test, out->metrics[i].id);
            }
        }
    }
    return 0;
}

static void qr_verify_summary_keys(qa_ctx *ctx, const char *test, const qr_summary *sum,
                                   const isp_eval_manifest *m)
{
    const char *expected_prov = isp_eval_provenance_name(m->provenance);
    const char *expected_note = m->provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK
                                    ? QR_SYNTH_DATA_NOTE
                                    : (m->provenance == ISP_EVAL_PROVENANCE_REAL_DEVICE
                                           ? QR_REAL_DATA_NOTE
                                           : "SENTINEL_INVALID_PROVENANCE");
    QA_CHECK(ctx, strcmp(sum->case_id, m->case_id) == 0, "%s: summary case_id='%s' expected '%s'", test,
             sum->case_id, m->case_id);
    QA_CHECK(ctx, strcmp(sum->module, isp_eval_module_name(m->module)) == 0,
             "%s: summary module='%s' expected '%s'", test, sum->module, isp_eval_module_name(m->module));
    QA_CHECK(ctx, strcmp(sum->scene, m->scene) == 0, "%s: summary scene='%s' expected '%s'", test, sum->scene,
             m->scene);
    QA_CHECK(ctx, strcmp(sum->provenance, expected_prov) == 0,
             "%s: summary provenance='%s' expected '%s'", test, sum->provenance, expected_prov);
    QA_CHECK(ctx, strcmp(sum->data_note, expected_note) == 0,
             "%s: summary data_note='%s' expected '%s'", test, sum->data_note, expected_note);
    QA_CHECK(ctx, strcmp(sum->source_id, m->source_id) == 0, "%s: summary source_id mismatch", test);
    QA_CHECK(ctx, strcmp(sum->source_frames, m->source_frames) == 0, "%s: summary source_frames mismatch",
             test);
    QA_CHECK(ctx, strcmp(sum->exposure_group, m->exposure_group) == 0, "%s: summary exposure_group mismatch",
             test);
    QA_CHECK(ctx, strcmp(sum->arm_a_config, m->arm_a_config) == 0, "%s: summary arm_a_config mismatch",
             test);
    QA_CHECK(ctx, strcmp(sum->arm_b_config, m->arm_b_config) == 0, "%s: summary arm_b_config mismatch",
             test);
    QA_CHECK(ctx, strcmp(sum->switch_confirmed, m->switch_confirmed ? "yes" : "no") == 0,
             "%s: summary switch_confirmed='%s' expected '%s'", test, sum->switch_confirmed,
             m->switch_confirmed ? "yes" : "no");
    QA_CHECK(ctx, sum->evaluator_version[0] != '\0', "%s: summary evaluator_version missing", test);
    QA_CHECK(ctx, strcmp(sum->contract_version, "1") == 0,
             "%s: summary contract_version='%s' expected '1'", test, sum->contract_version);
    QA_CHECK(ctx, strcmp(sum->crop_frame_offset, "0") == 0,
             "%s: summary crop_frame_offset='%s' expected '0'", test, sum->crop_frame_offset);
    if (m->provenance == ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK) {
        QA_CHECK(ctx, strcmp(sum->provenance, "synthetic_selfcheck") == 0 &&
                         strcmp(sum->data_note, QR_SYNTH_DATA_NOTE) == 0,
                 "%s: synthetic provenance/data_note not preserved", test);
    }
}

static int qr_metric_delta(const qr_metric *mt, double *out_a, double *out_b, double *out_delta)
{
    double a, b, d;
    if (!mt->valid || !qr_parse_double_strict(mt->a, &a) || !qr_parse_double_strict(mt->b, &b) ||
        !qr_parse_double_strict(mt->delta, &d)) {
        return 0;
    }
    if (out_a) *out_a = a;
    if (out_b) *out_b = b;
    if (out_delta) *out_delta = d;
    return 1;
}

static int qr_target_has_directional_improvement(const qr_summary *sum)
{
    size_t i;
    for (i = 0; i < sum->metric_count; ++i) {
        const qr_metric *mt = &sum->metrics[i];
        double delta;
        if (!mt->valid || strcmp(mt->role, "target") != 0) {
            continue;
        }
        if (!qr_metric_delta(mt, NULL, NULL, &delta)) {
            continue;
        }
        if (strcmp(mt->direction, "higher_is_better") == 0 && delta > 0.0) {
            return 1;
        }
        if (strcmp(mt->direction, "lower_is_better") == 0 && delta < 0.0) {
            return 1;
        }
    }
    return 0;
}

static void qr_verify_summary_invariants(qa_ctx *ctx, const char *test, const qr_summary *sum)
{
    size_t i;
    size_t target_count = 0, valid_target = 0;
    int any_target_invalid = 0;
    int known_verdict = strcmp(sum->verdict, "unverified") == 0 || strcmp(sum->verdict, "improved") == 0 ||
                        strcmp(sum->verdict, "no_significant_change") == 0 ||
                        strcmp(sum->verdict, "improved_with_cost") == 0 || strcmp(sum->verdict, "worse") == 0;
    int known_side = strcmp(sum->side_effect, "unmeasured") == 0 || strcmp(sum->side_effect, "clean") == 0 ||
                     strcmp(sum->side_effect, "cost") == 0;
    QA_CHECK(ctx, known_verdict, "%s: invalid verdict token '%s'", test, sum->verdict);
    QA_CHECK(ctx, known_side, "%s: invalid side_effect token '%s'", test, sum->side_effect);
    QA_CHECK(ctx, sum->verdict_reason[0] != '\0', "%s: empty verdict_reason", test);
    QA_CHECK(ctx, sum->side_effect_note[0] != '\0', "%s: side_effect_note empty", test);
    if (strcmp(sum->side_effect, "clean") == 0 || strcmp(sum->side_effect, "cost") == 0) {
        QA_CHECK(ctx, strcmp(sum->side_effect_note, "not_measured") != 0 &&
                         !qa_str_starts_with(sum->side_effect_note, "not measured") &&
                         strcmp(sum->side_effect_note, "unmeasured") != 0,
                 "%s: side_effect=%s but note='%s' looks unmeasured", test, sum->side_effect,
                 sum->side_effect_note);
    }
    for (i = 0; i < sum->metric_count; ++i) {
        const qr_metric *mt = &sum->metrics[i];
        if (strcmp(mt->role, "target") == 0) {
            ++target_count;
            if (mt->valid) {
                ++valid_target;
            } else {
                any_target_invalid = 1;
            }
        }
    }
    if (target_count == 0u || any_target_invalid) {
        QA_CHECK(ctx, strcmp(sum->verdict, "unverified") == 0,
                 "%s: no target metric / invalid target metric requires unverified, got '%s'", test,
                 sum->verdict);
    }
    if (strcmp(sum->verdict, "improved") == 0) {
        QA_CHECK(ctx, strcmp(sum->side_effect, "clean") == 0, "%s: improved requires side_effect=clean", test);
        QA_CHECK(ctx, strcmp(sum->verdict_reason, "target_improved") == 0,
                 "%s: improved verdict_reason='%s' expected target_improved", test, sum->verdict_reason);
    } else if (strcmp(sum->verdict, "improved_with_cost") == 0) {
        QA_CHECK(ctx, strcmp(sum->side_effect, "cost") == 0, "%s: improved_with_cost requires side_effect=cost",
                 test);
        QA_CHECK(ctx, strcmp(sum->verdict_reason, "target_improved_with_side_effect_cost") == 0,
                 "%s: improved_with_cost verdict_reason='%s' unexpected", test, sum->verdict_reason);
    } else if (strcmp(sum->verdict, "no_significant_change") == 0) {
        QA_CHECK(ctx, strcmp(sum->side_effect, "cost") != 0,
                 "%s: no_significant_change with side_effect=cost must be worse", test);
        QA_CHECK(ctx, strcmp(sum->verdict_reason, "target_no_significant_change") == 0,
                 "%s: no_significant_change verdict_reason='%s' unexpected", test, sum->verdict_reason);
    } else if (strcmp(sum->verdict, "worse") == 0) {
        QA_CHECK(ctx, strcmp(sum->verdict_reason, "target_outcome_worse") == 0,
                 "%s: worse verdict_reason='%s' expected target_outcome_worse", test, sum->verdict_reason);
    } else if (strcmp(sum->verdict, "unverified") == 0) {
        QA_CHECK(ctx, strcmp(sum->verdict_reason, "-") != 0 && sum->verdict_reason[0] != '\0',
                 "%s: unverified requires a reason", test);
    }
    (void)valid_target;
}

static int qr_verify_csv_parse_line(qa_ctx *ctx, const char *test, const char *line, size_t len,
                                    qr_csv_row *row)
{
    size_t pos = 0;
    if (row->field_count >= QR_CSV_FIELDS) {
        return -1;
    }
    while (1) {
        char *dst = row->fields[row->field_count];
        size_t out_len = 0;
        if (pos < len && line[pos] == '"') {
            ++pos;
            while (1) {
                if (pos >= len) {
                    QA_CHECK(ctx, 0, "%s: unterminated quoted CSV field", test);
                    return -1;
                }
                if (line[pos] == '"') {
                    if (pos + 1u < len && line[pos + 1u] == '"') {
                        if (out_len + 1u >= QR_CSV_FIELD_MAX) {
                            QA_CHECK(ctx, 0, "%s: CSV field too long", test);
                            return -1;
                        }
                        dst[out_len++] = '"';
                        pos += 2u;
                    } else {
                        ++pos;
                        break;
                    }
                } else {
                    if (out_len + 1u >= QR_CSV_FIELD_MAX) {
                        QA_CHECK(ctx, 0, "%s: CSV field too long", test);
                        return -1;
                    }
                    dst[out_len++] = line[pos++];
                }
            }
            if (pos < len && line[pos] != ',') {
                QA_CHECK(ctx, 0, "%s: garbage after closing CSV quote", test);
                return -1;
            }
        } else {
            while (pos < len && line[pos] != ',') {
                if (line[pos] == '"') {
                    QA_CHECK(ctx, 0, "%s: unexpected quote inside unquoted CSV field", test);
                    return -1;
                }
                if (out_len + 1u >= QR_CSV_FIELD_MAX) {
                    QA_CHECK(ctx, 0, "%s: CSV field too long", test);
                    return -1;
                }
                dst[out_len++] = line[pos++];
            }
        }
        dst[out_len] = '\0';
        ++row->field_count;
        if (pos < len && line[pos] == ',') {
            ++pos;
            if (row->field_count >= QR_CSV_FIELDS) {
                QA_CHECK(ctx, 0, "%s: too many CSV columns", test);
                return -1;
            }
            continue;
        }
        break;
    }
    return 0;
}

static int qr_parse_csv_file(qa_ctx *ctx, const char *test, const char *path,
                             qr_csv_row rows[QR_MAX_CSV_ROWS], size_t *row_count)
{
    unsigned char *data = NULL;
    size_t size = 0;
    char err[256];
    const char *cur, *end;
    size_t count = 0;
    err[0] = '\0';
    *row_count = 0;
    if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read metrics.csv: %s", test, err);
        return -1;
    }
    if (size >= 3u && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu) {
        QA_CHECK(ctx, 0, "%s: metrics.csv must not have a UTF-8 BOM", test);
    }
    if (size == 0u) {
        QA_CHECK(ctx, 0, "%s: metrics.csv is empty", test);
        free(data);
        return -1;
    }
    if (memchr(data, '\r', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: metrics.csv contains CR", test);
    }
    if (memchr(data, '\0', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: metrics.csv contains NUL", test);
    }
    cur = (const char *)data;
    end = cur + size;
    while (cur < end) {
        const char *nl = (const char *)memchr(cur, '\n', (size_t)(end - cur));
        size_t len = nl != NULL ? (size_t)(nl - cur) : (size_t)(end - cur);
        if (len > 4096u) {
            QA_CHECK(ctx, 0, "%s: CSV row too long", test);
            free(data);
            return -1;
        }
        if (len > 0u && cur[len - 1u] == '\r') {
            --len;
        }
        if (len == 0u) {
            if (nl == NULL || nl + 1 != end) {
                QA_CHECK(ctx, 0, "%s: blank row in metrics.csv", test);
                free(data);
                return -1;
            }
        } else {
            qr_csv_row *row;
            if (count >= (size_t)QR_MAX_CSV_ROWS) {
                QA_CHECK(ctx, 0, "%s: too many rows in metrics.csv", test);
                free(data);
                return -1;
            }
            row = &rows[count];
            memset(row, 0, sizeof(*row));
            if (qr_verify_csv_parse_line(ctx, test, cur, len, row) != 0) {
                free(data);
                return -1;
            }
            ++count;
        }
        cur = nl != NULL ? nl + 1 : end;
    }
    free(data);
    *row_count = count;
    return 0;
}

static void qr_verify_metrics_csv(qa_ctx *ctx, const char *test, const qr_summary *sum, const char *csv_path,
                                  const char *module_token)
{
    static const char *const header[QR_CSV_FIELDS] = {
        "module",   "metric_id", "label",   "role",  "direction", "unit",
        "a_value",  "b_value",   "delta",   "valid", "invalid_reason",
    };
    qr_csv_row rows[QR_MAX_CSV_ROWS];
    size_t row_count = 0, i;
    if (qr_parse_csv_file(ctx, test, csv_path, rows, &row_count) != 0) {
        return;
    }
    QA_CHECK(ctx, row_count >= 1u, "%s: metrics.csv missing header row", test);
    if (row_count == 0u) {
        return;
    }
    QA_CHECK(ctx, rows[0].field_count == QR_CSV_FIELDS,
             "%s: metrics.csv header fields=%d expected %u", test, rows[0].field_count,
             (unsigned)QR_CSV_FIELDS);
    for (i = 0; i < (size_t)QR_CSV_FIELDS && i < (size_t)rows[0].field_count; ++i) {
        QA_CHECK(ctx, strcmp(rows[0].fields[i], header[i]) == 0,
                 "%s: metrics.csv header col %lu='%s' expected '%s'", test, (unsigned long)i,
                 rows[0].fields[i], header[i]);
    }
    QA_CHECK(ctx, row_count == sum->metric_count + 1u, "%s: metrics.csv rows=%lu expected %lu", test,
             (unsigned long)(row_count > 0u ? row_count - 1u : 0u), (unsigned long)sum->metric_count);
    if (row_count != sum->metric_count + 1u) {
        return;
    }
    for (i = 0; i < sum->metric_count; ++i) {
        const qr_metric *mt = &sum->metrics[i];
        const qr_csv_row *row = &rows[i + 1u];
        const char *valid_token = mt->valid ? "true" : "false";
        QA_CHECK(ctx, row->field_count == QR_CSV_FIELDS, "%s: CSV row %lu has %d fields", test,
                 (unsigned long)(i + 1u), row->field_count);
        if (row->field_count != QR_CSV_FIELDS) {
            continue;
        }
        QA_CHECK(ctx, strcmp(row->fields[0], module_token) == 0,
                 "%s: CSV row %lu module='%s' expected '%s'", test, (unsigned long)(i + 1u), row->fields[0],
                 module_token);
        QA_CHECK(ctx, strcmp(row->fields[1], mt->id) == 0, "%s: CSV row %lu metric_id mismatch", test,
                 (unsigned long)(i + 1u));
        QA_CHECK(ctx, strcmp(row->fields[2], mt->label) == 0, "%s: CSV row %lu label mismatch", test,
                 (unsigned long)(i + 1u));
        QA_CHECK(ctx, strcmp(row->fields[3], mt->role) == 0, "%s: CSV row %lu role mismatch", test,
                 (unsigned long)(i + 1u));
        QA_CHECK(ctx, strcmp(row->fields[4], mt->direction) == 0, "%s: CSV row %lu direction mismatch", test,
                 (unsigned long)(i + 1u));
        QA_CHECK(ctx, strcmp(row->fields[5], mt->unit) == 0, "%s: CSV row %lu unit mismatch", test,
                 (unsigned long)(i + 1u));
        QA_CHECK(ctx, strcmp(row->fields[9], valid_token) == 0, "%s: CSV row %lu valid='%s' expected '%s'",
                 test, (unsigned long)(i + 1u), row->fields[9], valid_token);
        if (mt->valid) {
            double a, b, d;
            QA_CHECK(ctx, strcmp(row->fields[6], mt->a) == 0 && strcmp(row->fields[7], mt->b) == 0 &&
                             strcmp(row->fields[8], mt->delta) == 0,
                     "%s: CSV row %lu numeric values differ from summary", test, (unsigned long)(i + 1u));
            QA_CHECK(ctx, row->fields[10][0] == '\0', "%s: CSV valid row %lu has invalid_reason", test,
                     (unsigned long)(i + 1u));
            if (qr_parse_double_strict(row->fields[6], &a) && qr_parse_double_strict(row->fields[7], &b) &&
                qr_parse_double_strict(row->fields[8], &d)) {
                QA_CHECK(ctx, qr_abs_d(d - (b - a)) <= 1e-4 * (1.0 + qr_abs_d(a) + qr_abs_d(b)),
                         "%s: CSV row %lu delta=%.6g != b-a=%.6g", test, (unsigned long)(i + 1u), d, b - a);
            } else {
                QA_CHECK(ctx, 0, "%s: CSV row %lu valid values not finite numeric", test,
                         (unsigned long)(i + 1u));
            }
        } else {
            QA_CHECK(ctx, row->fields[6][0] == '\0' && row->fields[7][0] == '\0' &&
                             row->fields[8][0] == '\0',
                     "%s: CSV invalid row %lu numeric cells must be empty", test, (unsigned long)(i + 1u));
            QA_CHECK(ctx, strcmp(row->fields[10], mt->reason) == 0,
                     "%s: CSV invalid row %lu invalid_reason='%s' summary='%s'", test,
                     (unsigned long)(i + 1u), row->fields[10], mt->reason);
        }
    }
}

static int qr_summary_has_exact_crop_line(const qr_summary *sum, const char *roi_name)
{
    char expected[512];
    size_t i;
    (void)snprintf(expected, sizeof(expected),
                   "crop: %s off=crops/%s_off.ppm on=crops/%s_on.ppm ab=crops/%s_ab.ppm diff=crops/%s_diff.ppm",
                   roi_name, roi_name, roi_name, roi_name, roi_name);
    for (i = 0; i < sum->crop_line_count && i < (size_t)QR_MAX_ROIS; ++i) {
        if (strcmp(sum->crop_lines[i], expected) == 0) {
            return 1;
        }
    }
    return 0;
}

static int qr_summary_contains_reason(const qr_summary *sum, const char *needle)
{
    size_t i;
    if (needle == NULL || needle[0] == '\0') {
        return 0;
    }
    if (qa_str_contains(sum->verdict_reason, needle) || qa_str_contains(sum->side_effect_note, needle)) {
        return 1;
    }
    for (i = 0; i < sum->metric_count; ++i) {
        if (qa_str_contains(sum->metrics[i].reason, needle)) {
            return 1;
        }
    }
    return 0;
}

static int qr_summary_contains_any_reason(const qr_summary *sum, const char *any_pipe)
{
    const char *p = any_pipe;
    char token[96];
    if (any_pipe == NULL || any_pipe[0] == '\0') {
        return 1;
    }
    while (*p != '\0') {
        const char *bar = strchr(p, '|');
        size_t len = bar != NULL ? (size_t)(bar - p) : strlen(p);
        if (len >= sizeof(token)) {
            len = sizeof(token) - 1u;
        }
        memcpy(token, p, len);
        token[len] = '\0';
        if (qr_summary_contains_reason(sum, token)) {
            return 1;
        }
        if (bar == NULL) {
            break;
        }
        p = bar + 1;
    }
    return 0;
}

static int qr_compare_file_bytes(qa_ctx *ctx, const char *test, const char *label, const char *path,
                                 const unsigned char *expected, size_t expected_size)
{
    unsigned char *actual = NULL;
    size_t actual_size = 0;
    char err[256];
    int ok = 1;
    err[0] = '\0';
    if (qa_read_file(path, &actual, &actual_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: %s missing/unreadable: %s", test, label, err);
        return 0;
    }
    QA_CHECK(ctx, actual_size == expected_size, "%s: %s size=%lu expected %lu", test, label,
             (unsigned long)actual_size, (unsigned long)expected_size);
    if (actual_size != expected_size) {
        ok = 0;
    } else if (memcmp(actual, expected, expected_size) != 0) {
        size_t i, diff = 0;
        for (i = 0; i < actual_size; ++i) {
            if (actual[i] != expected[i]) {
                diff = i;
                break;
            }
        }
        QA_CHECK(ctx, 0, "%s: %s differs at byte %lu (actual=0x%02x expected=0x%02x)", test, label,
                 (unsigned long)diff, (unsigned)actual[diff], (unsigned)expected[diff]);
        ok = 0;
    }
    free(actual);
    return ok;
}

static int qr_build_roi_rgb(const qa_image *img, const isp_eval_roi *roi, unsigned char **out_rgb)
{
    size_t size = (size_t)roi->width * (size_t)roi->height * 3u;
    unsigned char *rgb = (unsigned char *)malloc(size);
    uint32_t y, x;
    if (rgb == NULL) {
        return -1;
    }
    for (y = 0; y < roi->height; ++y) {
        for (x = 0; x < roi->width; ++x) {
            uint8_t px[3];
            qr_pixel_rgb(img, roi->x + x, roi->y + y, px);
            memcpy(rgb + ((size_t)y * roi->width + x) * 3u, px, 3u);
        }
    }
    *out_rgb = rgb;
    return 0;
}

static void qr_verify_crops_exact(qa_ctx *ctx, const char *test, const isp_eval_manifest *m,
                                  const qa_images *a, const qa_images *b, const qr_summary *sum,
                                  const char *out_dir)
{
    size_t roi_i;
    size_t frame_index = (size_t)m->start_frame;
    char err[256];
    QA_CHECK(ctx, sum->crop_error_count == 0u, "%s: unexpected crop_error lines (%lu)", test,
             (unsigned long)sum->crop_error_count);
    QA_CHECK(ctx, sum->crop_line_count == m->roi_count, "%s: summary crop lines=%lu expected %lu", test,
             (unsigned long)sum->crop_line_count, (unsigned long)m->roi_count);
    if (a == NULL || b == NULL || frame_index >= a->count || frame_index >= b->count) {
        QA_CHECK(ctx, 0, "%s: QA image data unavailable for crop verification", test);
        return;
    }
    for (roi_i = 0; roi_i < m->roi_count; ++roi_i) {
        const isp_eval_roi *roi = &m->rois[roi_i];
        unsigned char *off_rgb = NULL, *on_rgb = NULL, *diff_rgb = NULL, *ab_rgb = NULL, *ppm = NULL;
        size_t ppm_size = 0;
        uint32_t ab_w = 2u * roi->width + 4u;
        size_t rgb_size = (size_t)roi->width * (size_t)roi->height * 3u;
        size_t ab_size = (size_t)ab_w * (size_t)roi->height * 3u;
        char rel[256], path[QR_PATH_MAX];
        uint32_t y, x;
        QA_CHECK(ctx, qr_summary_has_exact_crop_line(sum, roi->name),
                 "%s: summary missing exact crop line for ROI '%s'", test, roi->name);
        if (qr_build_roi_rgb(&a->frames[frame_index], roi, &off_rgb) != 0 ||
            qr_build_roi_rgb(&b->frames[frame_index], roi, &on_rgb) != 0) {
            QA_CHECK(ctx, 0, "%s: out of memory building RGB for ROI '%s'", test, roi->name);
            free(off_rgb);
            free(on_rgb);
            continue;
        }
        diff_rgb = (unsigned char *)malloc(rgb_size);
        ab_rgb = (unsigned char *)malloc(ab_size);
        if (diff_rgb == NULL || ab_rgb == NULL) {
            QA_CHECK(ctx, 0, "%s: out of memory for crop expectations ROI '%s'", test, roi->name);
            free(off_rgb);
            free(on_rgb);
            free(diff_rgb);
            free(ab_rgb);
            continue;
        }
        for (x = 0; x < rgb_size; ++x) {
            int d = (int)off_rgb[x] - (int)on_rgb[x];
            diff_rgb[x] = (unsigned char)(d < 0 ? -d : d);
        }
        for (y = 0; y < roi->height; ++y) {
            unsigned char *dst = ab_rgb + (size_t)y * (size_t)ab_w * 3u;
            const unsigned char *src_a = off_rgb + (size_t)y * (size_t)roi->width * 3u;
            const unsigned char *src_b = on_rgb + (size_t)y * (size_t)roi->width * 3u;
            memcpy(dst, src_a, (size_t)roi->width * 3u);
            for (x = 0; x < 4u; ++x) {
                dst[((size_t)roi->width + x) * 3u] = 128u;
                dst[((size_t)roi->width + x) * 3u + 1u] = 128u;
                dst[((size_t)roi->width + x) * 3u + 2u] = 128u;
            }
            memcpy(dst + ((size_t)roi->width + 4u) * 3u, src_b, (size_t)roi->width * 3u);
        }
#define QR_CHECK_CROP(suffix, w_, h_, rgb_ptr)                                                         \
    do {                                                                                               \
        (void)snprintf(rel, sizeof(rel), "crops/%s_%s.ppm", roi->name, suffix);                        \
        if (qa_path_join(path, sizeof(path), out_dir, rel) != 0) {                                     \
            QA_CHECK(ctx, 0, "%s: crop path too long for '%s'", test, rel);                            \
        } else if (qa_ppm_build((w_), (h_), (rgb_ptr), &ppm, &ppm_size, err, sizeof(err)) != 0) {       \
            QA_CHECK(ctx, 0, "%s: cannot build expected crop '%s'", test, rel);                        \
        } else {                                                                                       \
            (void)qr_compare_file_bytes(ctx, test, rel, path, ppm, ppm_size);                          \
            free(ppm);                                                                                 \
            ppm = NULL;                                                                                \
            ppm_size = 0;                                                                              \
        }                                                                                              \
    } while (0)
        QR_CHECK_CROP("off", roi->width, roi->height, off_rgb);
        QR_CHECK_CROP("on", roi->width, roi->height, on_rgb);
        QR_CHECK_CROP("ab", ab_w, roi->height, ab_rgb);
        QR_CHECK_CROP("diff", roi->width, roi->height, diff_rgb);
#undef QR_CHECK_CROP
        free(off_rgb);
        free(on_rgb);
        free(diff_rgb);
        free(ab_rgb);
    }
}

static void qr_verify_crops_light(qa_ctx *ctx, const char *test, const isp_eval_manifest *m,
                                  const qr_summary *sum, const char *out_dir, int allow_crop_error)
{
    static const char *const suffixes[4] = {"off", "on", "ab", "diff"};
    size_t roi_i;
    QA_CHECK(ctx, sum->crop_line_count + sum->crop_error_count >= 1u,
             "%s: summary must contain crop lines or crop_error after crops:", test);
    if (allow_crop_error && sum->crop_error_count > 0u) {
        QA_CHECK(ctx, sum->crop_line_count == 0u || sum->crop_line_count <= m->roi_count,
                 "%s: inconsistent crop/crop_error counts", test);
        return;
    }
    for (roi_i = 0; roi_i < m->roi_count; ++roi_i) {
        const isp_eval_roi *roi = &m->rois[roi_i];
        size_t si;
        if (!qr_summary_has_exact_crop_line(sum, roi->name)) {
            QA_CHECK(ctx, 0, "%s: summary missing crop line for ROI '%s'", test, roi->name);
            continue;
        }
        for (si = 0; si < 4u; ++si) {
            char rel[256], path[QR_PATH_MAX];
            unsigned char *data = NULL;
            size_t size = 0, raster_size = 0;
            char err[256];
            uint32_t w = 0, h = 0;
            const unsigned char *raster = NULL;
            uint32_t exp_w = (si == 2u) ? 2u * roi->width + 4u : roi->width;
            uint32_t exp_h = roi->height;
            err[0] = '\0';
            (void)snprintf(rel, sizeof(rel), "crops/%s_%s.ppm", roi->name, suffixes[si]);
            if (qa_path_join(path, sizeof(path), out_dir, rel) != 0) {
                QA_CHECK(ctx, 0, "%s: crop path too long", test);
                continue;
            }
            if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: listed crop file missing: %s", test, rel);
                continue;
            }
            if (qa_ppm_parse_strict(data, size, &w, &h, &raster, &raster_size, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: %s invalid PPM: %s", test, rel, err);
            } else {
                QA_CHECK(ctx, w == exp_w && h == exp_h, "%s: %s dims=%ux%u expected %ux%u", test, rel,
                         (unsigned)w, (unsigned)h, (unsigned)exp_w, (unsigned)exp_h);
            }
            (void)raster;
            (void)raster_size;
            free(data);
        }
    }
}

int qr_run_cli(qa_ctx *ctx, const char *test, const char *cli_exe, const char *manifest_path,
               const char *out_dir)
{
    const char *args[6];
    char err[256];
    int rc;
    err[0] = '\0';
    (void)qr_remove_tree(out_dir);
    args[0] = "run";
    args[1] = "--manifest";
    args[2] = manifest_path;
    args[3] = "--out";
    args[4] = out_dir;
    args[5] = NULL;
    rc = qa_spawn(cli_exe, args, err, sizeof(err));
    if (rc < 0) {
        QA_CHECK(ctx, 0, "%s: failed to spawn CLI '%s': %s", test, cli_exe, err);
    }
    return rc;
}

int qr_verify_standard_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                              const qa_images *a, const qa_images *b, const qr_case_expect *expect,
                              const char *out_dir)
{
    char summary_path[QR_PATH_MAX], csv_path[QR_PATH_MAX];
    qr_summary sum;
    size_t i;
    int parsed;
    const char *module_token = isp_eval_module_name(manifest->module);

    memset(&sum, 0, sizeof(sum));
    if (qa_path_join(summary_path, sizeof(summary_path), out_dir, "summary.txt") != 0 ||
        qa_path_join(csv_path, sizeof(csv_path), out_dir, "metrics.csv") != 0) {
        QA_CHECK(ctx, 0, "%s: report path too long", test);
        return -1;
    }
    QA_CHECK(ctx, qa_file_exists(summary_path), "%s: summary.txt not written", test);
    QA_CHECK(ctx, qa_file_exists(csv_path), "%s: metrics.csv not written", test);
    if (!qa_file_exists(summary_path) || !qa_file_exists(csv_path)) {
        return -1;
    }
    parsed = qr_parse_summary(ctx, test, summary_path, &sum);
    if (parsed != 0) {
        return -1;
    }
    qr_verify_summary_keys(ctx, test, &sum, manifest);
    QA_CHECK(ctx, strcmp(module_token, expect->module) == 0,
             "%s: manifest module token '%s' != frozen module '%s'", test, module_token, expect->module);
    QA_CHECK(ctx, strcmp(sum.module, expect->module) == 0 && strcmp(sum.module, module_token) == 0,
             "%s: report CLI module identity '%s' expected '%s'", test, sum.module, expect->module);
    QA_CHECK(ctx, strcmp(sum.case_id, expect->case_id) == 0, "%s: report case_id '%s' expected '%s'", test,
             sum.case_id, expect->case_id);
    QA_CHECK(ctx, strcmp(sum.provenance, "synthetic_selfcheck") == 0 &&
                     strcmp(sum.data_note, QR_SYNTH_DATA_NOTE) == 0,
             "%s: report synthetic marker/data_note not frozen text", test);
    QA_CHECK(ctx, strcmp(sum.switch_confirmed, "yes") == 0, "%s: report switch_confirmed='%s' expected yes",
             test, sum.switch_confirmed);
    qr_verify_summary_invariants(ctx, test, &sum);
    QA_CHECK(ctx, strcmp(sum.verdict, expect->expected_verdict) == 0,
             "%s: verdict='%s' expected '%s'", test, sum.verdict, expect->expected_verdict);
    QA_CHECK(ctx, strcmp(sum.side_effect, expect->expected_side_effect) == 0,
             "%s: side_effect='%s' expected '%s'", test, sum.side_effect, expect->expected_side_effect);
    QA_CHECK(ctx, strcmp(sum.verdict_reason, expect->expected_verdict_reason) == 0,
             "%s: verdict_reason='%s' expected '%s'", test, sum.verdict_reason,
             expect->expected_verdict_reason);

    {
        size_t target_count = 0;
        int target_invalid = 0;
        for (i = 0; i < sum.metric_count; ++i) {
            if (strcmp(sum.metrics[i].role, "target") == 0) {
                ++target_count;
                if (!sum.metrics[i].valid) {
                    target_invalid = 1;
                }
            }
        }
        QA_CHECK(ctx, target_count >= 1u, "%s: report must carry >=1 TARGET metric", test);
        QA_CHECK(ctx, !target_invalid, "%s: normal case must not have invalid TARGET metric", test);
    }
    if (strcmp(expect->expected_verdict, "improved") == 0 ||
        strcmp(expect->expected_verdict, "improved_with_cost") == 0) {
        QA_CHECK(ctx, qr_target_has_directional_improvement(&sum),
                 "%s: improved verdict lacks directional TARGET metric movement", test);
    } else if (strcmp(expect->expected_verdict, "no_significant_change") == 0) {
        for (i = 0; i < sum.metric_count; ++i) {
            const qr_metric *mt = &sum.metrics[i];
            double a_v, b_v, d;
            if (!mt->valid) {
                continue;
            }
            if (qr_metric_delta(mt, &a_v, &b_v, &d)) {
                QA_CHECK(ctx, qr_abs_d(d) <= 1e-4 * (1.0 + qr_abs_d(a_v) + qr_abs_d(b_v)),
                         "%s: nochange metric %s delta=%.6g must be ~0", test, mt->id, d);
            }
        }
    }
    qr_verify_metrics_csv(ctx, test, &sum, csv_path, module_token);
    qr_verify_crops_exact(ctx, test, manifest, a, b, &sum, out_dir);
    (void)printf("  report %s/%s: verdict=%s side_effect=%s reason=%s metrics=%lu crops=%lu\n", test,
                 expect->case_id, sum.verdict, sum.side_effect, sum.verdict_reason,
                 (unsigned long)sum.metric_count, (unsigned long)sum.crop_line_count);
    return 0;
}

int qr_verify_unverified_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *manifest,
                                const qa_images *a, const qa_images *b, const qr_neg_expect *neg,
                                const char *module_token, const char *out_dir)
{
    char summary_path[QR_PATH_MAX], csv_path[QR_PATH_MAX];
    qr_summary sum;
    int parsed;
    memset(&sum, 0, sizeof(sum));
    if (qa_path_join(summary_path, sizeof(summary_path), out_dir, "summary.txt") != 0 ||
        qa_path_join(csv_path, sizeof(csv_path), out_dir, "metrics.csv") != 0) {
        QA_CHECK(ctx, 0, "%s: report path too long", test);
        return -1;
    }
    QA_CHECK(ctx, qa_file_exists(summary_path), "%s: summary.txt not written for negative case", test);
    QA_CHECK(ctx, qa_file_exists(csv_path), "%s: metrics.csv not written for negative case", test);
    if (!qa_file_exists(summary_path) || !qa_file_exists(csv_path)) {
        return -1;
    }
    parsed = qr_parse_summary(ctx, test, summary_path, &sum);
    if (parsed != 0) {
        return -1;
    }
    qr_verify_summary_keys(ctx, test, &sum, manifest);
    QA_CHECK(ctx, strcmp(module_token, isp_eval_module_name(manifest->module)) == 0,
             "%s: manifest module token changed unexpectedly", test);
    QA_CHECK(ctx, strcmp(sum.module, module_token) == 0,
             "%s: negative report module identity '%s' expected '%s'", test, sum.module, module_token);
    QA_CHECK(ctx, strcmp(sum.provenance, "synthetic_selfcheck") == 0 &&
                     strcmp(sum.data_note, QR_SYNTH_DATA_NOTE) == 0,
             "%s: negative report synthetic marker/data_note not preserved", test);
    qr_verify_summary_invariants(ctx, test, &sum);
    QA_CHECK(ctx, strcmp(sum.verdict, "unverified") == 0,
             "%s: negative input verdict='%s' expected unverified", test, sum.verdict);
    QA_CHECK(ctx, strcmp(sum.verdict, "improved") != 0 && strcmp(sum.verdict, "improved_with_cost") != 0 &&
                     strcmp(sum.verdict, "no_significant_change") != 0,
             "%s: abnormal input must not be accepted as improved/nochange (got '%s')", test, sum.verdict);
    if (neg->expect_unmeasured == 1) {
        QA_CHECK(ctx, strcmp(sum.side_effect, "unmeasured") == 0,
                 "%s: side_effect='%s' expected unmeasured for %s", test, sum.side_effect, neg->kind_name);
    }
    if (neg->reason_required[0] != '\0') {
        QA_CHECK(ctx, qr_summary_contains_reason(&sum, neg->reason_required),
                 "%s: verdict_reason='%s' lacks required reason '%s'", test, sum.verdict_reason,
                 neg->reason_required);
    }
    if (neg->reason_any[0] != '\0') {
        QA_CHECK(ctx, qr_summary_contains_any_reason(&sum, neg->reason_any),
                 "%s: verdict_reason='%s' lacks any expected reason '%s'", test, sum.verdict_reason,
                 neg->reason_any);
    }
    qr_verify_metrics_csv(ctx, test, &sum, csv_path, module_token);
    if (neg->require_no_report) {
        /* handled by qr_verify_no_report; not expected here */
    } else if (neg->strict_crops) {
        qr_verify_crops_exact(ctx, test, manifest, a, b, &sum, out_dir);
    } else {
        qr_verify_crops_light(ctx, test, manifest, &sum, out_dir, neg->allow_crop_error);
    }
    (void)printf("  negative %s/%s: verdict=%s side_effect=%s reason=%s\n", test, neg->kind_name, sum.verdict,
                 sum.side_effect, sum.verdict_reason);
    return 0;
}

int qr_verify_no_report(qa_ctx *ctx, const char *test, const char *out_dir)
{
    char summary_path[QR_PATH_MAX], csv_path[QR_PATH_MAX], crops_path[QR_PATH_MAX];
    QA_CHECK(ctx, !qa_dir_exists(out_dir), "%s: bad input negative must not create output directory", test);
    if (qa_path_join(summary_path, sizeof(summary_path), out_dir, "summary.txt") == 0 &&
        qa_path_join(csv_path, sizeof(csv_path), out_dir, "metrics.csv") == 0 &&
        qa_path_join(crops_path, sizeof(crops_path), out_dir, "crops") == 0) {
        QA_CHECK(ctx, !qa_file_exists(summary_path), "%s: summary.txt must not be written on bad input", test);
        QA_CHECK(ctx, !qa_file_exists(csv_path), "%s: metrics.csv must not be written on bad input", test);
        QA_CHECK(ctx, !qa_dir_exists(crops_path), "%s: crops must not be written on bad input", test);
    }
    return 0;
}
