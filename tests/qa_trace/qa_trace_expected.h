#ifndef QA_TRACE_EXPECTED_H
#define QA_TRACE_EXPECTED_H

#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stddef.h>

#define QT_FAMILY_COUNT 15
#define QT_BEHAVIOR_COUNT 3

typedef enum qt_family_class {
    QT_CLASS_CONTROLLED_AB = 1, /* controlled A/B + independent reference + hardware evidence */
    QT_CLASS_CAPABILITY = 2,    /* RGBIR: hardware/capability evidence only, controlled_ab always unverified */
    QT_CLASS_STATE_STATS = 3,   /* S01 init/version/gain index: state/execution evidence only */
    QT_CLASS_DUMMY = 4          /* S04 DUMMY: capability marker only, never a quality conclusion */
} qt_family_class;

typedef enum qt_behavior {
    QT_BEHAVIOR_NORMAL = 0,
    QT_BEHAVIOR_SIDEFX = 1,
    QT_BEHAVIOR_NOCHANGE = 2
} qt_behavior;

typedef enum qt_direction {
    QT_DIR_LOWER_IS_BETTER = 1,
    QT_DIR_HIGHER_IS_BETTER = 2,
    QT_DIR_NONE = 3
} qt_direction;

typedef enum qt_metric_role {
    QT_ROLE_TARGET = 1,
    QT_ROLE_SIDE_EFFECT = 2
} qt_metric_role;

typedef enum qt_side_mode {
    QT_SIDE_FIXED = 0,
    QT_SIDE_DERIVED = 1
} qt_side_mode;

typedef struct qt_metric_expect {
    const char *id;
    qt_metric_role role;
    const char *unit;
    qt_direction direction;
} qt_metric_expect;

typedef struct qt_input_column {
    const char *name;
    const char *unit;
} qt_input_column;

typedef struct qt_case_expect {
    isp_eval_trace_effect_outcome controlled_ab;
    isp_eval_side_effect_status side_effect; /* used when side_mode == QT_SIDE_FIXED */
    qt_side_mode side_mode;
} qt_case_expect;

typedef struct qt_family_expect {
    isp_eval_trace_module module;
    const char *family_id;
    const char *display_name;
    const char *token;
    const char *group;
    const char *required_reference; /* "reference.<name>", NULL for DUMMY */
    unsigned int flags;
    qt_family_class family_class;
    size_t target_count;
    qt_metric_expect targets[4];
    bool has_side_effect_metric;
    qt_metric_expect side_effect;
    const char *normal_semantics;
    const char *sidefx_semantics;
    const char *nochange_semantics;
    /* Frozen 45-case matrix: log_format=valid, hardware_evidence=unverified
     * for every synthetic_selfcheck case; behavior index matches qt_behavior. */
    qt_case_expect cases[QT_BEHAVIOR_COUNT];
} qt_family_expect;

const qt_family_expect *qt_families(size_t *count);
const qt_family_expect *qt_find_family(const char *token);
const qt_family_expect *qt_find_family_by_module(isp_eval_trace_module module);
const char *qt_behavior_suffix(qt_behavior behavior);
const char *qt_behavior_name(qt_behavior behavior);
const char *qt_family_class_name(qt_family_class family_class);
const char *qt_role_name(qt_metric_role role);
const char *qt_direction_name(qt_direction direction);
const qt_metric_expect *qt_family_find_metric(const qt_family_expect *family, const char *id);
const qt_metric_expect *qt_family_find_target(const qt_family_expect *family, const char *id);
const qt_case_expect *qt_case_expectation(const qt_family_expect *family, qt_behavior behavior);

/*
 * Raw per-frame observation columns for families whose docs/trace_<token>.md
 * input contract differs from the section 13.5 output metric ids (A01-A04,
 * A06-A09). Returns NULL and *count=0 for families whose input observation
 * columns are the section 13.5 metric names themselves.
 */
const qt_input_column *qt_family_input_columns(const qt_family_expect *family, size_t *count);
int qt_family_has_raw_inputs(const qt_family_expect *family);

/*
 * Validate the frozen expectation table against the public trace contract:
 * 15 families, IDs/tokens/groups/flags/required references/flags exactly match
 * isp_eval_trace_module_table(), fixed 22-column CSV header, required metric
 * uniqueness/unit/role coverage, and DUMMY capability-only semantics.
 */
int qt_expected_validate(char *err, size_t err_size);

/* Number of negative mutations applicable to one family (dummy: no ref cases). */
size_t qt_negative_count_for_family(const qt_family_expect *family);
size_t qt_negative_total(void);

/* Enumerate negative mutation names for a family (index < count). */
const char *qt_negative_name_for_family(const qt_family_expect *family, size_t index);

#endif /* QA_TRACE_EXPECTED_H */
