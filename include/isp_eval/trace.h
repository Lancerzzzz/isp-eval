#ifndef ISP_EVAL_TRACE_H
#define ISP_EVAL_TRACE_H

/*
 * Device/log trace evaluation public contract (independent `trace` subcommand).
 *
 * This is a pure C11, file/log-driven contract for the 15 device/log families
 * that cannot be evaluated as blind image pairs. It does NOT depend on an SDK,
 * real hardware, or the image schema-1 module pipeline. The image `run`
 * command and its 25 modules remain unchanged.
 *
 * Fixed v1 inputs:
 *   - trace manifest (`trace_schema = 1`) with [trace], [arm_a], [arm_b],
 *     [event.<id>], [reference.<name>] and optional [values] sections;
 *   - per-frame CSV using exactly ISP_EVAL_TRACE_CSV_HEADER core columns,
 *     followed by the optional observation columns declared in [values].
 *
 * Three separate conclusions are always reported and never collapsed:
 *   log_format          - schema/header/metadata/time/row consistency check;
 *   controlled_ab       - controlled-reference A/B effect (only with valid
 *                         format, event-relative-time alignment, present+valid
 *                         independent reference and required values);
 *   hardware_evidence   - readback/applied/effective execution evidence.
 *
 * Rules:
 *   - Scenario events/frames use relative time (`time_basis = relative_ms`)
 *     and `sync_tolerance_ms`; frame-number coincidence alone is NOT proof of
 *     synchronization.
 *   - Missing critical values, unaligned frames/events, missing/invalid or
 *     non-independent reference, or a reported `stable=yes` flag alone can
 *     never produce an improved conclusion. `stable` is input, not proof.
 *   - S04 DUMMY is capability-only: controlled_ab and hardware_evidence are
 *     always UNVERIFIED (`capability_only_unverified`) and no quality benefit
 *     may be claimed.
 *   - Log format errors that prevent parsing are CLI/input errors (exit 3, no
 *     report). Parseable semantic log-format violations produce a report with
 *     log_format invalid/unverified, and controlled_ab/hardware_evidence
 *     UNVERIFIED. Missing optional module libraries are CLI/input errors
 *     (exit 3, no report) and never fake a pass.
 *   - Trace reports (written by src/trace_io) contain summary.txt with the
 *     three separate conclusions/reasons plus metrics.csv using the existing
 *     metric CSV schema (no image crops). See docs/contract.md section 13.
 */

#include "isp_eval/error.h"
#include "isp_eval/metric.h"
#include "isp_eval/types.h"

#define ISP_EVAL_TRACE_SCHEMA_VERSION 1u
#define ISP_EVAL_TRACE_CSV_CORE_COLUMNS 22u
#define ISP_EVAL_TRACE_MAX_EVENTS 16u
#define ISP_EVAL_TRACE_MAX_REFERENCES 8u
#define ISP_EVAL_TRACE_MAX_VALUES 16u
#define ISP_EVAL_TRACE_TIME_BASIS "relative_ms"

typedef enum isp_eval_trace_module {
    ISP_EVAL_TRACE_MODULE_UNKNOWN = 0,
    /* I07 */ ISP_EVAL_TRACE_MODULE_RGBIR = 1,
    /* A01 */ ISP_EVAL_TRACE_MODULE_AE_STATS = 2,
    /* A02 */ ISP_EVAL_TRACE_MODULE_AE_CONTROL = 3,
    /* A03 */ ISP_EVAL_TRACE_MODULE_AE_FLICKER = 4,
    /* A04 */ ISP_EVAL_TRACE_MODULE_AE_POLICY = 5,
    /* A05 */ ISP_EVAL_TRACE_MODULE_AWB_STATS = 6,
    /* A06 */ ISP_EVAL_TRACE_MODULE_AWB_CONTROL = 7,
    /* A07 */ ISP_EVAL_TRACE_MODULE_AF_QUERY = 8,
    /* A08 */ ISP_EVAL_TRACE_MODULE_AF_WINDOW = 9,
    /* A09 */ ISP_EVAL_TRACE_MODULE_AF_SEARCH = 10,
    /* S01 */ ISP_EVAL_TRACE_MODULE_INIT_GAIN = 11,
    /* S02 */ ISP_EVAL_TRACE_MODULE_BYPASS = 12,
    /* S03 */ ISP_EVAL_TRACE_MODULE_IQ_LOAD = 13,
    /* S04 */ ISP_EVAL_TRACE_MODULE_DUMMY = 14,
    /* S05 */ ISP_EVAL_TRACE_MODULE_DAY_NIGHT = 15
} isp_eval_trace_module;

typedef enum isp_eval_trace_tri_state {
    ISP_EVAL_TRACE_TRI_UNKNOWN = 0,
    ISP_EVAL_TRACE_TRI_YES = 1,
    ISP_EVAL_TRACE_TRI_NO = 2
} isp_eval_trace_tri_state;

typedef enum isp_eval_trace_check_kind {
    ISP_EVAL_TRACE_CHECK_LOG_FORMAT = 1,
    ISP_EVAL_TRACE_CHECK_CONTROLLED_AB = 2,
    ISP_EVAL_TRACE_CHECK_HARDWARE_EVIDENCE = 3
} isp_eval_trace_check_kind;

typedef enum isp_eval_trace_format_outcome {
    ISP_EVAL_TRACE_FORMAT_UNVERIFIED = 0,
    ISP_EVAL_TRACE_FORMAT_VALID = 1,
    ISP_EVAL_TRACE_FORMAT_INVALID = 2
} isp_eval_trace_format_outcome;

typedef enum isp_eval_trace_effect_outcome {
    ISP_EVAL_TRACE_EFFECT_UNVERIFIED = 0,
    ISP_EVAL_TRACE_EFFECT_NO_SIGNIFICANT_CHANGE = 1,
    ISP_EVAL_TRACE_EFFECT_IMPROVED = 2,
    ISP_EVAL_TRACE_EFFECT_WORSE = 3
} isp_eval_trace_effect_outcome;

typedef enum isp_eval_trace_hw_outcome {
    ISP_EVAL_TRACE_HW_UNVERIFIED = 0,
    ISP_EVAL_TRACE_HW_CONFIRMED = 1,
    ISP_EVAL_TRACE_HW_NOT_CONFIRMED = 2,
    ISP_EVAL_TRACE_HW_CONTRADICTED = 3
} isp_eval_trace_hw_outcome;

typedef enum isp_eval_trace_module_flag {
    ISP_EVAL_TRACE_FLAG_NONE = 0u,
    ISP_EVAL_TRACE_FLAG_LOG_FORMAT = 1u << 0,
    ISP_EVAL_TRACE_FLAG_CONTROLLED_AB = 1u << 1,
    ISP_EVAL_TRACE_FLAG_HARDWARE_EVIDENCE = 1u << 2,
    ISP_EVAL_TRACE_FLAG_CAPABILITY_ONLY = 1u << 3,
    ISP_EVAL_TRACE_FLAG_STATS = 1u << 4,
    ISP_EVAL_TRACE_FLAG_CONTROL = 1u << 5,
    ISP_EVAL_TRACE_FLAG_SENSOR = 1u << 6
} isp_eval_trace_module_flag;

/* Fixed manifest objects (v1). See docs/contract.md section 13 for keys. */
typedef struct isp_eval_trace_arm_config {
    char config_requested[ISP_EVAL_CONFIG_MAX];
    char config_readback[ISP_EVAL_CONFIG_MAX];
    char config_applied[ISP_EVAL_CONFIG_MAX];
    isp_eval_trace_tri_state effective;
    isp_eval_trace_tri_state readback_ok;
} isp_eval_trace_arm_config;

typedef struct isp_eval_trace_event {
    char id[ISP_EVAL_NAME_MAX];
    char kind[ISP_EVAL_NAME_MAX]; /* perturbation/stimulus/restore/settle/capability/query/reference */
    double time_ms;
    bool time_valid;
    char arm[8];                   /* "A", "B", "both", "none" */
    char description[ISP_EVAL_LABEL_MAX];
} isp_eval_trace_event;

typedef struct isp_eval_trace_reference {
    char name[ISP_EVAL_NAME_MAX];
    char kind[ISP_EVAL_NAME_MAX];
    char source[ISP_EVAL_PATH_MAX];
    isp_eval_trace_tri_state present;
    isp_eval_trace_tri_state valid;
    isp_eval_trace_tri_state independent;
    bool has_time_ms;
    double time_ms;
    bool has_value;
    double value;
    char expected[ISP_EVAL_CONFIG_MAX]; /* text target (version/checksum/state) */
    char unit[ISP_EVAL_UNIT_MAX];
    char missing_reason[ISP_EVAL_REASON_MAX];
} isp_eval_trace_reference;

typedef struct isp_eval_trace_value_def {
    char name[ISP_EVAL_NAME_MAX];
    char unit[ISP_EVAL_UNIT_MAX];
} isp_eval_trace_value_def;

typedef struct isp_eval_trace_frame {
    uint64_t frame_index;
    double time_ms;
    bool time_valid;
    char arm; /* 'A', 'B' or '?' */
    char source[ISP_EVAL_ID_MAX];
    char device[ISP_EVAL_ID_MAX];
    char scene[ISP_EVAL_ID_MAX];
    char config_requested[ISP_EVAL_CONFIG_MAX];
    char config_readback[ISP_EVAL_CONFIG_MAX];
    char config_applied[ISP_EVAL_CONFIG_MAX];
    isp_eval_trace_tri_state effective;
    isp_eval_trace_tri_state readback_ok;
    isp_eval_trace_tri_state stable; /* reported flag only; never alignment/evidence proof */
    char event_id[ISP_EVAL_NAME_MAX];
    char event_kind[ISP_EVAL_NAME_MAX];
    bool event_time_valid;
    double event_time_ms;
    isp_eval_trace_tri_state perturbation;
    isp_eval_trace_tri_state reference_present;
    isp_eval_trace_tri_state reference_valid;
    isp_eval_trace_tri_state reference_independent;
    char reference_missing[ISP_EVAL_REASON_MAX];
    char missing_fields[ISP_EVAL_REASON_MAX]; /* ';'-separated missing critical fields; empty = none */
    bool value_valid[ISP_EVAL_TRACE_MAX_VALUES];
    double values[ISP_EVAL_TRACE_MAX_VALUES];
} isp_eval_trace_frame;

typedef struct isp_eval_trace_document {
    unsigned int trace_schema;
    isp_eval_trace_module module;
    char trace_id[ISP_EVAL_ID_MAX];
    char source[ISP_EVAL_ID_MAX];
    char device[ISP_EVAL_ID_MAX];
    char scene[ISP_EVAL_ID_MAX];
    char provenance[ISP_EVAL_ID_MAX];
    char time_basis[ISP_EVAL_NAME_MAX]; /* must be "relative_ms" */
    uint32_t sync_tolerance_ms;
    char frames_csv[ISP_EVAL_PATH_MAX];
    char description[ISP_EVAL_LABEL_MAX];
    isp_eval_trace_arm_config arm_a;
    isp_eval_trace_arm_config arm_b;
    size_t event_count;
    isp_eval_trace_event events[ISP_EVAL_TRACE_MAX_EVENTS];
    size_t reference_count;
    isp_eval_trace_reference references[ISP_EVAL_TRACE_MAX_REFERENCES];
    size_t value_count;
    isp_eval_trace_value_def values[ISP_EVAL_TRACE_MAX_VALUES];
    size_t frame_count;
    const isp_eval_trace_frame *frames; /* parser/runner-owned; evaluators must not free */
} isp_eval_trace_document;

typedef struct isp_eval_trace_result {
    isp_eval_trace_module module;
    isp_eval_trace_format_outcome log_format;
    isp_eval_trace_effect_outcome controlled_ab;
    isp_eval_trace_hw_outcome hardware_evidence;
    char log_format_reason[ISP_EVAL_REASON_MAX];
    char controlled_ab_reason[ISP_EVAL_REASON_MAX];
    char hardware_evidence_reason[ISP_EVAL_REASON_MAX];
    isp_eval_side_effect_status side_effect_status;
    char side_effect_note[ISP_EVAL_REASON_MAX];
    isp_eval_metric_result metrics[ISP_EVAL_MAX_METRICS];
    size_t metric_count;
} isp_eval_trace_result;

typedef struct isp_eval_trace_module_info {
    isp_eval_trace_module module;
    const char *family_id; /* "I07", "A01", ..., "S05" */
    const char *display_name;
    const char *token;
    const char *function_name;
    const char *target_name;
    const char *src_dir;
    const char *tests_dir;
    const char *docs_path;
    const char *group; /* "RGBIR", "AE", "AWB", "AF", "S" */
    uint32_t flags;
    const char *required_reference; /* e.g. "reference.target_luma"; NULL for DUMMY */
} isp_eval_trace_module_info;

/*
 * Fixed v1 core CSV header (22 columns, exact order and lowercase names):
 * trace_schema,frame_index,time_ms,arm,source,device,scene,
 * config_requested,config_readback,config_applied,effective,readback_ok,
 * stable,event_id,event_kind,event_time_ms,perturbation,
 * reference_present,reference_valid,reference_independent,reference_missing,
 * missing_fields
 * Optional per-module observation columns follow these 22 columns and must
 * match [values] columns in the manifest.
 */
extern const char *const ISP_EVAL_TRACE_CSV_HEADER;

/* Public core table/name helpers (implemented in src/core/trace.c). */
const isp_eval_trace_module_info *isp_eval_trace_module_table(size_t *count);
const isp_eval_trace_module_info *isp_eval_trace_module_find(isp_eval_trace_module module);
const char *isp_eval_trace_module_name(isp_eval_trace_module module);
const char *isp_eval_trace_module_id(isp_eval_trace_module module);
bool isp_eval_trace_module_from_name(const char *name, isp_eval_trace_module *out);
const char *isp_eval_trace_check_kind_name(isp_eval_trace_check_kind kind);
const char *isp_eval_trace_format_outcome_name(isp_eval_trace_format_outcome outcome);
const char *isp_eval_trace_effect_outcome_name(isp_eval_trace_effect_outcome outcome);
const char *isp_eval_trace_hw_outcome_name(isp_eval_trace_hw_outcome outcome);
const char *isp_eval_trace_tri_state_name(isp_eval_trace_tri_state state);

/* Result helpers: init is always UNVERIFIED (never fake pass); added metrics start invalid. */
void isp_eval_trace_result_init(isp_eval_trace_result *result, isp_eval_trace_module module);
isp_eval_metric_result *isp_eval_trace_result_add_metric(isp_eval_trace_result *result, const char *id,
                                                         const char *label, isp_eval_metric_role role,
                                                         isp_eval_metric_direction direction, const char *unit);

/*
 * Trace runner hook implemented by the optional parser/CLI-output stream
 * (src/trace_io, target isp_eval_trace_io). The CLI `trace` command calls this
 * only when the target is linked; otherwise CLI exits 3 with an explicit
 * missing-library error and writes no report. Runner owns manifest/CSV parsing,
 * dispatch to an available isp_eval_trace_eval_<token>, and report writing.
 */
isp_eval_status isp_eval_trace_run_file(const char *manifest_path, const char *out_dir, isp_eval_error *err);

/* Per-family evaluator entry points (same signature; module dirs own implementation). */
isp_eval_status isp_eval_trace_eval_rgbir(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_ae_stats(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                             isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_ae_control(const isp_eval_trace_document *document,
                                               isp_eval_trace_result *out, isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_ae_flicker(const isp_eval_trace_document *document,
                                               isp_eval_trace_result *out, isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_ae_policy(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_awb_stats(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_awb_control(const isp_eval_trace_document *document,
                                                isp_eval_trace_result *out, isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_af_query(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                             isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_af_window(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_af_search(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_init_gain(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_bypass(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                           isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_iq_load(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                            isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_dummy(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err);
isp_eval_status isp_eval_trace_eval_day_night(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                              isp_eval_error *err);

#endif /* ISP_EVAL_TRACE_H */
