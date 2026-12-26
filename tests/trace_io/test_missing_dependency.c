/*
 * Product-library missing-dependency test: the real isp_eval_trace_io target
 * has no trace family targets on this branch, so every module token must
 * honestly fail with an explicit missing-library error (exit-code 3 category)
 * and must not create the output directory or any report file.
 */
#include "isp_eval/error.h"
#include "isp_eval/trace.h"

#include "test_util.h"

#include <stdio.h>
#include <string.h>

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

static const char *const MANIFEST_TEMPLATE =
    "[trace]\n"
    "trace_schema = 1\n"
    "module = %s\n"
    "trace_id = missing_case\n"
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
    "[reference.any]\n"
    "kind = any\n"
    "present = yes\n"
    "valid = yes\n"
    "independent = yes\n"
    "source = ref/source\n"
    "missing_reason =\n";

int main(void)
{
    char root[1024];
    const isp_eval_trace_module_info *table;
    size_t count = 0u;
    size_t i;

    table = isp_eval_trace_module_table(&count);
    CHECK(table != NULL && count == 15u);
    test_join_path(root, sizeof(root), test_tmp_base(), "missing_dependency");
    if (test_reset_dir(root) != 0) {
        (void)fprintf(stderr, "cannot reset tmp dir\n");
        return 2;
    }
    for (i = 0; i < count; ++i) {
        const isp_eval_trace_module_info *info = &table[i];
        char case_dir[1024];
        char manifest_path[1024];
        char out_dir[1024];
        char manifest_text[4096];
        char expected_target[128];
        char expected_msg[256];
        isp_eval_error err;
        isp_eval_status status;

        test_join_path(case_dir, sizeof(case_dir), root, info->token);
        CHECK(test_make_dir(case_dir) == 0);
        test_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini");
        test_join_path(out_dir, sizeof(out_dir), case_dir, "should_not_exist");
        (void)snprintf(manifest_text, sizeof(manifest_text), MANIFEST_TEMPLATE, info->token);
        CHECK(test_write_text(manifest_path, manifest_text) == 0);
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(manifest_path, out_dir, &err);
        if (status != ISP_EVAL_ERR_UNSUPPORTED) {
            (void)fprintf(stderr, "module %s: status=%d msg=[%s]\n", info->token, (int)status, err.message);
        }
        CHECK(status == ISP_EVAL_ERR_UNSUPPORTED);
        CHECK(strstr(err.message, "not available in this build") != NULL);
        (void)snprintf(expected_target, sizeof(expected_target), "isp_eval_trace_%s", info->token);
        (void)snprintf(expected_msg, sizeof(expected_msg), "missing %s library", expected_target);
        CHECK(strstr(err.message, expected_msg) != NULL);
        CHECK(strstr(err.message, "no report was written") != NULL);
        CHECK(!test_dir_exists(out_dir));
        CHECK(test_file_exists(manifest_path));
        {
            char summary[1024];
            char metrics[1024];
            test_join_path(summary, sizeof(summary), out_dir, "summary.txt");
            test_join_path(metrics, sizeof(metrics), out_dir, "metrics.csv");
            CHECK(!test_file_exists(summary));
            CHECK(!test_file_exists(metrics));
        }
    }
    /* Missing manifest input is still an input error before dispatch availability. */
    {
        char missing[1024];
        char out_dir[1024];
        isp_eval_error err;
        isp_eval_status status;

        test_join_path(missing, sizeof(missing), root, "does_not_exist.ini");
        test_join_path(out_dir, sizeof(out_dir), root, "out_missing");
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(missing, out_dir, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK(strstr(err.message, "cannot open trace manifest") != NULL);
        CHECK(!test_dir_exists(out_dir));
    }
    (void)test_remove_dir(root);
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_io missing dependency test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_io missing dependency test: %d checks passed\n", g_checks);
    return 0;
}
