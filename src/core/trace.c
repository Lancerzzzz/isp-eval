/*
 * Pure C11 public trace contract helpers: fixed v1 module table, CSV core
 * header, enum name helpers, and conservative result initialisation.
 *
 * No device/log business evaluator lives here; the 15 families and the
 * manifest/CSV parser/runner are separate streams. A zeroed/unimplemented
 * result is UNVERIFIED and never a pass.
 */
#include "isp_eval/trace.h"

#include <stdio.h>
#include <string.h>

const char *const ISP_EVAL_TRACE_CSV_HEADER =
    "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
    "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
    "reference_present,reference_valid,reference_independent,reference_missing,missing_fields";

#define TR_FLAGS_COMMON (ISP_EVAL_TRACE_FLAG_LOG_FORMAT | ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE)

static const isp_eval_trace_module_info g_trace_modules[] = {
    {ISP_EVAL_TRACE_MODULE_RGBIR, "I07", "RGBIR", "rgbir", "isp_eval_trace_eval_rgbir",
     "isp_eval_trace_rgbir", "src/trace_rgbir", "tests/trace_rgbir", "docs/trace_rgbir.md", "RGBIR",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY | ISP_EVAL_TRACE_FLAG_SENSOR,
     "reference.hardware_spec"},
    {ISP_EVAL_TRACE_MODULE_AE_STATS, "A01", "AE statistics", "ae_stats", "isp_eval_trace_eval_ae_stats",
     "isp_eval_trace_ae_stats", "src/trace_ae_stats", "tests/trace_ae_stats", "docs/trace_ae_stats.md", "AE",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, "reference.target_luma"},
    {ISP_EVAL_TRACE_MODULE_AE_CONTROL, "A02", "AE control", "ae_control", "isp_eval_trace_eval_ae_control",
     "isp_eval_trace_ae_control", "src/trace_ae_control", "tests/trace_ae_control", "docs/trace_ae_control.md",
     "AE", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
               ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.target_luma"},
    {ISP_EVAL_TRACE_MODULE_AE_FLICKER, "A03", "AE anti-flicker", "ae_flicker", "isp_eval_trace_eval_ae_flicker",
     "isp_eval_trace_ae_flicker", "src/trace_ae_flicker", "tests/trace_ae_flicker", "docs/trace_ae_flicker.md",
     "AE", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
               ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.flicker_source"},
    {ISP_EVAL_TRACE_MODULE_AE_POLICY, "A04", "AE policy/HDR/stabilizer", "ae_policy", "isp_eval_trace_eval_ae_policy",
     "isp_eval_trace_ae_policy", "src/trace_ae_policy", "tests/trace_ae_policy", "docs/trace_ae_policy.md", "AE",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
         ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.target_luma"},
    {ISP_EVAL_TRACE_MODULE_AWB_STATS, "A05", "AWB statistics", "awb_stats", "isp_eval_trace_eval_awb_stats",
     "isp_eval_trace_awb_stats", "src/trace_awb_stats", "tests/trace_awb_stats", "docs/trace_awb_stats.md",
     "AWB", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS,
     "reference.neutral_target"},
    {ISP_EVAL_TRACE_MODULE_AWB_CONTROL, "A06", "AWB control", "awb_control", "isp_eval_trace_eval_awb_control",
     "isp_eval_trace_awb_control", "src/trace_awb_control", "tests/trace_awb_control", "docs/trace_awb_control.md",
     "AWB", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
                ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.neutral_target"},
    {ISP_EVAL_TRACE_MODULE_AF_QUERY, "A07", "AF query", "af_query", "isp_eval_trace_eval_af_query",
     "isp_eval_trace_af_query", "src/trace_af_query", "tests/trace_af_query", "docs/trace_af_query.md", "AF",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, "reference.af_target"},
    {ISP_EVAL_TRACE_MODULE_AF_WINDOW, "A08", "AF window/filter statistics", "af_window",
     "isp_eval_trace_eval_af_window", "isp_eval_trace_af_window", "src/trace_af_window", "tests/trace_af_window",
     "docs/trace_af_window.md", "AF", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB |
                                      ISP_EVAL_TRACE_FLAG_STATS,
     "reference.af_target"},
    {ISP_EVAL_TRACE_MODULE_AF_SEARCH, "A09", "AF search/tracking", "af_search", "isp_eval_trace_eval_af_search",
     "isp_eval_trace_af_search", "src/trace_af_search", "tests/trace_af_search", "docs/trace_af_search.md", "AF",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
         ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.af_target"},
    {ISP_EVAL_TRACE_MODULE_INIT_GAIN, "S01", "init/version/gain index", "init_gain",
     "isp_eval_trace_eval_init_gain", "isp_eval_trace_init_gain", "src/trace_init_gain", "tests/trace_init_gain",
     "docs/trace_init_gain.md", "S", TR_FLAGS_COMMON, "reference.expected_state"},
    {ISP_EVAL_TRACE_MODULE_BYPASS, "S02", "bypass", "bypass", "isp_eval_trace_eval_bypass", "isp_eval_trace_bypass",
     "src/trace_bypass", "tests/trace_bypass", "docs/trace_bypass.md", "S",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB, "reference.restore_reference"},
    {ISP_EVAL_TRACE_MODULE_IQ_LOAD, "S03", "IQ/calibration load", "iq_load", "isp_eval_trace_eval_iq_load",
     "isp_eval_trace_iq_load", "src/trace_iq_load", "tests/trace_iq_load", "docs/trace_iq_load.md", "S",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB, "reference.calibration_expected"},
    {ISP_EVAL_TRACE_MODULE_DUMMY, "S04", "DUMMY", "dummy", "isp_eval_trace_eval_dummy", "isp_eval_trace_dummy",
     "src/trace_dummy", "tests/trace_dummy", "docs/trace_dummy.md", "S",
     ISP_EVAL_TRACE_FLAG_LOG_FORMAT | ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY, NULL},
    {ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "S05", "day/night detection", "day_night", "isp_eval_trace_eval_day_night",
     "isp_eval_trace_day_night", "src/trace_day_night", "tests/trace_day_night", "docs/trace_day_night.md", "S",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS |
         ISP_EVAL_TRACE_FLAG_CONTROL,
     "reference.day_night_scene"},
};

const isp_eval_trace_module_info *isp_eval_trace_module_table(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(g_trace_modules) / sizeof(g_trace_modules[0]);
    }
    return g_trace_modules;
}

const isp_eval_trace_module_info *isp_eval_trace_module_find(isp_eval_trace_module module)
{
    size_t i;

    for (i = 0u; i < sizeof(g_trace_modules) / sizeof(g_trace_modules[0]); ++i) {
        if (g_trace_modules[i].module == module) {
            return &g_trace_modules[i];
        }
    }
    return NULL;
}

const char *isp_eval_trace_module_name(isp_eval_trace_module module)
{
    const isp_eval_trace_module_info *info = isp_eval_trace_module_find(module);

    return info != NULL ? info->token : "unknown";
}

const char *isp_eval_trace_module_id(isp_eval_trace_module module)
{
    const isp_eval_trace_module_info *info = isp_eval_trace_module_find(module);

    return info != NULL ? info->family_id : "unknown";
}

bool isp_eval_trace_module_from_name(const char *name, isp_eval_trace_module *out)
{
    size_t i;

    if (name == NULL || name[0] == '\0') {
        return false;
    }
    for (i = 0u; i < sizeof(g_trace_modules) / sizeof(g_trace_modules[0]); ++i) {
        if (strcmp(g_trace_modules[i].token, name) == 0) {
            if (out != NULL) {
                *out = g_trace_modules[i].module;
            }
            return true;
        }
    }
    return false;
}

const char *isp_eval_trace_check_kind_name(isp_eval_trace_check_kind kind)
{
    switch (kind) {
    case ISP_EVAL_TRACE_CHECK_LOG_FORMAT:
        return "log_format";
    case ISP_EVAL_TRACE_CHECK_CONTROLLED_AB:
        return "controlled_ab";
    case ISP_EVAL_TRACE_CHECK_HARDWARE_EVIDENCE:
        return "hardware_evidence";
    default:
        return "unknown";
    }
}

const char *isp_eval_trace_format_outcome_name(isp_eval_trace_format_outcome outcome)
{
    switch (outcome) {
    case ISP_EVAL_TRACE_FORMAT_UNVERIFIED:
        return "unverified";
    case ISP_EVAL_TRACE_FORMAT_VALID:
        return "valid";
    case ISP_EVAL_TRACE_FORMAT_INVALID:
        return "invalid";
    default:
        return "unknown";
    }
}

const char *isp_eval_trace_effect_outcome_name(isp_eval_trace_effect_outcome outcome)
{
    switch (outcome) {
    case ISP_EVAL_TRACE_EFFECT_UNVERIFIED:
        return "unverified";
    case ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE:
        return "no_significant_change";
    case ISP_EVAL_TRACE_EFFECT_IMPROVED:
        return "improved";
    case ISP_EVAL_TRACE_EFFECT_WORSE:
        return "worse";
    default:
        return "unknown";
    }
}

const char *isp_eval_trace_hw_outcome_name(isp_eval_trace_hw_outcome outcome)
{
    switch (outcome) {
    case ISP_EVAL_TRACE_HW_UNVERIFIED:
        return "unverified";
    case ISP_EVAL_TRACE_HW_CONFIRMED:
        return "confirmed";
    case ISP_EVAL_TRACE_HW_NOT_CONFIRMED:
        return "not_confirmed";
    case ISP_EVAL_TRACE_HW_CONTRADICTED:
        return "contradicted";
    default:
        return "unknown";
    }
}

const char *isp_eval_trace_tri_state_name(isp_eval_trace_tri_state state)
{
    switch (state) {
    case ISP_EVAL_TRACE_TRI_UNKNOWN:
        return "unknown";
    case ISP_EVAL_TRACE_TRI_YES:
        return "yes";
    case ISP_EVAL_TRACE_TRI_NO:
        return "no";
    default:
        return "unknown";
    }
}

void isp_eval_trace_result_init(isp_eval_trace_result *result, isp_eval_trace_module module)
{
    if (result == NULL) {
        return;
    }
    memset(result, 0, sizeof(*result));
    result->module = module;
    result->log_format = ISP_EVAL_TRACE_FORMAT_UNVERIFIED;
    result->controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    result->hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    result->side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
}

isp_eval_metric_result *isp_eval_trace_result_add_metric(isp_eval_trace_result *result, const char *id,
                                                         const char *label, isp_eval_metric_role role,
                                                         isp_eval_metric_direction direction, const char *unit)
{
    isp_eval_metric_result *metric;

    if (result == NULL || id == NULL || id[0] == '\0' || label == NULL || label[0] == '\0' || unit == NULL ||
        unit[0] == '\0') {
        return NULL;
    }
    if (result->metric_count >= (size_t)ISP_EVAL_MAX_METRICS) {
        return NULL;
    }
    metric = &result->metrics[result->metric_count];
    memset(metric, 0, sizeof(*metric));
    (void)snprintf(metric->id, sizeof(metric->id), "%s", id);
    (void)snprintf(metric->label, sizeof(metric->label), "%s", label);
    (void)snprintf(metric->unit, sizeof(metric->unit), "%s", unit);
    metric->role = role;
    metric->direction = direction;
    metric->valid = false;
    ++result->metric_count;
    return metric;
}
