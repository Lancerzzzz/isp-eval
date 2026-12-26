#include "qa_trace_expected.h"

#include <stdio.h>
#include <string.h>

#define TR_FLAGS_COMMON (ISP_EVAL_TRACE_FLAG_LOG_FORMAT | ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE)

#define TGT(id_, unit_, dir_) {id_, QT_ROLE_TARGET, unit_, dir_}
#define SFX(id_, unit_, dir_) {id_, QT_ROLE_SIDE_EFFECT, unit_, dir_}
#define SEM_CTRL_NORMAL "valid_observation:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=improved,side_effect=clean"
#define SEM_CTRL_SIDEFX "side_effect_cost:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=improved,side_effect=cost"
#define SEM_CTRL_NOCHANGE "no_significant_change:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=no_significant_change,side_effect=clean"
#define SEM_BYPASS_NORMAL "base_switch_restore_no_net_change:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=no_significant_change,side_effect=clean"
#define SEM_BYPASS_SIDEFX "readback_applied_mismatch:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,side_effect=from_input"
#define SEM_BYPASS_NOCHANGE "missing_independent_evidence:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,side_effect=from_input"
#define SEM_CAP_NORMAL "valid_capability_record:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,side_effect=clean"
#define SEM_CAP_SIDEFX "anomaly_record:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,side_effect=from_input"
#define SEM_CAP_NOCHANGE "insufficient_evidence:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,side_effect=from_input"
#define SEM_DUMMY "capability_only_never_improved:log_format=valid,hardware_evidence=unverified(synthetic_selfcheck),controlled_ab=unverified,reason=capability_only_unverified,side_effect=unmeasured"

#define CASE_CTRL_NORMAL {ISP_EVAL_TRACE_EFFECT_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN, QT_SIDE_FIXED}
#define CASE_CTRL_SIDEFX {ISP_EVAL_TRACE_EFFECT_IMPROVED, ISP_EVAL_SIDE_EFFECT_COST, QT_SIDE_FIXED}
#define CASE_CTRL_NOCHANGE {ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN, QT_SIDE_FIXED}
#define CASE_BYPASS_NORMAL {ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN, QT_SIDE_FIXED}
#define CASE_UNVERIFIED_CLEAN {ISP_EVAL_TRACE_EFFECT_UNVERIFIED, ISP_EVAL_SIDE_EFFECT_CLEAN, QT_SIDE_FIXED}
#define CASE_UNVERIFIED_DERIVED {ISP_EVAL_TRACE_EFFECT_UNVERIFIED, ISP_EVAL_SIDE_EFFECT_UNMEASURED, QT_SIDE_DERIVED}
#define CASE_DUMMY {ISP_EVAL_TRACE_EFFECT_UNVERIFIED, ISP_EVAL_SIDE_EFFECT_UNMEASURED, QT_SIDE_FIXED}
#define CASES_CTRL {CASE_CTRL_NORMAL, CASE_CTRL_SIDEFX, CASE_CTRL_NOCHANGE}
#define CASES_BYPASS {CASE_BYPASS_NORMAL, CASE_UNVERIFIED_DERIVED, CASE_UNVERIFIED_DERIVED}
#define CASES_CAP {CASE_UNVERIFIED_CLEAN, CASE_UNVERIFIED_DERIVED, CASE_UNVERIFIED_DERIVED}
#define CASES_DUMMY {CASE_DUMMY, CASE_DUMMY, CASE_DUMMY}

/*
 * Frozen 15-family table derived directly from docs/contract.md section 13.5
 * (never from evaluator/CLI output). metric directions are the conservative
 * semantics of each reported indicator (errors/latency/count/ratio lower is
 * better, capability/match/confirm flags higher is better); they are used to
 * compute independent expectations from parsed manifest/CSV input facts.
 */
static const qt_family_expect g_families[QT_FAMILY_COUNT] = {
    {ISP_EVAL_TRACE_MODULE_RGBIR, "I07", "RGBIR", "rgbir", "RGBIR", "reference.hardware_spec",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY | ISP_EVAL_TRACE_FLAG_SENSOR,
     QT_CLASS_CAPABILITY, 2,
     {TGT("ir_capability_flag", "flag", QT_DIR_HIGHER_IS_BETTER),
      TGT("ir_illumination_readback_flag", "flag", QT_DIR_HIGHER_IS_BETTER)},
     true, SFX("normal_mode_contamination_flag", "flag", QT_DIR_LOWER_IS_BETTER),
     SEM_CAP_NORMAL, SEM_CAP_SIDEFX, SEM_CAP_NOCHANGE, CASES_CAP},

    {ISP_EVAL_TRACE_MODULE_AE_STATS, "A01", "AE statistics", "ae_stats", "AE", "reference.target_luma",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, QT_CLASS_CONTROLLED_AB,
     2,
     {TGT("ae_luma_error", "code8", QT_DIR_LOWER_IS_BETTER),
      TGT("ae_stats_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("ae_clip_pct", "%", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AE_CONTROL, "A02", "AE control", "ae_control", "AE", "reference.target_luma",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("ae_settle_time_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("ae_luma_error", "code8", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("ae_oscillation_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AE_FLICKER, "A03", "AE anti-flicker", "ae_flicker", "AE", "reference.flicker_source",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("flicker_band_amplitude", "%", QT_DIR_LOWER_IS_BETTER),
      TGT("flicker_update_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("underexposure_pct", "%", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AE_POLICY, "A04", "AE policy/HDR/stabilizer", "ae_policy", "AE",
     "reference.target_luma",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("backlight_subject_error", "code8", QT_DIR_LOWER_IS_BETTER),
      TGT("strategy_settle_time_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("highlight_clip_pct", "%", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AWB_STATS, "A05", "AWB statistics", "awb_stats", "AWB", "reference.neutral_target",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, QT_CLASS_CONTROLLED_AB,
     2,
     {TGT("awb_chroma_error", "code8", QT_DIR_LOWER_IS_BETTER),
      TGT("awb_stats_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("neutral_cast_error", "code8", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AWB_CONTROL, "A06", "AWB control", "awb_control", "AWB", "reference.neutral_target",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("awb_settle_time_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("awb_chroma_error", "code8", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("awb_oscillation_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AF_QUERY, "A07", "AF query", "af_query", "AF", "reference.af_target",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, QT_CLASS_CONTROLLED_AB,
     2,
     {TGT("af_query_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("af_position_report_error", "steps", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("af_unexpected_move_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AF_WINDOW, "A08", "AF window/filter statistics", "af_window", "AF",
     "reference.af_target",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS, QT_CLASS_CONTROLLED_AB,
     2,
     {TGT("af_window_peak_ratio", "ratio", QT_DIR_HIGHER_IS_BETTER),
      TGT("af_window_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("af_window_leak_ratio", "ratio", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_AF_SEARCH, "A09", "AF search/tracking", "af_search", "AF", "reference.af_target",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("af_focus_time_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("af_focus_error", "steps", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("af_hunting_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_INIT_GAIN, "S01", "init/version/gain index", "init_gain", "S",
     "reference.expected_state", TR_FLAGS_COMMON, QT_CLASS_STATE_STATS, 3,
     {TGT("init_ready_time_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("version_match_flag", "flag", QT_DIR_HIGHER_IS_BETTER),
      TGT("gain_index_match_flag", "flag", QT_DIR_HIGHER_IS_BETTER)},
     true, SFX("unexpected_reset_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CAP_NORMAL, SEM_CAP_SIDEFX, SEM_CAP_NOCHANGE, CASES_CAP},

    {ISP_EVAL_TRACE_MODULE_BYPASS, "S02", "bypass", "bypass", "S", "reference.restore_reference",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB, QT_CLASS_CONTROLLED_AB, 3,
     {TGT("bypass_readback_confirm_flag", "flag", QT_DIR_HIGHER_IS_BETTER),
      TGT("restore_error", "code8", QT_DIR_LOWER_IS_BETTER),
      TGT("restore_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("bypass_artifact_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_BYPASS_NORMAL, SEM_BYPASS_SIDEFX, SEM_BYPASS_NOCHANGE, CASES_BYPASS},

    {ISP_EVAL_TRACE_MODULE_IQ_LOAD, "S03", "IQ/calibration load", "iq_load", "S",
     "reference.calibration_expected", TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB,
     QT_CLASS_CONTROLLED_AB, 3,
     {TGT("iq_load_confirm_flag", "flag", QT_DIR_HIGHER_IS_BETTER),
      TGT("calibration_match_flag", "flag", QT_DIR_HIGHER_IS_BETTER),
      TGT("sensitive_target_error", "code8", QT_DIR_LOWER_IS_BETTER)},
     true, SFX("calibration_artifact_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},

    {ISP_EVAL_TRACE_MODULE_DUMMY, "S04", "DUMMY", "dummy", "S", NULL,
     ISP_EVAL_TRACE_FLAG_LOG_FORMAT | ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY, QT_CLASS_DUMMY, 1,
     {TGT("dummy_interface_flag", "flag", QT_DIR_HIGHER_IS_BETTER)},
     false, {NULL, QT_ROLE_SIDE_EFFECT, NULL, QT_DIR_NONE},
     SEM_DUMMY, SEM_DUMMY, SEM_DUMMY, CASES_DUMMY},

    {ISP_EVAL_TRACE_MODULE_DAY_NIGHT, "S05", "day/night detection", "day_night", "S",
     "reference.day_night_scene",
     TR_FLAGS_COMMON | ISP_EVAL_TRACE_FLAG_CONTROLLED_AB | ISP_EVAL_TRACE_FLAG_STATS | ISP_EVAL_TRACE_FLAG_CONTROL,
     QT_CLASS_CONTROLLED_AB, 2,
     {TGT("day_night_switch_latency_ms", "ms", QT_DIR_LOWER_IS_BETTER),
      TGT("day_night_state_match_flag", "flag", QT_DIR_HIGHER_IS_BETTER)},
     true, SFX("day_night_chatter_count", "count", QT_DIR_LOWER_IS_BETTER),
     SEM_CTRL_NORMAL, SEM_CTRL_SIDEFX, SEM_CTRL_NOCHANGE, CASES_CTRL},
};

static const char *const k_negative_names[] = {
    "neg_bad_header",
    "neg_bad_column_count",
    "neg_manifest_nonfinite",
    "neg_no_events",
    "neg_wrong_time_basis",
    "neg_value_nonfinite",
    "neg_out_of_order_time",
    "neg_duplicate_arm_frame",
    "neg_scene_mismatch",
    "neg_unknown_event_ref",
    "neg_ineffective",
    "neg_readback_conflict",
    "neg_stable_target_failed",
    "neg_stable_event_unaligned",
    "neg_missing_values",
    "neg_short_log",
    "neg_hardware_unknown",
    "neg_missing_fields",
    "neg_missing_reference",
    "neg_invalid_reference",
    "neg_nonindependent_reference",
    "neg_ref_missing_reason_note",
    "neg_ref_missing_reason_required",
};

#define QT_COMMON_NEG_COUNT 18u
#define QT_REF_NEG_COUNT (sizeof(k_negative_names) / sizeof(k_negative_names[0]) - QT_COMMON_NEG_COUNT)

const qt_family_expect *qt_families(size_t *count)
{
    if (count != NULL) {
        *count = (size_t)QT_FAMILY_COUNT;
    }
    return g_families;
}

const qt_family_expect *qt_find_family(const char *token)
{
    size_t i;

    if (token == NULL) {
        return NULL;
    }
    for (i = 0; i < (size_t)QT_FAMILY_COUNT; ++i) {
        if (strcmp(g_families[i].token, token) == 0) {
            return &g_families[i];
        }
    }
    return NULL;
}

const qt_family_expect *qt_find_family_by_module(isp_eval_trace_module module)
{
    size_t i;

    for (i = 0; i < (size_t)QT_FAMILY_COUNT; ++i) {
        if (g_families[i].module == module) {
            return &g_families[i];
        }
    }
    return NULL;
}

const char *qt_behavior_suffix(qt_behavior behavior)
{
    switch (behavior) {
    case QT_BEHAVIOR_NORMAL:
        return "";
    case QT_BEHAVIOR_SIDEFX:
        return "_sidefx";
    case QT_BEHAVIOR_NOCHANGE:
        return "_nochange";
    default:
        return "";
    }
}

const char *qt_behavior_name(qt_behavior behavior)
{
    switch (behavior) {
    case QT_BEHAVIOR_NORMAL:
        return "normal";
    case QT_BEHAVIOR_SIDEFX:
        return "sidefx";
    case QT_BEHAVIOR_NOCHANGE:
        return "nochange";
    default:
        return "unknown";
    }
}

const char *qt_family_class_name(qt_family_class family_class)
{
    switch (family_class) {
    case QT_CLASS_CONTROLLED_AB:
        return "controlled_ab";
    case QT_CLASS_CAPABILITY:
        return "capability_hardware";
    case QT_CLASS_STATE_STATS:
        return "state_stats";
    case QT_CLASS_DUMMY:
        return "dummy_capability_only";
    default:
        return "unknown";
    }
}

const char *qt_role_name(qt_metric_role role)
{
    switch (role) {
    case QT_ROLE_TARGET:
        return "target";
    case QT_ROLE_SIDE_EFFECT:
        return "side_effect";
    default:
        return "unknown";
    }
}

const char *qt_direction_name(qt_direction direction)
{
    switch (direction) {
    case QT_DIR_LOWER_IS_BETTER:
        return "lower_is_better";
    case QT_DIR_HIGHER_IS_BETTER:
        return "higher_is_better";
    case QT_DIR_NONE:
        return "none";
    default:
        return "unknown";
    }
}

const qt_metric_expect *qt_family_find_metric(const qt_family_expect *family, const char *id)
{
    size_t i;

    if (family == NULL || id == NULL || id[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < family->target_count; ++i) {
        if (strcmp(family->targets[i].id, id) == 0) {
            return &family->targets[i];
        }
    }
    if (family->has_side_effect_metric && strcmp(family->side_effect.id, id) == 0) {
        return &family->side_effect;
    }
    return NULL;
}

const qt_metric_expect *qt_family_find_target(const qt_family_expect *family, const char *id)
{
    size_t i;

    if (family == NULL || id == NULL || id[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < family->target_count; ++i) {
        if (strcmp(family->targets[i].id, id) == 0) {
            return &family->targets[i];
        }
    }
    return NULL;
}

const qt_case_expect *qt_case_expectation(const qt_family_expect *family, qt_behavior behavior)
{
    if (family == NULL || (int)behavior < 0 || (int)behavior >= QT_BEHAVIOR_COUNT) {
        return NULL;
    }
    return &family->cases[(int)behavior];
}

static const qt_input_column k_raw_inputs_a01[] = {
    {"ae_stats_reported_luma", "code8"},
    {"ae_stats_observed_luma", "code8"},
    {"ae_stats_latency_ms", "ms"},
    {"ae_stats_clip_pct", "%"},
};
static const qt_input_column k_raw_inputs_a02[] = {{"ae_control_luma", "code8"}};
static const qt_input_column k_raw_inputs_a03[] = {
    {"ae_flicker_band_luma", "code8"},
    {"ae_flicker_stripe_delta", "code8"},
    {"ae_flicker_update_latency_ms", "ms"},
    {"ae_flicker_underexposure_pct", "%"},
};
static const qt_input_column k_raw_inputs_a04[] = {
    {"ae_policy_subject_luma", "code8"},
    {"ae_policy_highlight_luma", "code8"},
    {"ae_policy_highlight_clip_pct", "%"},
};
static const qt_input_column k_raw_inputs_a06[] = {{"awb_chroma_error", "code8"}};
static const qt_input_column k_raw_inputs_a07[] = {
    {"af_query_request_ms", "ms"},
    {"af_query_response_ms", "ms"},
    {"af_position_reported_steps", "steps"},
    {"af_motor_position_steps", "steps"},
};
static const qt_input_column k_raw_inputs_a08[] = {
    {"af_window_start_steps", "steps"},
    {"af_window_end_steps", "steps"},
    {"af_window_in_peak", "ratio"},
    {"af_window_total_peak", "ratio"},
    {"af_window_out_energy", "ratio"},
    {"af_window_total_energy", "ratio"},
};
static const qt_input_column k_raw_inputs_a09[] = {{"af_motor_position_steps", "steps"}};

const qt_input_column *qt_family_input_columns(const qt_family_expect *family, size_t *count)
{
    if (count != NULL) {
        *count = 0u;
    }
    if (family == NULL) {
        return NULL;
    }
    if (strcmp(family->token, "ae_stats") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a01) / sizeof(k_raw_inputs_a01[0]);
        }
        return k_raw_inputs_a01;
    }
    if (strcmp(family->token, "ae_control") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a02) / sizeof(k_raw_inputs_a02[0]);
        }
        return k_raw_inputs_a02;
    }
    if (strcmp(family->token, "ae_flicker") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a03) / sizeof(k_raw_inputs_a03[0]);
        }
        return k_raw_inputs_a03;
    }
    if (strcmp(family->token, "ae_policy") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a04) / sizeof(k_raw_inputs_a04[0]);
        }
        return k_raw_inputs_a04;
    }
    if (strcmp(family->token, "awb_control") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a06) / sizeof(k_raw_inputs_a06[0]);
        }
        return k_raw_inputs_a06;
    }
    if (strcmp(family->token, "af_query") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a07) / sizeof(k_raw_inputs_a07[0]);
        }
        return k_raw_inputs_a07;
    }
    if (strcmp(family->token, "af_window") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a08) / sizeof(k_raw_inputs_a08[0]);
        }
        return k_raw_inputs_a08;
    }
    if (strcmp(family->token, "af_search") == 0) {
        if (count != NULL) {
            *count = sizeof(k_raw_inputs_a09) / sizeof(k_raw_inputs_a09[0]);
        }
        return k_raw_inputs_a09;
    }
    return NULL;
}

int qt_family_has_raw_inputs(const qt_family_expect *family)
{
    size_t count = 0u;
    return qt_family_input_columns(family, &count) != NULL && count > 0u;
}

static int expected_fail(char *err, size_t err_size, const char *message)
{
    if (err != NULL && err_size > 0) {
        (void)snprintf(err, err_size, "%s", message);
    }
    return -1;
}

int qt_expected_validate(char *err, size_t err_size)
{
    static const char *const family_ids[QT_FAMILY_COUNT] = {
        "I07", "A01", "A02", "A03", "A04", "A05", "A06", "A07", "A08", "A09",
        "S01", "S02", "S03", "S04", "S05"};
    static const char *const tokens[QT_FAMILY_COUNT] = {
        "rgbir", "ae_stats", "ae_control", "ae_flicker", "ae_policy", "awb_stats", "awb_control",
        "af_query", "af_window", "af_search", "init_gain", "bypass", "iq_load", "dummy", "day_night"};
    static const char *const groups[QT_FAMILY_COUNT] = {
        "RGBIR", "AE", "AE", "AE", "AE", "AWB", "AWB", "AF", "AF", "AF", "S", "S", "S", "S", "S"};
    const isp_eval_trace_module_info *pub_table;
    size_t pub_count = 0;
    size_t i;
    size_t j;
    size_t total_targets = 0;
    size_t total_sidefx = 0;
    size_t neg_total = 0;
    size_t improved_cases = 0;
    size_t nochange_cases = 0;
    size_t unverified_cases = 0;
    size_t fixed_clean_cases = 0;
    size_t fixed_cost_cases = 0;
    size_t fixed_unmeasured_cases = 0;
    size_t derived_cases = 0;

    if (err != NULL && err_size > 0) {
        err[0] = '\0';
    }
    pub_table = isp_eval_trace_module_table(&pub_count);
    if (pub_table == NULL || pub_count != (size_t)QT_FAMILY_COUNT) {
        return expected_fail(err, err_size, "public trace module table is not 15 families");
    }
    if (ISP_EVAL_TRACE_SCHEMA_VERSION != 1u || ISP_EVAL_TRACE_CSV_CORE_COLUMNS != 22u ||
        strcmp(ISP_EVAL_TRACE_TIME_BASIS, "relative_ms") != 0) {
        return expected_fail(err, err_size, "public trace schema/header constants changed");
    }
    if (ISP_EVAL_TRACE_CSV_HEADER == NULL ||
        strcmp(ISP_EVAL_TRACE_CSV_HEADER,
               "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
               "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
               "reference_present,reference_valid,reference_independent,reference_missing,missing_fields") != 0) {
        return expected_fail(err, err_size, "fixed 22-column trace CSV header changed");
    }

    for (i = 0; i < (size_t)QT_FAMILY_COUNT; ++i) {
        const qt_family_expect *f = &g_families[i];
        const isp_eval_trace_module_info *info = &pub_table[i];
        char expected_fn[96];
        char expected_target[96];
        char expected_src[128];
        char expected_tests[128];
        char expected_docs[128];

        if (f->module != (isp_eval_trace_module)(i + 1u) || info->module != f->module) {
            return expected_fail(err, err_size, "family module enum/order mismatch");
        }
        if (strcmp(f->family_id, family_ids[i]) != 0 || strcmp(f->token, tokens[i]) != 0 ||
            strcmp(f->group, groups[i]) != 0) {
            return expected_fail(err, err_size, "family id/token/group order mismatch");
        }
        if (info->family_id == NULL || strcmp(info->family_id, f->family_id) != 0 ||
            info->token == NULL || strcmp(info->token, f->token) != 0 ||
            info->group == NULL || strcmp(info->group, f->group) != 0 ||
            info->display_name == NULL || info->display_name[0] == '\0') {
            return expected_fail(err, err_size, "public module table metadata mismatch");
        }
        (void)snprintf(expected_fn, sizeof(expected_fn), "isp_eval_trace_eval_%s", f->token);
        (void)snprintf(expected_target, sizeof(expected_target), "isp_eval_trace_%s", f->token);
        (void)snprintf(expected_src, sizeof(expected_src), "src/trace_%s", f->token);
        (void)snprintf(expected_tests, sizeof(expected_tests), "tests/trace_%s", f->token);
        (void)snprintf(expected_docs, sizeof(expected_docs), "docs/trace_%s.md", f->token);
        if (info->function_name == NULL || strcmp(info->function_name, expected_fn) != 0 ||
            info->target_name == NULL || strcmp(info->target_name, expected_target) != 0 ||
            info->src_dir == NULL || strcmp(info->src_dir, expected_src) != 0 ||
            info->tests_dir == NULL || strcmp(info->tests_dir, expected_tests) != 0 ||
            info->docs_path == NULL || strcmp(info->docs_path, expected_docs) != 0) {
            return expected_fail(err, err_size, "public module path/function/target mismatch");
        }
        if (info->flags != f->flags) {
            return expected_fail(err, err_size, "public module flags differ from frozen expectation");
        }
        if (f->required_reference == NULL) {
            if (info->required_reference != NULL) {
                return expected_fail(err, err_size, "DUMMY must not require a reference");
            }
        } else if (info->required_reference == NULL ||
                   strcmp(info->required_reference, f->required_reference) != 0) {
            return expected_fail(err, err_size, "required reference differs from public module table");
        }
        if (f->family_class == QT_CLASS_DUMMY) {
            if ((f->flags & ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY) == 0u ||
                (f->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) != 0u ||
                (f->flags & ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE) != 0u || f->has_side_effect_metric ||
                info->required_reference != NULL) {
                return expected_fail(err, err_size, "DUMMY must be capability-only without quality/hardware pass");
            }
        }
        if (f->family_class == QT_CLASS_CONTROLLED_AB &&
            (f->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) == 0u) {
            return expected_fail(err, err_size, "controlled class lacks CONTROLLED_AB flag");
        }
        if (f->normal_semantics == NULL || f->sidefx_semantics == NULL ||
            f->nochange_semantics == NULL || f->normal_semantics[0] == '\0' ||
            f->sidefx_semantics[0] == '\0' || f->nochange_semantics[0] == '\0') {
            return expected_fail(err, err_size, "family missing frozen case semantics");
        }
        if (f->family_class == QT_CLASS_CONTROLLED_AB) {
            if (strcmp(f->token, "bypass") == 0) {
                if (f->cases[0].controlled_ab != ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE ||
                    f->cases[0].side_effect != ISP_EVAL_SIDE_EFFECT_CLEAN ||
                    f->cases[0].side_mode != QT_SIDE_FIXED ||
                    f->cases[1].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                    f->cases[1].side_mode != QT_SIDE_DERIVED ||
                    f->cases[2].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                    f->cases[2].side_mode != QT_SIDE_DERIVED ||
                    strstr(f->normal_semantics, "base_switch_restore_no_net_change") == NULL ||
                    strstr(f->sidefx_semantics, "readback_applied_mismatch") == NULL ||
                    strstr(f->nochange_semantics, "missing_independent_evidence") == NULL) {
                    return expected_fail(err, err_size, "S02 bypass frozen matrix inconsistent");
                }
            } else if (f->cases[0].controlled_ab != ISP_EVAL_TRACE_EFFECT_IMPROVED ||
                       f->cases[0].side_effect != ISP_EVAL_SIDE_EFFECT_CLEAN ||
                       f->cases[0].side_mode != QT_SIDE_FIXED ||
                       f->cases[1].controlled_ab != ISP_EVAL_TRACE_EFFECT_IMPROVED ||
                       f->cases[1].side_effect != ISP_EVAL_SIDE_EFFECT_COST ||
                       f->cases[1].side_mode != QT_SIDE_FIXED ||
                       f->cases[2].controlled_ab != ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE ||
                       f->cases[2].side_effect != ISP_EVAL_SIDE_EFFECT_CLEAN ||
                       f->cases[2].side_mode != QT_SIDE_FIXED ||
                       strstr(f->normal_semantics, "controlled_ab=improved") == NULL ||
                       strstr(f->sidefx_semantics, "controlled_ab=improved") == NULL ||
                       strstr(f->sidefx_semantics, "side_effect=cost") == NULL ||
                       strstr(f->nochange_semantics, "controlled_ab=no_significant_change") == NULL) {
                    return expected_fail(err, err_size, "controlled family frozen matrix inconsistent");
                }
            if (strstr(f->normal_semantics, "hardware_evidence=unverified(synthetic_selfcheck)") == NULL ||
                strstr(f->sidefx_semantics, "hardware_evidence=unverified(synthetic_selfcheck)") == NULL ||
                strstr(f->nochange_semantics, "hardware_evidence=unverified(synthetic_selfcheck)") == NULL) {
                return expected_fail(err, err_size, "controlled family synthetic hardware semantics inconsistent");
            }
        } else if (f->family_class == QT_CLASS_CAPABILITY || f->family_class == QT_CLASS_STATE_STATS) {
            if (f->cases[0].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[0].side_effect != ISP_EVAL_SIDE_EFFECT_CLEAN ||
                f->cases[0].side_mode != QT_SIDE_FIXED ||
                f->cases[1].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[1].side_mode != QT_SIDE_DERIVED ||
                f->cases[2].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[2].side_mode != QT_SIDE_DERIVED ||
                strstr(f->normal_semantics, "valid_capability_record") == NULL ||
                strstr(f->sidefx_semantics, "anomaly_record") == NULL ||
                strstr(f->nochange_semantics, "insufficient_evidence") == NULL ||
                strstr(f->normal_semantics, "controlled_ab=unverified") == NULL ||
                strstr(f->normal_semantics, "hardware_evidence=unverified(synthetic_selfcheck)") == NULL ||
                strstr(f->normal_semantics, "side_effect=clean") == NULL ||
                strstr(f->sidefx_semantics, "controlled_ab=unverified") == NULL ||
                strstr(f->nochange_semantics, "controlled_ab=unverified") == NULL) {
                return expected_fail(err, err_size, "capability/state family frozen semantics inconsistent");
            }
        } else if (f->family_class == QT_CLASS_DUMMY) {
            if (strstr(f->normal_semantics, "capability_only_never_improved") == NULL ||
                strstr(f->normal_semantics, "capability_only_unverified") == NULL ||
                strstr(f->normal_semantics, "hardware_evidence=unverified") == NULL ||
                strstr(f->normal_semantics, "side_effect=unmeasured") == NULL ||
                strcmp(f->sidefx_semantics, SEM_DUMMY) != 0 ||
                strcmp(f->nochange_semantics, SEM_DUMMY) != 0 ||
                f->cases[0].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[1].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[2].controlled_ab != ISP_EVAL_TRACE_EFFECT_UNVERIFIED ||
                f->cases[0].side_effect != ISP_EVAL_SIDE_EFFECT_UNMEASURED ||
                f->cases[1].side_effect != ISP_EVAL_SIDE_EFFECT_UNMEASURED ||
                f->cases[2].side_effect != ISP_EVAL_SIDE_EFFECT_UNMEASURED ||
                f->cases[0].side_mode != QT_SIDE_FIXED || f->cases[1].side_mode != QT_SIDE_FIXED ||
                f->cases[2].side_mode != QT_SIDE_FIXED) {
                return expected_fail(err, err_size, "DUMMY frozen semantics inconsistent");
            }
        }
        for (j = 0; j < (size_t)QT_BEHAVIOR_COUNT; ++j) {
            const qt_case_expect *ce = &f->cases[j];
            if (ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_IMPROVED) {
                ++improved_cases;
            } else if (ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE) {
                ++nochange_cases;
            } else if (ce->controlled_ab == ISP_EVAL_TRACE_EFFECT_UNVERIFIED) {
                ++unverified_cases;
            } else {
                return expected_fail(err, err_size, "case matrix has invalid controlled_ab outcome");
            }
            if (ce->side_mode == QT_SIDE_DERIVED) {
                ++derived_cases;
            } else if (ce->side_effect == ISP_EVAL_SIDE_EFFECT_CLEAN) {
                ++fixed_clean_cases;
            } else if (ce->side_effect == ISP_EVAL_SIDE_EFFECT_COST) {
                ++fixed_cost_cases;
            } else if (ce->side_effect == ISP_EVAL_SIDE_EFFECT_UNMEASURED) {
                ++fixed_unmeasured_cases;
            } else {
                return expected_fail(err, err_size, "case matrix has invalid side_effect outcome");
            }
        }
        if (f->family_class != QT_CLASS_CONTROLLED_AB &&
            (f->flags & ISP_EVAL_TRACE_FLAG_CONTROLLED_AB) != 0u) {
            return expected_fail(err, err_size, "non-controlled class has CONTROLLED_AB flag");
        }
        if (f->target_count == 0u || f->target_count > 4u) {
            return expected_fail(err, err_size, "invalid target metric count");
        }
        for (j = 0; j < f->target_count; ++j) {
            const qt_metric_expect *m = &f->targets[j];
            if (m->id == NULL || m->id[0] == '\0' || m->unit == NULL || m->unit[0] == '\0' ||
                m->role != QT_ROLE_TARGET) {
                return expected_fail(err, err_size, "invalid target metric entry");
            }
            if (j > 0u && strcmp(f->targets[j - 1u].id, m->id) == 0) {
                return expected_fail(err, err_size, "duplicate target metric id");
            }
            ++total_targets;
        }
        if (f->has_side_effect_metric) {
            const qt_metric_expect *m = &f->side_effect;
            if (m->id == NULL || m->id[0] == '\0' || m->unit == NULL || m->unit[0] == '\0' ||
                m->role != QT_ROLE_SIDE_EFFECT) {
                return expected_fail(err, err_size, "invalid side-effect metric entry");
            }
            for (j = 0; j < f->target_count; ++j) {
                if (strcmp(f->targets[j].id, m->id) == 0) {
                    return expected_fail(err, err_size, "side-effect metric overlaps target metric");
                }
            }
            ++total_sidefx;
        } else if (f->family_class != QT_CLASS_DUMMY) {
            return expected_fail(err, err_size, "non-DUMMY family lacks side-effect metric");
        }
        neg_total += qt_negative_count_for_family(f);
    }
    for (i = 0; i < (size_t)QT_FAMILY_COUNT; ++i) {
        for (j = i + 1u; j < (size_t)QT_FAMILY_COUNT; ++j) {
            if (strcmp(g_families[i].token, g_families[j].token) == 0 ||
                strcmp(g_families[i].family_id, g_families[j].family_id) == 0 ||
                g_families[i].module == g_families[j].module) {
                return expected_fail(err, err_size, "duplicate family identity");
            }
        }
    }
    if (total_targets != 32u || total_sidefx != 14u || neg_total != 340u ||
        improved_cases != 22u || nochange_cases != 12u || unverified_cases != 11u ||
        fixed_clean_cases != 25u || fixed_cost_cases != 11u || fixed_unmeasured_cases != 3u ||
        derived_cases != 6u) {
        return expected_fail(err, err_size, "frozen metric/negative totals changed");
    }
    (void)total_targets;
    (void)total_sidefx;
    return 0;
}

size_t qt_negative_count_for_family(const qt_family_expect *family)
{
    if (family == NULL) {
        return 0u;
    }
    if (family->required_reference == NULL) {
        return QT_COMMON_NEG_COUNT;
    }
    return QT_COMMON_NEG_COUNT + QT_REF_NEG_COUNT;
}

size_t qt_negative_total(void)
{
    size_t i;
    size_t total = 0u;

    for (i = 0; i < (size_t)QT_FAMILY_COUNT; ++i) {
        total += qt_negative_count_for_family(&g_families[i]);
    }
    return total;
}

const char *qt_negative_name_for_family(const qt_family_expect *family, size_t index)
{
    if (family == NULL || index >= qt_negative_count_for_family(family)) {
        return NULL;
    }
    return k_negative_names[index];
}
