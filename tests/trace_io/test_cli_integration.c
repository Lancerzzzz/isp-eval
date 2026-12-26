/*
 * Real CLI integration test for the trace_io reference-name fix:
 *  - references are stored bare (legal [reference.<name>] -> <name>),
 *  - real A02 docs example recognizes bare target_luma, stays within the
 *    100ms event-relative windows and gives improved/clean/unverified with
 *    the documented metrics; the same example with over-tolerance event
 *    references remains a controlled unverified negative,
 *  - generated A09 near/far fixture (two phase events + af_target) matches
 *    the direct evaluator expected outcome through the real CLI,
 *  - all 45 generated fixtures complete CLI parsing/report writing with the
 *    frozen outcome matrix, log_format=valid and synthetic hardware gating.
 *
 * The generator and evaluators are only invoked as built products; this file
 * does not modify generator, criteria or frozen expectations.
 */
#include "test_util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

#ifndef ISP_EVAL_TRACE_IO_TEST_TMP
#error "ISP_EVAL_TRACE_IO_TEST_TMP must be defined by CMake"
#endif
#ifndef ISP_EVAL_TRACE_IO_DOCS_DIR
#error "ISP_EVAL_TRACE_IO_DOCS_DIR must be defined by CMake"
#endif

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                                            \
    } while (0)

#define CHECK_CONTAINS(text, needle)                                                                 \
    do {                                                                                             \
        const char *t_ = (text);                                                                     \
        const char *n_ = (needle);                                                                   \
        ++g_checks;                                                                                  \
        if (t_ == NULL || strstr(t_, n_) == NULL) {                                                  \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: missing [%s]\n", __FILE__, __LINE__, n_);              \
        }                                                                                            \
    } while (0)

typedef struct expected_outcome {
    const char *case_name;
    const char *controlled_ab;
    const char *side_effect;
} expected_outcome;

static const expected_outcome k_expected[] = {
    {"synthetic_rgbir", "unverified", "clean"},
    {"synthetic_rgbir_sidefx", "unverified", "cost"},
    {"synthetic_rgbir_nochange", "unverified", "clean"},
    {"synthetic_ae_stats", "improved", "clean"},
    {"synthetic_ae_stats_sidefx", "improved", "cost"},
    {"synthetic_ae_stats_nochange", "no_significant_change", "clean"},
    {"synthetic_ae_control", "improved", "clean"},
    {"synthetic_ae_control_sidefx", "improved", "cost"},
    {"synthetic_ae_control_nochange", "no_significant_change", "clean"},
    {"synthetic_ae_flicker", "improved", "clean"},
    {"synthetic_ae_flicker_sidefx", "improved", "cost"},
    {"synthetic_ae_flicker_nochange", "no_significant_change", "clean"},
    {"synthetic_ae_policy", "improved", "clean"},
    {"synthetic_ae_policy_sidefx", "improved", "cost"},
    {"synthetic_ae_policy_nochange", "no_significant_change", "clean"},
    {"synthetic_awb_stats", "improved", "clean"},
    {"synthetic_awb_stats_sidefx", "improved", "cost"},
    {"synthetic_awb_stats_nochange", "no_significant_change", "clean"},
    {"synthetic_awb_control", "improved", "clean"},
    {"synthetic_awb_control_sidefx", "improved", "cost"},
    {"synthetic_awb_control_nochange", "no_significant_change", "clean"},
    {"synthetic_af_query", "improved", "clean"},
    {"synthetic_af_query_sidefx", "improved", "cost"},
    {"synthetic_af_query_nochange", "no_significant_change", "clean"},
    {"synthetic_af_window", "improved", "clean"},
    {"synthetic_af_window_sidefx", "improved", "cost"},
    {"synthetic_af_window_nochange", "no_significant_change", "clean"},
    {"synthetic_af_search", "improved", "clean"},
    {"synthetic_af_search_sidefx", "improved", "cost"},
    {"synthetic_af_search_nochange", "no_significant_change", "clean"},
    {"synthetic_init_gain", "unverified", "clean"},
    {"synthetic_init_gain_sidefx", "unverified", "cost"},
    {"synthetic_init_gain_nochange", "unverified", "clean"},
    {"synthetic_bypass", "no_significant_change", "clean"},
    {"synthetic_bypass_sidefx", "unverified", "cost"},
    {"synthetic_bypass_nochange", "unverified", "clean"},
    {"synthetic_iq_load", "improved", "clean"},
    {"synthetic_iq_load_sidefx", "improved", "cost"},
    {"synthetic_iq_load_nochange", "no_significant_change", "clean"},
    {"synthetic_dummy", "unverified", "unmeasured"},
    {"synthetic_dummy_sidefx", "unverified", "unmeasured"},
    {"synthetic_dummy_nochange", "unverified", "unmeasured"},
    {"synthetic_day_night", "improved", "clean"},
    {"synthetic_day_night_sidefx", "improved", "cost"},
    {"synthetic_day_night_nochange", "no_significant_change", "clean"},
};

static int normalize_status(int raw)
{
#if defined(_WIN32)
    return raw;
#else
    if (raw == -1) {
        return -1;
    }
    if (WIFEXITED(raw)) {
        return WEXITSTATUS(raw);
    }
    return -1;
#endif
}

static int run_capture(const char *command, char *out, size_t out_cap, char *err, size_t err_cap,
                       const char *stdout_path, const char *stderr_path)
{
    int raw;
    int code;

    (void)remove(stdout_path);
    (void)remove(stderr_path);
    raw = system(command);
    code = normalize_status(raw);
    if (out != NULL && out_cap > 0) {
        (void)test_read_file(stdout_path, out, out_cap);
    }
    if (err != NULL && err_cap > 0) {
        (void)test_read_file(stderr_path, err, err_cap);
    }
    (void)remove(stdout_path);
    (void)remove(stderr_path);
    return code;
}

static bool summary_field(const char *summary, const char *key, char *out, size_t cap)
{
    size_t key_len = strlen(key);
    const char *p = summary;

    while (*p != '\0') {
        const char *line_end = strchr(p, '\n');
        size_t line_len = line_end != NULL ? (size_t)(line_end - p) : strlen(p);
        if (line_len > key_len + 1u && strncmp(p, key, key_len) == 0 && p[key_len] == ':' &&
            p[key_len + 1u] == ' ') {
            size_t vlen = line_len - key_len - 2u;
            if (vlen >= cap) {
                vlen = cap - 1u;
            }
            memcpy(out, p + key_len + 2u, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (line_end == NULL) {
            break;
        }
        p = line_end + 1;
    }
    if (cap > 0) {
        out[0] = '\0';
    }
    return false;
}

static bool file_has_bare_reference(const char *summary)
{
    const char *p = summary;

    while (*p != '\0') {
        const char *line_end = strchr(p, '\n');
        size_t line_len = line_end != NULL ? (size_t)(line_end - p) : strlen(p);
        if (line_len > 11u && strncmp(p, "reference: ", 11u) == 0) {
            if (strncmp(p + 11u, "reference.", 10u) == 0) {
                return false;
            }
        }
        if (line_end == NULL) {
            break;
        }
        p = line_end + 1;
    }
    return true;
}

static void check_metrics_rows(const char *metrics_path, const char *case_name)
{
    char buf[8192];
    char *line;
    char *next;
    size_t rows = 0;

    if (test_read_file(metrics_path, buf, sizeof(buf)) <= 0) {
        (void)fprintf(stderr, "case %s: missing metrics.csv\n", case_name);
        CHECK(false);
        return;
    }
    line = strchr(buf, '\n');
    CHECK(line != NULL);
    if (line == NULL) {
        return;
    }
    line++;
    while (*line != '\0') {
        char *line_end = strchr(line, '\n');
        size_t len = line_end != NULL ? (size_t)(line_end - line) : strlen(line);
        if (len == 0u) {
            break;
        }
        if (line_end != NULL) {
            *line_end = '\0';
        }
        rows++;
        if (strstr(line, ",true,") == NULL || strstr(line, ",false,") != NULL) {
            (void)fprintf(stderr, "case %s: invalid metric row [%s]\n", case_name, line);
            CHECK(false);
        }
        if (line_end == NULL) {
            break;
        }
        line = line_end + 1;
    }
    CHECK(rows >= 1u);
    (void)next;
}

int main(int argc, char **argv)
{
    const char *cli_exe;
    const char *gen_exe;
    char root[1024];
    char fixtures_dir[1024];
    char reports_dir[1024];
    char out_file[1024];
    char err_file[1024];
    char command[4096];
    char summary[16384];
    char err[4096];
    char manifest_path[1024];
    char report_dir[1024];
    char summary_path[1024];
    char metrics_path[1024];
    char manifest_text[8192];
    char metrics_text[8192];
    char frames_text[32768];
    char docs_text[32768];
    char docs_markdown[1024];
    char docs_frames[1024];
    char overtolerance_dir[1024];
    char overtolerance_manifest[1024];
    char overtolerance_frames[1024];
    char overtolerance_report[1024];
    int written;
    int code;
    size_t i;
    size_t replaced = 0;
    char docs_manifest[1024];

    if (argc != 3 || argv[1] == NULL || argv[1][0] == '\0' || argv[2] == NULL || argv[2][0] == '\0') {
        (void)fprintf(stderr, "usage: %s <isp_eval> <isp_eval_synth_trace>\n",
                      (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    cli_exe = argv[1];
    gen_exe = argv[2];
    test_join_path(root, sizeof(root), ISP_EVAL_TRACE_IO_TEST_TMP, "cli_integration");
    if (test_reset_dir(root) != 0) {
        return 2;
    }
    test_join_path(fixtures_dir, sizeof(fixtures_dir), root, "fixtures");
    test_join_path(reports_dir, sizeof(reports_dir), root, "reports");
    CHECK(test_make_dir(reports_dir) == 0);
    test_join_path(out_file, sizeof(out_file), root, "stdout.txt");
    test_join_path(err_file, sizeof(err_file), root, "stderr.txt");

#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" --out \"%s\" > \"%s\" 2> \"%s\"\"", gen_exe,
                       fixtures_dir, out_file, err_file);
#else
    written = snprintf(command, sizeof(command), "\"%s\" --out \"%s\" > \"%s\" 2> \"%s\"", gen_exe,
                       fixtures_dir, out_file, err_file);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    code = run_capture(command, NULL, 0, err, sizeof(err), out_file, err_file);
    if (code != 0) {
        (void)fprintf(stderr, "synth_trace generate failed: exit=%d stderr=[%s]\n", code, err);
    }
    CHECK(code == 0);

    /* Docs A02 example: reference recognized as bare target_luma, no missing_reference. */
    test_join_path(docs_manifest, sizeof(docs_manifest), ISP_EVAL_TRACE_IO_DOCS_DIR, "trace_example.ini");
    test_join_path(report_dir, sizeof(report_dir), reports_dir, "docs_a02_example");
#if defined(_WIN32)
    written = snprintf(command, sizeof(command),
                       "\"\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"\"", cli_exe,
                       docs_manifest, report_dir, out_file, err_file);
#else
    written = snprintf(command, sizeof(command), "\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"",
                       cli_exe, docs_manifest, report_dir, out_file, err_file);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    code = run_capture(command, NULL, 0, err, sizeof(err), out_file, err_file);
    CHECK(code == 0);
    test_join_path(summary_path, sizeof(summary_path), report_dir, "summary.txt");
    CHECK(test_read_file(summary_path, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "side_effect: clean\n");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK_CONTAINS(summary, "reference: target_luma |");
    CHECK(strstr(summary, "missing_reference:") == NULL);
    CHECK(strstr(summary, "alignment_unverified") == NULL);
    CHECK(strstr(summary, "side_effect_not_measured") == NULL);
    CHECK_CONTAINS(summary, "metric: ae_settle_time_ms |");
    CHECK_CONTAINS(summary, "metric: ae_luma_error |");
    CHECK_CONTAINS(summary, "metric: ae_oscillation_count |");
    CHECK_CONTAINS(summary, "a=120 | b=40 | delta=-80 | valid=true");
    CHECK_CONTAINS(summary, "a=11.8333 | b=6.66667 | delta=-5.16667 | valid=true");
    CHECK_CONTAINS(summary, "a=0 | b=0 | delta=0 | valid=true");
    CHECK(file_has_bare_reference(summary));
    test_join_path(metrics_path, sizeof(metrics_path), report_dir, "metrics.csv");
    CHECK(test_read_file(metrics_path, metrics_text, sizeof(metrics_text)) > 0);
    CHECK_CONTAINS(metrics_text, "ae_control,ae_settle_time_ms,");
    CHECK_CONTAINS(metrics_text, ",120,40,-80,true,");
    CHECK_CONTAINS(metrics_text, ",11.8333,6.66667,-5.16667,true,");
    CHECK_CONTAINS(metrics_text, ",0,0,0,true,");
    test_join_path(docs_markdown, sizeof(docs_markdown), ISP_EVAL_TRACE_IO_DOCS_DIR, "trace_example.md");
    CHECK(test_read_file(docs_markdown, docs_text, sizeof(docs_text)) > 0);
    CHECK_CONTAINS(docs_text, "controlled_ab=improved");
    CHECK_CONTAINS(docs_text, "side_effect=clean");
    CHECK_CONTAINS(docs_text, "hardware_evidence=unverified");
    CHECK_CONTAINS(docs_text, "settle 120");
    CHECK_CONTAINS(docs_text, "luma error 11.833");
    CHECK_CONTAINS(docs_text, "6.667");

    /* Over-tolerance event references must stay a controlled unverified negative. */
    test_join_path(overtolerance_dir, sizeof(overtolerance_dir), root, "docs_a02_overtolerance");
    CHECK(test_reset_dir(overtolerance_dir) == 0);
    test_join_path(overtolerance_manifest, sizeof(overtolerance_manifest), overtolerance_dir,
                   "trace_example.ini");
    test_join_path(overtolerance_frames, sizeof(overtolerance_frames), overtolerance_dir,
                   "trace_example_frames.csv");
    CHECK(test_read_file(docs_manifest, manifest_text, sizeof(manifest_text)) > 0);
    CHECK(test_write_text(overtolerance_manifest, manifest_text) == 0);
    test_join_path(docs_frames, sizeof(docs_frames), ISP_EVAL_TRACE_IO_DOCS_DIR, "trace_example_frames.csv");
    CHECK(test_read_file(docs_frames, frames_text, sizeof(frames_text)) > 0);
    while (test_replace_inplace(frames_text, sizeof(frames_text), "settle_check,settle,1160",
                                "light_step,perturbation,1000")) {
        replaced++;
    }
    CHECK(replaced == 6u);
    CHECK(test_write_text(overtolerance_frames, frames_text) == 0);
    test_join_path(overtolerance_report, sizeof(overtolerance_report), overtolerance_dir, "report");
#if defined(_WIN32)
    written = snprintf(command, sizeof(command),
                       "\"\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"\"", cli_exe,
                       overtolerance_manifest, overtolerance_report, out_file, err_file);
#else
    written = snprintf(command, sizeof(command), "\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"",
                       cli_exe, overtolerance_manifest, overtolerance_report, out_file, err_file);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    code = run_capture(command, NULL, 0, err, sizeof(err), out_file, err_file);
    CHECK(code == 0);
    test_join_path(summary_path, sizeof(summary_path), overtolerance_report, "summary.txt");
    CHECK(test_read_file(summary_path, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
    CHECK_CONTAINS(summary, "alignment_unverified:event_time_out_of_tolerance:event=light_step");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK(strstr(summary, "controlled_ab: improved") == NULL);
    CHECK(strstr(summary, "missing_reference:") == NULL);

    for (i = 0; i < sizeof(k_expected) / sizeof(k_expected[0]); ++i) {
        const expected_outcome *exp = &k_expected[i];
        char keybuf[128];
        char case_dir[1024];

        test_join_path(case_dir, sizeof(case_dir), fixtures_dir, exp->case_name);
        test_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini");
        test_join_path(report_dir, sizeof(report_dir), reports_dir, exp->case_name);
#if defined(_WIN32)
        written = snprintf(command, sizeof(command),
                           "\"\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"\"", cli_exe,
                           manifest_path, report_dir, out_file, err_file);
#else
        written = snprintf(command, sizeof(command),
                           "\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"", cli_exe,
                           manifest_path, report_dir, out_file, err_file);
#endif
        CHECK(written > 0 && (size_t)written < sizeof(command));
        code = run_capture(command, NULL, 0, err, sizeof(err), out_file, err_file);
        if (code != 0) {
            (void)fprintf(stderr, "case %s: exit=%d stderr=[%s]\n", exp->case_name, code, err);
        }
        CHECK(code == 0);
        test_join_path(summary_path, sizeof(summary_path), report_dir, "summary.txt");
        test_join_path(metrics_path, sizeof(metrics_path), report_dir, "metrics.csv");
        CHECK(test_read_file(summary_path, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK(summary_field(summary, "controlled_ab", keybuf, sizeof(keybuf)));
        if (strcmp(keybuf, exp->controlled_ab) != 0) {
            (void)fprintf(stderr, "case %s: controlled_ab=%s expected=%s\n", exp->case_name, keybuf,
                          exp->controlled_ab);
        }
        CHECK(strcmp(keybuf, exp->controlled_ab) == 0);
        CHECK(summary_field(summary, "side_effect", keybuf, sizeof(keybuf)));
        if (strcmp(keybuf, exp->side_effect) != 0) {
            (void)fprintf(stderr, "case %s: side_effect=%s expected=%s\n", exp->case_name, keybuf,
                          exp->side_effect);
        }
        CHECK(strcmp(keybuf, exp->side_effect) == 0);
        CHECK(file_has_bare_reference(summary));
        CHECK(strstr(summary, "missing_reference:") == NULL);
        CHECK(strstr(summary, "alignment_unverified") == NULL);
        CHECK(strstr(summary, "reference_unavailable") == NULL);
        CHECK(strstr(summary, "critical_values_missing") == NULL);
        CHECK(strstr(summary, "effective_readback_evidence_required") == NULL);
        CHECK(strstr(summary, "side_effect_not_measured") == NULL);
        check_metrics_rows(metrics_path, exp->case_name);

        /* A09 near/far two-phase fixture via real CLI matches direct evaluator. */
        if (strcmp(exp->case_name, "synthetic_af_search") == 0 ||
            strcmp(exp->case_name, "synthetic_af_search_sidefx") == 0 ||
            strcmp(exp->case_name, "synthetic_af_search_nochange") == 0) {
            test_read_file(manifest_path, manifest_text, sizeof(manifest_text));
            CHECK_CONTAINS(manifest_text, "[event.near_target]");
            CHECK_CONTAINS(manifest_text, "[event.far_target]");
            CHECK_CONTAINS(manifest_text, "[reference.af_target]");
            CHECK_CONTAINS(summary, "reference: af_target |");
            CHECK_CONTAINS(summary, "event_count: 2\n");
            CHECK_CONTAINS(summary, "metric: af_focus_time_ms |");
        }
    }

    (void)test_remove_dir(root);
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_io cli integration test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_io cli integration test: %d checks passed (45 CLI fixtures + A02 example/outcome/metrics + over-tolerance negative + A09 phases)\n",
                 g_checks);
    return 0;
}
