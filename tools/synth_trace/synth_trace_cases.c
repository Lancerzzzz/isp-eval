/*
 * v0.5 synthetic trace fixture catalogue, ownership-safe output handling and
 * public generator API for isp_eval_synth_trace.
 *
 * The catalogue defines 15 trace families (I07, A01-A09, S01-S05) x exactly
 * three canonical cases: base, sidefx and nochange (45 cases total). Every
 * fixture is trace_schema 1, provenance synthetic_selfcheck, uses scene
 * relative time and is explicitly not a real device record.
 *
 * Observation columns are RAW per-frame measurements defined by each family's
 * docs/trace_<token>.md (brightness/latency/stripe/request/response/motor/
 * window energy/chroma error/etc.), NOT the final §13.5 evaluator metrics.
 * Known facts and expectations are defined in docs/synth_trace.md and
 * tests/synth_trace/test_synth_trace.c; no analyzer/evaluator output is
 * consulted by this generator.
 */

#include "synth_trace.h"
#include "synth_trace_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define SYNTH_TRACE_MKDIR(path) _mkdir(path)
#else
#include <unistd.h>
#define SYNTH_TRACE_MKDIR(path) mkdir((path), 0755)
#endif

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

enum {
    FAM_RGBIR = 0,
    FAM_AE_STATS,
    FAM_AE_CONTROL,
    FAM_AE_FLICKER,
    FAM_AE_POLICY,
    FAM_AWB_STATS,
    FAM_AWB_CONTROL,
    FAM_AF_QUERY,
    FAM_AF_WINDOW,
    FAM_AF_SEARCH,
    FAM_INIT_GAIN,
    FAM_BYPASS,
    FAM_IQ_LOAD,
    FAM_DUMMY,
    FAM_DAY_NIGHT
};

/* Explicit post-event raw trajectories for families whose evaluators derive
 * settle time / convergence / oscillation metrics from per-frame measurements. */
static const double k_ae_control_a[8] = {68.0, 68.0, 68.0, 68.0, 68.0, 68.0, 128.0, 128.0};
static const double k_ae_control_b_base[8] = {110.0, 120.0, 126.0, 124.0, 125.0, 126.0, 127.0, 126.0};
static const double k_ae_control_b_sidefx[8] = {132.0, 122.0, 132.0, 122.0, 132.0, 122.0, 132.0, 122.0};

static const double k_ae_policy_a[8] = {180.0, 180.0, 180.0, 180.0, 180.0, 180.0, 120.0, 120.0};
static const double k_ae_policy_b_base[8] = {132.0, 126.0, 124.0, 123.0, 124.0, 123.0, 124.0, 123.0};

static const double k_awb_control_a[8] = {14.0, 12.0, 10.0, 8.0, 6.0, 4.0, 2.0, 1.0};
static const double k_awb_control_b_base[8] = {9.0, 6.0, 2.0, 1.5, 1.2, 1.0, 0.8, 0.6};
static const double k_awb_control_b_sidefx[8] = {9.0, 4.0, 8.0, 2.0, 1.5, 1.0, 0.8, 0.6};

static const double k_af_search_a[10] = {320.0, 320.0, 320.0, 300.0, 280.0, 260.0, 252.0, 700.0, 670.0, 652.0};
static const double k_af_search_b_base[10] = {260.0, 260.0, 260.0, 250.0, 250.0, 250.0, 250.0, 640.0, 650.0, 650.0};
static const double k_af_search_b_sidefx[10] = {270.0, 270.0, 270.0, 230.0, 250.0, 250.0, 250.0, 640.0, 660.0, 650.0};

/*
 * Family table order matches docs/contract.md section 13.5 (I07, A01..A09,
 * S01..S05). Raw observation columns/units follow each docs/trace_<token>.md.
 * a_values/b_values provide whole-arm constant raw observations per variant;
 * trajectory families override their per-frame raw series in
 * synth_trace_raw_value() below.
 */
static const synth_trace_family_spec g_families[SYNTH_TRACE_FAMILY_COUNT] = {
    /* ---------------------------- I07 RGBIR ---------------------------- */
    {
        .token = "rgbir",
        .family_id = "I07",
        .cls = SYNTH_TRACE_CLASS_RGBIR,
        .arm_a_config = "rgbir=off",
        .arm_b_config = "rgbir=on",
        .event_id = {"ir_illumination_on", "ir_capability_query"},
        .event_kind = {"perturbation", "capability"},
        .scenes = {"rgbir_ir_capability_observed", "rgbir_illumination_not_effective_contamination",
                   "rgbir_missing_hardware_spec_insufficient_evidence"},
        .ref_name = "hardware_spec",
        .ref = {.present_valid = true,
                .kind = "hardware_spec",
                .source = "synthetic_reference/rgbir/hardware_spec_sheet",
                .expected = "rgbir_sensor_ir_capability_850nm_spec",
                .has_value = false,
                .value = 0.0,
                .unit = ""},
        .ref_missing_reason = "hardware_spec_not_provided_for_synthetic_insufficient_evidence_probe",
        .value_count = 3u,
        .value_names = {"ir_capability_flag", "ir_illumination_readback_flag", "normal_mode_contamination_flag"},
        .value_units = {"flag", "flag", "flag"},
        .a_values = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}},
        .b_values = {{1.0, 1.0, 0.0}, {1.0, 0.0, 1.0}, {0.0, 0.0, 0.0}},
    },
    /* --------------------------- A01 AE stats -------------------------- */
    {
        .token = "ae_stats",
        .family_id = "A01",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "ae_stats=off",
        .arm_b_config = "ae_stats=on",
        .event_id = {"occlusion_applied", "stats_query"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"ae_stats_occlusion_stats_correct", "ae_stats_occlusion_stats_correct_clip_cost",
                   "ae_stats_occlusion_no_change"},
        .ref_name = "target_luma",
        .ref = {.present_valid = true,
                .kind = "target_luma",
                .source = "synthetic_reference/ae_stats/target_luma",
                .expected = "target_luma_code8_128",
                .has_value = true,
                .value = 128.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 4u,
        .value_names = {"ae_stats_reported_luma", "ae_stats_observed_luma", "ae_stats_latency_ms",
                        "ae_stats_clip_pct"},
        .value_units = {"code8", "code8", "ms", "%"},
        .a_values = {{87.0, 86.0, 180.0, 4.0}, {87.0, 86.0, 180.0, 4.0}, {87.0, 86.0, 180.0, 4.0}},
        .b_values = {{117.0, 116.0, 120.0, 4.0},
                     {117.0, 116.0, 120.0, 22.0},
                     {87.0, 86.0, 180.0, 4.0}},
    },
    /* -------------------------- A02 AE control ------------------------- */
    {
        .token = "ae_control",
        .family_id = "A02",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "ae_control=off",
        .arm_b_config = "ae_control=on",
        .event_id = {"light_step", "settle_check"},
        .event_kind = {"perturbation", "settle"},
        .scenes = {"ae_control_light_step_settled", "ae_control_light_step_oscillation_cost",
                   "ae_control_light_step_no_change"},
        .ref_name = "target_luma",
        .ref = {.present_valid = true,
                .kind = "target_luma",
                .source = "synthetic_reference/ae_control/target_luma",
                .expected = "target_luma_after_light_step_code8_128",
                .has_value = true,
                .value = 128.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 1u,
        .value_names = {"ae_control_luma"},
        .value_units = {"code8"},
        .a_values = {{68.0}, {68.0}, {68.0}},
        .b_values = {{110.0}, {132.0}, {68.0}},
    },
    /* ------------------------- A03 AE anti-flicker --------------------- */
    {
        .token = "ae_flicker",
        .family_id = "A03",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "ae_flicker=off",
        .arm_b_config = "ae_flicker=on",
        .event_id = {"flicker_on", "settle_check"},
        .event_kind = {"perturbation", "settle"},
        .scenes = {"ae_flicker_50hz_band_reduced", "ae_flicker_50hz_underexposure_cost",
                   "ae_flicker_50hz_no_change"},
        .ref_name = "flicker_source",
        .ref = {.present_valid = true,
                .kind = "flicker_source",
                .source = "synthetic_reference/ae_flicker/flicker_source_50hz",
                .expected = "flicker_50hz_reference_record",
                .has_value = true,
                .value = 50.0,
                .unit = "Hz"},
        .ref_missing_reason = "",
        .value_count = 4u,
        .value_names = {"ae_flicker_band_luma", "ae_flicker_stripe_delta", "ae_flicker_update_latency_ms",
                        "ae_flicker_underexposure_pct"},
        .value_units = {"code8", "code8", "ms", "%"},
        .a_values = {{120.0, 24.0, 220.0, 8.0}, {120.0, 24.0, 220.0, 8.0}, {120.0, 24.0, 220.0, 8.0}},
        .b_values = {{120.0, 0.0, 90.0, 7.0},
                     {120.0, 0.0, 90.0, 24.0},
                     {120.0, 24.0, 220.0, 8.0}},
    },
    /* ---------------------- A04 AE policy/HDR/stabilizer --------------- */
    {
        .token = "ae_policy",
        .family_id = "A04",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "ae_policy=off",
        .arm_b_config = "ae_policy=on",
        .event_id = {"backlight_on", "settle_check"},
        .event_kind = {"perturbation", "settle"},
        .scenes = {"ae_policy_backlight_subject_recovered", "ae_policy_backlight_highlight_clip_cost",
                   "ae_policy_backlight_no_change"},
        .ref_name = "target_luma",
        .ref = {.present_valid = true,
                .kind = "target_luma",
                .source = "synthetic_reference/ae_policy/backlight_target",
                .expected = "backlight_subject_target_code8_120",
                .has_value = true,
                .value = 120.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 3u,
        .value_names = {"ae_policy_subject_luma", "ae_policy_highlight_luma", "ae_policy_highlight_clip_pct"},
        .value_units = {"code8", "code8", "%"},
        .a_values = {{180.0, 180.0, 6.0}, {180.0, 180.0, 6.0}, {180.0, 180.0, 6.0}},
        .b_values = {{132.0, 180.0, 5.0}, {132.0, 180.0, 23.0}, {180.0, 180.0, 6.0}},
    },
    /* --------------------------- A05 AWB stats ------------------------- */
    {
        .token = "awb_stats",
        .family_id = "A05",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "awb_stats=off",
        .arm_b_config = "awb_stats=on",
        .event_id = {"light_warm_to_cool", "stats_query"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"awb_stats_neutral_observed", "awb_stats_neutral_cast_cost", "awb_stats_no_change"},
        .ref_name = "neutral_target",
        .ref = {.present_valid = true,
                .kind = "neutral_target",
                .source = "synthetic_reference/awb_stats/neutral_gray_card",
                .expected = "neutral_gray_rgb_128_128_128",
                .has_value = true,
                .value = 128.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 3u,
        .value_names = {"awb_chroma_error", "awb_stats_latency_ms", "neutral_cast_error"},
        .value_units = {"code8", "ms", "code8"},
        .a_values = {{36.0, 170.0, 3.0}, {36.0, 170.0, 3.0}, {36.0, 170.0, 3.0}},
        .b_values = {{9.0, 110.0, 3.0}, {9.0, 110.0, 19.0}, {36.0, 170.0, 3.0}},
    },
    /* -------------------------- A06 AWB control ------------------------ */
    {
        .token = "awb_control",
        .family_id = "A06",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "awb_control=off",
        .arm_b_config = "awb_control=on",
        .event_id = {"light_change", "settle_check"},
        .event_kind = {"perturbation", "settle"},
        .scenes = {"awb_control_neutral_settled", "awb_control_oscillation_cost", "awb_control_no_change"},
        .ref_name = "neutral_target",
        .ref = {.present_valid = true,
                .kind = "neutral_target",
                .source = "synthetic_reference/awb_control/neutral_gray_card",
                .expected = "neutral_gray_after_light_change",
                .has_value = true,
                .value = 128.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 1u,
        .value_names = {"awb_chroma_error"},
        .value_units = {"code8"},
        .a_values = {{14.0}, {14.0}, {14.0}},
        .b_values = {{9.0}, {9.0}, {14.0}},
    },
    /* ---------------------------- A07 AF query ------------------------- */
    {
        .token = "af_query",
        .family_id = "A07",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "af_query=off",
        .arm_b_config = "af_query=on",
        .event_id = {"target_distance_change", "af_query"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"af_query_position_reported", "af_query_unexpected_move_cost", "af_query_no_change"},
        .ref_name = "af_target",
        .ref = {.present_valid = true,
                .kind = "af_target",
                .source = "synthetic_reference/af_query/target_distance_420_steps",
                .expected = "af_target_distance_420_steps",
                .has_value = true,
                .value = 420.0,
                .unit = "steps"},
        .ref_missing_reason = "",
        .value_count = 4u,
        .value_names = {"af_query_request_ms", "af_query_response_ms", "af_position_reported_steps",
                        "af_motor_position_steps"},
        .value_units = {"ms", "ms", "steps", "steps"},
        .a_values = {{1000.0, 1180.0, 455.0, 420.0},
                     {1000.0, 1180.0, 455.0, 420.0},
                     {1000.0, 1180.0, 455.0, 420.0}},
        .b_values = {{1000.0, 1045.0, 424.0, 420.0},
                     {1000.0, 1045.0, 424.0, 420.0},
                     {1000.0, 1180.0, 455.0, 420.0}},
    },
    /* ---------------------- A08 AF window/filter stats ----------------- */
    {
        .token = "af_window",
        .family_id = "A08",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "af_window=off",
        .arm_b_config = "af_window=on",
        .event_id = {"target_scene_change", "window_query"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"af_window_peak_observed", "af_window_leak_cost", "af_window_no_change"},
        .ref_name = "af_target",
        .ref = {.present_valid = true,
                .kind = "af_target",
                .source = "synthetic_reference/af_window/target_distance_420_steps",
                .expected = "af_window_target_distance_420_steps",
                .has_value = true,
                .value = 420.0,
                .unit = "steps"},
        .ref_missing_reason = "",
        .value_count = 6u,
        .value_names = {"af_window_start_steps", "af_window_end_steps", "af_window_in_peak",
                        "af_window_total_peak", "af_window_out_energy", "af_window_total_energy"},
        .value_units = {"steps", "steps", "ratio", "ratio", "ratio", "ratio"},
        .a_values = {{300.0, 520.0, 0.42, 1.0, 0.05, 1.0},
                     {300.0, 520.0, 0.42, 1.0, 0.05, 1.0},
                     {300.0, 520.0, 0.42, 1.0, 0.05, 1.0}},
        .b_values = {{300.0, 520.0, 0.86, 1.0, 0.05, 1.0},
                     {300.0, 520.0, 0.86, 1.0, 0.34, 1.0},
                     {300.0, 520.0, 0.42, 1.0, 0.05, 1.0}},
    },
    /* ----------------------- A09 AF search/tracking -------------------- */
    {
        .token = "af_search",
        .family_id = "A09",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "af_search=off",
        .arm_b_config = "af_search=on",
        .event_id = {"near_target", "far_target"},
        .event_kind = {"perturbation", "perturbation"},
        .scenes = {"af_search_focus_fast", "af_search_hunting_cost", "af_search_no_change"},
        .ref_name = "af_target",
        .ref = {.present_valid = true,
                .kind = "af_target",
                .source = "synthetic_reference/af_search/near_far_target_pair",
                .expected = "near_steps=250 far_steps=650",
                .has_value = false,
                .value = 0.0,
                .unit = ""},
        .ref_missing_reason = "",
        .value_count = 1u,
        .value_names = {"af_motor_position_steps"},
        .value_units = {"steps"},
        .a_values = {{320.0}, {320.0}, {320.0}},
        .b_values = {{260.0}, {270.0}, {320.0}},
    },
    /* -------------------- S01 init/version/gain index ------------------ */
    {
        .token = "init_gain",
        .family_id = "S01",
        .cls = SYNTH_TRACE_CLASS_INIT_GAIN,
        .arm_a_config = "init_gain=off",
        .arm_b_config = "init_gain=on",
        .event_id = {"init_boot", "state_query"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"init_gain_state_correct", "init_gain_version_gain_mismatch_reset",
                   "init_gain_expected_state_missing_insufficient"},
        .ref_name = "expected_state",
        .ref = {.present_valid = true,
                .kind = "expected_state",
                .source = "synthetic_reference/init_gain/expected_state_record",
                .expected = "fw_version_1.2.3_gain_index_v2_init_ready",
                .has_value = false,
                .value = 0.0,
                .unit = ""},
        .ref_missing_reason = "expected_state_not_provided_for_synthetic_insufficient_evidence_probe",
        .value_count = 4u,
        .value_names = {"init_ready_time_ms", "version_match_flag", "gain_index_match_flag",
                        "unexpected_reset_count"},
        .value_units = {"ms", "flag", "flag", "count"},
        .a_values = {{600.0, 1.0, 1.0, 0.0}, {600.0, 1.0, 1.0, 0.0}, {600.0, 1.0, 1.0, 0.0}},
        .b_values = {{150.0, 1.0, 1.0, 0.0},
                     {520.0, 0.0, 0.0, 2.0},
                     {600.0, 1.0, 1.0, 0.0}},
    },
    /* ----------------------------- S02 bypass -------------------------- */
    {
        .token = "bypass",
        .family_id = "S02",
        .cls = SYNTH_TRACE_CLASS_BYPASS,
        .arm_a_config = "bypass=off",
        .arm_b_config = "bypass=on",
        .event_id = {"bypass_enter", "bypass_restore"},
        .event_kind = {"perturbation", "restore"},
        .scenes = {"bypass_restore_no_net_change", "bypass_readback_effective_mismatch",
                   "bypass_restore_reference_missing_insufficient"},
        .ref_name = "restore_reference",
        .ref = {.present_valid = true,
                .kind = "restore_reference",
                .source = "synthetic_reference/bypass/restore_reference_state",
                .expected = "original_frame_restore_reference_zero_error",
                .has_value = true,
                .value = 0.0,
                .unit = "code8"},
        .ref_missing_reason = "restore_reference_not_provided_for_synthetic_insufficient_evidence_probe",
        .value_count = 4u,
        .value_names = {"bypass_readback_confirm_flag", "restore_error", "restore_latency_ms",
                        "bypass_artifact_count"},
        .value_units = {"flag", "code8", "ms", "count"},
        .a_values = {{1.0, 0.5, 120.0, 0.0}, {1.0, 0.5, 120.0, 0.0}, {1.0, 0.5, 120.0, 0.0}},
        .b_values = {{1.0, 0.5, 120.0, 0.0},
                     {0.0, 1.5, 120.0, 2.0},
                     {1.0, 0.5, 120.0, 0.0}},
    },
    /* -------------------------- S03 IQ/calibration --------------------- */
    {
        .token = "iq_load",
        .family_id = "S03",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "iq_load=baseline",
        .arm_b_config = "iq_load=candidate",
        .event_id = {"iq_load_request", "calibration_check"},
        .event_kind = {"stimulus", "query"},
        .scenes = {"iq_load_sensitive_target_improved", "iq_load_calibration_artifact_cost",
                   "iq_load_confirm_no_target_change"},
        .ref_name = "calibration_expected",
        .ref = {.present_valid = true,
                .kind = "calibration_expected",
                .source = "synthetic_reference/iq_load/calibration_v2_record",
                .expected = "iq_v2_checksum_synthetic_digest_0001_sensitive_target_128",
                .has_value = true,
                .value = 128.0,
                .unit = "code8"},
        .ref_missing_reason = "",
        .value_count = 4u,
        .value_names = {"iq_load_confirm_flag", "calibration_match_flag", "sensitive_target_error",
                        "calibration_artifact_count"},
        .value_units = {"flag", "flag", "code8", "count"},
        .a_values = {{1.0, 1.0, 38.0, 0.0}, {1.0, 1.0, 38.0, 0.0}, {1.0, 1.0, 38.0, 0.0}},
        .b_values = {{1.0, 1.0, 7.0, 0.0},
                     {1.0, 1.0, 7.0, 3.0},
                     {1.0, 1.0, 38.0, 0.0}},
    },
    /* ------------------------------ S04 DUMMY -------------------------- */
    {
        .token = "dummy",
        .family_id = "S04",
        .cls = SYNTH_TRACE_CLASS_DUMMY,
        .arm_a_config = "dummy=off",
        .arm_b_config = "dummy=on",
        .event_id = {"dummy_capability_probe", "dummy_interface_query"},
        .event_kind = {"capability", "query"},
        .scenes = {"dummy_interface_flag_observed_unverified", "dummy_interface_not_effective_unverified",
                   "dummy_interface_unknown_insufficient"},
        .ref_name = NULL,
        .ref = {0},
        .ref_missing_reason = "",
        .value_count = 1u,
        .value_names = {"dummy_interface_flag"},
        .value_units = {"flag"},
        .a_values = {{0.0}, {0.0}, {0.0}},
        .b_values = {{1.0}, {0.0}, {0.0}},
    },
    /* ------------------------- S05 day/night detection ----------------- */
    {
        .token = "day_night",
        .family_id = "S05",
        .cls = SYNTH_TRACE_CLASS_NORMAL,
        .arm_a_config = "day_night=off",
        .arm_b_config = "day_night=on",
        .event_id = {"day_night_transition", "settle_check"},
        .event_kind = {"perturbation", "settle"},
        .scenes = {"day_night_switch_fast", "day_night_chatter_cost", "day_night_no_change"},
        .ref_name = "day_night_scene",
        .ref = {.present_valid = true,
                .kind = "day_night_scene",
                .source = "synthetic_reference/day_night/scene_transition_record",
                .expected = "day_to_night_scene_transition_reference",
                .has_value = false,
                .value = 0.0,
                .unit = ""},
        .ref_missing_reason = "",
        .value_count = 3u,
        .value_names = {"day_night_switch_latency_ms", "day_night_state_match_flag",
                        "day_night_chatter_count"},
        .value_units = {"ms", "flag", "count"},
        .a_values = {{1450.0, 0.0, 0.0}, {1450.0, 0.0, 0.0}, {250.0, 1.0, 0.0}},
        .b_values = {{260.0, 1.0, 0.0}, {260.0, 1.0, 5.0}, {250.0, 1.0, 0.0}},
    },
};

#define CASE3(fi, tok)                                                                               \
    {"synthetic_" #tok, (fi), SYNTH_TRACE_VARIANT_BASE},                                             \
        {"synthetic_" #tok "_sidefx", (fi), SYNTH_TRACE_VARIANT_SIDEFX},                             \
        {"synthetic_" #tok "_nochange", (fi), SYNTH_TRACE_VARIANT_NOCHANGE}

static const synth_trace_case_ref g_cases[SYNTH_TRACE_CASE_COUNT] = {
    CASE3(0, rgbir),      CASE3(1, ae_stats),    CASE3(2, ae_control), CASE3(3, ae_flicker),
    CASE3(4, ae_policy),  CASE3(5, awb_stats),   CASE3(6, awb_control), CASE3(7, af_query),
    CASE3(8, af_window),  CASE3(9, af_search),   CASE3(10, init_gain), CASE3(11, bypass),
    CASE3(12, iq_load),   CASE3(13, dummy),      CASE3(14, day_night),
};

#undef CASE3

/* ------------------------------------------------------------------------- */
/* Errors, paths and deterministic helpers                                   */
/* ------------------------------------------------------------------------- */

void synth_trace_set_error(char *err, size_t err_size, const char *fmt, ...)
{
    if (err != NULL && err_size > 0) {
        va_list args;
        va_start(args, fmt);
        (void)vsnprintf(err, err_size, fmt, args);
        va_end(args);
    }
}

int synth_trace_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                          size_t err_size)
{
    size_t base_len;
    const char *sep;
    int written;

    if (cap == 0 || dst == NULL || base == NULL || rel == NULL) {
        synth_trace_set_error(err, err_size, "invalid path join arguments");
        return -1;
    }
    base_len = strlen(base);
    sep = (base_len > 0 && base[base_len - 1] != '/' && base[base_len - 1] != '\\') ? "/" : "";
    written = snprintf(dst, cap, "%s%s%s", base, sep, rel);
    if (written < 0 || (size_t)written >= cap) {
        synth_trace_set_error(err, err_size, "output path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Raw per-frame observation values                                          */
/* ------------------------------------------------------------------------- */

static const double *trajectory_post_series(size_t family_index, synth_trace_variant variant, char arm)
{
    if (family_index == FAM_AE_CONTROL) {
        if (arm == 'A' || variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
            return k_ae_control_a;
        }
        return variant == SYNTH_TRACE_VARIANT_SIDEFX ? k_ae_control_b_sidefx : k_ae_control_b_base;
    }
    if (family_index == FAM_AE_POLICY) {
        if (arm == 'A' || variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
            return k_ae_policy_a;
        }
        return k_ae_policy_b_base;
    }
    if (family_index == FAM_AWB_CONTROL) {
        if (arm == 'A' || variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
            return k_awb_control_a;
        }
        return variant == SYNTH_TRACE_VARIANT_SIDEFX ? k_awb_control_b_sidefx : k_awb_control_b_base;
    }
    return NULL;
}

double synth_trace_raw_value(size_t family_index, synth_trace_variant variant, char arm,
                             size_t frame_index, size_t col)
{
    const synth_trace_family_spec *family;
    const double *series;

    if (family_index >= SYNTH_TRACE_FAMILY_COUNT) {
        return 0.0;
    }
    family = &g_families[family_index];
    if (frame_index >= SYNTH_TRACE_FRAME_COUNT || col >= family->value_count) {
        return 0.0;
    }
    if (family_index == FAM_AE_CONTROL || family_index == FAM_AE_POLICY || family_index == FAM_AWB_CONTROL) {
        if (col == 0u) {
            series = trajectory_post_series(family_index, variant, arm);
            if (frame_index < 2u) {
                /* Pre-event baseline shared by both arms for trajectory families. */
                return series[0];
            }
            return series[frame_index - 2u];
        }
    } else if (family_index == FAM_AF_QUERY && col == 3u) {
        if (arm == 'A' || variant == SYNTH_TRACE_VARIANT_NOCHANGE || variant == SYNTH_TRACE_VARIANT_BASE) {
            return 420.0;
        }
        return frame_index == 1u ? 422.0 : 420.0;
    } else if (family_index == FAM_AF_SEARCH) {
        if (arm == 'A' || variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
            return k_af_search_a[frame_index];
        }
        return variant == SYNTH_TRACE_VARIANT_SIDEFX ? k_af_search_b_sidefx[frame_index]
                                                     : k_af_search_b_base[frame_index];
    }
    return arm == 'A' ? family->a_values[variant][col] : family->b_values[variant][col];
}

/* ------------------------------------------------------------------------- */
/* Public lookup helpers                                                     */
/* ------------------------------------------------------------------------- */

size_t isp_eval_synth_trace_case_count(void)
{
    return SYNTH_TRACE_CASE_COUNT;
}

const char *isp_eval_synth_trace_case_id(size_t index)
{
    if (index >= SYNTH_TRACE_CASE_COUNT) {
        return NULL;
    }
    return g_cases[index].case_id;
}

const char *isp_eval_synth_trace_version(void)
{
    return ISP_EVAL_SYNTH_TRACE_VERSION;
}

const synth_trace_family_spec *synth_trace_families(size_t *count)
{
    if (count != NULL) {
        *count = SYNTH_TRACE_FAMILY_COUNT;
    }
    return g_families;
}

const synth_trace_case_ref *synth_trace_cases(size_t *count)
{
    if (count != NULL) {
        *count = SYNTH_TRACE_CASE_COUNT;
    }
    return g_cases;
}

const char *synth_trace_variant_label(synth_trace_variant variant)
{
    switch (variant) {
    case SYNTH_TRACE_VARIANT_BASE:
        return "base";
    case SYNTH_TRACE_VARIANT_SIDEFX:
        return "sidefx";
    case SYNTH_TRACE_VARIANT_NOCHANGE:
        return "nochange";
    default:
        return "unknown";
    }
}

const char *synth_trace_expected_log_format(const synth_trace_family_spec *family,
                                            synth_trace_variant variant)
{
    (void)family;
    (void)variant;
    return "valid";
}

const char *synth_trace_expected_controlled_ab(const synth_trace_family_spec *family,
                                               synth_trace_variant variant)
{
    if (family->cls == SYNTH_TRACE_CLASS_NORMAL) {
        if (variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
            return "no_significant_change";
        }
        return "improved";
    }
    if (family->cls == SYNTH_TRACE_CLASS_BYPASS && variant == SYNTH_TRACE_VARIANT_BASE) {
        return "no_significant_change";
    }
    return "unverified";
}

const char *synth_trace_expected_hardware_evidence(const synth_trace_family_spec *family,
                                                   synth_trace_variant variant)
{
    (void)family;
    (void)variant;
    return "unverified";
}

const char *synth_trace_expected_side_effect(const synth_trace_family_spec *family,
                                             synth_trace_variant variant)
{
    if (family->cls == SYNTH_TRACE_CLASS_DUMMY) {
        return "unmeasured";
    }
    if (variant == SYNTH_TRACE_VARIANT_SIDEFX) {
        return "cost";
    }
    return "clean";
}

const char *synth_trace_expected_reference_state(const synth_trace_family_spec *family,
                                                synth_trace_variant variant)
{
    if (family->ref_name == NULL) {
        return "not_required";
    }
    if (synth_trace_reference_is_missing(family, variant)) {
        return "missing_declared";
    }
    return "present_valid_independent";
}

bool synth_trace_reference_is_declared(const synth_trace_family_spec *family, synth_trace_variant variant)
{
    (void)variant;
    return family->ref_name != NULL;
}

bool synth_trace_reference_is_missing(const synth_trace_family_spec *family, synth_trace_variant variant)
{
    if (family->ref_name == NULL || variant != SYNTH_TRACE_VARIANT_NOCHANGE) {
        return false;
    }
    return family->cls == SYNTH_TRACE_CLASS_RGBIR || family->cls == SYNTH_TRACE_CLASS_INIT_GAIN ||
           family->cls == SYNTH_TRACE_CLASS_BYPASS;
}

const char *synth_trace_stable_post(const synth_trace_family_spec *family, synth_trace_variant variant)
{
    if (variant == SYNTH_TRACE_VARIANT_BASE) {
        return "yes";
    }
    if (family->cls == SYNTH_TRACE_CLASS_NORMAL) {
        return "yes";
    }
    if (family->cls == SYNTH_TRACE_CLASS_BYPASS) {
        return variant == SYNTH_TRACE_VARIANT_NOCHANGE ? "yes" : "unknown";
    }
    return "unknown";
}

void synth_trace_case_source(const char *case_id, char *buf, size_t cap)
{
    if (buf == NULL || cap == 0) {
        return;
    }
    (void)snprintf(buf, cap, SYNTH_TRACE_SOURCE_PREFIX "%s/%s", ISP_EVAL_SYNTH_TRACE_VERSION, case_id);
}

void synth_trace_case_description(const synth_trace_family_spec *family, synth_trace_variant variant,
                                  char *buf, size_t cap)
{
    if (buf == NULL || cap == 0) {
        return;
    }
    (void)snprintf(buf, cap,
                   "synthetic selfcheck %s %s not real device record no hardware measured",
                   family->token, synth_trace_variant_label(variant));
}

void synth_trace_arm_view_for(const synth_trace_family_spec *family, synth_trace_variant variant, char arm,
                              synth_trace_arm_view *view)
{
    if (view == NULL) {
        return;
    }
    if (arm == 'A') {
        view->requested = family->arm_a_config;
        view->readback = family->arm_a_config;
        view->applied = family->arm_a_config;
        view->effective = "yes";
        view->readback_ok = "yes";
        return;
    }
    view->requested = family->arm_b_config;
    view->readback = family->arm_b_config;
    view->applied = family->arm_b_config;
    view->effective = "yes";
    view->readback_ok = "yes";
    if (family->cls == SYNTH_TRACE_CLASS_NORMAL) {
        return;
    }
    if (family->cls == SYNTH_TRACE_CLASS_BYPASS) {
        if (variant == SYNTH_TRACE_VARIANT_SIDEFX) {
            view->requested = "bypass=on";
            view->readback = "bypass=on";
            view->applied = "bypass=off";
            view->effective = "no";
            view->readback_ok = "yes";
        }
        return;
    }
    /* Capability/state/DUMMY classes: base correct, sidefx abnormal/not effective. */
    if (variant == SYNTH_TRACE_VARIANT_SIDEFX) {
        view->readback = family->arm_a_config;
        view->applied = family->arm_a_config;
        view->effective = "no";
        view->readback_ok = "no";
    } else if (variant == SYNTH_TRACE_VARIANT_NOCHANGE) {
        view->readback = "unknown";
        view->applied = "unknown";
        view->effective = "unknown";
        view->readback_ok = "unknown";
    }
}

/* ------------------------------------------------------------------------- */
/* Filesystem helpers and ownership preflight                                */
/* ------------------------------------------------------------------------- */

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (SYNTH_TRACE_MKDIR(path) == 0) {
        return 0;
    }
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 0;
    }
    synth_trace_set_error(err, err_size, "cannot create directory '%s' (errno %d)", path, errno);
    return -1;
}

static int ensure_dir_tree(const char *path, char *err, size_t err_size)
{
    char tmp[SYNTH_TRACE_PATH_MAX];
    size_t len = strlen(path);
    size_t i;

    if (len == 0 || len >= sizeof(tmp)) {
        synth_trace_set_error(err, err_size, "output path is empty or too long");
        return -1;
    }
    memcpy(tmp, path, len + 1u);
    for (i = 1; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (tmp[i - 1] == ':' || tmp[i - 1] == '/' || tmp[i - 1] == '\\') {
                continue;
            }
            tmp[i] = '\0';
            if (ensure_dir_single(tmp, err, err_size) != 0) {
                return -1;
            }
            tmp[i] = saved;
        }
    }
    return ensure_dir_single(tmp, err, err_size);
}

static int count_dir_entries(const char *path, size_t *count, char *err, size_t err_size)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    size_t entries = 0;

    if (dir == NULL) {
        synth_trace_set_error(err, err_size, "cannot list directory '%s' (errno %d)", path, errno);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            ++entries;
        }
    }
    closedir(dir);
    *count = entries;
    return 0;
}

static int file_has_generator_marker(const char *manifest_path)
{
    FILE *file = fopen(manifest_path, "rb");
    char buf[16384];
    size_t n;

    if (file == NULL) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1u, file);
    (void)fclose(file);
    buf[n] = '\0';
    if (strstr(buf, ISP_EVAL_SYNTH_TRACE_MARKER) == NULL) {
        return 0;
    }
    if (strstr(buf, "source = isp-eval-synth-trace/") == NULL) {
        return 0;
    }
    return 1;
}

static int preflight_case_dir(const char *root, const synth_trace_case_ref *case_ref, char *err, size_t err_size)
{
    char case_path[SYNTH_TRACE_PATH_MAX];
    char manifest_path[SYNTH_TRACE_PATH_MAX];
    char frames_path[SYNTH_TRACE_PATH_MAX];
    struct stat st;
    size_t entries = 0;

    if (synth_trace_join_path(case_path, sizeof(case_path), root, case_ref->case_id, err, err_size) != 0) {
        return -1;
    }
    if (stat(case_path, &st) != 0) {
        if (errno == ENOENT) {
            return 0;
        }
        synth_trace_set_error(err, err_size, "cannot inspect existing path '%s' (errno %d)", case_path, errno);
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        synth_trace_set_error(err, err_size, "refusing to overwrite: '%s' exists and is not a directory",
                              case_path);
        return -1;
    }
    if (synth_trace_join_path(manifest_path, sizeof(manifest_path), case_path, "manifest.ini", err, err_size) !=
        0) {
        return -1;
    }
    if (stat(manifest_path, &st) == 0) {
        if (!S_ISREG(st.st_mode) || !file_has_generator_marker(manifest_path)) {
            synth_trace_set_error(
                err, err_size,
                "refusing to overwrite existing non-synth_trace case directory '%s' (manifest lacks generator marker)",
                case_path);
            return -1;
        }
        if (synth_trace_join_path(frames_path, sizeof(frames_path), case_path, "frames.csv", err, err_size) != 0) {
            return -1;
        }
        if (stat(frames_path, &st) == 0 && !S_ISREG(st.st_mode)) {
            synth_trace_set_error(err, err_size, "refusing to overwrite non-file '%s'", frames_path);
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT) {
        synth_trace_set_error(err, err_size, "cannot inspect existing manifest '%s' (errno %d)", manifest_path,
                              errno);
        return -1;
    }
    if (count_dir_entries(case_path, &entries, err, err_size) != 0) {
        return -1;
    }
    if (entries != 0) {
        synth_trace_set_error(
            err, err_size,
            "refusing to overwrite non-empty directory '%s' that is not isp_eval_synth_trace output", case_path);
        return -1;
    }
    return 0;
}

static int normalize_out_dir(const char *out_dir, char *root, size_t cap, char *err, size_t err_size)
{
    size_t len;
    int written;

    if (out_dir == NULL || out_dir[0] == '\0') {
        synth_trace_set_error(err, err_size, "output directory is required");
        return -1;
    }
    written = snprintf(root, cap, "%s", out_dir);
    if (written < 0 || (size_t)written >= cap) {
        synth_trace_set_error(err, err_size, "output directory path is too long (limit %u bytes)", (unsigned)cap);
        return -1;
    }
    len = strlen(root);
    while (len > 1u && (root[len - 1u] == '/' || root[len - 1u] == '\\')) {
        if (len == 3u && root[1] == ':') {
            break;
        }
        root[--len] = '\0';
    }
    return 0;
}

int isp_eval_synth_trace_generate(const char *out_dir, char *err_buf, size_t err_buf_size)
{
    char err_local[SYNTH_TRACE_ERR_MAX];
    char root[SYNTH_TRACE_PATH_MAX];
    struct stat st;
    size_t i;
    char *err = (err_buf != NULL && err_buf_size > 0) ? err_buf : err_local;
    size_t err_size = (err_buf != NULL && err_buf_size > 0) ? err_buf_size : sizeof(err_local);

    if (err_size > 0) {
        err[0] = '\0';
    }
    if (normalize_out_dir(out_dir, root, sizeof(root), err, err_size) != 0) {
        return -1;
    }
    if (stat(root, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            synth_trace_set_error(err, err_size, "output path exists and is not a directory: '%s'", root);
            return -1;
        }
    } else if (errno != ENOENT) {
        synth_trace_set_error(err, err_size, "cannot inspect output path '%s' (errno %d)", root, errno);
        return -1;
    }

    /* Preflight every target before writing so foreign data is never partially overwritten. */
    for (i = 0; i < SYNTH_TRACE_CASE_COUNT; ++i) {
        if (preflight_case_dir(root, &g_cases[i], err, err_size) != 0) {
            return -1;
        }
    }

    if (ensure_dir_tree(root, err, err_size) != 0) {
        return -1;
    }

    for (i = 0; i < SYNTH_TRACE_CASE_COUNT; ++i) {
        const synth_trace_case_ref *case_ref = &g_cases[i];
        char case_path[SYNTH_TRACE_PATH_MAX];

        if (synth_trace_join_path(case_path, sizeof(case_path), root, case_ref->case_id, err, err_size) != 0) {
            return -1;
        }
        if (ensure_dir_single(case_path, err, err_size) != 0) {
            return -1;
        }
        if (synth_trace_write_case_files(case_path, case_ref, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}
