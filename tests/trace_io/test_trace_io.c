/*
 * Trace parser/dispatch/report tests. The isolated fake evaluators in
 * fake_modules.c are compiled only into the test library; the real product
 * library is tested separately in test_missing_dependency.c.
 */
#include "isp_eval/error.h"
#include "isp_eval/trace.h"

#include "fake_modules.h"
#include "test_util.h"

#include <ctype.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif

static int g_checks = 0;
static int g_failures = 0;
static char g_topic_root[1024];

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        const char *a_ = (actual);                                                                   \
        const char *e_ = (expected);                                                                 \
        ++g_checks;                                                                                  \
        if (a_ == NULL || e_ == NULL || strcmp(a_, e_) != 0) {                                       \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: got [%s] expected [%s]\n", __FILE__, __LINE__,         \
                          a_ != NULL ? a_ : "(null)", e_ != NULL ? e_ : "(null)");                    \
        }                                                                                            \
    } while (0)

#define CHECK_CONTAINS(text, needle)                                                                 \
    do {                                                                                             \
        const char *t_ = (text);                                                                     \
        const char *n_ = (needle);                                                                   \
        ++g_checks;                                                                                  \
        if (t_ == NULL || strstr(t_, n_) == NULL) {                                                  \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: missing [%s] in [%.400s]\n", __FILE__, __LINE__, n_,   \
                          t_ != NULL ? t_ : "(null)");                                               \
        }                                                                                            \
    } while (0)

static const char *const BASE_MANIFEST =
    "[trace]\n"
    "trace_schema = 1\n"
    "module = ae_control\n"
    "trace_id = case_ae_control\n"
    "source = synthetic/logs\n"
    "device = example-dev-0.0\n"
    "scene = light_switch\n"
    "provenance = synthetic_selfcheck\n"
    "time_basis = relative_ms\n"
    "sync_tolerance_ms = 100\n"
    "frames_csv = frames.csv\n"
    "description = parser self-test\n"
    "\n"
    "[arm_a]\n"
    "config_requested = ae=off\n"
    "config_readback = ae=off\n"
    "config_applied = ae=off\n"
    "effective = yes\n"
    "readback_ok = yes\n"
    "\n"
    "[arm_b]\n"
    "config_requested = ae=on\n"
    "config_readback = ae=on\n"
    "config_applied = ae=on\n"
    "effective = yes\n"
    "readback_ok = yes\n"
    "\n"
    "[event.light_on]\n"
    "kind = perturbation\n"
    "time_ms = 1000\n"
    "arm = both\n"
    "description = light switch\n"
    "\n"
    "[reference.target_luma]\n"
    "kind = target_luma\n"
    "present = yes\n"
    "valid = yes\n"
    "independent = yes\n"
    "source = synthetic/reference/target_luma\n"
    "value = 128\n"
    "unit = code8\n"
    "time_ms = 1000\n"
    "missing_reason =\n"
    "\n"
    "[values]\n"
    "columns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count\n"
    "units = code8,ms,count\n";

static const char *const BASE_CSV =
    "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
    "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
    "reference_present,reference_valid,reference_independent,reference_missing,missing_fields,"
    "ae_luma_error,ae_stats_latency_ms,ae_oscillation_count\n"
    "1,0,900,A,synthetic/logs,example-dev-0.0,light_switch,ae=off,ae=off,ae=off,yes,yes,yes,light_on,"
    "perturbation,1000,no,yes,yes,yes,,,4.5,120,0\n"
    "1,0,900,B,synthetic/logs,example-dev-0.0,light_switch,ae=on,ae=on,ae=on,yes,yes,yes,light_on,"
    "perturbation,1000,no,yes,yes,yes,,,5.0,115,0\n"
    "1,1,1100,A,synthetic/logs,example-dev-0.0,light_switch,ae=off,ae=off,ae=off,yes,yes,yes,light_on,"
    "perturbation,1000,yes,yes,yes,yes,,,6.0,118,0\n"
    "1,1,1100,B,synthetic/logs,example-dev-0.0,light_switch,ae=on,ae=on,ae=on,yes,yes,yes,light_on,"
    "perturbation,1000,yes,yes,yes,yes,,,2.0,110,0\n";

typedef struct fixture {
    char dir[1024];
    char manifest[1024];
    char frames[1024];
    char out[1024];
    char summary[1024];
    char metrics[1024];
} fixture;

static void set_fixture_paths(fixture *fx)
{
    test_join_path(fx->manifest, sizeof(fx->manifest), fx->dir, "manifest.ini");
    test_join_path(fx->frames, sizeof(fx->frames), fx->dir, "frames.csv");
    test_join_path(fx->out, sizeof(fx->out), fx->dir, "out");
    test_join_path(fx->summary, sizeof(fx->summary), fx->out, "summary.txt");
    test_join_path(fx->metrics, sizeof(fx->metrics), fx->out, "metrics.csv");
}

static void fixture_init(fixture *fx, const char *sub, const char *manifest_text, const char *csv_text)
{
    test_join_path(fx->dir, sizeof(fx->dir), g_topic_root, sub);
    (void)test_make_dir(fx->dir);
    set_fixture_paths(fx);
    CHECK(test_write_text(fx->manifest, manifest_text) == 0);
    if (csv_text != NULL) {
        CHECK(test_write_text(fx->frames, csv_text) == 0);
    }
}

static void copy_base_manifest(char *buf, size_t cap)
{
    (void)snprintf(buf, cap, "%s", BASE_MANIFEST);
}

static void copy_device_manifest(char *buf, size_t cap)
{
    copy_base_manifest(buf, cap);
    test_replace_inplace(buf, cap, "provenance = synthetic_selfcheck", "provenance = device_record");
}

static void copy_base_csv(char *buf, size_t cap)
{
    (void)snprintf(buf, cap, "%s", BASE_CSV);
}

static void mutate(char *buf, size_t cap, const char *find, const char *repl)
{
    if (!test_replace_inplace(buf, cap, find, repl)) {
        (void)fprintf(stderr, "test setup: cannot replace [%s]\n", find);
        exit(2);
    }
}

static void mutate_all(char *buf, size_t cap, const char *find, const char *repl)
{
    int guard = 0;
    while (strstr(buf, find) != NULL) {
        if (!test_replace_inplace(buf, cap, find, repl) || ++guard > 100) {
            (void)fprintf(stderr, "test setup: cannot replace all [%s]\n", find);
            exit(2);
        }
    }
}

static void fake_positive(void)
{
    fake_config *cfg;

    fake_reset();
    cfg = fake_get();
    cfg->controlled_ab = ISP_EVAL_TRACE_EFFECT_IMPROVED;
    (void)snprintf(cfg->controlled_reason, sizeof(cfg->controlled_reason), "fake_improved");
    cfg->hardware_evidence = ISP_EVAL_TRACE_HW_CONFIRMED;
    (void)snprintf(cfg->hardware_reason, sizeof(cfg->hardware_reason), "fake_confirmed");
    cfg->side_effect_status = ISP_EVAL_SIDE_EFFECT_CLEAN;
    (void)snprintf(cfg->side_effect_note, sizeof(cfg->side_effect_note), "side effect measured");
    cfg->metric_count = 1u;
    (void)snprintf(cfg->metrics[0].id, sizeof(cfg->metrics[0].id), "ae_luma_error");
    (void)snprintf(cfg->metrics[0].label, sizeof(cfg->metrics[0].label), "AE luma error");
    (void)snprintf(cfg->metrics[0].unit, sizeof(cfg->metrics[0].unit), "code8");
    cfg->metrics[0].role = ISP_EVAL_METRIC_ROLE_TARGET;
    cfg->metrics[0].direction = ISP_EVAL_DIR_LOWER_IS_BETTER;
    cfg->metrics[0].valid = true;
    cfg->metrics[0].a_value = 4.5;
    cfg->metrics[0].b_value = 2.0;
}

static isp_eval_status run_fixture(const fixture *fx, isp_eval_error *err)
{
    isp_eval_error_clear(err);
    return isp_eval_trace_run_file(fx->manifest, fx->out, err);
}

static void expect_no_report(const fixture *fx)
{
    CHECK(!test_file_exists(fx->summary));
    CHECK(!test_file_exists(fx->metrics));
    CHECK(!test_dir_exists(fx->out));
}

static void expect_report_exists(const fixture *fx)
{
    CHECK(test_file_exists(fx->summary));
    CHECK(test_file_exists(fx->metrics));
}

static long read_summary(const fixture *fx, char *buf, size_t cap)
{
    return test_read_file(fx->summary, buf, cap);
}

static long read_metrics(const fixture *fx, char *buf, size_t cap)
{
    return test_read_file(fx->metrics, buf, cap);
}

/* ------------------------------------------------------------------------- */
/* manifest_valid                                                            */
/* ------------------------------------------------------------------------- */

static void test_manifest_valid(void)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    fake_config *cfg;
    char summary[8192];
    char metrics[4096];

    fixture_init(&fx, "valid_base", BASE_MANIFEST, BASE_CSV);
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    expect_report_exists(&fx);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK(read_metrics(&fx, metrics, sizeof(metrics)) > 0);
    CHECK_CONTAINS(summary, "trace_schema: 1\n");
    CHECK_CONTAINS(summary, "module: ae_control\n");
    CHECK_CONTAINS(summary, "trace_id: case_ae_control\n");
    CHECK_CONTAINS(summary, "source: synthetic/logs\n");
    CHECK_CONTAINS(summary, "device: example-dev-0.0\n");
    CHECK_CONTAINS(summary, "scene: light_switch\n");
    CHECK_CONTAINS(summary, "provenance: synthetic_selfcheck\n");
    CHECK_CONTAINS(summary, "data_note:");
    CHECK_CONTAINS(summary, "not hardware acceptance");
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "log_format_reason: all_format_checks_passed\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "controlled_ab_reason: fake_improved\n");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK_CONTAINS(summary, "hardware_evidence_reason: synthetic_selfcheck_hardware_evidence_unverified\n");
    CHECK_CONTAINS(summary, "side_effect: clean\n");
    CHECK_CONTAINS(summary, "side_effect_note: side effect measured\n");
    CHECK_CONTAINS(summary, "reference: target_luma |");
    CHECK_CONTAINS(summary, "present=yes");
    CHECK_CONTAINS(summary, "valid=yes");
    CHECK_CONTAINS(summary, "independent=yes");
    CHECK_CONTAINS(summary, "source=synthetic/reference/target_luma");
    CHECK_CONTAINS(summary, "value=128");
    CHECK_CONTAINS(summary, "unit=code8");
    CHECK_CONTAINS(summary, "time_ms=1000");
    CHECK_CONTAINS(summary, "missing_reason=-");
    CHECK_CONTAINS(summary, "missing_fields: -\n");
    CHECK_CONTAINS(summary, "frame_reference_missing: -\n");
    CHECK_CONTAINS(summary, "metrics:\n");
    CHECK_CONTAINS(summary, "metric: ae_luma_error | AE luma error | role=target | direction=lower_is_better | "
                           "unit=code8 | a=4.5 | b=2 | delta=-2.5 | valid=true | reason=-\n");
    CHECK(strstr(summary, "verdict:") == NULL);
    CHECK(strchr(summary, '\r') == NULL);
    CHECK(strstr(metrics, "\r\n") == NULL);
    CHECK(strncmp(metrics, "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n",
                  84) == 0);
    CHECK_CONTAINS(metrics, "ae_control,ae_luma_error,AE luma error,target,lower_is_better,code8,4.5,2,-2.5,"
                            "true,\n");
    {
        char crops[1024];
        test_join_path(crops, sizeof(crops), fx.out, "crops");
        CHECK(!test_dir_exists(crops));
    }
    cfg = fake_get();
    CHECK(cfg->call_count == 1);
    CHECK(cfg->last_module == ISP_EVAL_TRACE_MODULE_AE_CONTROL);
    CHECK(cfg->snap_frame_count == 4u);
    CHECK(cfg->snap_first_frame_present);
    CHECK(cfg->snap_first_frame_index == 0u);
    CHECK(cfg->snap_first_time_valid && cfg->snap_first_time_ms == 900.0);
    CHECK(cfg->snap_first_arm == 'A');
    CHECK_STR_EQ(cfg->snap_first_source, "synthetic/logs");
    CHECK_STR_EQ(cfg->snap_first_device, "example-dev-0.0");
    CHECK_STR_EQ(cfg->snap_first_scene, "light_switch");
    CHECK_STR_EQ(cfg->snap_first_event_id, "light_on");
    CHECK_STR_EQ(cfg->snap_first_event_kind, "perturbation");
    CHECK(cfg->snap_first_event_time_valid && cfg->snap_first_event_time_ms == 1000.0);
    CHECK_STR_EQ(cfg->snap_first_missing, "");
    CHECK(cfg->snap_first_value_valid && cfg->snap_first_value == 4.5);
    CHECK(cfg->snap_event_count == 1u);
    CHECK_STR_EQ(cfg->snap_event_id, "light_on");
    CHECK_STR_EQ(cfg->snap_event_kind, "perturbation");
    CHECK_STR_EQ(cfg->snap_event_arm, "both");
    CHECK(cfg->snap_event_time_ms == 1000.0);
    CHECK(cfg->snap_reference_count == 1u);
    CHECK_STR_EQ(cfg->snap_ref_name, "target_luma");
    CHECK_STR_EQ(cfg->snap_ref_kind, "target_luma");
    CHECK_STR_EQ(cfg->snap_ref_source, "synthetic/reference/target_luma");
    CHECK(cfg->snap_ref_present == ISP_EVAL_TRACE_TRI_YES);
    CHECK(cfg->snap_ref_valid == ISP_EVAL_TRACE_TRI_YES);
    CHECK(cfg->snap_ref_independent == ISP_EVAL_TRACE_TRI_YES);
    CHECK(cfg->snap_ref_has_value && cfg->snap_ref_value == 128.0);
    CHECK(cfg->snap_ref_has_time && cfg->snap_ref_time == 1000.0);
    CHECK_STR_EQ(cfg->snap_ref_missing, "");
    CHECK(cfg->snap_value_count == 3u);
    CHECK_STR_EQ(cfg->snap_value_names[0], "ae_luma_error");
    CHECK_STR_EQ(cfg->snap_value_names[1], "ae_stats_latency_ms");
    CHECK_STR_EQ(cfg->snap_value_names[2], "ae_oscillation_count");
    CHECK_STR_EQ(cfg->snap_value_units[0], "code8");
    CHECK_STR_EQ(cfg->snap_value_units[1], "ms");
    CHECK_STR_EQ(cfg->snap_value_units[2], "count");
    CHECK_STR_EQ(cfg->snap_frames_csv, "frames.csv");
    CHECK_STR_EQ(cfg->snap_trace_id, "case_ae_control");
    CHECK_STR_EQ(cfg->snap_source, "synthetic/logs");
    CHECK_STR_EQ(cfg->snap_provenance, "synthetic_selfcheck");
    CHECK_STR_EQ(cfg->snap_time_basis, "relative_ms");
    CHECK(cfg->snap_schema == 1u);
    CHECK(cfg->snap_tolerance == 100ul);
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* device_record provenance stays explicit and never claims acceptance. */
    {
        char manifest[4096];
        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
        fixture_init(&fx, "valid_device", manifest, BASE_CSV);
        fake_positive();
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "provenance: device_record\n");
        CHECK_CONTAINS(summary, "data_note: user-supplied device/log record");
        CHECK_CONTAINS(summary, "not independent hardware acceptance");
        CHECK(strstr(summary, "synthetic self-check only") == NULL);
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
    /* custom provenance uses non-device data note. */
    {
        char manifest[4096];
        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = bench_fixture");
        fixture_init(&fx, "valid_custom_prov", manifest, BASE_CSV);
        fake_positive();
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "provenance: bench_fixture\n");
        CHECK_CONTAINS(summary, "not hardware acceptance");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* manifest_errors                                                           */
/* ------------------------------------------------------------------------- */

static void manifest_error_case(const char *sub, const char *manifest_text, const char *needle)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    fake_positive();
    fixture_init(&fx, sub, manifest_text, BASE_CSV);
    status = run_fixture(&fx, &err);
    if (status == ISP_EVAL_OK) {
        (void)fprintf(stderr, "manifest error case [%s]: unexpectedly succeeded\n", sub);
    }
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, needle);
    CHECK_CONTAINS(err.message, "line ");
    expect_no_report(&fx);
}

static void test_manifest_errors(void)
{
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    /* missing manifest file */
    fake_positive();
    test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "missing_file");
    (void)test_make_dir(fx.dir);
    set_fixture_paths(&fx);
    isp_eval_error_clear(&err);
    status = isp_eval_trace_run_file(fx.manifest, fx.out, &err);
    CHECK(status == ISP_EVAL_ERR_IO);
    CHECK_CONTAINS(err.message, "cannot open trace manifest");
    expect_no_report(&fx);

    /* malformed non-section line without '=' */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "description = parser self-test", "description parser self-test");
    manifest_error_case("malformed_line", manifest, "expected 'key = value'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "description = parser self-test", "unknown_key = x");
    manifest_error_case("unknown_key", manifest, "unknown key 'unknown_key'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "description = parser self-test",
           "description = parser self-test\ndescription = duplicate");
    manifest_error_case("duplicate_key", manifest, "duplicate key 'description'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "time_basis = relative_ms\n", "");
    manifest_error_case("missing_key", manifest, "missing required key 'time_basis'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "trace_id = case_ae_control", "trace_id = ");
    manifest_error_case("empty_required", manifest, "trace_id must not be empty");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "effective = yes\n", "effective = maybe\n");
    manifest_error_case("invalid_enum", manifest, "invalid effective");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "config_readback = ae=off", "config_readback = ");
    manifest_error_case("empty_arm_config", manifest, "config_readback must not be empty");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "module = ae_control", "module = not_a_module");
    manifest_error_case("invalid_module", manifest, "invalid module token");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "trace_schema = 1", "trace_schema = 2");
    manifest_error_case("bad_schema", manifest, "trace_schema must be 1");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "time_basis = relative_ms", "time_basis = absolute_ms");
    manifest_error_case("bad_time_basis", manifest, "time_basis must be 'relative_ms'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "sync_tolerance_ms = 100", "sync_tolerance_ms = 4294967296");
    manifest_error_case("tolerance_overflow", manifest, "sync_tolerance_ms");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "sync_tolerance_ms = 100", "sync_tolerance_ms = -1");
    manifest_error_case("tolerance_negative", manifest, "sync_tolerance_ms");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "time_ms = 1000\narm", "time_ms = NaN\narm");
    manifest_error_case("event_nan", manifest, "finite decimal");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "time_ms = 1000\narm", "time_ms = inf\narm");
    manifest_error_case("event_inf", manifest, "finite decimal");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "time_ms = 1000\narm", "time_ms = 1e309\narm");
    manifest_error_case("event_overflow", manifest, "finite decimal");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "kind = perturbation", "kind = bogus_kind");
    manifest_error_case("event_kind", manifest, "invalid event kind");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "arm = both", "arm = C");
    manifest_error_case("event_arm", manifest, "invalid arm");

    /* duplicate event section: append another section with same id before [reference...] */
    {
        char dup[4096];
        copy_base_manifest(dup, sizeof(dup));
        mutate(dup, sizeof(dup), "\n[reference.target_luma]",
               "\n[event.light_on]\nkind = perturbation\ntime_ms = 1000\narm = both\n\n[reference.target_luma]");
        manifest_error_case("dup_event", dup, "duplicate section [event.light_on]");
    }

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "present = yes", "present = maybe");
    manifest_error_case("ref_present_enum", manifest, "invalid present");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "valid = yes", "valid = maybe");
    manifest_error_case("ref_valid_enum", manifest, "invalid valid");
}

static void test_manifest_errors_more(void)
{
    char manifest[4096];

    {
        char tmp[4096];
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp), "present = yes\nvalid = yes", "present = no\nvalid = no");
        /* missing_reason remains empty line -> conditional required must error */
        fake_positive();
        {
            fixture fx;
            isp_eval_error err;
            isp_eval_status status;
            fixture_init(&fx, "ref_missing_reason_empty", tmp, BASE_CSV);
            status = run_fixture(&fx, &err);
            CHECK(status != ISP_EVAL_OK);
            CHECK_CONTAINS(err.message, "missing_reason");
            CHECK_CONTAINS(err.message, "line ");
            expect_no_report(&fx);
        }
    }
    {
        char tmp[4096];
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp), "present = yes\nvalid = yes",
               "present = no\nvalid = no\nmissing_reason = reason_text");
        mutate(tmp, sizeof(tmp), "independent = yes", "independent = no");
        mutate(tmp, sizeof(tmp), "missing_reason =\n", "");
        fake_positive();
        {
            fixture fx;
            isp_eval_error err;
            isp_eval_status status;
            fixture_init(&fx, "ref_missing_reason_ok2", tmp, BASE_CSV);
            status = run_fixture(&fx, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(test_file_exists(fx.summary));
            (void)test_remove_dir(fx.out);
            (void)test_remove_dir(fx.dir);
        }
    }
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "value = 128\nunit = code8\n", "value = 128\n");
    manifest_error_case("ref_value_without_unit", manifest, "missing required key 'unit'");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "value = 128", "value = NaN");
    manifest_error_case("ref_value_nan", manifest, "finite decimal");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "units = code8,ms,count", "units = code8,ms");
    manifest_error_case("values_count_mismatch", manifest, "does not match columns count");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "units = code8,ms,count", "units = code8,ms,count,extra");
    manifest_error_case("values_count_mismatch2", manifest, "does not match columns count");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "columns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count",
           "columns = ae_luma_error,ae_luma_error,ae_oscillation_count");
    manifest_error_case("values_duplicate", manifest, "duplicate column");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "columns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count",
           "columns = source,ae_stats_latency_ms,ae_oscillation_count");
    manifest_error_case("values_core_override", manifest, "conflicts with core CSV column");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "columns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count",
           "columns = bad-name,ae_stats_latency_ms,ae_oscillation_count");
    manifest_error_case("values_bad_name", manifest, "must match [A-Za-z_]");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "columns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count",
           "columns = ae_luma_error,");
    manifest_error_case("values_trailing_comma", manifest, "empty item");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "\n[reference.target_luma]", "\n[unknown.ref]");
    manifest_error_case("unknown_section", manifest, "unknown section [unknown.ref]");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "trace_schema = 1", "trace_schema = 1\ntrace_schema = 1");
    manifest_error_case("trace_dup_section_key", manifest, "duplicate key 'trace_schema'");

    /* duplicate [trace] section */
    {
        char tmp[4096];
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp), "\n[arm_a]", "\n[trace]\n\n[arm_a]");
        manifest_error_case("dup_trace_section", tmp, "duplicate section [trace]");
    }
    /* missing required section [arm_b] */
    {
        char tmp[4096];
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp),
               "[arm_b]\nconfig_requested = ae=on\nconfig_readback = ae=on\nconfig_applied = ae=on\n"
               "effective = yes\nreadback_ok = yes\n\n",
               "");
        manifest_error_case("missing_arm_b", tmp, "missing required section [arm_b]");
    }
    /* no event section */
    {
        char tmp[4096];
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp),
               "[event.light_on]\nkind = perturbation\ntime_ms = 1000\narm = both\ndescription = light switch\n\n",
               "");
        manifest_error_case("no_event", tmp, "at least one [event.<id>]");
    }
    /* too many events */
    {
        char tmp[8192];
        char extra[128];
        int i;
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp), "\n[reference.target_luma]",
               "\n[reference.target_luma]"); /* no-op */
        for (i = 2; i <= 17; ++i) {
            (void)snprintf(extra, sizeof(extra),
                           "\n[event.e%d]\nkind = stimulus\ntime_ms = %d\narm = both\n", i, i);
            if (!test_append(tmp, sizeof(tmp), extra)) {
                (void)fprintf(stderr, "setup append failed\n");
                exit(2);
            }
        }
        {
            fixture fx;
            isp_eval_status status;
            isp_eval_error err;
            fake_positive();
            fixture_init(&fx, "too_many_events", tmp, BASE_CSV);
            status = run_fixture(&fx, &err);
            CHECK(status != ISP_EVAL_OK);
            CHECK_CONTAINS(err.message, "too many [event.<id>]");
            expect_no_report(&fx);
        }
    }
    /* overlong manifest line */
    {
        char tmp[8192];
        size_t i;
        copy_base_manifest(tmp, sizeof(tmp));
        mutate(tmp, sizeof(tmp), "description = parser self-test", "description = ");
        if (!test_append(tmp, sizeof(tmp), "")) {
            exit(2);
        }
        /* replace description line with a 3000-byte comment line */
        {
            char big[4096];
            size_t used = 0;
            big[used++] = '#';
            for (i = 0; i < 3000u; ++i) {
                big[used++] = 'x';
            }
            big[used++] = '\n';
            big[used] = '\0';
            copy_base_manifest(tmp, sizeof(tmp));
            mutate(tmp, sizeof(tmp), "description = parser self-test\n", big);
            {
                fixture fx;
                isp_eval_status status;
                isp_eval_error err;
                fake_positive();
                fixture_init(&fx, "overlong_manifest_line", tmp, BASE_CSV);
                status = run_fixture(&fx, &err);
                CHECK(status != ISP_EVAL_OK);
                CHECK_CONTAINS(err.message, "line ");
                CHECK_CONTAINS(err.message, "maximum length");
                expect_no_report(&fx);
            }
        }
    }
    /* invalid UTF-8 / NUL in manifest */
    {
        char tmp[4096];
        const char nul_text[] = "[trace]\n\0bad\n";
        copy_base_manifest(tmp, sizeof(tmp));
        {
            fixture fx;
            isp_eval_status status;
            isp_eval_error err;
            fake_positive();
            test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "nul_manifest");
            (void)test_make_dir(fx.dir);
            set_fixture_paths(&fx);
            CHECK(test_write_bytes(fx.manifest, nul_text, sizeof(nul_text) - 1u) == 0);
            status = run_fixture(&fx, &err);
            CHECK(status != ISP_EVAL_OK);
            CHECK_CONTAINS(err.message, "line ");
            expect_no_report(&fx);
        }
        {
            fixture fx;
            isp_eval_status status;
            isp_eval_error err;
            static const unsigned char bad_utf8[] = {'[', 't', 'r', 'a', 'c', 'e', ']', '\n', 'x', '=', 0xC0,
                                                     0x80, '\n'};
            fake_positive();
            test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "bad_utf8_manifest");
            (void)test_make_dir(fx.dir);
            set_fixture_paths(&fx);
            CHECK(test_write_bytes(fx.manifest, bad_utf8, sizeof(bad_utf8)) == 0);
            status = run_fixture(&fx, &err);
            CHECK(status != ISP_EVAL_OK);
            CHECK_CONTAINS(err.message, "line 2");
            expect_no_report(&fx);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* manifest_paths: safe relative frames_csv + cross-cwd resolution           */
/* ------------------------------------------------------------------------- */

static void path_error_case(const char *sub, const char *frames_value, const char *needle)
{
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    copy_base_manifest(manifest, sizeof(manifest));
    {
        char line[1024];
        (void)snprintf(line, sizeof(line), "frames_csv = %s", frames_value);
        mutate(manifest, sizeof(manifest), "frames_csv = frames.csv", line);
    }
    fake_positive();
    fixture_init(&fx, sub, manifest, BASE_CSV);
    status = run_fixture(&fx, &err);
    if (status == ISP_EVAL_OK) {
        (void)fprintf(stderr, "path error case [%s] unexpectedly succeeded\n", sub);
    }
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, "frames_csv");
    CHECK_CONTAINS(err.message, needle);
    expect_no_report(&fx);
}

static void test_manifest_paths(void)
{
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char saved_cwd[1024];
    char elsewhere[1024];

    path_error_case("path_abs_unix", "/tmp/frames.csv", "relative path");
    path_error_case("path_abs_win", "C:/frames.csv", "drive prefix");
    path_error_case("path_abs_unc", "\\\\server\\share\\frames.csv", "relative path");
    path_error_case("path_dotdot", "../frames.csv", "'.' or '..'");
    path_error_case("path_dotdot_inner", "data/../frames.csv", "'.' or '..'");
    path_error_case("path_dot", "./frames.csv", "'.' or '..'");
    path_error_case("path_backslash", "data\\frames.csv", "unsafe character");
    path_error_case("path_double_slash", "data//frames.csv", "empty path components");
    path_error_case("path_trailing_slash", "data/", "empty path components");
    path_error_case("path_colon", "data/a:b.csv", "unsafe character");
    path_error_case("path_empty", "", "must not be empty");
    path_error_case("path_trailing_dot", "data/frames.", "must not end with '.' or space");

    /* nested safe relative path resolves relative to manifest directory */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "frames_csv = frames.csv", "frames_csv = data/frames.csv");
    fixture_init(&fx, "nested", manifest, NULL);
    {
        char data_dir[1024];
        char data_frames[1024];
        test_join_path(data_dir, sizeof(data_dir), fx.dir, "data");
        CHECK(test_make_dir(data_dir) == 0);
        test_join_path(data_frames, sizeof(data_frames), data_dir, "frames.csv");
        CHECK(test_write_text(data_frames, BASE_CSV) == 0);
    }
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    expect_report_exists(&fx);
    CHECK_STR_EQ(fake_get()->snap_frames_csv, "data/frames.csv");
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* cross working directory: relative manifest path and relative out dir */
    {
        fixture cwdfx;
        char docs_dir[1024];
        char data_dir[1024];
        char data_frames[1024];
        char manifest_arg[1024];
        char out_arg[1024];
        char summary_buf[4096];

        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "frames_csv = frames.csv", "frames_csv = data/frames.csv");
        test_join_path(cwdfx.dir, sizeof(cwdfx.dir), g_topic_root, "cwd_case");
        CHECK(test_make_dir(cwdfx.dir) == 0);
        test_join_path(docs_dir, sizeof(docs_dir), cwdfx.dir, "docs");
        CHECK(test_make_dir(docs_dir) == 0);
        test_join_path(data_dir, sizeof(data_dir), docs_dir, "data");
        CHECK(test_make_dir(data_dir) == 0);
        test_join_path(data_frames, sizeof(data_frames), data_dir, "frames.csv");
        CHECK(test_write_text(data_frames, BASE_CSV) == 0);
        {
            char manifest_path[1024];
            test_join_path(manifest_path, sizeof(manifest_path), docs_dir, "manifest.ini");
            CHECK(test_write_text(manifest_path, manifest) == 0);
        }
        test_join_path(elsewhere, sizeof(elsewhere), g_topic_root, "cwd_elsewhere");
        CHECK(test_make_dir(elsewhere) == 0);
        CHECK(test_getcwd(saved_cwd, sizeof(saved_cwd)));
        CHECK(test_chdir(elsewhere));
        test_join_path(manifest_arg, sizeof(manifest_arg), "..", "cwd_case/docs/manifest.ini");
        test_join_path(out_arg, sizeof(out_arg), "..", "cwd_case/reports/from_elsewhere");
        {
            char reports_dir[1024];
            test_join_path(reports_dir, sizeof(reports_dir), cwdfx.dir, "reports");
            CHECK(test_make_dir(reports_dir) == 0);
        }
        fake_positive();
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(manifest_arg, out_arg, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(test_chdir(saved_cwd));
        set_fixture_paths(&cwdfx);
        test_join_path(cwdfx.out, sizeof(cwdfx.out), cwdfx.dir, "reports/from_elsewhere");
        test_join_path(cwdfx.summary, sizeof(cwdfx.summary), cwdfx.out, "summary.txt");
        test_join_path(cwdfx.metrics, sizeof(cwdfx.metrics), cwdfx.out, "metrics.csv");
        CHECK(test_file_exists(cwdfx.summary));
        CHECK(test_file_exists(cwdfx.metrics));
        if (read_summary(&cwdfx, summary_buf, sizeof(summary_buf)) > 0) {
            CHECK_CONTAINS(summary_buf, "log_format: valid\n");
        }
        CHECK(fake_get()->call_count == 1);
        CHECK_STR_EQ(fake_get()->snap_frames_csv, "data/frames.csv");
        (void)test_remove_dir(cwdfx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* csv_errors                                                                */
/* ------------------------------------------------------------------------- */

static void csv_error_case(const char *sub, const char *manifest_custom, const char *csv_text,
                           const char *needle)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    fake_positive();
    fixture_init(&fx, sub, manifest_custom != NULL ? manifest_custom : BASE_MANIFEST, csv_text);
    status = run_fixture(&fx, &err);
    if (status == ISP_EVAL_OK) {
        (void)fprintf(stderr, "csv error case [%s] unexpectedly succeeded\n", sub);
    }
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, needle);
    CHECK_CONTAINS(err.message, "line ");
    expect_no_report(&fx);
}

static void test_csv_errors(void)
{
    char csv[8192];
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    /* missing CSV file */
    fake_positive();
    fixture_init(&fx, "csv_missing", BASE_MANIFEST, NULL);
    status = run_fixture(&fx, &err);
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, "cannot open trace frames CSV");
    expect_no_report(&fx);

    /* missing header: empty file */
    csv_error_case("csv_empty", NULL, "", "missing CSV header");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "time_ms", "time");
    csv_error_case("csv_header_wrong", NULL, csv, "CSV header mismatch");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "trace_schema,frame_index", "frame_index,trace_schema");
    csv_error_case("csv_header_order", NULL, csv, "CSV header mismatch");

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest),
           "\n[values]\ncolumns = ae_luma_error,ae_stats_latency_ms,ae_oscillation_count\nunits = code8,ms,count\n",
           "");
    copy_base_csv(csv, sizeof(csv));
    csv_error_case("csv_header_extra_no_values", manifest, csv, "CSV header mismatch");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,900,A,extra,");
    csv_error_case("csv_too_many_columns", NULL, csv, "columns, expected");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,synthetic/logs,", "1,0,900,A,");
    csv_error_case("csv_too_few_columns", NULL, csv, "columns, expected");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "2,0,900,A,");
    csv_error_case("csv_schema_row", NULL, csv, "trace_schema");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,-1,900,A,");
    csv_error_case("csv_index_negative", NULL, csv, "frame_index");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,18446744073709551616,900,A,");
    csv_error_case("csv_index_overflow", NULL, csv, "frame_index");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,abc,900,A,");
    csv_error_case("csv_index_text", NULL, csv, "frame_index");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,NaN,A,");
    csv_error_case("csv_time_nan", NULL, csv, "time_ms");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,inf,A,");
    csv_error_case("csv_time_inf", NULL, csv, "time_ms");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,1e309,A,");
    csv_error_case("csv_time_overflow", NULL, csv, "time_ms");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,0x1p2,A,");
    csv_error_case("csv_time_hex", NULL, csv, "time_ms");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,900,C,");
    csv_error_case("csv_arm_invalid", NULL, csv, "arm");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,900,, ");
    csv_error_case("csv_arm_empty", NULL, csv, "arm");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), ",yes,yes,yes,light_on,", ",maybe,yes,yes,light_on,");
    csv_error_case("csv_effective_invalid", NULL, csv, "effective");

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "perturbation,1000,no,", "perturbation,NaN,no,");
    csv_error_case("csv_event_time_nan", NULL, csv, "event_time_ms");

    copy_base_csv(csv, sizeof(csv));
    {
        /* blank line between rows */
        char blank[8192];
        (void)snprintf(blank, sizeof(blank), "%s", csv);
        mutate(blank, sizeof(blank), "1,0,900,B,", "\n1,0,900,B,");
        csv_error_case("csv_blank_row", NULL, blank, "empty CSV row");
    }

    /* overlong CSV line (> 16384 bytes) */
    {
        char line[20000];
        char big[24000];
        size_t used = 0;
        size_t i;
        copy_base_csv(csv, sizeof(csv));
        /* put a very long line on row 1 (> 16384 bytes) */
        {
            char *field = strstr(csv, ",,4.5,120,0");
            if (field != NULL) {
                size_t prefix = (size_t)(field - csv) + 2u;
                used = 0;
                memcpy(big, csv, prefix);
                used = prefix;
                for (i = 0; i < 17000u; ++i) {
                    line[i] = 'x';
                }
                line[17000] = '\n';
                memcpy(big + used, line, 17001);
                used += 17001;
                (void)snprintf(big + used, sizeof(big) - used, "1,1,1100,A,synthetic/logs,example-dev-0.0,"
                                                                "light_switch,ae=off,ae=off,ae=off,yes,yes,yes,"
                                                                "light_on,perturbation,1000,yes,yes,yes,yes,,,6.0,"
                                                                "118,0\n");
                csv_error_case("csv_overlong_line", NULL, big, "maximum length");
            }
        }
    }

    /* invalid UTF-8 in CSV */
    {
        static const unsigned char bad[] = "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,"
                                           "config_readback,config_applied,effective,readback_ok,stable,event_id,"
                                           "event_kind,event_time_ms,perturbation,reference_present,reference_valid,"
                                           "reference_independent,reference_missing,missing_fields,ae_luma_error,"
                                           "ae_stats_latency_ms,ae_oscillation_count\n"
                                           "1,0,900,A,syn\xC0\x80,example-dev-0.0,light_switch,ae=off,ae=off,"
                                           "ae=off,yes,yes,yes,light_on,perturbation,1000,no,yes,yes,yes,,,4.5,120,0\n";
        fake_positive();
        fixture_init(&fx, "csv_bad_utf8", BASE_MANIFEST, NULL);
        CHECK(test_write_bytes(fx.frames, bad, sizeof(bad) - 1u) == 0);
        status = run_fixture(&fx, &err);
        CHECK(status != ISP_EVAL_OK);
        CHECK_CONTAINS(err.message, "line 2");
        expect_no_report(&fx);
    }

    /* frames_csv points to a directory */
    {
        char frames_dir[1024];
        fake_positive();
        fixture_init(&fx, "csv_is_dir", BASE_MANIFEST, NULL);
        frames_dir[0] = '\0';
        test_join_path(frames_dir, sizeof(frames_dir), fx.dir, "frames.csv");
        CHECK(test_make_dir(frames_dir) == 0);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "cannot open trace frames CSV");
        CHECK_CONTAINS(err.message, "is a directory");
        CHECK(test_dir_exists(frames_dir));
        expect_no_report(&fx);
    }
}

/* ------------------------------------------------------------------------- */
/* csv_semantics: parseable semantic log-format violations -> report          */
/* ------------------------------------------------------------------------- */

static void semantic_report_case(const char *sub, const char *manifest_text, const char *csv_text,
                                 const char *log_field, const char *log_value, const char *reason_needle,
                                 int expect_evaluator_called)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];

    fake_positive();
    fixture_init(&fx, sub, manifest_text, csv_text);
    status = run_fixture(&fx, &err);
    if (status != ISP_EVAL_OK) {
        (void)fprintf(stderr, "semantic case [%s] failed: %s\n", sub, err.message);
    }
    CHECK(status == ISP_EVAL_OK);
    expect_report_exists(&fx);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, log_field);
    if (strstr(summary, log_value) == NULL) {
        (void)fprintf(stderr, "semantic case [%s] missing log_value [%s]\n", sub, log_value);
    }
    CHECK_CONTAINS(summary, log_value);
    CHECK_CONTAINS(summary, reason_needle);
    CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK(fake_get()->call_count == expect_evaluator_called);
}

static void test_csv_semantics(void)
{
    char csv[8192];
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,synthetic/logs,", "1,0,900,A,other/logs,");
    semantic_report_case("sem_source_mismatch", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "source", 0);

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,synthetic/logs,example-dev-0.0,light_switch,",
           "1,0,900,A,synthetic/logs,other-dev,light_switch,");
    semantic_report_case("sem_device_mismatch", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "device", 0);

    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,synthetic/logs,example-dev-0.0,light_switch,",
           "1,0,900,A,synthetic/logs,example-dev-0.0,,");
    semantic_report_case("sem_scene_empty", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "scene", 0);

    /* duplicate (arm, frame_index) */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,1,1100,A,", "1,0,1100,A,");
    semantic_report_case("sem_duplicate_frame", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 4:", "duplicate (arm, frame_index)", 0);

    /* out-of-order timestamps for arm A */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,1,1100,A,", "1,1,800,A,");
    semantic_report_case("sem_time_order", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 4:", "time_ms", 0);

    /* missing time_ms -> log_format unverified (report still written) */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "1,0,900,A,", "1,0,,A,");
    {
        fake_positive();
        fixture_init(&fx, "sem_time_missing", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        expect_report_exists(&fx);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: unverified\n");
        CHECK_CONTAINS(summary, "log_format_reason: line 2:");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK(fake_get()->call_count == 0);
    }

    /* unknown event id */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_on,perturbation,1000,no,", "no_such_event,perturbation,1000,no,");
    semantic_report_case("sem_unknown_event", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "unknown event_id", 0);

    /* event kind mismatch */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_on,perturbation,1000,no,", "light_on,stimulus,1000,no,");
    semantic_report_case("sem_event_kind_mismatch", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "event_kind", 0);

    /* event time mismatch */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_on,perturbation,1000,no,", "light_on,perturbation,1001,no,");
    semantic_report_case("sem_event_time_mismatch", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "event_time_ms does not match", 0);

    /* event fields without event_id */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), ",light_on,perturbation,1000,no,", ",,perturbation,1000,no,");
    semantic_report_case("sem_event_fields_no_id", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "without 'event_id'", 0);

    /* row config conflicts with manifest arm metadata */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_switch,ae=on,ae=on,ae=on,", "light_switch,ae=on,ae=on,ae=off,");
    semantic_report_case("sem_config_conflict", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 3:", "config_applied", 0);

    /* reference declaration conflict in manifest -> report log_format invalid */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "present = yes\nvalid = yes", "present = no\nvalid = yes");
    mutate(manifest, sizeof(manifest), "missing_reason =\n", "missing_reason = unavailable\n");
    semantic_report_case("sem_ref_decl_conflict", manifest, BASE_CSV, "log_format: invalid\n",
                         "log_format_reason: line ", "reference.target_luma", 0);

    /* frame reference state conflict present=no + valid=yes */
    copy_base_csv(csv, sizeof(csv));
    /* first row reference flags: perturbation=no, present=yes valid=yes independent=yes */
    mutate(csv, sizeof(csv), ",no,yes,yes,yes,,,4.5,120,0", ",no,no,yes,yes,,,4.5,120,0");
    semantic_report_case("sem_frame_ref_conflict", BASE_MANIFEST, csv, "log_format: invalid\n",
                         "log_format_reason: line 2:", "reference state conflict", 0);

    /* config refinement ("more detail") is allowed and keeps conclusions */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_switch,ae=on,ae=on,ae=on,",
           "light_switch,ae=on;ev=+1,ae=on,ae=on;ev=+1,");
    mutate(csv, sizeof(csv), "light_switch,ae=on,ae=on,ae=on,",
           "light_switch,ae=on;ev=+1,ae=on,ae=on;ev=+1,");
    {
        fake_positive();
        fixture_init(&fx, "config_refinement", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
        CHECK(fake_get()->call_count == 1);
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* empty event_id/kind/time_ms on all rows is legal; alignment still uses event-relative time */
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "light_on,perturbation,1000,", ",,,");
    {
        fake_positive();
        fixture_init(&fx, "event_fields_optional", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        CHECK_STR_EQ(fake_get()->snap_first_event_id, "");
        CHECK_STR_EQ(fake_get()->snap_first_event_kind, "");
        CHECK(!fake_get()->snap_first_event_time_valid);
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* no frame rows after header -> parseable semantic violation report */
    {
        const char *header_only =
            "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
            "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
            "reference_present,reference_valid,reference_independent,reference_missing,missing_fields,"
            "ae_luma_error,ae_stats_latency_ms,ae_oscillation_count\n";
        fake_positive();
        fixture_init(&fx, "no_frame_rows", BASE_MANIFEST, header_only);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: invalid\n");
        CHECK_CONTAINS(summary, "no_frame_rows");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* missing_alignment: legal missing values, event alignment, stable red line  */
/* ------------------------------------------------------------------------- */

static void test_missing_alignment(void)
{
    char csv[8192];
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];

    /* empty observation cell -> missing_fields; log_format remains valid */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), ",,4.5,120,0", ",,,120,0");
    {
        copy_device_manifest(manifest, sizeof(manifest));
        fake_positive();
        fixture_init(&fx, "missing_obs_empty", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "critical_values_missing");
        CHECK_CONTAINS(summary, "ae_luma_error");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        CHECK_CONTAINS(summary, "missing_fields: ae_luma_error\n");
        CHECK(fake_get()->call_count == 1);
        CHECK(!fake_get()->snap_first_value_valid);
        CHECK_CONTAINS(fake_get()->snap_first_missing, "ae_luma_error");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* invalid observation cell including NaN/inf is treated as missing, not parse error */
    {
        static const char *bad_values[] = {"NaN", "inf", "abc", "0x1p2"};
        size_t i;
        for (i = 0; i < sizeof(bad_values) / sizeof(bad_values[0]); ++i) {
            char sub[64];
            copy_base_csv(csv, sizeof(csv));
            {
                char repl[64];
                char *pos = strstr(csv, ",,4.5,120,0");
                (void)snprintf(sub, sizeof(sub), "missing_obs_invalid_%lu", (unsigned long)i);
                if (pos == NULL) {
                    continue;
                }
                (void)snprintf(repl, sizeof(repl), ",,%s,120,0", bad_values[i]);
                mutate(csv, sizeof(csv), ",,4.5,120,0", repl);
            }
            fake_positive();
            fixture_init(&fx, sub, BASE_MANIFEST, csv);
            status = run_fixture(&fx, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
            CHECK_CONTAINS(summary, "log_format: valid\n");
            CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
            CHECK_CONTAINS(summary, "ae_luma_error");
            CHECK_CONTAINS(summary, "missing_fields: ae_luma_error");
            (void)test_remove_dir(fx.out);
            (void)test_remove_dir(fx.dir);
        }
    }

    /* empty config_applied row cell -> legal missing evidence, not parse error */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "light_switch,ae=off,ae=off,ae=off,yes",
           "light_switch,ae=off,ae=off,,yes");
    {
        fake_positive();
        fixture_init(&fx, "missing_config_applied", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "config_applied");
        CHECK_CONTAINS(summary, "missing_fields: config_applied");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* manifest readback_ok unknown -> missing execution evidence unverified */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "config_applied = ae=off\neffective = yes\nreadback_ok = yes",
           "config_applied = ae=off\neffective = yes\nreadback_ok = unknown");
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    {
        fake_positive();
        fixture_init(&fx, "missing_manifest_readback", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "missing_readback_ok");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* empty effective/readback_ok cells -> unknown + missing_fields */
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), "ae=off,yes,yes,yes,light_on,", "ae=off,,yes,yes,light_on,");
    {
        fake_positive();
        fixture_init(&fx, "missing_effective", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "effective");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* missing reference: controlled_ab unverified, hardware independent confirmed */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "present = yes\nvalid = yes\nindependent = yes\nsource = synthetic/reference/target_luma",
           "present = no\nvalid = no\nindependent = no\nsource = synthetic/reference/target_luma");
    mutate(manifest, sizeof(manifest), "missing_reason =\n", "missing_reason = target_luma_not_captured\n");
    copy_base_csv(csv, sizeof(csv));
    mutate(csv, sizeof(csv), ",no,yes,yes,yes,,,4.5,120,0", ",no,no,no,no,target_luma_not_captured,,4.5,120,0");
    mutate(csv, sizeof(csv), ",no,yes,yes,yes,,,5.0,115,0", ",no,no,no,no,target_luma_not_captured,,5.0,115,0");
    mutate(csv, sizeof(csv), ",yes,yes,yes,yes,,,6.0,118,0", ",yes,no,no,no,target_luma_not_captured,,6.0,118,0");
    mutate(csv, sizeof(csv), ",yes,yes,yes,yes,,,2.0,110,0", ",yes,no,no,no,target_luma_not_captured,,2.0,110,0");
    {
        fake_positive();
        fixture_init(&fx, "missing_reference", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "reference_unavailable");
        CHECK_CONTAINS(summary, "target_luma_not_captured");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        CHECK_CONTAINS(summary, "present=no");
        CHECK_CONTAINS(summary, "valid=no");
        CHECK_CONTAINS(summary, "independent=no");
        CHECK_CONTAINS(summary, "missing_reason=target_luma_not_captured");
        CHECK_CONTAINS(summary, "frame_reference_missing: target_luma_not_captured");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* non-empty missing_reason with present/valid/independent yes keeps log_format valid
       but preserves reason and forces controlled_ab unverified */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "missing_reason =\n", "missing_reason = partial_capture_doubt\n");
    {
        fake_positive();
        fixture_init(&fx, "missing_reason_nonempty", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "partial_capture_doubt");
        CHECK_CONTAINS(summary, "missing_reason=partial_capture_doubt");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* independent=no -> controlled_ab unverified */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "independent = yes", "independent = no");
    {
        fake_positive();
        fixture_init(&fx, "not_independent", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "reference_not_independent");
        CHECK_CONTAINS(summary, "independent=no");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* no reference section at all -> required reference missing */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest),
           "\n[reference.target_luma]\nkind = target_luma\npresent = yes\nvalid = yes\nindependent = yes\n"
           "source = synthetic/reference/target_luma\nvalue = 128\nunit = code8\ntime_ms = 1000\nmissing_reason =\n",
           "");
    {
        fake_positive();
        fixture_init(&fx, "no_reference_section", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "missing_reference:target_luma");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* frame reference fields empty -> missing_fields recorded, controlled/hardware unverified */
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), ",yes,yes,yes,,,", ",,,,,,");
    {
        copy_device_manifest(manifest, sizeof(manifest));
        fake_positive();
        fixture_init(&fx, "frame_ref_empty", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "reference_present");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* event-relative time alignment fails while log_format stays valid */
    {
        /* change manifest event time to 5000 and all CSV event_time_ms to 5000,
           while frame time_ms stays 900/1100 -> valid format, misaligned window */
        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "time_ms = 1000\narm", "time_ms = 5000\narm");
        {
            char aligned_csv[8192];
            copy_base_csv(aligned_csv, sizeof(aligned_csv));
            mutate_all(aligned_csv, sizeof(aligned_csv), "light_on,perturbation,1000,",
                       "light_on,perturbation,5000,");
            fake_positive();
            fixture_init(&fx, "alignment_out_of_window", manifest, aligned_csv);
            status = run_fixture(&fx, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
            CHECK_CONTAINS(summary, "log_format: valid\n");
            CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
            CHECK_CONTAINS(summary, "alignment_unverified");
            CHECK_CONTAINS(summary, "event_time_out_of_tolerance");
            CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
            (void)test_remove_dir(fx.out);
            (void)test_remove_dir(fx.dir);
        }
    }

    /* frame-number coincidence does not prove synchronization: times far from event */
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), ",0,900,", ",0,500,");
    mutate_all(csv, sizeof(csv), ",1,1100,", ",1,500,");
    {
        fake_positive();
        fixture_init(&fx, "frame_number_coincidence", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "alignment_unverified");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* module-documented phase window (A09 near/far): a frame after the earlier
       event but before the next phase event is event-relative-time aligned. */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "[event.light_on]", "[event.near_target]");
    mutate(manifest, sizeof(manifest), "\n[reference.target_luma]",
           "\n[event.far_target]\nkind = perturbation\ntime_ms = 1500\narm = both\n\n[reference.target_luma]");
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "light_on,perturbation,1000,", "near_target,perturbation,1000,");
    mutate(csv, sizeof(csv), "1,1,1100,B,", "1,1,1460,B,");
    {
        fake_positive();
        fixture_init(&fx, "phase_window_aligned", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        CHECK(strstr(summary, "alignment_unverified") == NULL);
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
    /* frame at the next phase event's timestamp still referencing the earlier
       event is outside [event, next_event) and must remain unverified. */
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "light_on,perturbation,1000,", "near_target,perturbation,1000,");
    mutate(csv, sizeof(csv), "1,1,1100,B,", "1,1,1500,B,");
    {
        fake_positive();
        fixture_init(&fx, "phase_window_boundary", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "alignment_unverified");
        CHECK_CONTAINS(summary, "event_time_out_of_tolerance");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* stable=yes self-proof cannot rescue missing reference / missing values */
    {
        char manifest2[4096];
        copy_base_manifest(manifest2, sizeof(manifest2));
        mutate(manifest2, sizeof(manifest2), "present = yes", "present = no");
        mutate(manifest2, sizeof(manifest2), "valid = yes", "valid = no");
        mutate(manifest2, sizeof(manifest2), "independent = yes", "independent = no");
        mutate(manifest2, sizeof(manifest2), "missing_reason =\n", "missing_reason = unavailable\n");
        copy_base_csv(csv, sizeof(csv));
        mutate(csv, sizeof(csv), ",no,yes,yes,yes,,,4.5,120,0", ",no,no,no,no,unavailable,,4.5,120,0");
        mutate(csv, sizeof(csv), ",no,yes,yes,yes,,,5.0,115,0", ",no,no,no,no,unavailable,,5.0,115,0");
        mutate(csv, sizeof(csv), ",yes,yes,yes,yes,,,6.0,118,0", ",yes,no,no,no,unavailable,,6.0,118,0");
        mutate(csv, sizeof(csv), ",yes,yes,yes,yes,,,2.0,110,0", ",yes,no,no,no,unavailable,,2.0,110,0");
        fake_positive();
        fixture_init(&fx, "stable_self_proof", manifest2, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* side_effect unmeasured blocks controlled_ab but not independent hardware */
    {
        copy_device_manifest(manifest, sizeof(manifest));
        fake_positive();
        fake_get()->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
        fake_get()->side_effect_note[0] = '\0';
        fixture_init(&fx, "side_effect_unmeasured", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "side_effect_not_measured");
        CHECK_CONTAINS(summary, "side_effect: unmeasured\n");
        CHECK_CONTAINS(summary, "side_effect_note: not_measured\n");
        CHECK_CONTAINS(summary, "hardware_evidence: confirmed\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* hardware_audit                                                            */
/* ------------------------------------------------------------------------- */

static void test_hardware_audit(void)
{
    char csv[8192];
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];

    /* explicit readback_ok=no -> not_confirmed */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "config_applied = ae=on\neffective = yes\nreadback_ok = yes",
           "config_applied = ae=on\neffective = yes\nreadback_ok = no");
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "ae=on,ae=on,ae=on,yes,yes,yes,light_on,",
               "ae=on,ae=on,ae=on,yes,no,yes,light_on,");
    {
        fake_positive();
        fixture_init(&fx, "hw_readback_no", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: not_confirmed\n");
        CHECK_CONTAINS(summary, "readback_ok=no");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* explicit effective=no on arm A -> not_confirmed */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "config_applied = ae=off\neffective = yes",
           "config_applied = ae=off\neffective = no");
    {
        fake_positive();
        fixture_init(&fx, "hw_effective_no", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: not_confirmed\n");
        CHECK_CONTAINS(summary, "effective=no");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* readback vs applied contradiction -> contradicted, even if evaluator says confirmed */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "config_readback = ae=on\nconfig_applied = ae=on",
           "config_readback = ae=on\nconfig_applied = ae=off");
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "light_switch,ae=on,ae=on,ae=on,yes,yes,yes,",
               "light_switch,ae=on,ae=on,ae=off,yes,yes,yes,");
    {
        fake_positive();
        fixture_init(&fx, "hw_contradiction", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence: contradicted\n");
        CHECK_CONTAINS(summary, "config_applied");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* effective=yes contradicts readback_ok=no */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "provenance = synthetic_selfcheck", "provenance = device_record");
    mutate(manifest, sizeof(manifest), "config_applied = ae=on\neffective = yes\nreadback_ok = yes",
           "config_applied = ae=off\neffective = yes\nreadback_ok = no");
    copy_base_csv(csv, sizeof(csv));
    mutate_all(csv, sizeof(csv), "ae=on,ae=on,ae=on,yes,yes,yes,light_on,",
               "ae=on,ae=on,ae=off,yes,no,yes,light_on,");
    {
        /* This matches the first case's not_confirmed plus contradiction: contradiction must win. */
        fake_positive();
        fixture_init(&fx, "hw_contradiction_eff_rb", manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "hardware_evidence: contradicted\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* evaluator UNVERIFIED is never upgraded even when audit confirms */
    {
        copy_device_manifest(manifest, sizeof(manifest));
        fake_positive();
        fake_get()->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
        fake_get()->hardware_reason[0] = '\0';
        fixture_init(&fx, "hw_no_upgrade", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence_reason: unverified\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* evaluator CONTRADICTED is preserved */
    {
        copy_device_manifest(manifest, sizeof(manifest));
        fake_positive();
        fake_get()->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        (void)snprintf(fake_get()->hardware_reason, sizeof(fake_get()->hardware_reason),
                       "module_specific_contradiction");
        fixture_init(&fx, "hw_module_contradicted", manifest, BASE_CSV);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "hardware_evidence: contradicted\n");
        CHECK_CONTAINS(summary, "module_specific_contradiction");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* non-finite metric value is sanitized to invalid; no NaN written */
    {
        double nan_value;
        copy_base_csv(csv, sizeof(csv));
        (void)snprintf(csv, sizeof(csv), "%s", BASE_CSV);
        nan_value = strtod("nan", NULL);
        fake_positive();
        fake_get()->metrics[0].valid = true;
        fake_get()->metrics[0].a_value = nan_value;
        fixture_init(&fx, "metric_nan", BASE_MANIFEST, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "valid=false");
        CHECK_CONTAINS(summary, "non_finite_value");
        {
            char metrics[2048];
            CHECK(read_metrics(&fx, metrics, sizeof(metrics)) > 0);
            CHECK_CONTAINS(metrics, "ae_control,ae_luma_error,AE luma error,target,lower_is_better,code8,,,,"
                                    "false,non_finite_value\n");
            CHECK(strstr(metrics, "nan") == NULL);
        }
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* synthetic_selfcheck must never yield confirmed/contradicted/not_confirmed
       hardware_evidence; the runner forces unverified even over an evaluator claim
       or an audit contradiction, while controlled_ab is judged separately. */
    {
        fixture_init(&fx, "hw_synthetic_confirmed", BASE_MANIFEST, BASE_CSV);
        fake_positive();
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "hardware_evidence_reason: synthetic_selfcheck_hardware_evidence_unverified\n");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
    {
        fixture_init(&fx, "hw_synthetic_contradicted_claim", BASE_MANIFEST, BASE_CSV);
        fake_positive();
        fake_get()->hardware_evidence = ISP_EVAL_TRACE_HW_CONTRADICTED;
        (void)snprintf(fake_get()->hardware_reason, sizeof(fake_get()->hardware_reason), "fake_contradiction");
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
        CHECK(strstr(summary, "hardware_evidence: contradicted") == NULL);
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
    {
        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "config_readback = ae=on\nconfig_applied = ae=on",
               "config_readback = ae=on\nconfig_applied = ae=off");
        copy_base_csv(csv, sizeof(csv));
        mutate_all(csv, sizeof(csv), "light_switch,ae=on,ae=on,ae=on,yes,yes,yes,",
                   "light_switch,ae=on,ae=on,ae=off,yes,yes,yes,");
        fixture_init(&fx, "hw_synthetic_audit_contradiction", manifest, csv);
        fake_positive();
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "log_format: valid\n");
        CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
        CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* report_format: escaping, three conclusions, deterministic LF/no BOM        */
/* ------------------------------------------------------------------------- */

static void test_report_format(void)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    fake_config *cfg;
    char summary[8192];
    char metrics[4096];
    static const char *const expected_metrics =
        "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
        "ae_control,ae_luma_error,\"AE, \"\"luma\"\"\r\nnext\",target,lower_is_better,\"code,8\",4.5,2,-2.5,true,\n"
        "ae_control,second_metric,side_effect_label,side_effect,none,count,,,,false,\"because, \"\"quoted\"\"\r\nline\"\n";

    fake_positive();
    cfg = fake_get();
    (void)snprintf(cfg->metrics[0].label, sizeof(cfg->metrics[0].label), "AE, \"luma\"\r\nnext");
    (void)snprintf(cfg->metrics[0].unit, sizeof(cfg->metrics[0].unit), "code,8");
    cfg->metric_count = 2u;
    (void)snprintf(cfg->metrics[1].id, sizeof(cfg->metrics[1].id), "second_metric");
    (void)snprintf(cfg->metrics[1].label, sizeof(cfg->metrics[1].label), "side_effect_label");
    (void)snprintf(cfg->metrics[1].unit, sizeof(cfg->metrics[1].unit), "count");
    cfg->metrics[1].role = ISP_EVAL_METRIC_ROLE_SIDE_EFFECT;
    cfg->metrics[1].direction = ISP_EVAL_DIR_NONE;
    cfg->metrics[1].valid = false;
    (void)snprintf(cfg->metrics[1].invalid_reason, sizeof(cfg->metrics[1].invalid_reason),
                   "because, \"quoted\"\r\nline");
    fixture_init(&fx, "format_escape", BASE_MANIFEST, BASE_CSV);
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    expect_report_exists(&fx);
    CHECK(read_metrics(&fx, metrics, sizeof(metrics)) > 0);
    CHECK_STR_EQ(metrics, expected_metrics);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK(strchr(summary, '\r') == NULL);
    CHECK_CONTAINS(summary, "metric: ae_luma_error | AE, \"luma\"  next |");
    CHECK_CONTAINS(summary, "metric: second_metric | side_effect_label | role=side_effect | direction=none | "
                            "unit=count | a=n/a | b=n/a | delta=n/a | valid=false | reason=because, \"quoted\"  line\n");
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
    CHECK(strstr(summary, "verdict:") == NULL);
    CHECK(strstr(summary, "hardware acceptance: yes") == NULL);
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);
}

/* ------------------------------------------------------------------------- */
/* output_guards: dir creation, failure cleanup, refuse input overwrite       */
/* ------------------------------------------------------------------------- */

static void test_output_guards(void)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];
    char manifest_path[1024];
    char frames_path[1024];

    /* output dir created if missing; trailing slash accepted; rerun overwrites report */
    {
        fake_positive();
        fixture_init(&fx, "out_create", BASE_MANIFEST, BASE_CSV);
        fake_get()->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
        (void)snprintf(fake_get()->controlled_reason, sizeof(fake_get()->controlled_reason), "first_run");
        status = isp_eval_trace_run_file(fx.manifest, fx.out, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK_CONTAINS(summary, "controlled_ab_reason: first_run");
        {
            char out_slash[1024];
            (void)snprintf(out_slash, sizeof(out_slash), "%s/", fx.out);
            fake_positive();
            isp_eval_error_clear(&err);
            status = isp_eval_trace_run_file(fx.manifest, out_slash, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
            CHECK_CONTAINS(summary, "controlled_ab: improved\n");
            CHECK(test_file_exists(fx.summary));
            CHECK(test_file_exists(fx.metrics));
        }
        /* input manifest/frames unchanged */
        {
            char buf[8192];
            CHECK(test_read_file(fx.manifest, buf, sizeof(buf)) > 0);
            CHECK_STR_EQ(buf, BASE_MANIFEST);
            CHECK(test_read_file(fx.frames, buf, sizeof(buf)) > 0);
            CHECK_STR_EQ(buf, BASE_CSV);
        }
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* output path exists as a regular file */
    {
        fake_positive();
        fixture_init(&fx, "out_is_file", BASE_MANIFEST, BASE_CSV);
        CHECK(test_write_text(fx.out, "keep me\n") == 0);
        status = run_fixture(&fx, &err);
        CHECK(status != ISP_EVAL_OK);
        CHECK_CONTAINS(err.message, "not a directory");
        {
            char buf[64];
            CHECK(test_read_file(fx.out, buf, sizeof(buf)) > 0);
            CHECK_STR_EQ(buf, "keep me\n");
        }
        CHECK(!test_file_exists(fx.summary));
        (void)test_remove_file(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* output parent missing */
    {
        char missing_out[1024];
        fake_positive();
        fixture_init(&fx, "out_parent_missing", BASE_MANIFEST, BASE_CSV);
        test_join_path(missing_out, sizeof(missing_out), fx.dir, "no_parent/out");
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(fx.manifest, missing_out, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "cannot create output directory");
        CHECK(!test_dir_exists(missing_out));
        (void)test_remove_dir(fx.dir);
    }

    /* summary.txt is a directory -> fail before writing metrics */
    {
        char summary_dir[1024];
        fake_positive();
        fixture_init(&fx, "summary_is_dir", BASE_MANIFEST, BASE_CSV);
        CHECK(test_make_dir(fx.out) == 0);
        test_join_path(summary_dir, sizeof(summary_dir), fx.out, "summary.txt");
        CHECK(test_make_dir(summary_dir) == 0);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "is a directory");
        CHECK(!test_file_exists(fx.metrics));
        CHECK(!test_dir_exists(fx.metrics));
        CHECK(!test_file_exists(fx.summary));
        CHECK(test_dir_exists(summary_dir));
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* metrics.csv is a directory -> summary must not remain */
    {
        char metrics_dir[1024];
        fake_positive();
        fixture_init(&fx, "metrics_is_dir", BASE_MANIFEST, BASE_CSV);
        CHECK(test_make_dir(fx.out) == 0);
        test_join_path(metrics_dir, sizeof(metrics_dir), fx.out, "metrics.csv");
        CHECK(test_make_dir(metrics_dir) == 0);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "is a directory");
        CHECK(!test_file_exists(fx.summary));
        CHECK(!test_dir_exists(fx.summary));
        CHECK(!test_file_exists(fx.metrics));
        CHECK(test_dir_exists(metrics_dir));
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* failure after summary written (read-only metrics.csv) removes summary */
    {
        fake_positive();
        fixture_init(&fx, "write_fail_cleanup", BASE_MANIFEST, BASE_CSV);
        CHECK(test_make_dir(fx.out) == 0);
        CHECK(test_write_text(fx.metrics, "sentinel\n") == 0);
#ifdef _WIN32
        CHECK(_chmod(fx.metrics, _S_IREAD) == 0);
#else
        CHECK(chmod(fx.metrics, 0444) == 0);
#endif
        status = run_fixture(&fx, &err);
#ifdef _WIN32
        (void)_chmod(fx.metrics, _S_IREAD | _S_IWRITE);
#else
        (void)chmod(fx.metrics, 0666);
#endif
        if (status == ISP_EVAL_OK) {
            /* Some elevated/odd filesystems allow overwriting read-only files;
               then the report is coherent and we only check the outcome is a full report. */
            CHECK(test_file_exists(fx.summary));
            CHECK(test_file_exists(fx.metrics));
        } else {
            CHECK(status == ISP_EVAL_ERR_IO);
            CHECK(!test_file_exists(fx.summary));
            {
                char buf[64];
                CHECK(test_read_file(fx.metrics, buf, sizeof(buf)) > 0);
                CHECK_STR_EQ(buf, "sentinel\n");
            }
        }
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }

    /* refuse overwriting input manifest named summary.txt inside out dir */
    {
        char outdir[1024];
        char input_manifest[1024];
        char input_frames[1024];
        char buf[8192];
        fake_positive();
        test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "overwrite_manifest");
        CHECK(test_make_dir(fx.dir) == 0);
        test_join_path(outdir, sizeof(outdir), fx.dir, "out");
        CHECK(test_make_dir(outdir) == 0);
        test_join_path(input_manifest, sizeof(input_manifest), outdir, "summary.txt");
        test_join_path(input_frames, sizeof(input_frames), outdir, "frames.csv");
        CHECK(test_write_text(input_manifest, BASE_MANIFEST) == 0);
        CHECK(test_write_text(input_frames, BASE_CSV) == 0);
        {
            /* manifest path is itself out/summary.txt, frames relative = frames.csv */
            isp_eval_error_clear(&err);
            status = isp_eval_trace_run_file(input_manifest, outdir, &err);
        }
        CHECK(status != ISP_EVAL_OK);
        CHECK_CONTAINS(err.message, "refusing to overwrite input file");
        CHECK(test_read_file(input_manifest, buf, sizeof(buf)) > 0);
        CHECK_STR_EQ(buf, BASE_MANIFEST);
        CHECK(!test_file_exists(fx.metrics));
        CHECK(!test_file_exists(fx.summary) || test_file_exists(input_manifest));
        (void)test_remove_dir(fx.dir);
    }

    /* refuse overwriting frames CSV named metrics.csv inside out dir */
    {
        char outdir[1024];
        char manifest_path2[1024];
        char input_frames[1024];
        char manifest_text[4096];
        char buf[8192];
        copy_base_manifest(manifest_text, sizeof(manifest_text));
        mutate(manifest_text, sizeof(manifest_text), "frames_csv = frames.csv", "frames_csv = out/metrics.csv");
        fake_positive();
        test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "overwrite_frames");
        CHECK(test_make_dir(fx.dir) == 0);
        test_join_path(outdir, sizeof(outdir), fx.dir, "out");
        CHECK(test_make_dir(outdir) == 0);
        test_join_path(manifest_path2, sizeof(manifest_path2), fx.dir, "manifest.ini");
        test_join_path(input_frames, sizeof(input_frames), outdir, "metrics.csv");
        CHECK(test_write_text(manifest_path2, manifest_text) == 0);
        CHECK(test_write_text(input_frames, BASE_CSV) == 0);
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(manifest_path2, outdir, &err);
        CHECK(status != ISP_EVAL_OK);
        CHECK_CONTAINS(err.message, "refusing to overwrite input file");
        CHECK(test_read_file(input_frames, buf, sizeof(buf)) > 0);
        CHECK_STR_EQ(buf, BASE_CSV);
        CHECK(!test_file_exists(fx.summary));
        (void)test_remove_dir(fx.dir);
    }

    /* out_dir equals an input file path */
    {
        fake_positive();
        fixture_init(&fx, "out_eq_input", BASE_MANIFEST, BASE_CSV);
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(fx.manifest, fx.manifest, &err);
        CHECK(status != ISP_EVAL_OK);
        CHECK_CONTAINS(err.message, "refusing");
        {
            char buf[8192];
            CHECK(test_read_file(fx.manifest, buf, sizeof(buf)) > 0);
            CHECK_STR_EQ(buf, BASE_MANIFEST);
        }
        (void)test_remove_dir(fx.dir);
    }

    (void)manifest_path;
    (void)frames_path;
}

/* ------------------------------------------------------------------------- */
/* io_errors                                                                 */
/* ------------------------------------------------------------------------- */

static void test_io_errors(void)
{
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    /* manifest path is a directory */
    {
        fake_positive();
        test_join_path(fx.dir, sizeof(fx.dir), g_topic_root, "manifest_is_dir");
        CHECK(test_make_dir(fx.dir) == 0);
        set_fixture_paths(&fx);
        CHECK(test_make_dir(fx.manifest) == 0);
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(fx.manifest, fx.out, &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "cannot open trace manifest");
        CHECK_CONTAINS(err.message, "is a directory");
        CHECK(test_dir_exists(fx.manifest));
        expect_no_report(&fx);
        (void)test_remove_dir(fx.dir);
    }
    /* missing arg validation */
    {
        isp_eval_error_clear(&err);
        status = isp_eval_trace_run_file(NULL, fx.out, &err);
        CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
        CHECK_CONTAINS(err.message, "manifest path is required");
        status = isp_eval_trace_run_file("x.ini", NULL, &err);
        CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
        CHECK_CONTAINS(err.message, "output directory is required");
        status = isp_eval_trace_run_file("", fx.out, &err);
        CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
        status = isp_eval_trace_run_file(fx.manifest, "", &err);
        CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
    }
    /* evaluator hard errors -> no report */
    {
        fixture_init(&fx, "eval_internal", BASE_MANIFEST, BASE_CSV);
        fake_positive();
        fake_get()->eval_status = ISP_EVAL_ERR_INTERNAL;
        (void)snprintf(fake_get()->eval_error, sizeof(fake_get()->eval_error), "module_hard_failure");
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_INTERNAL);
        CHECK_CONTAINS(err.message, "module_hard_failure");
        expect_no_report(&fx);
        (void)test_remove_dir(fx.dir);
    }
    {
        fixture_init(&fx, "eval_nomem", BASE_MANIFEST, BASE_CSV);
        fake_positive();
        fake_get()->eval_status = ISP_EVAL_ERR_NO_MEMORY;
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_NO_MEMORY);
        expect_no_report(&fx);
        (void)test_remove_dir(fx.dir);
    }
    {
        fixture_init(&fx, "eval_other", BASE_MANIFEST, BASE_CSV);
        fake_positive();
        fake_get()->eval_status = ISP_EVAL_ERR_FORMAT;
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_ERR_INTERNAL);
        expect_no_report(&fx);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* dispatch_all: all 15 optional family entry points + capability gating      */
/* ------------------------------------------------------------------------- */

static void test_dispatch_all(void)
{
    const isp_eval_trace_module_info *table;
    size_t count = 0u;
    size_t i;

    table = isp_eval_trace_module_table(&count);
    CHECK(table != NULL && count == 15u);
    for (i = 0; i < count; ++i) {
        const isp_eval_trace_module_info *info = &table[i];
        char manifest[4096];
        char csv[8192];
        fixture fx;
        isp_eval_error err;
        isp_eval_status status;
        char summary[8192];
        char sub[96];
        char module_line[128];
        const char *expected_reason = NULL;

        (void)snprintf(sub, sizeof(sub), "dispatch_%s", info->token);
        (void)snprintf(module_line, sizeof(module_line), "module = %s", info->token);
        copy_base_manifest(manifest, sizeof(manifest));
        mutate(manifest, sizeof(manifest), "module = ae_control", module_line);
        if (info->required_reference != NULL) {
            char ref_find[128];
            char ref_repl[128];
            (void)snprintf(ref_find, sizeof(ref_find), "reference.target_luma");
            (void)snprintf(ref_repl, sizeof(ref_repl), "%s", info->required_reference);
            mutate(manifest, sizeof(manifest), ref_find, ref_repl);
        }
        copy_base_csv(csv, sizeof(csv));
        fake_positive();
        if (info->module == ISP_EVAL_TRACE_MODULE_BYPASS) {
            fake_get()->controlled_ab = ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE;
            (void)snprintf(fake_get()->controlled_reason, sizeof(fake_get()->controlled_reason),
                           "restored_no_net_change");
        }
        fixture_init(&fx, sub, manifest, csv);
        status = run_fixture(&fx, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
        CHECK(fake_get()->call_count == 1);
        CHECK(fake_get()->last_module == info->module);
        {
            char mod_line[128];
            (void)snprintf(mod_line, sizeof(mod_line), "module: %s\n", info->token);
            CHECK_CONTAINS(summary, mod_line);
        }
        if ((info->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) == 0u) {
            expected_reason = (info->flags & ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY) != 0u
                                  ? "capability_only_unverified"
                                  : "controlled_ab_not_applicable";
            CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
            CHECK_CONTAINS(summary, expected_reason);
        } else if (info->module == ISP_EVAL_TRACE_MODULE_BYPASS) {
            CHECK_CONTAINS(summary, "controlled_ab: no_significant_change\n");
            CHECK_CONTAINS(summary, "restored_no_net_change");
        } else {
            CHECK_CONTAINS(summary, "controlled_ab: improved\n");
        }
        if (info->module == ISP_EVAL_TRACE_MODULE_DUMMY) {
            CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
            CHECK_CONTAINS(summary, "capability_only_unverified");
        } else {
            CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
            CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
        }
        (void)test_remove_dir(fx.out);
        (void)test_remove_dir(fx.dir);
    }
}

/* ------------------------------------------------------------------------- */
/* reference_names: strip legal reference. once, bare memory name, errors     */
/* ------------------------------------------------------------------------- */

static void reference_error_case(const char *sub, const char *section_header, const char *needle)
{
    char manifest[4096];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "[reference.target_luma]", section_header);
    fake_positive();
    fixture_init(&fx, sub, manifest, BASE_CSV);
    status = run_fixture(&fx, &err);
    if (status == ISP_EVAL_OK) {
        (void)fprintf(stderr, "reference error case [%s] unexpectedly succeeded\n", sub);
    }
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, needle);
    CHECK_CONTAINS(err.message, "line ");
    expect_no_report(&fx);
}

static void test_reference_names(void)
{
    char manifest[8192];
    char summary[8192];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;

    /* legal [reference.target_luma] -> in-memory bare name target_luma */
    fixture_init(&fx, "ref_legal_single", BASE_MANIFEST, BASE_CSV);
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "reference: target_luma |");
    CHECK(strstr(summary, "missing_reference:") == NULL);
    CHECK_STR_EQ(fake_get()->snap_ref_name, "target_luma");
    CHECK(fake_get()->snap_reference_count == 1u);
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* multiple legal references keep bare names (A09 near/far and dotted name) */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "\n[values]",
           "\n[reference.af_target_near]\n"
           "kind = af_target\n"
           "present = yes\n"
           "valid = yes\n"
           "independent = yes\n"
           "source = synthetic_reference/af/near\n"
           "\n[reference.af_target_far]\n"
           "kind = af_target\n"
           "present = yes\n"
           "valid = yes\n"
           "independent = yes\n"
           "source = synthetic_reference/af/far\n"
           "\n[reference.sensor-spec.v1]\n"
           "kind = custom\n"
           "present = yes\n"
           "valid = yes\n"
           "independent = yes\n"
           "source = synthetic_reference/custom\n"
           "\n[values]");
    fixture_init(&fx, "ref_legal_multi", manifest, BASE_CSV);
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "reference_count: 4\n");
    CHECK_CONTAINS(summary, "reference: target_luma |");
    CHECK_CONTAINS(summary, "reference: af_target_near |");
    CHECK_CONTAINS(summary, "reference: af_target_far |");
    CHECK_CONTAINS(summary, "reference: sensor-spec.v1 |");
    CHECK(fake_get()->snap_reference_count == 4u);
    CHECK_STR_EQ(fake_get()->snap_ref_name, "target_luma");
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* no fuzzy/prefix/case fallback: wrong bare name never matches target_luma */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "[reference.target_luma]", "[reference.Target_Luma]");
    fixture_init(&fx, "ref_no_fuzzy_case", manifest, BASE_CSV);
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
    CHECK_CONTAINS(summary, "missing_reference:target_luma");
    CHECK(strstr(summary, "missing_reference:Target_Luma") == NULL);
    CHECK_CONTAINS(summary, "reference: Target_Luma |");
    CHECK(strstr(summary, "reference: target_luma |") == NULL);
    CHECK(fake_get()->call_count == 1);
    CHECK_STR_EQ(fake_get()->snap_ref_name, "Target_Luma");
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* unrelated extra reference does not satisfy the required target_luma */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest),
           "\n[reference.target_luma]\nkind = target_luma\npresent = yes\nvalid = yes\nindependent = yes\n"
           "source = synthetic/reference/target_luma\nvalue = 128\nunit = code8\ntime_ms = 1000\nmissing_reason =\n",
           "\n[reference.af_target]\nkind = af_target\npresent = yes\nvalid = yes\nindependent = yes\n"
           "source = synthetic/reference/af_target\n");
    fixture_init(&fx, "ref_unrelated_only", manifest, BASE_CSV);
    fake_positive();
    status = run_fixture(&fx, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: unverified\n");
    CHECK_CONTAINS(summary, "missing_reference:target_luma");
    CHECK_CONTAINS(summary, "reference: af_target |");
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);

    /* empty reference name / double prefix / confusing names are rejected */
    reference_error_case("ref_empty", "[reference.]", "empty reference section name");
    reference_error_case("ref_double_prefix", "[reference.reference.target_luma]",
                         "ambiguous reference section");
    reference_error_case("ref_prefix_token", "[reference.reference]", "ambiguous reference section");
    reference_error_case("ref_leading_dot", "[reference..target_luma]", "malformed '.' placement");
    reference_error_case("ref_trailing_dot", "[reference.target_luma.]", "malformed '.' placement");
    reference_error_case("ref_double_dot", "[reference.target..luma]", "malformed '.' placement");
    reference_error_case("ref_invalid_char", "[reference.target/luma]", "invalid reference section name");

    /* duplicate bare reference section */
    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "\n[values]",
           "\n[reference.target_luma]\n"
           "kind = target_luma\n"
           "present = yes\n"
           "valid = yes\n"
           "independent = yes\n"
           "source = duplicate/reference\n"
           "\n[values]");
    fake_positive();
    fixture_init(&fx, "ref_duplicate", manifest, BASE_CSV);
    status = run_fixture(&fx, &err);
    CHECK(status != ISP_EVAL_OK);
    CHECK_CONTAINS(err.message, "duplicate section [reference.target_luma]");
    CHECK_CONTAINS(err.message, "line ");
    expect_no_report(&fx);
}

/* ------------------------------------------------------------------------- */
/* extrema_bounds: u64 max, u32 max tolerance, extreme finite doubles         */
/* ------------------------------------------------------------------------- */

static void test_extrema_bounds(void)
{
    char manifest[4096];
    char csv[8192];
    fixture fx;
    isp_eval_error err;
    isp_eval_status status;
    char summary[8192];
    char metrics[4096];

    copy_base_manifest(manifest, sizeof(manifest));
    mutate(manifest, sizeof(manifest), "sync_tolerance_ms = 100", "sync_tolerance_ms = 4294967295");
    mutate(manifest, sizeof(manifest), "time_ms = 1000\narm", "time_ms = -1e308\narm");
    mutate(manifest, sizeof(manifest), "value = 128\nunit = code8\ntime_ms = 1000",
           "value = 1e308\nunit = code8\ntime_ms = -1e308");
    copy_base_csv(csv, sizeof(csv));
    {
        const char *header =
            "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
            "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
            "reference_present,reference_valid,reference_independent,reference_missing,missing_fields,"
            "ae_luma_error,ae_stats_latency_ms,ae_oscillation_count\n";
        (void)snprintf(csv, sizeof(csv), "%s", header);
        CHECK(test_append(csv, sizeof(csv),
                          "1,18446744073709551615,-1e308,A,synthetic/logs,example-dev-0.0,light_switch,"
                          "ae=off,ae=off,ae=off,yes,yes,yes,light_on,perturbation,-1e308,no,yes,yes,yes,,,"
                          "1e308,1e308,0\n"));
        CHECK(test_append(csv, sizeof(csv),
                          "1,18446744073709551614,-1e308,B,synthetic/logs,example-dev-0.0,light_switch,"
                          "ae=on,ae=on,ae=on,yes,yes,yes,light_on,perturbation,-1e308,no,yes,yes,yes,,,"
                          "-1e308,0,0\n"));
    }
    fake_positive();
    fake_get()->metrics[0].a_value = 1e308;
    fake_get()->metrics[0].b_value = 1e308;
    fixture_init(&fx, "extrema", manifest, csv);
    status = run_fixture(&fx, &err);
    if (status != ISP_EVAL_OK) {
        (void)fprintf(stderr, "extrema case failed: %s\n", err.message);
    }
    CHECK(status == ISP_EVAL_OK);
    CHECK(read_summary(&fx, summary, sizeof(summary)) > 0);
    CHECK_CONTAINS(summary, "log_format: valid\n");
    CHECK_CONTAINS(summary, "controlled_ab: improved\n");
    CHECK_CONTAINS(summary, "hardware_evidence: unverified\n");
    CHECK_CONTAINS(summary, "synthetic_selfcheck_hardware_evidence_unverified");
    CHECK_CONTAINS(summary, "sync_tolerance_ms: 4294967295\n");
    CHECK_CONTAINS(summary, "value=1e+308");
    CHECK_CONTAINS(summary, "time_ms=-1e+308");
    CHECK_CONTAINS(summary, "a=1e+308 | b=1e+308 | delta=0");
    CHECK(read_metrics(&fx, metrics, sizeof(metrics)) > 0);
    CHECK_CONTAINS(metrics, ",1e+308,1e+308,0,true,\n");
    CHECK(fake_get()->snap_first_frame_index == 18446744073709551615ull);
    CHECK(fake_get()->snap_first_time_valid);
    CHECK(fake_get()->snap_first_value_valid);
    {
        /* 1e308 rounded to binary64 under round-to-nearest. Compare stored
         * doubles, not an unsuffixed decimal constant in the evaluation format. */
        const volatile double expected = 0x1.1ccf385ebc8a0p+1023;
        const double time = fake_get()->snap_first_time_ms;
        const double value = fake_get()->snap_first_value;

        if (time != -expected || value != expected) {
            (void)fprintf(stderr, "extrema snapshot: time %.17g value %.17g expected magnitude %.17g "
                          "(FLT_EVAL_METHOD=%d)\n", time, value, expected, FLT_EVAL_METHOD);
        }
        CHECK(time == -expected);
        CHECK(value == expected);
    }
    (void)test_remove_dir(fx.out);
    (void)test_remove_dir(fx.dir);
}

int main(int argc, char **argv)
{
    const char *topic;
    const char *topics[] = {"manifest_valid", "manifest_errors", "manifest_paths",      "csv_errors",
                            "csv_semantics",  "missing_alignment", "hardware_audit",   "report_format",
                            "output_guards",  "io_errors",         "dispatch_all",     "reference_names",
                            "extrema_bounds"};
    size_t i;
    bool found = false;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        (void)fprintf(stderr, "usage: %s <topic>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    topic = argv[1];
    for (i = 0; i < sizeof(topics) / sizeof(topics[0]); ++i) {
        if (strcmp(topic, topics[i]) == 0) {
            found = true;
            break;
        }
    }
    if (!found) {
        (void)fprintf(stderr, "unknown topic '%s'\n", topic);
        return 2;
    }
    test_join_path(g_topic_root, sizeof(g_topic_root), test_tmp_base(), topic);
    if (test_reset_dir(g_topic_root) != 0) {
        (void)fprintf(stderr, "cannot reset test directory '%s'\n", g_topic_root);
        return 2;
    }
    if (strcmp(topic, "manifest_valid") == 0) {
        test_manifest_valid();
    } else if (strcmp(topic, "manifest_errors") == 0) {
        test_manifest_errors();
        test_manifest_errors_more();
    } else if (strcmp(topic, "manifest_paths") == 0) {
        test_manifest_paths();
    } else if (strcmp(topic, "csv_errors") == 0) {
        test_csv_errors();
    } else if (strcmp(topic, "csv_semantics") == 0) {
        test_csv_semantics();
    } else if (strcmp(topic, "missing_alignment") == 0) {
        test_missing_alignment();
    } else if (strcmp(topic, "hardware_audit") == 0) {
        test_hardware_audit();
    } else if (strcmp(topic, "report_format") == 0) {
        test_report_format();
    } else if (strcmp(topic, "output_guards") == 0) {
        test_output_guards();
    } else if (strcmp(topic, "io_errors") == 0) {
        test_io_errors();
    } else if (strcmp(topic, "dispatch_all") == 0) {
        test_dispatch_all();
    } else if (strcmp(topic, "reference_names") == 0) {
        test_reference_names();
    } else if (strcmp(topic, "extrema_bounds") == 0) {
        test_extrema_bounds();
    }
    (void)test_remove_dir(g_topic_root);
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace_io test [%s]: %d/%d checks failed\n", topic, g_failures, g_checks);
        return 1;
    }
    (void)printf("trace_io test [%s]: %d checks passed\n", topic, g_checks);
    return 0;
}
