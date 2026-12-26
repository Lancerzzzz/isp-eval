#ifndef ISP_EVAL_TRACE_IO_FAKE_MODULES_H
#define ISP_EVAL_TRACE_IO_FAKE_MODULES_H

#include "isp_eval/trace.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct fake_metric_def {
    char id[ISP_EVAL_METRIC_ID_MAX];
    char label[ISP_EVAL_LABEL_MAX];
    char unit[ISP_EVAL_UNIT_MAX];
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    bool valid;
    double a_value;
    double b_value;
    char invalid_reason[ISP_EVAL_REASON_MAX];
} fake_metric_def;

typedef struct fake_config {
    int call_count;
    bool called;
    isp_eval_trace_module last_module;
    int eval_status;
    char eval_error[ISP_EVAL_REASON_MAX];
    isp_eval_trace_effect_outcome controlled_ab;
    isp_eval_trace_hw_outcome hardware_evidence;
    isp_eval_side_effect_status side_effect_status;
    char side_effect_note[ISP_EVAL_REASON_MAX];
    char controlled_reason[ISP_EVAL_REASON_MAX];
    char hardware_reason[ISP_EVAL_REASON_MAX];
    size_t metric_count;
    fake_metric_def metrics[4];

    /* Snapshot of the parsed document as seen by the fake evaluator. */
    size_t snap_frame_count;
    bool snap_first_frame_present;
    uint64_t snap_first_frame_index;
    bool snap_first_time_valid;
    double snap_first_time_ms;
    char snap_first_arm;
    char snap_first_source[ISP_EVAL_ID_MAX];
    char snap_first_device[ISP_EVAL_ID_MAX];
    char snap_first_scene[ISP_EVAL_ID_MAX];
    char snap_first_missing[ISP_EVAL_REASON_MAX];
    bool snap_first_value_valid;
    double snap_first_value;
    char snap_first_event_id[ISP_EVAL_NAME_MAX];
    char snap_first_event_kind[ISP_EVAL_NAME_MAX];
    bool snap_first_event_time_valid;
    double snap_first_event_time_ms;
    size_t snap_event_count;
    char snap_event_id[ISP_EVAL_NAME_MAX];
    char snap_event_kind[ISP_EVAL_NAME_MAX];
    double snap_event_time_ms;
    char snap_event_arm[8];
    size_t snap_reference_count;
    char snap_ref_name[ISP_EVAL_NAME_MAX];
    char snap_ref_kind[ISP_EVAL_NAME_MAX];
    char snap_ref_source[ISP_EVAL_PATH_MAX];
    isp_eval_trace_tri_state snap_ref_present;
    isp_eval_trace_tri_state snap_ref_valid;
    isp_eval_trace_tri_state snap_ref_independent;
    bool snap_ref_has_value;
    double snap_ref_value;
    bool snap_ref_has_time;
    double snap_ref_time;
    char snap_ref_missing[ISP_EVAL_REASON_MAX];
    size_t snap_value_count;
    char snap_value_names[ISP_EVAL_TRACE_MAX_VALUES][ISP_EVAL_NAME_MAX];
    char snap_value_units[ISP_EVAL_TRACE_MAX_VALUES][ISP_EVAL_UNIT_MAX];
    char snap_frames_csv[ISP_EVAL_PATH_MAX];
    char snap_manifest_path_note[ISP_EVAL_LABEL_MAX];
    char snap_trace_id[ISP_EVAL_ID_MAX];
    char snap_source[ISP_EVAL_ID_MAX];
    char snap_device[ISP_EVAL_ID_MAX];
    char snap_scene[ISP_EVAL_ID_MAX];
    char snap_provenance[ISP_EVAL_ID_MAX];
    char snap_time_basis[ISP_EVAL_NAME_MAX];
    unsigned int snap_schema;
    unsigned long snap_tolerance;
} fake_config;

void fake_reset(void);
fake_config *fake_get(void);

#endif /* ISP_EVAL_TRACE_IO_FAKE_MODULES_H */
