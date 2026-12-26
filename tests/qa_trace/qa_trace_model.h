#ifndef QA_TRACE_MODEL_H
#define QA_TRACE_MODEL_H

#include "qa_trace_expected.h"
#include "qa_trace_util.h"

#include <stddef.h>
#include <stdint.h>

#define QT_MAX_EVENTS 16
#define QT_MAX_REFS 8
#define QT_MAX_VALUES 16
#define QT_MAX_ROWS 4096
#define QT_MAX_COLUMNS 64
#define QT_HEADER_NAME_MAX 128

typedef enum qt_tri {
    QT_TRI_INVALID = -2,
    QT_TRI_UNKNOWN = -1,
    QT_TRI_NO = 0,
    QT_TRI_YES = 1
} qt_tri;

typedef struct qt_event_def {
    char id[64];
    char kind[64];
    int has_time;
    int time_valid;
    double time_ms;
    char arm[8];
} qt_event_def;

typedef struct qt_ref_def {
    char name[64];
    char kind[64];
    qt_tri present;
    qt_tri valid;
    qt_tri independent;
    char source[1024];
    int has_value;
    int value_valid;
    double value;
    char expected[256];
    char unit[64];
    int has_time;
    int time_valid;
    double time_ms;
    char missing_reason[256];
} qt_ref_def;

typedef struct qt_value_def {
    char name[64];
    char unit[64];
} qt_value_def;

typedef struct qt_manifest {
    int has_trace_section;
    int has_trace_schema;
    uint64_t trace_schema;
    char module_token[64];
    char trace_id[128];
    char source[128];
    char device[128];
    char scene[128];
    char provenance[128];
    char time_basis[64];
    int has_sync_tolerance;
    uint64_t sync_tolerance_ms;
    char frames_csv[1024];
    char description[256];
    int arm_exists[2];
    char arm_cfg[2][5][256]; /* requested, readback, applied, effective, readback_ok */
    size_t event_count;
    qt_event_def events[QT_MAX_EVENTS];
    size_t ref_count;
    qt_ref_def refs[QT_MAX_REFS];
    int has_values_section;
    size_t value_count;
    size_t value_unit_count;
    qt_value_def values[QT_MAX_VALUES];
} qt_manifest;

typedef struct qt_frame {
    int parse_ok;
    size_t field_count;
    char trace_schema[16];
    char frame_index_text[32];
    int frame_index_ok;
    uint64_t frame_index;
    char time_ms_text[64];
    int time_ok;
    double time_ms;
    char arm[8];
    char source[128];
    char device[128];
    char scene[128];
    char config_requested[256];
    char config_readback[256];
    char config_applied[256];
    char effective[16];
    char readback_ok[16];
    char stable[16];
    char perturbation[16];
    char event_id[64];
    char event_kind[64];
    char event_time_ms_text[64];
    int event_time_ok;
    double event_time_ms;
    char reference_present[16];
    char reference_valid[16];
    char reference_independent[16];
    char reference_missing[256];
    char missing_fields[256];
    int value_valid[QT_MAX_VALUES];
    int value_bad[QT_MAX_VALUES];
    double values[QT_MAX_VALUES];
} qt_frame;

typedef struct qt_csv_model {
    int header_parsed;
    int header_ok;
    size_t col_count;
    char header[QT_MAX_COLUMNS][QT_HEADER_NAME_MAX];
    size_t row_count;
    qt_frame *rows;
} qt_csv_model;

typedef struct qt_model {
    char *manifest_text;
    char *csv_text;
    char manifest_path[QT_PATH_MAX];
    char csv_path[QT_PATH_MAX];
    qt_manifest manifest;
    qt_csv_model csv;
} qt_model;

typedef struct qt_facts {
    int log_format_valid;
    char log_format_reason[256];

    int required_columns_ok;
    char required_columns_reason[256];

    int refs_ok;
    char refs_reason[256];
    int row_ref_ok;

    int alignment_ok;
    int has_effect_window;
    char alignment_reason[256];

    int missing_fields_any;
    int missing_values_any;
    int bad_value_any;
    int target_outcome_known;
    int target_improved_count;
    int target_worse_count;
    int target_equal_count;
    double target_a[4];
    double target_b[4];
    int target_column_present[4];
    int target_values_ok[4];

    int sidefx_column_present;
    int sidefx_values_ok;
    int sidefx_worse;
    double sidefx_a;
    double sidefx_b;

    isp_eval_trace_format_outcome log_format;
    isp_eval_side_effect_status side_effect;
    isp_eval_trace_effect_outcome controlled_ab;
    isp_eval_trace_hw_outcome hardware_evidence;
    /* Logical readback/applied/effective consistency derived from input;
     * gates controlled_ab without equating synthetic hardware_evidence
     * (always reported unverified) to "all controlled_ab disabled". */
    isp_eval_trace_hw_outcome execution_hw;
    char hardware_reason[256];
    char controlled_reason[256];
    char side_effect_reason[256];
} qt_facts;

int qt_model_load(const char *manifest_path, qt_model **out, char *err, size_t err_size);
void qt_model_free(qt_model *model);

/* Independent contract validation of manifest + CSV format (section 13.2/13.3). */
int qt_model_log_format(const qt_model *model, char *reason, size_t reason_size);

/*
 * Find a manifest [values] column / CSV header column for a metric id.
 * Returns 1 if both found, 0 otherwise; unit_out (optional) receives manifest
 * declared unit when the entry exists.
 */
int qt_model_find_value_column(const qt_model *model, const char *id, int *manifest_index, int *csv_index,
                               char *unit_out, size_t unit_out_size);

/* Derive independent expected conclusions from parsed input facts. */
void qt_model_derive_facts(const qt_model *model, const qt_family_expect *family, qt_facts *out);

const qt_metric_expect *qt_facts_metric(const qt_family_expect *family, const char *id);

#endif /* QA_TRACE_MODEL_H */
