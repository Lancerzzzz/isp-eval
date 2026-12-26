/*
 * Contract self-tests for the independent device/log `trace` public layer.
 * No parser, hardware, SDK, or family evaluator is required: this checks the
 * frozen v1 module table, CSV header, names, failure-safe defaults and that
 * the image schema-1 module namespace/version remain untouched.
 */
#include "isp_eval/isp_eval.h"

#include <stdbool.h>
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

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        const char *a_ = (actual);                                                                   \
        const char *e_ = (expected);                                                                 \
        ++g_checks;                                                                                  \
        if (a_ == NULL || e_ == NULL || strcmp(a_, e_) != 0) {                                       \
            ++g_failures;                                                                            \
            (void)fprintf(stderr, "FAIL %s:%d: got '%s' expected '%s'\n", __FILE__, __LINE__,         \
                          a_ != NULL ? a_ : "(null)", e_ != NULL ? e_ : "(null)");                   \
        }                                                                                            \
    } while (0)

static void test_versions_and_old_namespace(void)
{
    isp_eval_module image_module = ISP_EVAL_MODULE_UNKNOWN;
    isp_eval_trace_module trace_module = ISP_EVAL_TRACE_MODULE_UNKNOWN;
    const char *fixed_tokens[] = {"rgbir", "ae_stats", "dummy", "day_night"};
    size_t i;

    CHECK_STR_EQ(ISP_EVAL_VERSION_STRING, "0.5.0"); /* current product version */
    CHECK(ISP_EVAL_CONTRACT_VERSION == 1);
    CHECK(ISP_EVAL_TRACE_SCHEMA_VERSION == 1u);
    CHECK_STR_EQ(ISP_EVAL_TRACE_TIME_BASIS, "relative_ms");
    CHECK(ISP_EVAL_TRACE_CSV_CORE_COLUMNS == 22u);

    /* Existing 25 image modules still resolve; trace tokens stay out of schema-1 image namespace. */
    CHECK(isp_eval_module_from_name("3dnr", &image_module) && image_module == ISP_EVAL_MODULE_3DNR);
    CHECK(isp_eval_module_from_name("temperature_compensation", &image_module) &&
          image_module == ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION);
    for (i = 0; i < sizeof(fixed_tokens) / sizeof(fixed_tokens[0]); ++i) {
        CHECK(!isp_eval_module_from_name(fixed_tokens[i], &image_module));
        CHECK(isp_eval_trace_module_from_name(fixed_tokens[i], &trace_module));
    }
    CHECK(!isp_eval_trace_module_from_name("3dnr", &trace_module));
    CHECK(!isp_eval_trace_module_from_name("", &trace_module));
    CHECK(!isp_eval_trace_module_from_name(NULL, &trace_module));
}

static void test_csv_header(void)
{
    const char *required[] = {"trace_schema", "frame_index", "time_ms", "arm",          "source",
                              "device",       "scene",      "config_requested", "config_readback",
                              "config_applied", "effective", "readback_ok", "stable",     "event_id",
                              "event_kind",   "event_time_ms", "perturbation", "reference_present",
                              "reference_valid", "reference_independent", "reference_missing",
                              "missing_fields"};
    const char *p = ISP_EVAL_TRACE_CSV_HEADER;
    unsigned int columns = 1u;
    size_t i;

    CHECK(p != NULL);
    for (i = 0; p != NULL && p[i] != '\0'; ++i) {
        if (p[i] == ',') {
            ++columns;
        }
    }
    CHECK(columns == ISP_EVAL_TRACE_CSV_CORE_COLUMNS);
    CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, "source,device,scene") != NULL);
    CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, "config_requested,config_readback,config_applied") != NULL);
    CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, "effective,readback_ok,stable") != NULL);
    CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, "event_id,event_kind,event_time_ms,perturbation") != NULL);
    CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, "reference_present,reference_valid,reference_independent,"
                                             "reference_missing,missing_fields") != NULL);
    for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        CHECK(strstr(ISP_EVAL_TRACE_CSV_HEADER, required[i]) != NULL);
    }
}

static void test_module_table(void)
{
    static const char *const family_ids[] = {"I07", "A01", "A02", "A03", "A04", "A05", "A06", "A07",
                                             "A08", "A09", "S01", "S02", "S03", "S04", "S05"};
    static const char *const tokens[] = {"rgbir",  "ae_stats", "ae_control", "ae_flicker", "ae_policy",
                                         "awb_stats", "awb_control", "af_query", "af_window", "af_search",
                                         "init_gain", "bypass", "iq_load", "dummy", "day_night"};
    static const char *const groups[] = {"RGBIR", "AE", "AE", "AE", "AE", "AWB", "AWB", "AF",
                                         "AF",    "AF", "S",  "S",  "S",  "S",   "S"};
    const isp_eval_trace_module_info *table;
    size_t count = 0u;
    size_t i;
    size_t j;

    table = isp_eval_trace_module_table(&count);
    CHECK(table != NULL);
    CHECK(count == 15u);
    CHECK(isp_eval_trace_module_table(NULL) == table);

    for (i = 0; i < count; ++i) {
        const isp_eval_trace_module_info *info = &table[i];
        isp_eval_trace_module parsed = ISP_EVAL_TRACE_MODULE_UNKNOWN;
        char expected_fn[96];
        char expected_target[96];
        char expected_src[128];
        char expected_tests[128];
        char expected_docs[128];

        CHECK((unsigned int)info->module == (unsigned int)(i + 1u));
        CHECK_STR_EQ(info->family_id, family_ids[i]);
        CHECK_STR_EQ(info->token, tokens[i]);
        CHECK_STR_EQ(info->group, groups[i]);
        CHECK(info->display_name != NULL && info->display_name[0] != '\0');
        CHECK((info->required_reference != NULL && strncmp(info->required_reference, "reference.", 10) == 0) ||
              info->module == ISP_EVAL_TRACE_MODULE_DUMMY);
        CHECK((info->flags & ISP_EVAL_TRACE_FLAG_LOG_FORMAT) != 0u);

        (void)snprintf(expected_fn, sizeof(expected_fn), "isp_eval_trace_eval_%s", info->token);
        (void)snprintf(expected_target, sizeof(expected_target), "isp_eval_trace_%s", info->token);
        (void)snprintf(expected_src, sizeof(expected_src), "src/trace_%s", info->token);
        (void)snprintf(expected_tests, sizeof(expected_tests), "tests/trace_%s", info->token);
        (void)snprintf(expected_docs, sizeof(expected_docs), "docs/trace_%s.md", info->token);
        CHECK_STR_EQ(info->function_name, expected_fn);
        CHECK_STR_EQ(info->target_name, expected_target);
        CHECK_STR_EQ(info->src_dir, expected_src);
        CHECK_STR_EQ(info->tests_dir, expected_tests);
        CHECK_STR_EQ(info->docs_path, expected_docs);

        CHECK(isp_eval_trace_module_find(info->module) == info);
        CHECK_STR_EQ(isp_eval_trace_module_name(info->module), info->token);
        CHECK_STR_EQ(isp_eval_trace_module_id(info->module), info->family_id);
        CHECK(isp_eval_trace_module_from_name(info->token, &parsed) && parsed == info->module);

        for (j = i + 1u; j < count; ++j) {
            CHECK(table[j].module != info->module);
            CHECK(strcmp(table[j].token, info->token) != 0);
            CHECK(strcmp(table[j].target_name, info->target_name) != 0);
            CHECK(strcmp(table[j].src_dir, info->src_dir) != 0);
        }
    }

    CHECK(isp_eval_trace_module_find(ISP_EVAL_TRACE_MODULE_UNKNOWN) == NULL);
    CHECK(isp_eval_trace_module_find((isp_eval_trace_module)99) == NULL);
    CHECK_STR_EQ(isp_eval_trace_module_name(ISP_EVAL_TRACE_MODULE_UNKNOWN), "unknown");
    CHECK_STR_EQ(isp_eval_trace_module_id(ISP_EVAL_TRACE_MODULE_UNKNOWN), "unknown");
    CHECK(!isp_eval_trace_module_from_name("unknown", NULL));
}

static void test_capability_only_and_dummy(void)
{
    const isp_eval_trace_module_info *dummy = isp_eval_trace_module_find(ISP_EVAL_TRACE_MODULE_DUMMY);
    const isp_eval_trace_module_info *rgbir = isp_eval_trace_module_find(ISP_EVAL_TRACE_MODULE_RGBIR);
    const isp_eval_trace_module_info *ae_control = isp_eval_trace_module_find(ISP_EVAL_TRACE_MODULE_AE_CONTROL);
    const isp_eval_trace_module_info *bypass = isp_eval_trace_module_find(ISP_EVAL_TRACE_MODULE_BYPASS);

    CHECK(dummy != NULL && rgbir != NULL && ae_control != NULL && bypass != NULL);
    /* DUMMY is capability marker only: no controlled-A/B class, no reference, no reward. */
    CHECK((dummy->flags & ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY) != 0u);
    CHECK((dummy->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) == 0u);
    CHECK((dummy->flags & ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE) == 0u);
    CHECK(dummy->required_reference == NULL);
    /* RGBIR is hardware/capability evidence, not blind image A/B reward. */
    CHECK((rgbir->flags & ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY) != 0u);
    CHECK((rgbir->flags & ISP_EVAL_TRACE_FLAG_SENSOR) != 0u);
    CHECK((rgbir->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) == 0u);
    CHECK_STR_EQ(rgbir->required_reference, "reference.hardware_spec");
    /* Closed-loop families expose CONTROL/STATS and independent target reference. */
    CHECK((ae_control->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) != 0u);
    CHECK((ae_control->flags & ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE) != 0u);
    CHECK((ae_control->flags & ISP_EVAL_TRACE_FLAG_STATS) != 0u);
    CHECK((ae_control->flags & ISP_EVAL_TRACE_FLAG_CONTROL) != 0u);
    CHECK_STR_EQ(ae_control->required_reference, "reference.target_luma");
    CHECK((bypass->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) != 0u);
    CHECK_STR_EQ(bypass->required_reference, "reference.restore_reference");
}

static void test_names_and_result_defaults(void)
{
    isp_eval_trace_result result;
    isp_eval_metric_result *m;
    size_t i;

    CHECK_STR_EQ(isp_eval_trace_check_kind_name(ISP_EVAL_TRACE_CHECK_LOG_FORMAT), "log_format");
    CHECK_STR_EQ(isp_eval_trace_check_kind_name(ISP_EVAL_TRACE_CHECK_CONTROLLED_AB), "controlled_ab");
    CHECK_STR_EQ(isp_eval_trace_check_kind_name(ISP_EVAL_TRACE_CHECK_HARDWARE_EVIDENCE), "hardware_evidence");
    CHECK_STR_EQ(isp_eval_trace_format_outcome_name(ISP_EVAL_TRACE_FORMAT_VALID), "valid");
    CHECK_STR_EQ(isp_eval_trace_format_outcome_name(ISP_EVAL_TRACE_FORMAT_INVALID), "invalid");
    CHECK_STR_EQ(isp_eval_trace_format_outcome_name(ISP_EVAL_TRACE_FORMAT_UNVERIFIED), "unverified");
    CHECK_STR_EQ(isp_eval_trace_effect_outcome_name(ISP_EVAL_TRACE_EFFECT_IMPROVED), "improved");
    CHECK_STR_EQ(isp_eval_trace_effect_outcome_name(ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE),
                 "no_significant_change");
    CHECK_STR_EQ(isp_eval_trace_effect_outcome_name(ISP_EVAL_TRACE_EFFECT_WORSE), "worse");
    CHECK_STR_EQ(isp_eval_trace_effect_outcome_name(ISP_EVAL_TRACE_EFFECT_UNVERIFIED), "unverified");
    CHECK_STR_EQ(isp_eval_trace_hw_outcome_name(ISP_EVAL_TRACE_HW_CONFIRMED), "confirmed");
    CHECK_STR_EQ(isp_eval_trace_hw_outcome_name(ISP_EVAL_TRACE_HW_NOT_CONFIRMED), "not_confirmed");
    CHECK_STR_EQ(isp_eval_trace_hw_outcome_name(ISP_EVAL_TRACE_HW_CONTRADICTED), "contradicted");
    CHECK_STR_EQ(isp_eval_trace_hw_outcome_name(ISP_EVAL_TRACE_HW_UNVERIFIED), "unverified");
    CHECK_STR_EQ(isp_eval_trace_tri_state_name(ISP_EVAL_TRACE_TRI_YES), "yes");
    CHECK_STR_EQ(isp_eval_trace_tri_state_name(ISP_EVAL_TRACE_TRI_NO), "no");
    CHECK_STR_EQ(isp_eval_trace_tri_state_name(ISP_EVAL_TRACE_TRI_UNKNOWN), "unknown");
    CHECK_STR_EQ(isp_eval_trace_check_kind_name((isp_eval_trace_check_kind)99), "unknown");

    memset(&result, 0x5a, sizeof(result));
    isp_eval_trace_result_init(&result, ISP_EVAL_TRACE_MODULE_AE_CONTROL);
    CHECK(result.module == ISP_EVAL_TRACE_MODULE_AE_CONTROL);
    CHECK(result.log_format == ISP_EVAL_TRACE_FORMAT_UNVERIFIED);
    CHECK(result.controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED);
    CHECK(result.hardware_evidence == ISP_EVAL_TRACE_HW_UNVERIFIED);
    CHECK(result.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED);
    CHECK(result.metric_count == 0u);

    /* Adding metrics never creates a valid/pass metric by default. */
    m = isp_eval_trace_result_add_metric(&result, "ae_luma_error", "AE luma error", ISP_EVAL_METRIC_ROLE_TARGET,
                                         ISP_EVAL_DIR_LOWER_IS_BETTER, "code8");
    CHECK(m != NULL && !m->valid && result.metric_count == 1u);
    CHECK_STR_EQ(m->id, "ae_luma_error");
    CHECK_STR_EQ(m->unit, "code8");
    CHECK(m->role == ISP_EVAL_METRIC_ROLE_TARGET);
    CHECK(m->direction == ISP_EVAL_DIR_LOWER_IS_BETTER);
    CHECK(isp_eval_trace_result_add_metric(&result, "", "x", ISP_EVAL_METRIC_ROLE_TARGET,
                                           ISP_EVAL_DIR_NONE, "flag") == NULL);
    CHECK(isp_eval_trace_result_add_metric(&result, "x", "x", ISP_EVAL_METRIC_ROLE_TARGET,
                                           ISP_EVAL_DIR_NONE, "") == NULL);
    CHECK(isp_eval_trace_result_add_metric(NULL, "x", "x", ISP_EVAL_METRIC_ROLE_TARGET, ISP_EVAL_DIR_NONE,
                                           "flag") == NULL);
    for (i = 1u; i < (size_t)ISP_EVAL_MAX_METRICS; ++i) {
        CHECK(isp_eval_trace_result_add_metric(&result, "m", "metric", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                                               ISP_EVAL_DIR_NONE, "count") != NULL);
    }
    CHECK(result.metric_count == (size_t)ISP_EVAL_MAX_METRICS);
    CHECK(isp_eval_trace_result_add_metric(&result, "overflow", "overflow", ISP_EVAL_METRIC_ROLE_TARGET,
                                           ISP_EVAL_DIR_NONE, "count") == NULL);
    isp_eval_trace_result_init(NULL, ISP_EVAL_TRACE_MODULE_DUMMY);
}

int main(void)
{
    test_versions_and_old_namespace();
    test_csv_header();
    test_module_table();
    test_capability_only_and_dummy();
    test_names_and_result_defaults();
    if (g_failures != 0) {
        (void)fprintf(stderr, "trace contract test: %d/%d checks failed\n", g_failures, g_checks);
        return 1;
    }
    (void)printf("trace contract test: %d checks passed\n", g_checks);
    return 0;
}
