#ifndef QA_HTML_REPORT_H
#define QA_HTML_REPORT_H

#include <stddef.h>

#include "qa_html_expected.h"

#define QA_REPORT_MAX_METRICS 32u
#define QA_REPORT_MAX_CROPS 16u
#define QA_REPORT_MAX_CROP_ERRORS 17u
#define QA_REPORT_MAX_REFS 8u
#define QA_REPORT_MAX_KEYS 48u
#define QA_REPORT_TEXT_MAX 1024u

typedef struct qa_metric {
    char id[64];
    char label[128];
    char role[24];
    char direction[24];
    char unit[64];
    char a[64];
    char b[64];
    char delta[64];
    char invalid_reason[300];
    int valid;
} qa_metric;

typedef struct qa_crop {
    char roi[64];
    char refs[4][192];
    int available[4];
    unsigned int width[4];
    unsigned int height[4];
} qa_crop;

typedef struct qa_reference {
    char name[64];
    char kind[64];
    char present[16];
    char valid[16];
    char independent[16];
    char source[512];
    char value[64];
    char unit[64];
    char time_ms[64];
    char missing_reason[300];
    int has_value;
    int has_time_ms;
} qa_reference;

typedef struct qa_key_value {
    char key[64];
    char value[QA_REPORT_TEXT_MAX];
} qa_key_value;

typedef struct qa_report {
    char dir[2048];
    qa_html_kind kind;

    qa_key_value keys[QA_REPORT_MAX_KEYS];
    size_t key_count;

    qa_metric metrics[QA_REPORT_MAX_METRICS];
    size_t metric_count;

    qa_crop crops[QA_REPORT_MAX_CROPS];
    size_t crop_count;

    char crop_errors[QA_REPORT_MAX_CROP_ERRORS][300];
    size_t crop_error_count;

    qa_reference references[QA_REPORT_MAX_REFS];
    size_t reference_count;
} qa_report;

const char *qa_report_key(const qa_report *report, const char *key);
const char *qa_report_outcome(const qa_report *report);
int qa_metric_delta_is_zero(const qa_metric *metric);
int qa_report_invalid_count(const qa_report *report);
int qa_report_target_count(const qa_report *report);
int qa_report_side_count(const qa_report *report);
int qa_report_shown_side_cards(const qa_report *report);
const qa_metric *qa_report_first_target(const qa_report *report);
int qa_ppm_info(const char *path, unsigned int *width, unsigned int *height);

/*
 * Test-owned independent parser for a v0.5 report directory (summary.txt,
 * metrics.csv and PPM headers of summary-referenced crops). It deliberately
 * does not link any product library.
 */
int qa_report_load(const char *dir, qa_report *out, char *err, size_t err_cap);

#endif /* QA_HTML_REPORT_H */
