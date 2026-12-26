#ifndef QA_TRACE_REPORT_H
#define QA_TRACE_REPORT_H

#include "qa_trace_expected.h"
#include "qa_trace_model.h"

#include <stddef.h>

#define QT_MAX_METRIC_ROWS 16

typedef struct qt_report_metric {
    char id[64];
    char label[128];
    char role[16];
    char direction[24];
    char unit[64];
    int valid;
    double a_value;
    double b_value;
    double delta;
    char invalid_reason[256];
} qt_report_metric;

typedef struct qt_summary_data {
    char trace_schema[16];
    char module[64];
    char trace_id[128];
    char source[128];
    char device[128];
    char scene[128];
    char provenance[128];
    char log_format[32];
    char log_format_reason[256];
    char controlled_ab[32];
    char controlled_ab_reason[256];
    char hardware_evidence[32];
    char hardware_evidence_reason[256];
    char side_effect[16];
    char side_effect_note[256];
    char verdict[64];
    int has_trace_schema;
    int has_module;
    int has_trace_id;
    int has_source;
    int has_device;
    int has_scene;
    int has_provenance;
    int has_log_format;
    int has_log_format_reason;
    int has_controlled_ab;
    int has_controlled_ab_reason;
    int has_hardware_evidence;
    int has_hardware_evidence_reason;
    int has_side_effect;
    int has_side_effect_note;
    int has_metrics_section;
    int has_verdict;
    size_t metric_count;
    qt_report_metric metrics[QT_MAX_METRIC_ROWS];
} qt_summary_data;

typedef struct qt_report {
    char report_dir[QT_PATH_MAX];
    char *summary_text;
    size_t summary_len;
    int summary_has_nul;
    int summary_has_cr;
    int summary_has_bom;
    qt_summary_data summary;

    char *csv_text;
    size_t csv_len;
    int csv_has_nul;
    int csv_has_cr;
    int csv_has_bom;
    int csv_header_ok;
    size_t csv_row_count;
    char csv_modules[QT_MAX_METRIC_ROWS][64];
    qt_report_metric csv_rows[QT_MAX_METRIC_ROWS];
    int csv_parse_ok;
} qt_report;

int qt_report_load(const char *report_dir, qt_report **out, char *err, size_t err_size);
void qt_report_free(qt_report *report);

/*
 * Validate trace report structural contract (section 13.1/6.2): required
 * summary keys, separated conclusions, metric shapes/arithmetic, metrics.csv
 * schema and exact agreement with summary, no crops directory/PPM.
 * expected_token selects the trace module token for metrics.csv module column.
 */
int qt_report_validate_structure(const qt_report *report, const char *expected_token, char *err,
                                 size_t err_size);

/* Check summary metadata equals parsed manifest metadata. */
int qt_report_validate_metadata(const qt_report *report, const qt_model *model, char *err, size_t err_size);

/* Metric lookup helpers (summary and csv). */
const qt_report_metric *qt_report_find_metric(const qt_report *report, const char *id);
const qt_report_metric *qt_report_find_csv_metric(const qt_report *report, const char *id);

/* Independently check required metrics and conclusion/metric consistency. */
int qt_report_check_semantics(const qt_report *report, const qt_family_expect *family,
                              const qt_facts *facts, int strict_valid_metrics, int require_improvement,
                              int require_nochange, int require_worse, int require_sidefx_cost,
                              int require_sidefx_clean, char *err, size_t err_size);

/* Helper: true if summary/any report text contains needle. */
int qt_report_text_contains(const qt_report *report, const char *needle);

#endif /* QA_TRACE_REPORT_H */
