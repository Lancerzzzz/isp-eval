/*
 * End-to-end CLI check on a branch without trace family libraries: valid
 * `trace` invocation must exit 3 with an explicit missing trace-module
 * library error and must not create the output directory or report files.
 */
#include "test_util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/wait.h>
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

static const char *const VALID_MANIFEST =
    "[trace]\n"
    "trace_schema = 1\n"
    "module = ae_control\n"
    "trace_id = cli_missing\n"
    "source = src/logs\n"
    "device = dev-0\n"
    "scene = scene\n"
    "provenance = synthetic_selfcheck\n"
    "time_basis = relative_ms\n"
    "sync_tolerance_ms = 100\n"
    "frames_csv = frames.csv\n"
    "\n"
    "[arm_a]\n"
    "config_requested = off\n"
    "config_readback = off\n"
    "config_applied = off\n"
    "effective = yes\n"
    "readback_ok = yes\n"
    "\n"
    "[arm_b]\n"
    "config_requested = on\n"
    "config_readback = on\n"
    "config_applied = on\n"
    "effective = yes\n"
    "readback_ok = yes\n"
    "\n"
    "[event.evt]\n"
    "kind = perturbation\n"
    "time_ms = 1000\n"
    "arm = both\n"
    "\n"
    "[reference.target_luma]\n"
    "kind = target_luma\n"
    "present = yes\n"
    "valid = yes\n"
    "independent = yes\n"
    "source = ref/source\n"
    "missing_reason =\n";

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

int main(int argc, char **argv)
{
    char root[1024];
    char manifest_path[1024];
    char frames_path[1024];
    char out_dir[1024];
    char summary_path[1024];
    char metrics_path[1024];
    char stdout_path[1024];
    char stderr_path[1024];
    char command[4096];
    char out[4096];
    char err[4096];
    int written;
    int raw;
    int code;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        (void)fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    test_join_path(root, sizeof(root), test_tmp_base(), "cli_missing");
    if (test_reset_dir(root) != 0) {
        return 2;
    }
    test_join_path(manifest_path, sizeof(manifest_path), root, "manifest.ini");
    test_join_path(frames_path, sizeof(frames_path), root, "frames.csv");
    test_join_path(out_dir, sizeof(out_dir), root, "out");
    test_join_path(summary_path, sizeof(summary_path), out_dir, "summary.txt");
    test_join_path(metrics_path, sizeof(metrics_path), out_dir, "metrics.csv");
    test_join_path(stdout_path, sizeof(stdout_path), root, "stdout.txt");
    test_join_path(stderr_path, sizeof(stderr_path), root, "stderr.txt");
    CHECK(test_write_text(manifest_path, VALID_MANIFEST) == 0);
    CHECK(test_write_text(frames_path, "") == 0);

#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"\"",
                       argv[1], manifest_path, out_dir, stdout_path, stderr_path);
#else
    written = snprintf(command, sizeof(command), "\"%s\" trace --manifest \"%s\" --out \"%s\" > \"%s\" 2> \"%s\"",
                       argv[1], manifest_path, out_dir, stdout_path, stderr_path);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        return 1;
    }
    raw = system(command);
    code = normalize_status(raw);
    (void)test_read_file(stdout_path, out, sizeof(out));
    (void)test_read_file(stderr_path, err, sizeof(err));
    if (code != 3) {
        (void)fprintf(stderr, "cli missing module: exit=%d stderr=[%s]\n", code, err);
    }
    CHECK(code == 3);
    CHECK(strstr(err, "isp_eval: error:") != NULL);
    CHECK(strstr(err, "trace module 'ae_control' is not available in this build") != NULL);
    CHECK(strstr(err, "isp_eval_trace_ae_control") != NULL);
    CHECK(strstr(err, "no report was written") != NULL);
    CHECK(!test_dir_exists(out_dir));
    CHECK(!test_file_exists(summary_path));
    CHECK(!test_file_exists(metrics_path));
    (void)test_remove_dir(root);
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_io cli missing module test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_io cli missing module test: %d checks passed\n", g_checks);
    return 0;
}
