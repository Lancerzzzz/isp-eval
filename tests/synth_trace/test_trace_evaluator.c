/*
 * Repeatable integration check for isp_eval_synth_trace fixtures against the
 * real v0.5 trace evaluators in this build.
 *
 * The generator itself never consults evaluator output: fixtures carry RAW
 * per-frame observation columns from docs/trace_<token>.md. This test:
 *  - generates the 45 fixtures into a temporary build directory;
 *  - parses manifest.ini + frames.csv into isp_eval_trace_document/frames;
 *  - runs all 15 isp_eval_trace_eval_<token> evaluators;
 *  - checks the three-axis outcomes, side effects and output metric values
 *    against expectations defined in docs/synth_trace.md;
 *  - keeps negative probes proving rejection of old "final metric as
 *    observation" inputs, untriggered events, contradictory RGBIR flags and
 *    both-arms-wrong S05 nochange input.
 *
 * All fixtures remain synthetic_selfcheck (hardware_evidence unverified).
 */

#include "synth_trace.h"
#include "isp_eval/trace.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EV_MAX_FRAMES 32u
#define EV_MAX_VALUES 16u
#define EV_MAX_EVENTS 8u
#define EV_MAX_REFS 4u
#define EV_LINE_MAX 2048

static int g_checks = 0;
static int g_failures = 0;

static void ev_check(int ok, const char *file, int line, const char *fmt, ...)
{
    ++g_checks;
    if (!ok) {
        va_list args;
        ++g_failures;
        (void)fprintf(stderr, "FAIL %s:%d: ", file, line);
        va_start(args, fmt);
        (void)vfprintf(stderr, fmt, args);
        va_end(args);
        (void)fprintf(stderr, "\n");
    }
}

#define CHECK(cond, ...) ev_check((cond) ? 1 : 0, __FILE__, __LINE__, __VA_ARGS__)

typedef struct ev_case {
    isp_eval_trace_document doc;
    isp_eval_trace_frame frames[EV_MAX_FRAMES];
    size_t frame_count;
    char ref_expected_storage[EV_MAX_REFS][ISP_EVAL_CONFIG_MAX];
} ev_case;

typedef isp_eval_status (*ev_fn)(const isp_eval_trace_document *, isp_eval_trace_result *,
                                 isp_eval_error *);

typedef struct ev_entry {
    const char *token;
    ev_fn fn;
} ev_entry;

static const ev_entry k_evals[15] = {
    {"rgbir", isp_eval_trace_eval_rgbir},
    {"ae_stats", isp_eval_trace_eval_ae_stats},
    {"ae_control", isp_eval_trace_eval_ae_control},
    {"ae_flicker", isp_eval_trace_eval_ae_flicker},
    {"ae_policy", isp_eval_trace_eval_ae_policy},
    {"awb_stats", isp_eval_trace_eval_awb_stats},
    {"awb_control", isp_eval_trace_eval_awb_control},
    {"af_query", isp_eval_trace_eval_af_query},
    {"af_window", isp_eval_trace_eval_af_window},
    {"af_search", isp_eval_trace_eval_af_search},
    {"init_gain", isp_eval_trace_eval_init_gain},
    {"bypass", isp_eval_trace_eval_bypass},
    {"iq_load", isp_eval_trace_eval_iq_load},
    {"dummy", isp_eval_trace_eval_dummy},
    {"day_night", isp_eval_trace_eval_day_night},
};

static ev_fn find_eval(const char *token)
{
    size_t i;
    for (i = 0; i < 15u; ++i) {
        if (strcmp(k_evals[i].token, token) == 0) {
            return k_evals[i].fn;
        }
    }
    return NULL;
}

typedef struct exp_result_family {
    const char *token;
    int cls; /* 0 normal, 1 rgbir, 2 init_gain, 3 bypass, 4 dummy */
    size_t metric_count;
    const char *metric_ids[4];
    double a[3][4];
    double b[3][4];
} exp_result_family;

static const exp_result_family k_result_exp[15] = {
    {"rgbir", 1, 3,
     {"ir_capability_flag", "ir_illumination_readback_flag", "normal_mode_contamination_flag"},
     {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
     {{1, 1, 0}, {1, 0, 1}, {0, 0, 0}}},
    {"ae_stats", 0, 3, {"ae_luma_error", "ae_stats_latency_ms", "ae_clip_pct"},
     {{42, 180, 4}, {42, 180, 4}, {42, 180, 4}},
     {{12, 120, 4}, {12, 120, 22}, {42, 180, 4}}},
    {"ae_control", 0, 3, {"ae_settle_time_ms", "ae_luma_error", "ae_oscillation_count"},
     {{540, 45, 0}, {540, 45, 0}, {540, 45, 0}},
     {{40, 5, 0}, {0, 5, 7}, {540, 45, 0}}},
    {"ae_flicker", 0, 3, {"flicker_band_amplitude", "flicker_update_latency_ms", "underexposure_pct"},
     {{20, 220, 8}, {20, 220, 8}, {20, 220, 8}},
     {{0, 90, 7}, {0, 90, 24}, {20, 220, 8}}},
    {"ae_policy", 0, 3, {"backlight_subject_error", "strategy_settle_time_ms", "highlight_clip_pct"},
     {{45, 540, 6}, {45, 540, 6}, {45, 540, 6}},
     {{4.875, 40, 5}, {4.875, 40, 23}, {45, 540, 6}}},
    {"awb_stats", 0, 3, {"awb_chroma_error", "awb_stats_latency_ms", "neutral_cast_error"},
     {{36, 170, 3}, {36, 170, 3}, {36, 170, 3}},
     {{9, 110, 3}, {9, 110, 19}, {36, 170, 3}}},
    {"awb_control", 0, 3, {"awb_settle_time_ms", "awb_chroma_error", "awb_oscillation_count"},
     {{540, 7.125, 0}, {540, 7.125, 0}, {540, 7.125, 0}},
     {{80, 2.7625, 0}, {420, 3.3625, 2}, {540, 7.125, 0}}},
    {"af_query", 0, 3, {"af_query_latency_ms", "af_position_report_error", "af_unexpected_move_count"},
     {{180, 35, 0}, {180, 35, 0}, {180, 35, 0}},
     {{45, 4, 0}, {45, 4, 1}, {180, 35, 0}}},
    {"af_window", 0, 3, {"af_window_peak_ratio", "af_window_latency_ms", "af_window_leak_ratio"},
     {{0.42, 0, 0.05}, {0.42, 0, 0.05}, {0.42, 0, 0.05}},
     {{0.86, 0, 0.05}, {0.86, 0, 0.34}, {0.42, 0, 0.05}}},
    {"af_search", 0, 3, {"af_focus_time_ms", "af_focus_error", "af_hunting_count"},
     {{460, 2, 0}, {460, 2, 0}, {460, 2, 0}},
     {{40, 0, 0}, {80, 0, 2}, {460, 2, 0}}},
    {"init_gain", 2, 4, {"init_ready_time_ms", "version_match_flag", "gain_index_match_flag", "unexpected_reset_count"},
     {{600, 1, 1, 0}, {600, 1, 1, 0}, {600, 1, 1, 0}},
     {{150, 1, 1, 0}, {520, 0, 0, 2}, {600, 1, 1, 0}}},
    {"bypass", 3, 4, {"bypass_readback_confirm_flag", "restore_error", "restore_latency_ms", "bypass_artifact_count"},
     {{1, 0.5, 120, 0}, {1, 0.5, 120, 0}, {1, 0.5, 120, 0}},
     {{1, 0.5, 120, 0}, {0, 1.5, 120, 2}, {1, 0.5, 120, 0}}},
    {"iq_load", 0, 4, {"iq_load_confirm_flag", "calibration_match_flag", "sensitive_target_error", "calibration_artifact_count"},
     {{1, 1, 38, 0}, {1, 1, 38, 0}, {1, 1, 38, 0}},
     {{1, 1, 7, 0}, {1, 1, 7, 3}, {1, 1, 38, 0}}},
    {"dummy", 4, 1, {"dummy_interface_flag"},
     {{0}, {0}, {0}}, {{1}, {0}, {0}}},
    {"day_night", 0, 3, {"day_night_switch_latency_ms", "day_night_state_match_flag", "day_night_chatter_count"},
     {{1450, 0, 0}, {1450, 0, 0}, {250, 1, 0}},
     {{260, 1, 0}, {260, 1, 5}, {250, 1, 0}}},
};

static const char *const k_variant_suffix[3] = {"", "_sidefx", "_nochange"};
static const char *const k_tokens[15] = {
    "rgbir", "ae_stats", "ae_control", "ae_flicker", "ae_policy", "awb_stats", "awb_control",
    "af_query", "af_window", "af_search", "init_gain", "bypass", "iq_load", "dummy", "day_night"};

static int num_eq(double a, double b)
{
    double d = a - b;
    if (d < 0.0) {
        d = -d;
    }
    return d <= 1.0e-4;
}

static void trim(char *s)
{
    char *p = s;
    size_t n;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        ++p;
    }
    if (p != s) {
        memmove(s, p, strlen(p) + 1u);
    }
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n' || s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
}

static int parse_tri(const char *s, isp_eval_trace_tri_state *out)
{
    if (strcmp(s, "yes") == 0) {
        *out = ISP_EVAL_TRACE_TRI_YES;
        return 1;
    }
    if (strcmp(s, "no") == 0) {
        *out = ISP_EVAL_TRACE_TRI_NO;
        return 1;
    }
    if (strcmp(s, "unknown") == 0) {
        *out = ISP_EVAL_TRACE_TRI_UNKNOWN;
        return 1;
    }
    return 0;
}

static int split_csv(char *line, char *fields[], size_t max_fields, size_t *count_out)
{
    size_t n = 0;
    char *p = line;
    for (;;) {
        char *comma;
        if (n >= max_fields) {
            return -1;
        }
        fields[n++] = p;
        comma = strchr(p, ',');
        if (comma == NULL) {
            break;
        }
        *comma = '\0';
        p = comma + 1;
    }
    *count_out = n;
    return 0;
}

static void join_dir(char *dst, size_t cap, const char *base, const char *case_id, const char *file)
{
    (void)snprintf(dst, cap, "%s/%s/%s", base, case_id, file);
}

static int parse_fixture(const char *root, const char *case_id, ev_case *out, char *err, size_t err_size)
{
    char manifest_path[1024];
    char csv_path[1024];
    char line[EV_LINE_MAX];
    char section[128] = "";
    FILE *f;
    int lineno = 0;
    int rc = 0;

    memset(out, 0, sizeof(*out));
    out->doc.frames = out->frames;
    join_dir(manifest_path, sizeof(manifest_path), root, case_id, "manifest.ini");
    join_dir(csv_path, sizeof(csv_path), root, case_id, "frames.csv");

    f = fopen(manifest_path, "rb");
    if (f == NULL) {
        (void)snprintf(err, err_size, "cannot open %s", manifest_path);
        return -1;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char key[64];
        char val[512];
        char *eq;
        ++lineno;
        trim(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close == NULL) {
                (void)snprintf(err, err_size, "manifest line %d malformed section", lineno);
                rc = -1;
                break;
            }
            *close = '\0';
            (void)snprintf(section, sizeof(section), "%s", line + 1);
            if (strncmp(section, "event.", 6) == 0) {
                size_t i = out->doc.event_count++;
                if (i >= EV_MAX_EVENTS) {
                    (void)snprintf(err, err_size, "too many events");
                    rc = -1;
                    break;
                }
                memset(&out->doc.events[i], 0, sizeof(out->doc.events[i]));
                (void)snprintf(out->doc.events[i].id, sizeof(out->doc.events[i].id), "%s", section + 6);
                out->doc.events[i].time_valid = true;
            } else if (strncmp(section, "reference.", 10) == 0) {
                size_t i = out->doc.reference_count++;
                if (i >= EV_MAX_REFS) {
                    (void)snprintf(err, err_size, "too many references");
                    rc = -1;
                    break;
                }
                memset(&out->doc.references[i], 0, sizeof(out->doc.references[i]));
                (void)snprintf(out->doc.references[i].name, sizeof(out->doc.references[i].name), "%s",
                               section + 10);
            }
            continue;
        }
        eq = strchr(line, '=');
        if (eq == NULL) {
            (void)snprintf(err, err_size, "manifest line %d missing '='", lineno);
            rc = -1;
            break;
        }
        *eq = '\0';
        (void)snprintf(key, sizeof(key), "%s", line);
        (void)snprintf(val, sizeof(val), "%s", eq + 1);
        trim(key);
        trim(val);

        if (strcmp(section, "trace") == 0) {
            if (strcmp(key, "trace_schema") == 0) {
                out->doc.trace_schema = (unsigned int)strtoul(val, NULL, 10);
            } else if (strcmp(key, "module") == 0) {
                if (!isp_eval_trace_module_from_name(val, &out->doc.module)) {
                    (void)snprintf(err, err_size, "unknown module %s", val);
                    rc = -1;
                    break;
                }
            } else if (strcmp(key, "trace_id") == 0) {
                (void)snprintf(out->doc.trace_id, sizeof(out->doc.trace_id), "%s", val);
            } else if (strcmp(key, "source") == 0) {
                (void)snprintf(out->doc.source, sizeof(out->doc.source), "%s", val);
            } else if (strcmp(key, "device") == 0) {
                (void)snprintf(out->doc.device, sizeof(out->doc.device), "%s", val);
            } else if (strcmp(key, "scene") == 0) {
                (void)snprintf(out->doc.scene, sizeof(out->doc.scene), "%s", val);
            } else if (strcmp(key, "provenance") == 0) {
                (void)snprintf(out->doc.provenance, sizeof(out->doc.provenance), "%s", val);
            } else if (strcmp(key, "time_basis") == 0) {
                (void)snprintf(out->doc.time_basis, sizeof(out->doc.time_basis), "%s", val);
            } else if (strcmp(key, "sync_tolerance_ms") == 0) {
                out->doc.sync_tolerance_ms = (uint32_t)strtoul(val, NULL, 10);
            } else if (strcmp(key, "frames_csv") == 0) {
                (void)snprintf(out->doc.frames_csv, sizeof(out->doc.frames_csv), "%s", val);
            } else if (strcmp(key, "description") == 0) {
                (void)snprintf(out->doc.description, sizeof(out->doc.description), "%s", val);
            }
        } else if (strcmp(section, "arm_a") == 0 || strcmp(section, "arm_b") == 0) {
            isp_eval_trace_arm_config *arm = strcmp(section, "arm_a") == 0 ? &out->doc.arm_a : &out->doc.arm_b;
            if (strcmp(key, "config_requested") == 0) {
                (void)snprintf(arm->config_requested, sizeof(arm->config_requested), "%s", val);
            } else if (strcmp(key, "config_readback") == 0) {
                (void)snprintf(arm->config_readback, sizeof(arm->config_readback), "%s", val);
            } else if (strcmp(key, "config_applied") == 0) {
                (void)snprintf(arm->config_applied, sizeof(arm->config_applied), "%s", val);
            } else if (strcmp(key, "effective") == 0) {
                if (!parse_tri(val, &arm->effective)) {
                    rc = -1;
                    break;
                }
            } else if (strcmp(key, "readback_ok") == 0) {
                if (!parse_tri(val, &arm->readback_ok)) {
                    rc = -1;
                    break;
                }
            }
        } else if (strncmp(section, "event.", 6) == 0) {
            isp_eval_trace_event *ev = &out->doc.events[out->doc.event_count - 1u];
            if (strcmp(key, "kind") == 0) {
                (void)snprintf(ev->kind, sizeof(ev->kind), "%s", val);
            } else if (strcmp(key, "time_ms") == 0) {
                ev->time_ms = strtod(val, NULL);
            } else if (strcmp(key, "arm") == 0) {
                (void)snprintf(ev->arm, sizeof(ev->arm), "%s", val);
            } else if (strcmp(key, "description") == 0) {
                (void)snprintf(ev->description, sizeof(ev->description), "%s", val);
            }
        } else if (strncmp(section, "reference.", 10) == 0) {
            size_t idx = out->doc.reference_count - 1u;
            isp_eval_trace_reference *ref = &out->doc.references[idx];
            if (strcmp(key, "kind") == 0) {
                (void)snprintf(ref->kind, sizeof(ref->kind), "%s", val);
            } else if (strcmp(key, "present") == 0) {
                if (!parse_tri(val, &ref->present)) {
                    rc = -1;
                    break;
                }
            } else if (strcmp(key, "valid") == 0) {
                if (!parse_tri(val, &ref->valid)) {
                    rc = -1;
                    break;
                }
            } else if (strcmp(key, "independent") == 0) {
                if (!parse_tri(val, &ref->independent)) {
                    rc = -1;
                    break;
                }
            } else if (strcmp(key, "source") == 0) {
                (void)snprintf(ref->source, sizeof(ref->source), "%s", val);
            } else if (strcmp(key, "value") == 0) {
                ref->has_value = true;
                ref->value = strtod(val, NULL);
            } else if (strcmp(key, "unit") == 0) {
                (void)snprintf(ref->unit, sizeof(ref->unit), "%s", val);
            } else if (strcmp(key, "expected") == 0) {
                /* ref->expected is copied below after all keys are read. */
                (void)snprintf(out->ref_expected_storage[idx], sizeof(out->ref_expected_storage[idx]), "%s", val);
                (void)snprintf(ref->expected, sizeof(ref->expected), "%s", val);
            } else if (strcmp(key, "time_ms") == 0) {
                ref->has_time_ms = true;
                ref->time_ms = strtod(val, NULL);
            } else if (strcmp(key, "missing_reason") == 0) {
                (void)snprintf(ref->missing_reason, sizeof(ref->missing_reason), "%s", val);
            }
        } else if (strcmp(section, "values") == 0) {
            char list[512];
            char *tok[17];
            size_t n = 0;
            if (strcmp(key, "columns") == 0) {
                (void)snprintf(list, sizeof(list), "%s", val);
                if (split_csv(list, tok, 17u, &n) != 0 || n > ISP_EVAL_TRACE_MAX_VALUES) {
                    rc = -1;
                    break;
                }
                out->doc.value_count = n;
                for (size_t i = 0; i < n; ++i) {
                    memset(&out->doc.values[i], 0, sizeof(out->doc.values[i]));
                    (void)snprintf(out->doc.values[i].name, sizeof(out->doc.values[i].name), "%s", tok[i]);
                }
            } else if (strcmp(key, "units") == 0) {
                (void)snprintf(list, sizeof(list), "%s", val);
                if (split_csv(list, tok, 17u, &n) != 0 || n != out->doc.value_count) {
                    rc = -1;
                    break;
                }
                for (size_t i = 0; i < n; ++i) {
                    (void)snprintf(out->doc.values[i].unit, sizeof(out->doc.values[i].unit), "%s", tok[i]);
                }
            }
        }
        if (rc != 0) {
            break;
        }
    }
    fclose(f);
    if (rc != 0) {
        return -1;
    }

    f = fopen(csv_path, "rb");
    if (f == NULL) {
        (void)snprintf(err, err_size, "cannot open %s", csv_path);
        return -1;
    }
    {
        int header = 1;
        while (fgets(line, sizeof(line), f) != NULL) {
            char *fields[40];
            size_t nf = 0;
            size_t i;
            size_t ln = strlen(line);
            while (ln > 0 && (line[ln - 1] == '\n' || line[ln - 1] == '\r')) {
                line[--ln] = '\0';
            }
            if (header) {
                header = 0;
                continue;
            }
            if (line[0] == '\0') {
                continue;
            }
            if (out->frame_count >= EV_MAX_FRAMES) {
                rc = -1;
                break;
            }
            if (split_csv(line, fields, 40u, &nf) != 0 || nf < 22u + out->doc.value_count) {
                (void)snprintf(err, err_size, "bad CSV row for %s", case_id);
                rc = -1;
                break;
            }
            {
                isp_eval_trace_frame *fr = &out->frames[out->frame_count];
                memset(fr, 0, sizeof(*fr));
                fr->frame_index = (uint64_t)strtoull(fields[1], NULL, 10);
                fr->time_ms = strtod(fields[2], NULL);
                fr->time_valid = true;
                fr->arm = fields[3][0];
                (void)snprintf(fr->source, sizeof(fr->source), "%s", fields[4]);
                (void)snprintf(fr->device, sizeof(fr->device), "%s", fields[5]);
                (void)snprintf(fr->scene, sizeof(fr->scene), "%s", fields[6]);
                (void)snprintf(fr->config_requested, sizeof(fr->config_requested), "%s", fields[7]);
                (void)snprintf(fr->config_readback, sizeof(fr->config_readback), "%s", fields[8]);
                (void)snprintf(fr->config_applied, sizeof(fr->config_applied), "%s", fields[9]);
                parse_tri(fields[10], &fr->effective);
                parse_tri(fields[11], &fr->readback_ok);
                parse_tri(fields[12], &fr->stable);
                (void)snprintf(fr->event_id, sizeof(fr->event_id), "%s", fields[13]);
                (void)snprintf(fr->event_kind, sizeof(fr->event_kind), "%s", fields[14]);
                fr->event_time_ms = strtod(fields[15], NULL);
                fr->event_time_valid = fr->event_id[0] != '\0';
                parse_tri(fields[16], &fr->perturbation);
                parse_tri(fields[17], &fr->reference_present);
                parse_tri(fields[18], &fr->reference_valid);
                parse_tri(fields[19], &fr->reference_independent);
                (void)snprintf(fr->reference_missing, sizeof(fr->reference_missing), "%s", fields[20]);
                (void)snprintf(fr->missing_fields, sizeof(fr->missing_fields), "%s", fields[21]);
                for (i = 0; i < out->doc.value_count && i < ISP_EVAL_TRACE_MAX_VALUES; ++i) {
                    const char *cell = fields[22u + i];
                    if (cell[0] != '\0') {
                        char *end = NULL;
                        double v = strtod(cell, &end);
                        if (end != cell && *end == '\0') {
                            fr->value_valid[i] = true;
                            fr->values[i] = v;
                        }
                    }
                }
            }
            ++out->frame_count;
        }
    }
    fclose(f);
    out->doc.frame_count = out->frame_count;
    if (rc != 0) {
        return -1;
    }
    return 0;
}

static isp_eval_status run_eval(const ev_case *c, const char *token, isp_eval_trace_result *res)
{
    ev_fn fn = find_eval(token);
    isp_eval_error err;
    memset(&err, 0, sizeof(err));
    isp_eval_trace_result_init(res, c->doc.module);
    if (fn == NULL) {
        return ISP_EVAL_ERR_UNSUPPORTED;
    }
    return fn(&c->doc, res, &err);
}

static isp_eval_trace_effect_outcome expected_ab(int cls, int variant)
{
    if (cls == 0) {
        return variant == 2 ? ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE : ISP_EVAL_TRACE_EFFECT_IMPROVED;
    }
    if (cls == 3 && variant == 0) {
        return ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
    }
    return ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
}

static isp_eval_side_effect_status expected_se(int cls, int variant)
{
    if (cls == 4) {
        return ISP_EVAL_SIDE_EFFECT_UNMEASURED;
    }
    return variant == 1 ? ISP_EVAL_SIDE_EFFECT_COST : ISP_EVAL_SIDE_EFFECT_CLEAN;
}

static const isp_eval_metric_result *find_metric(const isp_eval_trace_result *res, const char *id)
{
    size_t i;
    for (i = 0; i < res->metric_count; ++i) {
        if (strcmp(res->metrics[i].id, id) == 0) {
            return &res->metrics[i];
        }
    }
    return NULL;
}

static void verify_expected_result(const ev_case *c, const exp_result_family *exp, int variant,
                                   const char *case_id)
{
    isp_eval_trace_result res;
    isp_eval_status st = run_eval(c, exp->token, &res);
    size_t m;

    CHECK(st == ISP_EVAL_OK, "%s: evaluator status %d != OK", case_id, (int)st);
    CHECK(res.log_format == ISP_EVAL_TRACE_FORMAT_VALID, "%s: log_format %s expected valid (reason=%s)", case_id,
          isp_eval_trace_format_outcome_name(res.log_format), res.log_format_reason);
    CHECK(res.controlled_ab == expected_ab(exp->cls, variant), "%s: controlled_ab %s expected %s (reason=%s)",
          case_id, isp_eval_trace_effect_outcome_name(res.controlled_ab),
          isp_eval_trace_effect_outcome_name(expected_ab(exp->cls, variant)), res.controlled_ab_reason);
    CHECK(res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
          "%s: hardware_evidence %s expected unverified (reason=%s)", case_id,
          isp_eval_trace_hw_outcome_name(res.hardware_evidence), res.hardware_evidence_reason);
    CHECK(res.side_effect_status == expected_se(exp->cls, variant), "%s: side_effect %d expected %d (note=%s)",
          case_id, (int)res.side_effect_status, (int)expected_se(exp->cls, variant), res.side_effect_note);
    CHECK(res.log_format_reason[0] != '\0' && res.controlled_ab_reason[0] != '\0' &&
              res.hardware_evidence_reason[0] != '\0' && res.side_effect_note[0] != '\0',
          "%s: empty result reason/note", case_id);
    CHECK(res.metric_count == exp->metric_count, "%s: metric_count %u expected %u", case_id,
          (unsigned)res.metric_count, (unsigned)exp->metric_count);
    for (m = 0; m < exp->metric_count; ++m) {
        const isp_eval_metric_result *mr = find_metric(&res, exp->metric_ids[m]);
        CHECK(mr != NULL, "%s: missing output metric %s", case_id, exp->metric_ids[m]);
        if (mr != NULL) {
            CHECK(mr->valid, "%s: output metric %s invalid: %s", case_id, exp->metric_ids[m], mr->invalid_reason);
            CHECK(num_eq(mr->a_value, exp->a[variant][m]),
                  "%s: metric %s A=%.6g expected %.6g", case_id, exp->metric_ids[m], mr->a_value,
                  exp->a[variant][m]);
            CHECK(num_eq(mr->b_value, exp->b[variant][m]),
                  "%s: metric %s B=%.6g expected %.6g", case_id, exp->metric_ids[m], mr->b_value,
                  exp->b[variant][m]);
        }
    }
    /* Case-specific expected result facts. */
    if (exp->cls == 4) {
        CHECK(strstr(res.controlled_ab_reason, "capability_only_unverified") != NULL,
              "%s: DUMMY controlled_ab reason must be capability_only_unverified", case_id);
        CHECK(strstr(res.hardware_evidence_reason, "capability_only_unverified") != NULL,
              "%s: DUMMY hardware_evidence reason must be capability_only_unverified", case_id);
        CHECK(strstr(res.side_effect_note, "not_applicable") != NULL, "%s: DUMMY side_effect note wrong", case_id);
    }
    if (exp->cls == 1 || exp->cls == 2 || exp->cls == 3) {
        CHECK(res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
              "%s: special synthetic fixture hardware must stay unverified", case_id);
    }
}

/* ------------------------------------------------------------------------- */
/* Negative probe helpers                                                    */
/* ------------------------------------------------------------------------- */

static void replace_values_single(ev_case *c, const char *col_name, const char *unit, double a_val, double b_val)
{
    size_t i;
    memset(&c->doc.values[0], 0, sizeof(c->doc.values[0]));
    (void)snprintf(c->doc.values[0].name, sizeof(c->doc.values[0].name), "%s", col_name);
    (void)snprintf(c->doc.values[0].unit, sizeof(c->doc.values[0].unit), "%s", unit);
    c->doc.value_count = 1u;
    for (i = 0; i < c->frame_count; ++i) {
        isp_eval_trace_frame *fr = &c->frames[i];
        memset(fr->value_valid, 0, sizeof(fr->value_valid));
        memset(fr->values, 0, sizeof(fr->values));
        fr->value_valid[0] = true;
        fr->values[0] = fr->arm == 'A' ? a_val : b_val;
    }
}

static void probe_metric_as_observation(const char *root)
{
    /* Old generator used §13.5 final output metric names as CSV observation
     * columns. Module evaluators must reject these as missing raw inputs. */
    static const struct {
        const char *case_id;
        const char *token;
        const char *old_col;
        const char *unit;
        double a_val;
        double b_val;
    } probes[] = {
        {"synthetic_ae_stats", "ae_stats", "ae_luma_error", "code8", 42.0, 12.0},
        {"synthetic_ae_control", "ae_control", "ae_settle_time_ms", "ms", 950.0, 180.0},
        {"synthetic_ae_flicker", "ae_flicker", "flicker_band_amplitude", "%", 18.5, 2.5},
        {"synthetic_ae_policy", "ae_policy", "backlight_subject_error", "code8", 46.0, 14.0},
        {"synthetic_awb_control", "awb_control", "awb_settle_time_ms", "ms", 960.0, 190.0},
        {"synthetic_af_query", "af_query", "af_query_latency_ms", "ms", 180.0, 45.0},
        {"synthetic_af_window", "af_window", "af_window_peak_ratio", "ratio", 0.42, 0.86},
        {"synthetic_af_search", "af_search", "af_focus_time_ms", "ms", 1180.0, 320.0},
    };
    size_t i;
    for (i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        ev_case c;
        char err[256];
        isp_eval_trace_result res;
        isp_eval_status st;
        CHECK(parse_fixture(root, probes[i].case_id, &c, err, sizeof(err)) == 0,
              "probe %s: fixture parse failed: %s", probes[i].case_id, err);
        replace_values_single(&c, probes[i].old_col, probes[i].unit, probes[i].a_val, probes[i].b_val);
        st = run_eval(&c, probes[i].token, &res);
        CHECK(st == ISP_EVAL_OK, "probe %s: evaluator error", probes[i].case_id);
        CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
              "probe %s: final-metric-as-observation must be rejected (got %s, reason=%s)",
              probes[i].case_id, isp_eval_trace_effect_outcome_name(res.controlled_ab), res.controlled_ab_reason);
        CHECK(res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
              "probe %s: synthetic probe hardware must be unverified", probes[i].case_id);
    }
    /* Exact old A06 input: constants awb_settle_time_ms/awb_chroma_error/
     * awb_oscillation_count with no genuine per-frame decay series. */
    {
        ev_case c;
        char err[256];
        isp_eval_trace_result res;
        isp_eval_status st;
        size_t k;
        CHECK(parse_fixture(root, "synthetic_awb_control", &c, err, sizeof(err)) == 0,
              "probe synthetic_awb_control exact-old parse failed: %s", err);
        memset(c.doc.values, 0, sizeof(c.doc.values));
        c.doc.value_count = 3u;
        (void)snprintf(c.doc.values[0].name, sizeof(c.doc.values[0].name), "awb_settle_time_ms");
        (void)snprintf(c.doc.values[0].unit, sizeof(c.doc.values[0].unit), "ms");
        (void)snprintf(c.doc.values[1].name, sizeof(c.doc.values[1].name), "awb_chroma_error");
        (void)snprintf(c.doc.values[1].unit, sizeof(c.doc.values[1].unit), "code8");
        (void)snprintf(c.doc.values[2].name, sizeof(c.doc.values[2].name), "awb_oscillation_count");
        (void)snprintf(c.doc.values[2].unit, sizeof(c.doc.values[2].unit), "count");
        for (k = 0; k < c.frame_count; ++k) {
            isp_eval_trace_frame *fr = &c.frames[k];
            memset(fr->value_valid, 0, sizeof(fr->value_valid));
            memset(fr->values, 0, sizeof(fr->values));
            fr->value_valid[0] = fr->value_valid[1] = fr->value_valid[2] = true;
            if (fr->arm == 'A') {
                fr->values[0] = 960.0;
                fr->values[1] = 38.0;
                fr->values[2] = 1.0;
            } else {
                fr->values[0] = 190.0;
                fr->values[1] = 9.0;
                fr->values[2] = 0.0;
            }
        }
        st = run_eval(&c, "awb_control", &res);
        CHECK(st == ISP_EVAL_OK, "probe awb_control exact-old: evaluator error");
        CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
              "probe awb_control exact-old: final metrics as observations must be rejected (got %s, reason=%s)",
              isp_eval_trace_effect_outcome_name(res.controlled_ab), res.controlled_ab_reason);
    }
}

static void probe_untriggered_event(const char *root)
{
    /* A02 requires perturbation|stimulus both; changing the trigger to
     * capability/query must block controlled_ab. */
    ev_case c;
    char err[256];
    isp_eval_trace_result res;
    isp_eval_status st;
    CHECK(parse_fixture(root, "synthetic_ae_control", &c, err, sizeof(err)) == 0,
          "untriggered probe parse failed: %s", err);
    (void)snprintf(c.doc.events[0].kind, sizeof(c.doc.events[0].kind), "capability");
    (void)snprintf(c.doc.events[1].kind, sizeof(c.doc.events[1].kind), "query");
    st = run_eval(&c, "ae_control", &res);
    CHECK(st == ISP_EVAL_OK, "untriggered probe: evaluator error");
    CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
          "untriggered probe: must be unverified (got %s, reason=%s)",
          isp_eval_trace_effect_outcome_name(res.controlled_ab), res.controlled_ab_reason);

    /* A07 requires a query event; changing the query to settle must block. */
    CHECK(parse_fixture(root, "synthetic_af_query", &c, err, sizeof(err)) == 0,
          "missing query probe parse failed: %s", err);
    (void)snprintf(c.doc.events[1].kind, sizeof(c.doc.events[1].kind), "settle");
    {
        size_t i;
        for (i = 0; i < c.frame_count; ++i) {
            if (strcmp(c.frames[i].event_id, c.doc.events[1].id) == 0) {
                (void)snprintf(c.frames[i].event_kind, sizeof(c.frames[i].event_kind), "settle");
            }
        }
    }
    st = run_eval(&c, "af_query", &res);
    CHECK(st == ISP_EVAL_OK, "missing query probe: evaluator error");
    CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
          "missing query probe: must be unverified (got %s, reason=%s)",
          isp_eval_trace_effect_outcome_name(res.controlled_ab), res.controlled_ab_reason);
}

static void probe_i07_contradiction(const char *root)
{
    /* Old I07 sidefx had B contamination_flag pre=0 / post=1, which violates
     * whole-arm flag consistency. That contradictory input must remain
     * rejected as unmeasured side effect. */
    ev_case c;
    char err[256];
    isp_eval_trace_result res;
    isp_eval_status st;
    size_t i;
    CHECK(parse_fixture(root, "synthetic_rgbir_sidefx", &c, err, sizeof(err)) == 0,
          "rgbir contradiction probe parse failed: %s", err);
    /* Make B arm contamination inconsistent: frames with index < 2 -> 0, others -> 1. */
    for (i = 0; i < c.frame_count; ++i) {
        if (c.frames[i].arm == 'B') {
            c.frames[i].values[2] = c.frames[i].frame_index < 2u ? 0.0 : 1.0;
        }
    }
    st = run_eval(&c, "rgbir", &res);
    CHECK(st == ISP_EVAL_OK, "rgbir contradiction probe: evaluator error");
    CHECK(res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED,
          "rgbir contradiction probe: inconsistent flags must be unmeasured (got %d, note=%s)",
          (int)res.side_effect_status, res.side_effect_note);
    CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED &&
              res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
          "rgbir contradiction probe: conclusions must stay unverified");
}

static void probe_s05_both_wrong(const char *root)
{
    /* Old S05 nochange had A=B both wrong (state_match=0, latency=1450).
     * It must be unverified, never no_significant_change. */
    ev_case c;
    char err[256];
    isp_eval_trace_result res;
    isp_eval_status st;
    size_t i;
    CHECK(parse_fixture(root, "synthetic_day_night_nochange", &c, err, sizeof(err)) == 0,
          "day_night both-wrong probe parse failed: %s", err);
    for (i = 0; i < c.frame_count; ++i) {
        c.frames[i].values[0] = 1450.0;
        c.frames[i].values[1] = 0.0;
        c.frames[i].values[2] = 0.0;
    }
    st = run_eval(&c, "day_night", &res);
    CHECK(st == ISP_EVAL_OK, "day_night both-wrong probe: evaluator error");
    CHECK(res.log_format == ISP_EVAL_TRACE_FORMAT_VALID, "day_night both-wrong probe: format should stay valid");
    CHECK(res.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED,
          "day_night both-wrong probe: must be unverified (got %s, reason=%s)",
          isp_eval_trace_effect_outcome_name(res.controlled_ab), res.controlled_ab_reason);
    CHECK(res.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED,
          "day_night both-wrong probe: synthetic hardware must be unverified");
}

static void cleanup_dir(const char *path)
{
    char cmd[512];
#if defined(_WIN32)
    (void)snprintf(cmd, sizeof(cmd), "rmdir /s /q \"%s\" > nul 2> nul", path);
#else
    (void)snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", path);
#endif
    (void)system(cmd);
}

int main(void)
{
    const char *root = "eval_fixtures";
    char err[512];
    int rc;
    size_t i, j;

    cleanup_dir(root);
    err[0] = '\0';
    rc = isp_eval_synth_trace_generate(root, err, sizeof(err));
    CHECK(rc == 0, "generate fixtures failed: %s", err);
    if (rc != 0) {
        return 1;
    }

    for (i = 0; i < 15u; ++i) {
        for (j = 0; j < 3u; ++j) {
            char case_id[128];
            ev_case c;
            (void)snprintf(case_id, sizeof(case_id), "synthetic_%s%s", k_result_exp[i].token,
                           k_variant_suffix[j]);
            CHECK(strcmp(k_result_exp[i].token, k_tokens[i]) == 0, "expected result table token order mismatch");
            err[0] = '\0';
            CHECK(parse_fixture(root, case_id, &c, err, sizeof(err)) == 0, "%s: parse failed: %s", case_id, err);
            if (err[0] == '\0') {
                verify_expected_result(&c, &k_result_exp[i], (int)j, case_id);
            }
        }
    }

    probe_metric_as_observation(root);
    probe_untriggered_event(root);
    probe_i07_contradiction(root);
    probe_s05_both_wrong(root);

    cleanup_dir(root);

    if (g_failures != 0) {
        (void)fprintf(stderr, "synth_trace evaluator integration: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    (void)printf("synth_trace evaluator integration: %d checks passed (45/45 fixtures + negative probes)\n",
                 g_checks);
    return 0;
}
