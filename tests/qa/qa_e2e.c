#include "qa_e2e.h"
#include "qa_expected.h"
#include "qa_filechain.h"
#include "qa_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QA_SYNTH_DATA_NOTE "synthetic self-check only; does not validate a real ISP or real-device image quality"
#define QA_MAX_ROIS 16u
#define QA_MAX_SUMMARY_METRICS 16u
#define QA_MAX_CSV_ROWS 32u
#define QA_MAX_CSV_FIELDS 11u
#define QA_CSV_FIELD_MAX 512u
#define QA_TEXT_MAX 16384u

typedef struct parsed_metric {
    char id[64];
    char label[96];
    char role[16];
    char direction[24];
    char unit[32];
    char a[64];
    char b[64];
    char delta[64];
    int valid;
    char reason[256];
} parsed_metric;

typedef struct parsed_summary {
    char case_id[64];
    char module[32];
    char scene[64];
    char provenance[32];
    char data_note[256];
    char source_id[128];
    char source_frames[128];
    char exposure_group[128];
    char arm_a_config[256];
    char arm_b_config[256];
    char switch_confirmed[16];
    char evaluator_version[128];
    char contract_version[16];
    char verdict[32];
    char verdict_reason[256];
    char side_effect[32];
    char side_effect_note[256];
    char crop_frame_offset[16];
    parsed_metric metrics[QA_MAX_SUMMARY_METRICS];
    size_t metric_count;
    int has_metrics_section;
    int has_crops_section;
    char crop_lines[QA_MAX_ROIS][512];
    size_t crop_line_count;
    size_t crop_error_count;
} parsed_summary;

typedef struct csv_row {
    int field_count;
    char fields[QA_MAX_CSV_FIELDS][QA_CSV_FIELD_MAX];
} csv_row;

typedef struct unverified_expect {
    const char *reason_substring;
    int require_unmeasured;
} unverified_expect;

static int qa_abs_path(const char *cwd, const char *path, char *out, size_t out_size)
{
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    if ((path[0] >= 'A' && path[0] <= 'Z' && path[1] == ':') || path[0] == '/' || path[0] == '\\') {
        if (strlen(path) >= out_size) {
            return -1;
        }
        memcpy(out, path, strlen(path) + 1u);
        return 0;
    }
    return qa_path_join(out, out_size, cwd, path);
}

static void store_value(qa_ctx *ctx, const char *test, const char *field, const char *src, char *dst, size_t cap)
{
    size_t len = strlen(src);
    if (len >= cap) {
        QA_CHECK(ctx, 0, "%s: %s value too long (%lu bytes)", test, field, (unsigned long)len);
        dst[0] = '\0';
        return;
    }
    memcpy(dst, src, len + 1u);
}

static int next_line(const char **cursor, const char *end, char *out, size_t out_size, size_t *out_len)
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
    if (out_len != NULL) {
        *out_len = len;
    }
    *cursor = nl != NULL ? nl + 1 : end;
    return 1;
}

static int parse_double_strict(const char *text, double *out)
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
    if (endp == text || endp == NULL || *endp != '\0' || !isfinite(value)) {
        return 0;
    }
    if (out != NULL) {
        *out = value;
    }
    return 1;
}

static int split_metric_parts(const char *line, char parts[10][512])
{
    const char *p = line;
    size_t i;
    *parts[0] = '\0';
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
        if (len >= 512u) {
            return 0;
        }
        memcpy(parts[i], p, len);
        parts[i][len] = '\0';
        p = sep + 3;
    }
    if (strlen(p) >= 512u) {
        return 0;
    }
    memcpy(parts[9], p, strlen(p) + 1u);
    return 1;
}

static int parse_metric_line(qa_ctx *ctx, const char *test, const char *line, parsed_metric *out)
{
    char parts[10][512];
    const char *v;
    double a, b, delta;
    memset(out, 0, sizeof(*out));
    if (!split_metric_parts(line, parts)) {
        QA_CHECK(ctx, 0, "%s: malformed summary metric line: %s", test, line);
        return -1;
    }
    store_value(ctx, test, "metric.id", parts[0], out->id, sizeof(out->id));
    store_value(ctx, test, "metric.label", parts[1], out->label, sizeof(out->label));
    if (!qa_str_starts_with(parts[2], "role=") || !qa_str_starts_with(parts[3], "direction=") ||
        !qa_str_starts_with(parts[4], "unit=") || !qa_str_starts_with(parts[5], "a=") ||
        !qa_str_starts_with(parts[6], "b=") || !qa_str_starts_with(parts[7], "delta=") ||
        !qa_str_starts_with(parts[8], "valid=") || !qa_str_starts_with(parts[9], "reason=")) {
        QA_CHECK(ctx, 0, "%s: summary metric line has bad field prefix: %s", test, line);
        return -1;
    }
    store_value(ctx, test, "metric.role", parts[2] + 5, out->role, sizeof(out->role));
    store_value(ctx, test, "metric.direction", parts[3] + 10, out->direction, sizeof(out->direction));
    store_value(ctx, test, "metric.unit", parts[4] + 5, out->unit, sizeof(out->unit));
    store_value(ctx, test, "metric.a", parts[5] + 2, out->a, sizeof(out->a));
    store_value(ctx, test, "metric.b", parts[6] + 2, out->b, sizeof(out->b));
    store_value(ctx, test, "metric.delta", parts[7] + 6, out->delta, sizeof(out->delta));
    v = parts[8] + 6;
    if (strcmp(v, "true") == 0) {
        out->valid = 1;
    } else if (strcmp(v, "false") == 0) {
        out->valid = 0;
    } else {
        QA_CHECK(ctx, 0, "%s: summary metric valid token='%s'", test, v);
        return -1;
    }
    v = parts[9] + 7;
    store_value(ctx, test, "metric.reason", v, out->reason, sizeof(out->reason));

    QA_CHECK(ctx, strcmp(out->role, "target") == 0 || strcmp(out->role, "side_effect") == 0,
             "%s: metric %s invalid role '%s'", test, out->id, out->role);
    QA_CHECK(ctx, strcmp(out->direction, "higher_is_better") == 0 ||
                     strcmp(out->direction, "lower_is_better") == 0 || strcmp(out->direction, "none") == 0,
             "%s: metric %s invalid direction '%s'", test, out->id, out->direction);
    QA_CHECK(ctx, out->id[0] != '\0' && out->label[0] != '\0' && out->unit[0] != '\0',
             "%s: metric has empty id/label/unit", test);
    if (out->valid) {
        QA_CHECK(ctx, parse_double_strict(out->a, &a), "%s: metric %s valid a='%s' not numeric", test, out->id,
                 out->a);
        QA_CHECK(ctx, parse_double_strict(out->b, &b), "%s: metric %s valid b='%s' not numeric", test, out->id,
                 out->b);
        QA_CHECK(ctx, parse_double_strict(out->delta, &delta), "%s: metric %s valid delta='%s' not numeric",
                 test, out->id, out->delta);
        QA_CHECK(ctx, strcmp(out->reason, "-") == 0, "%s: valid metric %s summary reason='%s' expected '-'",
                 test, out->id, out->reason);
        QA_CHECK(ctx, parse_double_strict(out->a, &a) && parse_double_strict(out->b, &b) &&
                         parse_double_strict(out->delta, &delta) &&
                         fabs(delta - (b - a)) <= 1e-4 * (1.0 + fabs(a) + fabs(b)),
                 "%s: metric %s delta=%.6g != b-a=%.6g", test, out->id, delta, b - a);
    } else {
        QA_CHECK(ctx, strcmp(out->a, "n/a") == 0 && strcmp(out->b, "n/a") == 0 && strcmp(out->delta, "n/a") == 0,
                 "%s: invalid metric %s should print n/a values, got a=%s b=%s delta=%s", test, out->id, out->a,
                 out->b, out->delta);
        QA_CHECK(ctx, out->reason[0] != '\0' && strcmp(out->reason, "-") != 0,
                 "%s: invalid metric %s missing reason (got '%s')", test, out->id, out->reason);
    }
    return 0;
}

static int parse_summary(qa_ctx *ctx, const char *test, const char *path, parsed_summary *out)
{
    static const char *const key_prefixes[18] = {
        "case_id: ",       "module: ",          "scene: ",       "provenance: ",
        "data_note: ",     "source_id: ",       "source_frames: ", "exposure_group: ",
        "arm_a_config: ",  "arm_b_config: ",    "switch_confirmed: ", "evaluator_version: ",
        "contract_version: ", "verdict: ",      "verdict_reason: ", "side_effect: ",
        "side_effect_note: ", "crop_frame_offset: ",
    };
    unsigned char *data = NULL;
    size_t size = 0;
    char err[256];
    const char *cur;
    const char *end;
    int line_index = 0;
    int in_metrics = 0;
    int in_crops = 0;
    char line[1200];

    memset(out, 0, sizeof(*out));
    err[0] = '\0';
    if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read %s", test, path);
        return -1;
    }
    if (memchr(data, '\r', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: summary.txt contains CR (contract requires LF)", test);
    }
    cur = (const char *)data;
    end = cur + size;
    while (1) {
        size_t line_len = 0;
        int rr = next_line(&cur, end, line, sizeof(line), &line_len);
        if (rr == 0) {
            break;
        }
        if (rr < 0) {
            QA_CHECK(ctx, 0, "%s: summary line %d exceeds %lu bytes", test, line_index + 1,
                     (unsigned long)(sizeof(line) - 1));
            break;
        }
        if (line_index < 18) {
            const char *prefix = key_prefixes[line_index];
            size_t plen = strlen(prefix);
            QA_CHECK(ctx, strncmp(line, prefix, plen) == 0, "%s: summary line %d expected prefix '%s' got '%s'",
                     test, line_index + 1, prefix, line);
            if (strncmp(line, prefix, plen) == 0) {
                const char *val = line + plen;
                switch (line_index) {
                case 0: store_value(ctx, test, "case_id", val, out->case_id, sizeof(out->case_id)); break;
                case 1: store_value(ctx, test, "module", val, out->module, sizeof(out->module)); break;
                case 2: store_value(ctx, test, "scene", val, out->scene, sizeof(out->scene)); break;
                case 3: store_value(ctx, test, "provenance", val, out->provenance, sizeof(out->provenance)); break;
                case 4: store_value(ctx, test, "data_note", val, out->data_note, sizeof(out->data_note)); break;
                case 5: store_value(ctx, test, "source_id", val, out->source_id, sizeof(out->source_id)); break;
                case 6:
                    store_value(ctx, test, "source_frames", val, out->source_frames, sizeof(out->source_frames));
                    break;
                case 7:
                    store_value(ctx, test, "exposure_group", val, out->exposure_group,
                                sizeof(out->exposure_group));
                    break;
                case 8:
                    store_value(ctx, test, "arm_a_config", val, out->arm_a_config, sizeof(out->arm_a_config));
                    break;
                case 9:
                    store_value(ctx, test, "arm_b_config", val, out->arm_b_config, sizeof(out->arm_b_config));
                    break;
                case 10:
                    store_value(ctx, test, "switch_confirmed", val, out->switch_confirmed,
                                sizeof(out->switch_confirmed));
                    break;
                case 11:
                    store_value(ctx, test, "evaluator_version", val, out->evaluator_version,
                                sizeof(out->evaluator_version));
                    break;
                case 12:
                    store_value(ctx, test, "contract_version", val, out->contract_version,
                                sizeof(out->contract_version));
                    break;
                case 13: store_value(ctx, test, "verdict", val, out->verdict, sizeof(out->verdict)); break;
                case 14:
                    store_value(ctx, test, "verdict_reason", val, out->verdict_reason,
                                sizeof(out->verdict_reason));
                    break;
                case 15:
                    store_value(ctx, test, "side_effect", val, out->side_effect, sizeof(out->side_effect));
                    break;
                case 16:
                    store_value(ctx, test, "side_effect_note", val, out->side_effect_note,
                                sizeof(out->side_effect_note));
                    break;
                case 17:
                    store_value(ctx, test, "crop_frame_offset", val, out->crop_frame_offset,
                                sizeof(out->crop_frame_offset));
                    break;
                default:
                    break;
                }
            }
        } else if (line_index == 18) {
            QA_CHECK(ctx, strcmp(line, "metrics:") == 0, "%s: summary line 19 expected 'metrics:' got '%s'", test,
                     line);
            out->has_metrics_section = strcmp(line, "metrics:") == 0;
            in_metrics = 1;
        } else if (in_metrics) {
            if (strcmp(line, "crops:") == 0) {
                in_metrics = 0;
                in_crops = 1;
                out->has_crops_section = 1;
            } else if (qa_str_starts_with(line, "metric: ")) {
                if (out->metric_count >= QA_MAX_SUMMARY_METRICS) {
                    QA_CHECK(ctx, 0, "%s: too many summary metrics (>%u)", test, (unsigned)QA_MAX_SUMMARY_METRICS);
                } else if (parse_metric_line(ctx, test, line, &out->metrics[out->metric_count]) == 0) {
                    ++out->metric_count;
                } else {
                    ++out->metric_count;
                }
            } else {
                QA_CHECK(ctx, 0, "%s: unexpected line in summary metrics section: '%s'", test, line);
            }
        } else if (in_crops) {
            if (qa_str_starts_with(line, "crop: ")) {
                if (out->crop_line_count < QA_MAX_ROIS) {
                    store_value(ctx, test, "crop_line", line, out->crop_lines[out->crop_line_count],
                                sizeof(out->crop_lines[0]));
                } else {
                    QA_CHECK(ctx, 0, "%s: too many crop lines", test);
                }
                ++out->crop_line_count;
            } else if (qa_str_starts_with(line, "crop_error: ")) {
                ++out->crop_error_count;
            } else if (qa_str_starts_with(line, "note: ")) {
                /* allowed supplemental note */
            } else {
                QA_CHECK(ctx, 0, "%s: unexpected line after summary crops: '%s'", test, line);
            }
        } else {
            QA_CHECK(ctx, 0, "%s: unexpected summary line %d: '%s'", test, line_index + 1, line);
        }
        ++line_index;
    }
    QA_CHECK(ctx, line_index >= 19, "%s: summary too short (%d lines)", test, line_index);
    QA_CHECK(ctx, out->has_metrics_section && out->has_crops_section,
             "%s: summary missing metrics:/crops: sections", test);
    free(data);
    return 0;
}

static int parse_csv_file(qa_ctx *ctx, const char *test, const char *path, csv_row rows[], size_t max_rows,
                          size_t *out_row_count)
{
    unsigned char *data = NULL;
    size_t size = 0;
    char err[256];
    size_t i;
    size_t row_count = 0;
    size_t flen = 0;
    int field_started = 0;
    int in_quotes = 0;
    int field_count = 0;
    char field[QA_CSV_FIELD_MAX];

    *out_row_count = 0;
    err[0] = '\0';
    if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read %s", test, path);
        return -1;
    }
    if (size >= 3u && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        QA_CHECK(ctx, 0, "%s: metrics.csv must not contain a BOM", test);
    }
    if (memchr(data, '\r', size) != NULL) {
        QA_CHECK(ctx, 0, "%s: metrics.csv contains CR (contract requires LF)", test);
    }
    memset(field, 0, sizeof(field));
    for (i = 0; i <= size; ++i) {
        unsigned char c = i < size ? data[i] : (unsigned char)'\n';
        int at_end = i == size;
        if (in_quotes) {
            if (at_end) {
                QA_CHECK(ctx, 0, "%s: metrics.csv has unterminated quoted field", test);
                free(data);
                return -1;
            }
            if (c == '"') {
                if (i + 1u < size && data[i + 1u] == '"') {
                    if (flen + 1u < sizeof(field)) field[flen++] = '"';
                    ++i;
                } else {
                    in_quotes = 0;
                }
            } else {
                if (flen + 1u < sizeof(field)) {
                    field[flen++] = (char)c;
                } else {
                    QA_CHECK(ctx, 0, "%s: CSV field too long", test);
                }
            }
            continue;
        }
        if (c == '"' && flen == 0 && !field_started) {
            in_quotes = 1;
            field_started = 1;
        } else if (c == ',') {
            field[flen] = '\0';
            if (field_count >= (int)QA_MAX_CSV_FIELDS) {
                QA_CHECK(ctx, 0, "%s: CSV row has too many fields", test);
            } else {
                memcpy(rows[row_count].fields[field_count], field, flen + 1u);
            }
            ++field_count;
            flen = 0;
            field_started = 0;
            field[0] = '\0';
            if (at_end) {
                break;
            }
        } else if (c == '\n') {
            if (at_end && flen == 0 && !field_started && field_count == 0) {
                break;
            }
            field[flen] = '\0';
            if (field_count >= (int)QA_MAX_CSV_FIELDS) {
                QA_CHECK(ctx, 0, "%s: CSV row has too many fields", test);
            } else {
                memcpy(rows[row_count].fields[field_count], field, flen + 1u);
            }
            ++field_count;
            rows[row_count].field_count = field_count;
            ++row_count;
            if (row_count >= max_rows) {
                QA_CHECK(ctx, 0, "%s: metrics.csv has too many rows", test);
                free(data);
                *out_row_count = row_count;
                return -1;
            }
            field_count = 0;
            flen = 0;
            field_started = 0;
            field[0] = '\0';
            if (at_end) {
                break;
            }
        } else if (c == '"') {
            QA_CHECK(ctx, 0, "%s: metrics.csv has unexpected quote in unquoted field", test);
        } else {
            if (flen + 1u < sizeof(field)) {
                field[flen++] = (char)c;
            } else {
                QA_CHECK(ctx, 0, "%s: CSV field too long", test);
            }
            field_started = 1;
        }
    }
    free(data);
    *out_row_count = row_count;
    return 0;
}

/* ---------------------- report field/consistency checks ------------------ */

static void verify_summary_keys(qa_ctx *ctx, const char *test, const parsed_summary *sum,
                                const isp_eval_manifest *m, uint32_t crop_offset, int is_negative,
                                const char *expected_switch_confirmed)
{
    QA_CHECK(ctx, strcmp(sum->case_id, m->case_id) == 0, "%s: summary case_id='%s' manifest='%s'", test,
             sum->case_id, m->case_id);
    QA_CHECK(ctx, strcmp(sum->module, isp_eval_module_name(m->module)) == 0,
             "%s: summary module='%s' manifest='%s'", test, sum->module, isp_eval_module_name(m->module));
    QA_CHECK(ctx, strcmp(sum->scene, m->scene) == 0, "%s: summary scene='%s' manifest='%s'", test, sum->scene,
             m->scene);
    QA_CHECK(ctx, strcmp(sum->provenance, "synthetic_selfcheck") == 0,
             "%s: summary provenance='%s' must be synthetic_selfcheck", test, sum->provenance);
    QA_CHECK(ctx, strcmp(sum->data_note, QA_SYNTH_DATA_NOTE) == 0,
             "%s: summary data_note='%s' does not match frozen synthetic text", test, sum->data_note);
    QA_CHECK(ctx, strcmp(sum->source_id, m->source_id) == 0, "%s: summary source_id mismatch", test);
    QA_CHECK(ctx, strcmp(sum->source_frames, m->source_frames) == 0, "%s: summary source_frames mismatch", test);
    QA_CHECK(ctx, strcmp(sum->exposure_group, m->exposure_group) == 0, "%s: summary exposure_group mismatch",
             test);
    QA_CHECK(ctx, strcmp(sum->arm_a_config, m->arm_a_config) == 0, "%s: summary arm_a_config mismatch", test);
    QA_CHECK(ctx, strcmp(sum->arm_b_config, m->arm_b_config) == 0, "%s: summary arm_b_config mismatch", test);
    QA_CHECK(ctx, strcmp(sum->switch_confirmed,
                         expected_switch_confirmed != NULL ? expected_switch_confirmed
                                                          : (m->switch_confirmed ? "yes" : "no")) == 0,
             "%s: summary switch_confirmed='%s'", test, sum->switch_confirmed);
    QA_CHECK(ctx, sum->evaluator_version[0] != '\0', "%s: empty evaluator_version", test);
    QA_CHECK(ctx, strcmp(sum->contract_version, "1") == 0, "%s: contract_version='%s' expected 1", test,
             sum->contract_version);
    {
        char expected_offset[32];
        (void)snprintf(expected_offset, sizeof(expected_offset), "%u", (unsigned)crop_offset);
        QA_CHECK(ctx, strcmp(sum->crop_frame_offset, expected_offset) == 0,
                 "%s: crop_frame_offset='%s' expected '%s'", test, sum->crop_frame_offset, expected_offset);
    }
    QA_CHECK(ctx, strcmp(sum->side_effect, "unmeasured") == 0 || strcmp(sum->side_effect, "clean") == 0 ||
                     strcmp(sum->side_effect, "cost") == 0,
             "%s: invalid side_effect token '%s'", test, sum->side_effect);
    if (!is_negative || strcmp(sum->side_effect, "unmeasured") != 0) {
        QA_CHECK(ctx, sum->side_effect_note[0] != '\0', "%s: empty side_effect_note", test);
    }
}

static size_t count_target_metrics(const parsed_summary *sum, size_t *invalid_targets)
{
    size_t i;
    size_t targets = 0;
    size_t invalid = 0;
    for (i = 0; i < sum->metric_count; ++i) {
        if (strcmp(sum->metrics[i].role, "target") == 0) {
            ++targets;
            if (!sum->metrics[i].valid) {
                ++invalid;
            }
        }
    }
    *invalid_targets = invalid;
    return targets;
}

static void verify_verdict_consistency(qa_ctx *ctx, const char *test, const parsed_summary *sum)
{
    size_t invalid_targets = 0;
    size_t targets = count_target_metrics(sum, &invalid_targets);
    const char *verdict = sum->verdict;
    const char *reason = sum->verdict_reason;
    const char *side = sum->side_effect;

    QA_CHECK(ctx, reason[0] != '\0', "%s: empty verdict_reason for verdict '%s'", test, verdict);
    QA_CHECK(ctx, sum->metric_count <= ISP_EVAL_MAX_METRICS, "%s: metric_count=%lu exceeds %d", test,
             (unsigned long)sum->metric_count, ISP_EVAL_MAX_METRICS);
    if (invalid_targets > 0 || targets == 0) {
        QA_CHECK(ctx, strcmp(verdict, "unverified") == 0,
                 "%s: no-valid-target (%lu invalid of %lu) must yield unverified, got %s", test,
                 (unsigned long)invalid_targets, (unsigned long)targets, verdict);
    }
    if (strcmp(verdict, "improved") == 0) {
        QA_CHECK(ctx, strcmp(reason, "target_improved") == 0 && strcmp(side, "clean") == 0,
                 "%s: improved requires target_improved+clean, got reason='%s' side='%s'", test, reason, side);
        QA_CHECK(ctx, targets > 0 && invalid_targets == 0, "%s: improved requires valid target metrics", test);
    } else if (strcmp(verdict, "improved_with_cost") == 0) {
        QA_CHECK(ctx, strcmp(reason, "target_improved_with_side_effect_cost") == 0 && strcmp(side, "cost") == 0,
                 "%s: improved_with_cost requires target_improved_with_side_effect_cost+cost, got reason='%s' side='%s'",
                 test, reason, side);
        QA_CHECK(ctx, targets > 0 && invalid_targets == 0,
                 "%s: improved_with_cost requires valid target metrics", test);
    } else if (strcmp(verdict, "no_significant_change") == 0) {
        QA_CHECK(ctx, strcmp(reason, "target_no_significant_change") == 0 && strcmp(side, "cost") != 0,
                 "%s: no_significant_change requires target_no_significant_change and side!=cost, got reason='%s' side='%s'",
                 test, reason, side);
        QA_CHECK(ctx, targets > 0 && invalid_targets == 0,
                 "%s: no_significant_change requires valid target metrics", test);
    } else if (strcmp(verdict, "worse") == 0) {
        QA_CHECK(ctx, strcmp(reason, "target_outcome_worse") == 0 ||
                         strcmp(reason, "side_effect_cost_without_target_improvement") == 0,
                 "%s: worse has unexpected reason '%s'", test, reason);
        QA_CHECK(ctx, targets > 0 && invalid_targets == 0, "%s: worse requires valid target metrics", test);
    } else if (strcmp(verdict, "unverified") == 0) {
        /* explicit reason already checked non-empty */
    } else {
        QA_CHECK(ctx, 0, "%s: invalid verdict token '%s'", test, verdict);
    }
}

static void verify_metrics_csv(qa_ctx *ctx, const char *test, const parsed_summary *sum, const char *csv_path,
                               const char *manifest_module_token, int expect_nonempty_metrics)
{
    static const char header_exact[] =
        "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason";
    static const char *const header_fields[11] = {
        "module", "metric_id", "label", "role", "direction", "unit",
        "a_value", "b_value", "delta", "valid", "invalid_reason",
    };
    csv_row rows[QA_MAX_CSV_ROWS];
    size_t row_count = 0;
    size_t i;
    memset(rows, 0, sizeof(rows));
    if (parse_csv_file(ctx, test, csv_path, rows, QA_MAX_CSV_ROWS, &row_count) != 0) {
        return;
    }
    QA_CHECK(ctx, row_count >= 1u, "%s: metrics.csv is empty", test);
    if (row_count < 1u) {
        return;
    }
    QA_CHECK(ctx, rows[0].field_count == 11, "%s: CSV header has %d fields expected 11", test,
             rows[0].field_count);
    for (i = 0; i < 11u; ++i) {
        QA_CHECK(ctx, strcmp(rows[0].fields[i], header_fields[i]) == 0,
                 "%s: CSV header field %lu='%s' expected '%s'", test, (unsigned long)i,
                 i < (size_t)rows[0].field_count ? rows[0].fields[i] : "<missing>", header_fields[i]);
    }
    QA_CHECK(ctx, strstr(header_exact, "%") == NULL, "%s: CSV header must not contain percent column", test);
    QA_CHECK(ctx, row_count - 1u == sum->metric_count, "%s: CSV data rows=%lu summary metrics=%lu", test,
             (unsigned long)(row_count - 1u), (unsigned long)sum->metric_count);
    if (expect_nonempty_metrics) {
        QA_CHECK(ctx, sum->metric_count >= 1u, "%s: expected at least one metric in report", test);
    }
    for (i = 0; i < sum->metric_count && i + 1u < row_count && i + 1u < QA_MAX_CSV_ROWS; ++i) {
        const parsed_metric *pm = &sum->metrics[i];
        const csv_row *row = &rows[i + 1u];
        QA_CHECK(ctx, row->field_count == 11, "%s: CSV row %lu has %d fields", test, (unsigned long)(i + 1u),
                 row->field_count);
        if (row->field_count != 11) {
            continue;
        }
        QA_CHECK(ctx, strcmp(row->fields[0], manifest_module_token) == 0, "%s: CSV row %lu module='%s' expected '%s'",
                 test, (unsigned long)(i + 1u), row->fields[0], manifest_module_token);
        QA_CHECK(ctx, strcmp(row->fields[1], pm->id) == 0, "%s: CSV row %lu metric_id='%s' summary='%s'", test,
                 (unsigned long)(i + 1u), row->fields[1], pm->id);
        QA_CHECK(ctx, strcmp(row->fields[2], pm->label) == 0, "%s: CSV row %lu label mismatch for %s", test,
                 (unsigned long)(i + 1u), pm->id);
        QA_CHECK(ctx, strcmp(row->fields[3], pm->role) == 0, "%s: CSV row %lu role='%s' summary='%s'", test,
                 (unsigned long)(i + 1u), row->fields[3], pm->role);
        QA_CHECK(ctx, strcmp(row->fields[4], pm->direction) == 0, "%s: CSV row %lu direction mismatch for %s",
                 test, (unsigned long)(i + 1u), pm->id);
        QA_CHECK(ctx, strcmp(row->fields[5], pm->unit) == 0, "%s: CSV row %lu unit mismatch for %s", test,
                 (unsigned long)(i + 1u), pm->id);
        if (pm->valid) {
            QA_CHECK(ctx, strcmp(row->fields[9], "true") == 0, "%s: CSV row %lu valid='%s' expected true", test,
                     (unsigned long)(i + 1u), row->fields[9]);
            QA_CHECK(ctx, strcmp(row->fields[6], pm->a) == 0 && strcmp(row->fields[7], pm->b) == 0 &&
                             strcmp(row->fields[8], pm->delta) == 0,
                     "%s: CSV row %lu values (%s,%s,%s) != summary (%s,%s,%s)", test, (unsigned long)(i + 1u),
                     row->fields[6], row->fields[7], row->fields[8], pm->a, pm->b, pm->delta);
            QA_CHECK(ctx, row->fields[10][0] == '\0', "%s: CSV valid row %lu has invalid_reason '%s'", test,
                     (unsigned long)(i + 1u), row->fields[10]);
        } else {
            QA_CHECK(ctx, strcmp(row->fields[9], "false") == 0, "%s: CSV row %lu valid='%s' expected false", test,
                     (unsigned long)(i + 1u), row->fields[9]);
            QA_CHECK(ctx, row->fields[6][0] == '\0' && row->fields[7][0] == '\0' && row->fields[8][0] == '\0',
                     "%s: CSV invalid row %lu values must be empty", test, (unsigned long)(i + 1u));
            QA_CHECK(ctx, strcmp(row->fields[10], pm->reason) == 0,
                     "%s: CSV invalid row %lu reason='%s' summary='%s'", test, (unsigned long)(i + 1u),
                     row->fields[10], pm->reason);
        }
    }
}

/* ---------------------------- crop verification -------------------------- */

static void build_frame_view(const qa_image *img, isp_eval_frame_view *view)
{
    memset(view, 0, sizeof(*view));
    view->format = img->format;
    view->width = img->width;
    view->height = img->height;
    view->range = img->range;
    view->matrix = img->matrix;
    if (img->format == ISP_EVAL_PIX_NV12) {
        view->data[0] = img->data;
        view->data[1] = img->data + (size_t)img->width * img->height;
        view->stride[0] = img->width;
        view->stride[1] = img->width;
    } else {
        view->data[0] = img->data;
        view->data[1] = NULL;
        view->stride[0] = img->width * 3u;
        view->stride[1] = 0u;
    }
}

static void compare_file_bytes(qa_ctx *ctx, const char *test, const char *label, const char *path,
                               const unsigned char *expected, size_t expected_size)
{
    unsigned char *actual = NULL;
    size_t actual_size = 0;
    char err[256];
    err[0] = '\0';
    if (qa_read_file(path, &actual, &actual_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: %s missing: %s", test, label, err);
        return;
    }
    QA_CHECK(ctx, actual_size == expected_size, "%s: %s file size=%lu expected %lu", test, label,
             (unsigned long)actual_size, (unsigned long)expected_size);
    if (actual_size == expected_size) {
        size_t i;
        int diff = -1;
        for (i = 0; i < actual_size; ++i) {
            if (actual[i] != expected[i]) {
                diff = (int)i;
                break;
            }
        }
        QA_CHECK(ctx, diff < 0, "%s: %s content differs at byte %d (actual=0x%02x expected=0x%02x)", test, label,
                 diff, diff >= 0 ? actual[diff] : 0, diff >= 0 ? expected[diff] : 0);
    }
    free(actual);
}

static void verify_crops_exact(qa_ctx *ctx, const char *test, const isp_eval_manifest *m, const char *out_dir,
                               uint32_t crop_offset)
{
    qa_images a, b;
    char err[256];
    uint32_t frame_index = m->start_frame + crop_offset;
    size_t roi_i;
    int ok = 1;

    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    err[0] = '\0';
    if (qa_source_read_all(&m->arm_a, NULL, &a, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read arm_a for crop check: %s", test, err);
        ok = 0;
    }
    err[0] = '\0';
    if (qa_source_read_all(&m->arm_b, NULL, &b, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read arm_b for crop check: %s", test, err);
        ok = 0;
    }
    if (!ok) {
        qa_images_free(&a);
        qa_images_free(&b);
        return;
    }
    QA_CHECK(ctx, (size_t)frame_index < a.count && (size_t)frame_index < b.count,
             "%s: crop frame %u out of range (counts %lu/%lu)", test, (unsigned)frame_index,
             (unsigned long)a.count, (unsigned long)b.count);
    if ((size_t)frame_index >= a.count || (size_t)frame_index >= b.count) {
        qa_images_free(&a);
        qa_images_free(&b);
        return;
    }
    {
        isp_eval_frame_view va, vb;
        build_frame_view(&a.frames[frame_index], &va);
        build_frame_view(&b.frames[frame_index], &vb);
        for (roi_i = 0; roi_i < m->roi_count; ++roi_i) {
            const isp_eval_roi *roi = &m->rois[roi_i];
            size_t rgb_size = (size_t)roi->width * roi->height * 3u;
            unsigned char *off = (unsigned char *)malloc(rgb_size);
            unsigned char *on = (unsigned char *)malloc(rgb_size);
            unsigned char *ab_rgb = NULL;
            unsigned char *diff_rgb = (unsigned char *)malloc(rgb_size);
            unsigned char *off_ppm = NULL, *on_ppm = NULL, *ab_ppm = NULL, *diff_ppm = NULL;
            size_t off_size = 0, on_size = 0, ab_size = 0, diff_size = 0;
            char label[256];
            uint32_t ab_w = 2u * roi->width + 4u;
            size_t ab_rgb_size = (size_t)ab_w * roi->height * 3u;
            isp_eval_error ferr;
            int fail = 0;

            if (off == NULL || on == NULL || diff_rgb == NULL) {
                QA_CHECK(ctx, 0, "%s: out of memory for crop ROI %s", test, roi->name);
                free(off); free(on); free(diff_rgb);
                continue;
            }
            isp_eval_error_clear(&ferr);
            if (isp_eval_frame_to_rgb8(&va, roi->x, roi->y, roi->width, roi->height, off, roi->width * 3u,
                                       &ferr) != ISP_EVAL_OK ||
                isp_eval_frame_to_rgb8(&vb, roi->x, roi->y, roi->width, roi->height, on, roi->width * 3u,
                                       &ferr) != ISP_EVAL_OK) {
                QA_CHECK(ctx, 0, "%s: core RGB conversion failed for crop %s: %s", test, roi->name, ferr.message);
                free(off); free(on); free(diff_rgb);
                continue;
            }
            {
                size_t i;
                for (i = 0; i < rgb_size; ++i) {
                    int d = (int)off[i] - (int)on[i];
                    diff_rgb[i] = (unsigned char)(d < 0 ? -d : d);
                }
            }
            ab_rgb = (unsigned char *)malloc(ab_rgb_size);
            if (ab_rgb == NULL) {
                QA_CHECK(ctx, 0, "%s: out of memory for ab crop %s", test, roi->name);
                free(off); free(on); free(diff_rgb);
                continue;
            }
            {
                uint32_t y, x;
                for (y = 0; y < roi->height; ++y) {
                    unsigned char *dst = ab_rgb + (size_t)y * ab_w * 3u;
                    const unsigned char *src_a = off + (size_t)y * roi->width * 3u;
                    const unsigned char *src_b = on + (size_t)y * roi->width * 3u;
                    memcpy(dst, src_a, (size_t)roi->width * 3u);
                    for (x = 0; x < 4u; ++x) {
                        dst[(size_t)roi->width * 3u + (size_t)x * 3u] = 128u;
                        dst[(size_t)roi->width * 3u + (size_t)x * 3u + 1u] = 128u;
                        dst[(size_t)roi->width * 3u + (size_t)x * 3u + 2u] = 128u;
                    }
                    memcpy(dst + ((size_t)roi->width + 4u) * 3u, src_b, (size_t)roi->width * 3u);
                }
            }
            if (qa_ppm_build(roi->width, roi->height, off, &off_ppm, &off_size, err, sizeof(err)) != 0 ||
                qa_ppm_build(roi->width, roi->height, on, &on_ppm, &on_size, err, sizeof(err)) != 0 ||
                qa_ppm_build(ab_w, roi->height, ab_rgb, &ab_ppm, &ab_size, err, sizeof(err)) != 0 ||
                qa_ppm_build(roi->width, roi->height, diff_rgb, &diff_ppm, &diff_size, err, sizeof(err)) != 0) {
                QA_CHECK(ctx, 0, "%s: failed to build expected PPM for %s", test, roi->name);
                fail = 1;
            }
            if (!fail) {
                char file[1400];
                (void)snprintf(label, sizeof(label), "crops/%s_off.ppm", roi->name);
                if (qa_path_join(file, sizeof(file), out_dir, label) != 0) {
                    QA_CHECK(ctx, 0, "%s: crop path too long", test);
                } else {
                    compare_file_bytes(ctx, test, label, file, off_ppm, off_size);
                }
                (void)snprintf(label, sizeof(label), "crops/%s_on.ppm", roi->name);
                if (qa_path_join(file, sizeof(file), out_dir, label) != 0) {
                    QA_CHECK(ctx, 0, "%s: crop path too long", test);
                } else {
                    compare_file_bytes(ctx, test, label, file, on_ppm, on_size);
                }
                (void)snprintf(label, sizeof(label), "crops/%s_ab.ppm", roi->name);
                if (qa_path_join(file, sizeof(file), out_dir, label) != 0) {
                    QA_CHECK(ctx, 0, "%s: crop path too long", test);
                } else {
                    compare_file_bytes(ctx, test, label, file, ab_ppm, ab_size);
                }
                (void)snprintf(label, sizeof(label), "crops/%s_diff.ppm", roi->name);
                if (qa_path_join(file, sizeof(file), out_dir, label) != 0) {
                    QA_CHECK(ctx, 0, "%s: crop path too long", test);
                } else {
                    compare_file_bytes(ctx, test, label, file, diff_ppm, diff_size);
                }
            }
            free(off);
            free(on);
            free(ab_rgb);
            free(diff_rgb);
            free(off_ppm);
            free(on_ppm);
            free(ab_ppm);
            free(diff_ppm);
        }
    }
    qa_images_free(&a);
    qa_images_free(&b);
}

static int summary_has_exact_crop_line(const parsed_summary *sum, const char *roi_name)
{
    char expected[512];
    size_t i;
    (void)snprintf(expected, sizeof(expected),
                   "crop: %s off=crops/%s_off.ppm on=crops/%s_on.ppm ab=crops/%s_ab.ppm diff=crops/%s_diff.ppm",
                   roi_name, roi_name, roi_name, roi_name, roi_name);
    for (i = 0; i < sum->crop_line_count && i < QA_MAX_ROIS; ++i) {
        if (strcmp(sum->crop_lines[i], expected) == 0) {
            return 1;
        }
    }
    return 0;
}

static void verify_crops_light(qa_ctx *ctx, const char *test, const isp_eval_manifest *m,
                               const parsed_summary *sum, const char *out_dir)
{
    size_t roi_i;
    QA_CHECK(ctx, sum->crop_line_count + sum->crop_error_count >= 1u,
             "%s: summary must contain crop lines or crop_error after crops:", test);
    for (roi_i = 0; roi_i < m->roi_count; ++roi_i) {
        const isp_eval_roi *roi = &m->rois[roi_i];
        if (!summary_has_exact_crop_line(sum, roi->name)) {
            continue;
        }
        {
            static const char *const suffixes[4] = {"off", "on", "ab", "diff"};
            uint32_t exp_w[4];
            uint32_t exp_h[4];
            size_t si;
            exp_w[0] = roi->width;
            exp_h[0] = roi->height;
            exp_w[1] = roi->width;
            exp_h[1] = roi->height;
            exp_w[2] = 2u * roi->width + 4u;
            exp_h[2] = roi->height;
            exp_w[3] = roi->width;
            exp_h[3] = roi->height;
            for (si = 0; si < 4u; ++si) {
                char rel[256];
                char path[1400];
                unsigned char *data = NULL;
                size_t size = 0;
                char err[256];
                uint32_t w = 0, h = 0;
                const unsigned char *raster = NULL;
                size_t raster_size = 0;
                (void)snprintf(rel, sizeof(rel), "crops/%s_%s.ppm", roi->name, suffixes[si]);
                if (qa_path_join(path, sizeof(path), out_dir, rel) != 0) {
                    QA_CHECK(ctx, 0, "%s: crop path too long", test);
                    continue;
                }
                err[0] = '\0';
                if (qa_read_file(path, &data, &size, err, sizeof(err)) != 0) {
                    QA_CHECK(ctx, 0, "%s: listed crop file missing: %s", test, rel);
                    continue;
                }
                if (qa_ppm_parse_strict(data, size, &w, &h, &raster, &raster_size, err, sizeof(err)) != 0) {
                    QA_CHECK(ctx, 0, "%s: %s invalid PPM: %s", test, rel, err);
                } else {
                    QA_CHECK(ctx, w == exp_w[si] && h == exp_h[si], "%s: %s dims=%ux%u expected %ux%u", test, rel,
                             (unsigned)w, (unsigned)h, (unsigned)exp_w[si], (unsigned)exp_h[si]);
                }
                free(data);
            }
        }
    }
}

/* ------------------------- summary parse/verify glue --------------------- */

static int load_manifest_for_report(qa_ctx *ctx, const char *test, const char *path, isp_eval_manifest *m)
{
    isp_eval_error err;
    isp_eval_status st;
    memset(m, 0, sizeof(*m));
    isp_eval_error_clear(&err);
    st = isp_eval_manifest_load_file(path, m, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: manifest load failed (%s): %s", test, isp_eval_status_name(st),
             err.message);
    return st == ISP_EVAL_OK ? 0 : -1;
}

static void verify_full_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *m, const char *out_dir,
                               uint32_t crop_offset, const char *expected_verdict,
                               const char *expected_reason, const char *expected_side)
{
    char path[1400];
    parsed_summary sum;
    memset(&sum, 0, sizeof(sum));
    if (qa_path_join(path, sizeof(path), out_dir, "summary.txt") != 0) {
        QA_CHECK(ctx, 0, "%s: out path too long", test);
        return;
    }
    QA_CHECK(ctx, qa_file_exists(path), "%s: summary.txt not written", test);
    if (!qa_file_exists(path)) {
        return;
    }
    (void)parse_summary(ctx, test, path, &sum);
    verify_summary_keys(ctx, test, &sum, m, crop_offset, 0, "yes");
    QA_CHECK(ctx, strcmp(sum.verdict, expected_verdict) == 0, "%s: verdict='%s' expected='%s'", test,
             sum.verdict, expected_verdict);
    QA_CHECK(ctx, qa_reason_matches(expected_reason, sum.verdict_reason),
             "%s: verdict_reason='%s' expected='%s'", test, sum.verdict_reason, expected_reason);
    QA_CHECK(ctx, strcmp(sum.side_effect, expected_side) == 0, "%s: side_effect='%s' expected='%s'", test,
             sum.side_effect, expected_side);
    if (strcmp(expected_verdict, "unverified") == 0) {
        size_t mi;
        QA_CHECK(ctx, sum.metric_count >= 1u, "%s: unverified report has no metrics", test);
        QA_CHECK(ctx, qa_str_contains(sum.side_effect_note, "not measured") &&
                         qa_str_contains(sum.side_effect_note, "saturated_roi:"),
                 "%s: unverified side_effect_note='%s' should mark not measured saturated_roi", test,
                 sum.side_effect_note);
        for (mi = 0; mi < sum.metric_count; ++mi) {
            QA_CHECK(ctx, !sum.metrics[mi].valid,
                     "%s: unverified report metric %s must be valid=false", test, sum.metrics[mi].id);
            QA_CHECK(ctx, strcmp(sum.metrics[mi].a, "n/a") == 0 && strcmp(sum.metrics[mi].b, "n/a") == 0 &&
                             strcmp(sum.metrics[mi].delta, "n/a") == 0,
                     "%s: unverified metric %s values must be n/a", test, sum.metrics[mi].id);
            QA_CHECK(ctx, qa_reason_matches(expected_reason, sum.metrics[mi].reason),
                     "%s: unverified metric %s reason='%s' expected pattern '%s'", test, sum.metrics[mi].id,
                     sum.metrics[mi].reason, expected_reason);
        }
    }
    verify_verdict_consistency(ctx, test, &sum);
    {
        char csv_path[1400];
        if (qa_path_join(csv_path, sizeof(csv_path), out_dir, "metrics.csv") != 0) {
            QA_CHECK(ctx, 0, "%s: csv path too long", test);
        } else {
            QA_CHECK(ctx, qa_file_exists(csv_path), "%s: metrics.csv not written", test);
            verify_metrics_csv(ctx, test, &sum, csv_path, isp_eval_module_name(m->module), 1);
        }
    }
    {
        size_t i;
        for (i = 0; i < m->roi_count; ++i) {
            QA_CHECK(ctx, summary_has_exact_crop_line(&sum, m->rois[i].name),
                     "%s: summary missing exact crop line for ROI '%s'", test, m->rois[i].name);
        }
        QA_CHECK(ctx, sum.crop_error_count == 0, "%s: unexpected crop_error lines (%lu)", test,
                 (unsigned long)sum.crop_error_count);
        if (sum.crop_line_count != m->roi_count) {
            QA_CHECK(ctx, 0, "%s: summary crop lines=%lu expected %lu", test, (unsigned long)sum.crop_line_count,
                     (unsigned long)m->roi_count);
        }
    }
    verify_crops_exact(ctx, test, m, out_dir, crop_offset);
}

static void verify_unverified_report(qa_ctx *ctx, const char *test, const isp_eval_manifest *m,
                                     const char *out_dir, const unverified_expect *expect,
                                     const char *expected_switch_confirmed)
{
    char path[1400];
    parsed_summary sum;
    memset(&sum, 0, sizeof(sum));
    if (qa_path_join(path, sizeof(path), out_dir, "summary.txt") != 0) {
        QA_CHECK(ctx, 0, "%s: out path too long", test);
        return;
    }
    QA_CHECK(ctx, qa_file_exists(path), "%s: summary.txt not written for unverified scenario", test);
    if (!qa_file_exists(path)) {
        return;
    }
    (void)parse_summary(ctx, test, path, &sum);
    verify_summary_keys(ctx, test, &sum, m, 0, 1, expected_switch_confirmed);
    QA_CHECK(ctx, strcmp(sum.verdict, "unverified") == 0, "%s: verdict='%s' expected unverified", test,
             sum.verdict);
    QA_CHECK(ctx, strcmp(sum.verdict, "improved") != 0 && strcmp(sum.verdict, "improved_with_cost") != 0,
             "%s: negative case must not pass as improved", test);
    if (expect != NULL) {
        int found = qa_str_contains(sum.verdict_reason, expect->reason_substring);
        size_t i;
        if (!found) {
            for (i = 0; i < sum.metric_count; ++i) {
                if (qa_str_contains(sum.metrics[i].reason, expect->reason_substring)) {
                    found = 1;
                    break;
                }
            }
        }
        QA_CHECK(ctx, found, "%s: verdict_reason='%s' does not contain '%s'", test, sum.verdict_reason,
                 expect->reason_substring);
        if (expect->require_unmeasured) {
            QA_CHECK(ctx, strcmp(sum.side_effect, "unmeasured") == 0, "%s: side_effect='%s' expected unmeasured",
                     test, sum.side_effect);
        }
    }
    verify_verdict_consistency(ctx, test, &sum);
    {
        char csv_path[1400];
        if (qa_path_join(csv_path, sizeof(csv_path), out_dir, "metrics.csv") != 0) {
            QA_CHECK(ctx, 0, "%s: csv path too long", test);
        } else {
            QA_CHECK(ctx, qa_file_exists(csv_path), "%s: metrics.csv not written for unverified scenario", test);
            verify_metrics_csv(ctx, test, &sum, csv_path, isp_eval_module_name(m->module), 0);
        }
    }
    verify_crops_light(ctx, test, m, &sum, out_dir);
}

/* ----------------------- manifest text transformations ------------------- */

typedef struct text_builder {
    char *buf;
    size_t len;
    size_t cap;
    int failed;
} text_builder;

static void tb_init(text_builder *tb, size_t cap)
{
    tb->buf = (char *)malloc(cap);
    tb->len = 0;
    tb->cap = cap;
    tb->failed = tb->buf == NULL;
    if (tb->buf != NULL) {
        tb->buf[0] = '\0';
    }
}

static void tb_append(text_builder *tb, const char *s, size_t len)
{
    if (tb->failed) {
        return;
    }
    if (tb->len + len + 1u > tb->cap) {
        tb->failed = 1;
        return;
    }
    memcpy(tb->buf + tb->len, s, len);
    tb->len += len;
    tb->buf[tb->len] = '\0';
}

static void tb_append_str(text_builder *tb, const char *s)
{
    tb_append(tb, s, strlen(s));
}

static void tb_free(text_builder *tb)
{
    free(tb->buf);
    tb->buf = NULL;
    tb->len = 0;
    tb->cap = 0;
}

static int line_has_key(const char *line, size_t len, const char *key)
{
    size_t klen = strlen(key);
    size_t i;
    if (len < klen) {
        return 0;
    }
    if (memcmp(line, key, klen) != 0) {
        return 0;
    }
    i = klen;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    return i < len && line[i] == '=';
}

/* Edit one key inside [section]; returns 0 on success. */
static int manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                               char **out)
{
    text_builder tb;
    const char *p = src;
    const char *end = src + strlen(src);
    int in_section = 0;
    int found = 0;
    tb_init(&tb, QA_TEXT_MAX);
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t len = nl != NULL ? (size_t)(nl - p) : (size_t)(end - p);
        int had_nl = nl != NULL;
        const char *line = p;
        if (len > 0 && line[len - 1u] == '\r') {
            --len;
        }
        if (len >= 2u && line[0] == '[' && line[len - 1u] == ']') {
            char sec[128];
            size_t slen = len - 2u;
            if (slen >= sizeof(sec)) slen = sizeof(sec) - 1u;
            memcpy(sec, line + 1, slen);
            sec[slen] = '\0';
            in_section = strcmp(sec, section) == 0;
        }
        if (in_section && line_has_key(line, len, key)) {
            char replacement[512];
            int n = snprintf(replacement, sizeof(replacement), "%s = %s", key, new_value);
            if (n < 0 || (size_t)n >= sizeof(replacement)) {
                tb_free(&tb);
                return -1;
            }
            tb_append_str(&tb, replacement);
            if (had_nl) {
                tb_append_str(&tb, "\n");
            }
            ++found;
        } else {
            tb_append(&tb, p, nl != NULL ? (size_t)(nl - p) + 1u : (size_t)(end - p));
        }
        p = nl != NULL ? nl + 1 : end;
    }
    if (found != 1 || tb.failed) {
        tb_free(&tb);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

static int manifest_remove_section(const char *src, const char *section, char **out)
{
    text_builder tb;
    const char *p = src;
    const char *end = src + strlen(src);
    int in_removed = 0;
    int found = 0;
    tb_init(&tb, QA_TEXT_MAX);
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t len = nl != NULL ? (size_t)(nl - p) : (size_t)(end - p);
        const char *line = p;
        char header[128];
        int is_header = 0;
        if (len > 0 && line[len - 1u] == '\r') {
            --len;
        }
        if (len >= 2u && line[0] == '[' && line[len - 1u] == ']') {
            memcpy(header, line + 1, len - 2u >= sizeof(header) - 1u ? sizeof(header) - 1u : len - 2u);
            header[len - 2u >= sizeof(header) - 1u ? sizeof(header) - 1u : len - 2u] = '\0';
            is_header = 1;
        }
        if (is_header) {
            if (strcmp(header, section) == 0) {
                in_removed = 1;
                ++found;
            } else {
                in_removed = 0;
            }
        }
        if (!in_removed) {
            tb_append(&tb, p, nl != NULL ? (size_t)(nl - p) + 1u : (size_t)(end - p));
        }
        p = nl != NULL ? nl + 1 : end;
    }
    if (found != 1 || tb.failed) {
        tb_free(&tb);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

static int manifest_replace_section_body(const char *src, const char *section, const char *body, char **out)
{
    text_builder tb;
    const char *p = src;
    const char *end = src + strlen(src);
    int in_section = 0;
    int found = 0;
    int body_written = 0;
    tb_init(&tb, QA_TEXT_MAX);
    while (p < end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t len = nl != NULL ? (size_t)(nl - p) : (size_t)(end - p);
        const char *line = p;
        char header[128];
        int is_header = 0;
        if (len > 0 && line[len - 1u] == '\r') {
            --len;
        }
        if (len >= 2u && line[0] == '[' && line[len - 1u] == ']') {
            size_t hlen = len - 2u;
            if (hlen >= sizeof(header)) hlen = sizeof(header) - 1u;
            memcpy(header, line + 1, hlen);
            header[hlen] = '\0';
            is_header = 1;
        }
        if (is_header) {
            if (strcmp(header, section) == 0) {
                in_section = 1;
                ++found;
                tb_append(&tb, p, nl != NULL ? (size_t)(nl - p) + 1u : (size_t)(end - p));
                tb_append_str(&tb, body);
                if (strlen(body) == 0 || body[strlen(body) - 1u] != '\n') {
                    tb_append_str(&tb, "\n");
                }
                body_written = 1;
            } else {
                in_section = 0;
                tb_append(&tb, p, nl != NULL ? (size_t)(nl - p) + 1u : (size_t)(end - p));
            }
        } else if (!in_section) {
            tb_append(&tb, p, nl != NULL ? (size_t)(nl - p) + 1u : (size_t)(end - p));
        }
        p = nl != NULL ? nl + 1 : end;
    }
    if (found != 1 || !body_written || tb.failed) {
        tb_free(&tb);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

/* ------------------------------- E2E modes ------------------------------- */

int qa_run_e2e_generate(const char *synth_exe, const char *work_dir)
{
    char synth_abs[1200];
    char work_abs[1200];
    char samples[1024];
    char err[512];
    if (qa_make_absolute(synth_exe, synth_abs, sizeof(synth_abs)) != 0 ||
        qa_make_absolute(work_dir, work_abs, sizeof(work_abs)) != 0) {
        (void)printf("FAIL [e2e.generate]: cannot resolve synth/work paths to absolute paths\n");
        return 1;
    }
    if (qa_path_join(samples, sizeof(samples), work_abs, "samples") != 0) {
        (void)printf("FAIL [e2e.generate]: work dir path too long\n");
        return 1;
    }
    err[0] = '\0';
    if (qa_generate_samples(synth_abs, samples, err, sizeof(err)) != 0) {
        (void)printf("FAIL [e2e.generate]: %s\n", err);
        return 1;
    }
    (void)printf("qa e2e.generate: generated 18 synthetic cases in %s\n", samples);
    return 0;
}

static void make_negative_manifest(qa_ctx *ctx, const char *test, const char *base_case_dir,
                                   const char *neg_dir, const char *name, char *manifest_path_out,
                                   size_t manifest_path_size)
{
    char base_manifest[1400];
    char neg_manifest[1400];
    char err[512];
    unsigned char *text = NULL;
    size_t text_size = 0;
    char *edited = NULL;
    int rc = -1;

    manifest_path_out[0] = '\0';
    if (qa_path_join(base_manifest, sizeof(base_manifest), base_case_dir, "manifest.ini") != 0 ||
        qa_path_join(neg_manifest, sizeof(neg_manifest), neg_dir, "manifest.ini") != 0) {
        QA_CHECK(ctx, 0, "%s: negative path too long", test);
        return;
    }
    err[0] = '\0';
    if (qa_copy_dir(base_case_dir, neg_dir, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot copy base case dir: %s", test, err);
        return;
    }
    if (qa_read_file(base_manifest, &text, &text_size, err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot read base manifest: %s", test, err);
        return;
    }
    if (strcmp(name, "neg_3dnr_switch_unconfirmed") == 0) {
        rc = manifest_edit_value((const char *)text, "case", "switch_confirmed", "no", &edited);
    } else if (strcmp(name, "neg_3dnr_missing_guard") == 0) {
        rc = manifest_remove_section((const char *)text, "roi.moving", &edited);
    } else if (strcmp(name, "neg_3dnr_missing_primary") == 0) {
        rc = manifest_remove_section((const char *)text, "roi.wall", &edited);
    } else if (strcmp(name, "neg_3dnr_sequence_out_of_range") == 0) {
        char *step1 = NULL;
        if (manifest_edit_value((const char *)text, "case", "start_frame", "4", &step1) == 0) {
            rc = manifest_edit_value(step1, "case", "frame_count", "4", &edited);
            free(step1);
        }
    } else if (strcmp(name, "neg_3dnr_ab_matrix_mismatch") == 0) {
        rc = manifest_edit_value((const char *)text, "arm_b", "matrix", "bt601", &edited);
    } else if (strcmp(name, "neg_3dnr_roi_out_of_bounds") == 0) {
        rc = manifest_edit_value((const char *)text, "roi.moving", "width", "25", &edited);
    } else if (strcmp(name, "neg_3dnr_missing_media") == 0) {
        rc = manifest_edit_value((const char *)text, "arm_b", "path", "media/missing_on.nv12", &edited);
    } else if (strcmp(name, "neg_3dnr_truncated_media") == 0) {
        char src_file[1400];
        char dst_file[1400];
        unsigned char *media = NULL;
        size_t media_size = 0;
        if (qa_path_join(src_file, sizeof(src_file), base_case_dir, "media/on.nv12") != 0 ||
            qa_path_join(dst_file, sizeof(dst_file), neg_dir, "media/trunc.nv12") != 0) {
            QA_CHECK(ctx, 0, "%s: truncation path too long", test);
        } else if (qa_read_file(src_file, &media, &media_size, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot read on.nv12 for truncation: %s", test, err);
        } else if (media_size == 0 ||
                   qa_write_file(dst_file, media, media_size - 1u, err, sizeof(err)) != 0) {
            QA_CHECK(ctx, 0, "%s: cannot write truncated media: %s", test, err);
        } else {
            rc = manifest_edit_value((const char *)text, "arm_b", "path", "media/trunc.nv12", &edited);
        }
        free(media);
    } else if (strcmp(name, "neg_ccm_missing_reference") == 0) {
        rc = manifest_remove_section((const char *)text, "ref.color_chart", &edited);
    } else if (strcmp(name, "neg_ccm_invalid_reference") == 0) {
        rc = manifest_replace_section_body(
            (const char *)text, "ref.color_chart",
            "valid = no\nreason = qa negative: reference marked invalid for QA test\n", &edited);
    } else if (strcmp(name, "neg_ccm_missing_ref_media") == 0) {
        rc = manifest_edit_value((const char *)text, "ref.color_chart", "path", "media/missing_ref.ppm", &edited);
    } else if (strcmp(name, "neg_demosaic_missing_reference") == 0) {
        rc = manifest_remove_section((const char *)text, "ref.full_color", &edited);
    } else if (strcmp(name, "neg_crop_frame_out_of_range") == 0) {
        rc = 0;
        edited = (char *)malloc(text_size + 1u);
        if (edited != NULL) {
            memcpy(edited, text, text_size + 1u);
        } else {
            rc = -1;
        }
    } else {
        QA_CHECK(ctx, 0, "%s: no manifest transformation defined", test);
    }
    free(text);
    if (rc != 0 || edited == NULL) {
        QA_CHECK(ctx, 0, "%s: failed to build negative manifest transformation", test);
        free(edited);
        return;
    }
    err[0] = '\0';
    if (qa_write_file(neg_manifest, edited, strlen(edited), err, sizeof(err)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot write negative manifest: %s", test, err);
        free(edited);
        return;
    }
    free(edited);
    if (strlen(neg_manifest) >= manifest_path_size) {
        QA_CHECK(ctx, 0, "%s: neg manifest path too long", test);
        return;
    }
    memcpy(manifest_path_out, neg_manifest, strlen(neg_manifest) + 1u);
}

static int run_cli(qa_ctx *ctx, const char *test, const char *cli_exe, const char *cwd, const char *manifest_path,
                   const char *out_dir, int crop_offset_arg, char *err, size_t err_size)
{
    char orig[1024];
    char crop_buf[32];
    const char *args[10];
    int n = 0;
    int rc;
    const char *manifest_abs = manifest_path;
    const char *out_abs = out_dir;
    const char *cwd_abs = cwd;
    char manifest_buf[1400];
    char out_buf[1400];
    char cwd_buf[1024];
    char base[1024];

    if (qa_getcwd(orig, sizeof(orig)) != 0) {
        orig[0] = '\0';
        base[0] = '\0';
    } else {
        (void)snprintf(base, sizeof(base), "%s", orig);
    }
    if (qa_abs_path(base, manifest_path, manifest_buf, sizeof(manifest_buf)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot make manifest path absolute", test);
        return -1;
    }
    if (qa_abs_path(base, out_dir, out_buf, sizeof(out_buf)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot make out path absolute", test);
        return -1;
    }
    if (qa_abs_path(base, cwd, cwd_buf, sizeof(cwd_buf)) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot make cwd absolute", test);
        return -1;
    }
    manifest_abs = manifest_buf;
    out_abs = out_buf;
    cwd_abs = cwd_buf;
    args[n++] = "run";
    args[n++] = "--manifest";
    args[n++] = manifest_abs;
    args[n++] = "--out";
    args[n++] = out_abs;
    if (crop_offset_arg >= 0) {
        (void)snprintf(crop_buf, sizeof(crop_buf), "%d", crop_offset_arg);
        args[n++] = "--crop-frame";
        args[n++] = crop_buf;
    }
    args[n] = NULL;
    err[0] = '\0';
    if (qa_chdir(cwd_abs, err, err_size) != 0) {
        QA_CHECK(ctx, 0, "%s: cannot chdir to CLI working dir: %s", test, err);
        return -1;
    }
    rc = qa_spawn(cli_exe, args, err, err_size);
    if (orig[0] != '\0') {
        char chdir_err[256];
        (void)qa_chdir(orig, chdir_err, sizeof(chdir_err));
    }
    if (rc < 0) {
        QA_CHECK(ctx, 0, "%s: CLI spawn failed: %s", test, err);
        return -1;
    }
    return rc;
}

static const unverified_expect *unverified_expect_for(const char *name)
{
    static const unverified_expect switch_exp = {"switch_not_confirmed", 1};
    static const unverified_expect guard_exp = {"side_effect_not_measured", 1};
    static const unverified_expect primary_exp = {"missing_primary_roi", 0};
    static const unverified_expect seq_exp = {"sequence_out_of_range", 0};
    static const unverified_expect mismatch_exp = {"ab_mismatch", 0};
    static const unverified_expect roi_exp = {"invalid_roi", 0};
    static const unverified_expect ccm_missing_exp = {"missing_reference:color_chart", 0};
    static const unverified_expect ccm_invalid_exp = {"invalid_reference:color_chart", 0};
    static const unverified_expect demosaic_missing_exp = {"missing_reference:full_color", 0};
    if (strcmp(name, "neg_3dnr_switch_unconfirmed") == 0) return &switch_exp;
    if (strcmp(name, "neg_3dnr_missing_guard") == 0) return &guard_exp;
    if (strcmp(name, "neg_3dnr_missing_primary") == 0) return &primary_exp;
    if (strcmp(name, "neg_3dnr_sequence_out_of_range") == 0) return &seq_exp;
    if (strcmp(name, "neg_3dnr_ab_matrix_mismatch") == 0) return &mismatch_exp;
    if (strcmp(name, "neg_3dnr_roi_out_of_bounds") == 0) return &roi_exp;
    if (strcmp(name, "neg_ccm_missing_reference") == 0) return &ccm_missing_exp;
    if (strcmp(name, "neg_ccm_invalid_reference") == 0) return &ccm_invalid_exp;
    if (strcmp(name, "neg_demosaic_missing_reference") == 0) return &demosaic_missing_exp;
    return NULL;
}

static int negative_expected_exit(const char *name)
{
    if (strcmp(name, "neg_3dnr_missing_media") == 0 || strcmp(name, "neg_3dnr_truncated_media") == 0 ||
        strcmp(name, "neg_ccm_missing_ref_media") == 0 || strcmp(name, "neg_crop_frame_out_of_range") == 0) {
        return 3;
    }
    return 0;
}

int qa_run_e2e_case(const char *name, const char *cli_exe, const char *samples_dir, const char *work_dir)
{
    qa_ctx ctx;
    const qa_e2e_case *e2e;
    const qa_case_expect *base;
    isp_eval_manifest manifest;
    char orig_cwd[1024];
    char work_abs[1200];
    char samples_abs[1200];
    char cli_abs[1200];
    char base_dir[1400];
    char case_dir[1400];
    char manifest_path[1500];
    char out_dir[1500];
    char out_parent[1400];
    char cwd_dirs[3][1400];
    char err[512];
    char test[128];
    int is_negative;
    int expected_exit;
    int rc;
    int crop_arg = -1;
    unsigned hash = 0;
    const char *p;
    int i;

    qa_ctx_init(&ctx, name != NULL ? name : "e2e");
    (void)snprintf(test, sizeof(test), "%s", name != NULL ? name : "e2e");
    e2e = qa_e2e_find(name);
    QA_CHECK(&ctx, e2e != NULL, "%s: unknown E2E test name", test);
    if (e2e == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (cli_exe == NULL || cli_exe[0] == '\0') {
        (void)printf("UNRUN: qa.e2e.%s: isp_eval CLI target not present in this build (not executed, not passed)\n",
                     test);
        return QA_SKIP_RETURN_CODE;
    }
    base = qa_find_case(e2e->base_case_id);
    QA_CHECK(&ctx, base != NULL, "%s: unknown base case '%s'", test, e2e->base_case_id);
    if (base == NULL) {
        return qa_ctx_finish(&ctx);
    }
    if (qa_getcwd(orig_cwd, sizeof(orig_cwd)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot get current directory", test);
        return qa_ctx_finish(&ctx);
    }
    if (qa_abs_path(orig_cwd, work_dir, work_abs, sizeof(work_abs)) != 0 ||
        qa_abs_path(orig_cwd, samples_dir, samples_abs, sizeof(samples_abs)) != 0 ||
        qa_abs_path(orig_cwd, cli_exe, cli_abs, sizeof(cli_abs)) != 0) {
        QA_CHECK(&ctx, 0, "%s: path resolution failed", test);
        return qa_ctx_finish(&ctx);
    }
    QA_CHECK(&ctx, qa_file_exists(cli_abs), "%s: CLI executable not found: %s", test, cli_abs);
    if (!qa_file_exists(cli_abs)) {
        return qa_ctx_finish(&ctx);
    }
    is_negative = qa_e2e_is_negative(e2e->name);
    expected_exit = is_negative ? negative_expected_exit(e2e->name) : 0;

    for (p = test; *p != '\0'; ++p) {
        hash = hash * 33u + (unsigned char)*p;
    }
    err[0] = '\0';
    if (qa_ensure_dir(work_abs, err, sizeof(err)) != 0 ||
        qa_path_join(out_parent, sizeof(out_parent), work_abs, "out") != 0 ||
        qa_ensure_dir(out_parent, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "%s: cannot prepare work directories: %s", test, err);
        return qa_ctx_finish(&ctx);
    }
    for (i = 0; i < 3; ++i) {
        char cwd_name[32];
        (void)snprintf(cwd_name, sizeof(cwd_name), "cwd%d", i);
        if (qa_path_join(cwd_dirs[i], sizeof(cwd_dirs[i]), work_abs, cwd_name) != 0 ||
            qa_ensure_dir(cwd_dirs[i], err, sizeof(err)) != 0) {
            QA_CHECK(&ctx, 0, "%s: cannot create cwd%d: %s", test, i, err);
            return qa_ctx_finish(&ctx);
        }
    }

    if (qa_path_join(base_dir, sizeof(base_dir), samples_abs, base->case_id) != 0 ||
        qa_path_join(out_dir, sizeof(out_dir), out_parent, test) != 0) {
        QA_CHECK(&ctx, 0, "%s: path construction failed", test);
        return qa_ctx_finish(&ctx);
    }
    if (!is_negative) {
        if (qa_path_join(manifest_path, sizeof(manifest_path), base_dir, "manifest.ini") != 0) {
            QA_CHECK(&ctx, 0, "%s: manifest path too long", test);
            return qa_ctx_finish(&ctx);
        }
    } else {
        char cases_parent[1400];
        if (qa_path_join(cases_parent, sizeof(cases_parent), work_abs, "cases") != 0 ||
            qa_path_join(case_dir, sizeof(case_dir), cases_parent, test) != 0) {
            QA_CHECK(&ctx, 0, "%s: negative case path too long", test);
            return qa_ctx_finish(&ctx);
        }
        QA_CHECK(&ctx, qa_dir_exists(base_dir), "%s: base samples not generated: %s", test, base_dir);
        if (!qa_dir_exists(base_dir)) {
            return qa_ctx_finish(&ctx);
        }
        make_negative_manifest(&ctx, test, base_dir, case_dir, e2e->name, manifest_path,
                               sizeof(manifest_path));
        if (manifest_path[0] == '\0') {
            return qa_ctx_finish(&ctx);
        }
        if (strcmp(e2e->name, "neg_crop_frame_out_of_range") == 0) {
            crop_arg = 4;
        }
    }
    QA_CHECK(&ctx, qa_file_exists(manifest_path), "%s: sample manifest missing: %s", test, manifest_path);
    if (is_negative && manifest_path[0] == '\0') {
        return qa_ctx_finish(&ctx);
    }
    if (load_manifest_for_report(&ctx, test, manifest_path, &manifest) != 0) {
        return qa_ctx_finish(&ctx);
    }

    rc = run_cli(&ctx, test, cli_abs, cwd_dirs[hash % 3u], manifest_path, out_dir, crop_arg, err, sizeof(err));
    QA_CHECK(&ctx, rc == expected_exit, "%s: CLI exit code=%d expected %d", test, rc, expected_exit);
    if (rc != expected_exit) {
        return qa_ctx_finish(&ctx);
    }
    if (is_negative) {
        if (expected_exit == 0) {
            const unverified_expect *expect = unverified_expect_for(e2e->name);
            verify_unverified_report(&ctx, test, &manifest, out_dir, expect,
                                     manifest.switch_confirmed ? "yes" : "no");
        } else {
            char summary_path[1500];
            if (qa_path_join(summary_path, sizeof(summary_path), out_dir, "summary.txt") == 0 &&
                qa_file_exists(summary_path)) {
                parsed_summary sum;
                (void)parse_summary(&ctx, test, summary_path, &sum);
                QA_CHECK(&ctx, strcmp(sum.verdict, "improved") != 0 &&
                                     strcmp(sum.verdict, "improved_with_cost") != 0,
                         "%s: failed CLI run must not leave an improved report (verdict='%s')", test,
                         sum.verdict);
            }
        }
        return qa_ctx_finish(&ctx);
    }

    verify_full_report(&ctx, test, &manifest, out_dir, 0, base->expected_verdict,
                       base->expected_verdict_reason,
                       isp_eval_side_effect_name(base->expected_side_effect));

    if (strcmp(e2e->name, "synthetic_3dnr") == 0) {
        char out_dir_crop[1500];
        char default_off[1500];
        char crop_off[1500];
        if (qa_path_join(out_dir_crop, sizeof(out_dir_crop), out_parent, "synthetic_3dnr_crop1") == 0) {
            int rc2 = run_cli(&ctx, test, cli_abs, cwd_dirs[(hash + 1u) % 3u], manifest_path, out_dir_crop, 1,
                              err, sizeof(err));
            QA_CHECK(&ctx, rc2 == 0, "%s: --crop-frame 1 run exit=%d expected 0", test, rc2);
            if (rc2 == 0) {
                verify_full_report(&ctx, test, &manifest, out_dir_crop, 1, base->expected_verdict,
                                   base->expected_verdict_reason,
                                   isp_eval_side_effect_name(base->expected_side_effect));
                if (qa_path_join(default_off, sizeof(default_off), out_dir, "crops/moving_off.ppm") == 0 &&
                    qa_path_join(crop_off, sizeof(crop_off), out_dir_crop, "crops/moving_off.ppm") == 0) {
                    unsigned char *d0 = NULL, *d1 = NULL;
                    size_t s0 = 0, s1 = 0;
                    char e1[256], e2[256];
                    e1[0] = e2[0] = '\0';
                    if (qa_read_file(default_off, &d0, &s0, e1, sizeof(e1)) == 0 &&
                        qa_read_file(crop_off, &d1, &s1, e2, sizeof(e2)) == 0) {
                        QA_CHECK(&ctx, !(s0 == s1 && memcmp(d0, d1, s0) == 0),
                                 "%s: --crop-frame 1 must change moving crop vs frame offset 0", test);
                    } else {
                        QA_CHECK(&ctx, 0, "%s: cannot compare crop offsets: %s %s", test, e1, e2);
                    }
                    free(d0);
                    free(d1);
                }
            }
        }
    }
    return qa_ctx_finish(&ctx);
}
