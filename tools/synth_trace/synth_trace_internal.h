#ifndef ISP_EVAL_SYNTH_TRACE_INTERNAL_H
#define ISP_EVAL_SYNTH_TRACE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SYNTH_TRACE_PATH_MAX 2048
#define SYNTH_TRACE_ERR_MAX 512
#define SYNTH_TRACE_SOURCE_MAX 128
#define SYNTH_TRACE_FRAME_COUNT 10u
#define SYNTH_TRACE_EVENT_COUNT 2u
#define SYNTH_TRACE_SYNC_TOLERANCE_MS 100u
#define SYNTH_TRACE_VALUE_COLS_MAX 8u
#define SYNTH_TRACE_FAMILY_COUNT 15u
#define SYNTH_TRACE_CASE_COUNT 45u
#define SYNTH_TRACE_CORE_COLUMN_COUNT 22u
#define SYNTH_TRACE_SOURCE_PREFIX "isp-eval-synth-trace/"

#define SYNTH_TRACE_DEVICE_ID "synthetic-selfcheck-no-hardware"
#define SYNTH_TRACE_PROVENANCE "synthetic_selfcheck"
#define SYNTH_TRACE_TIME_BASIS "relative_ms"
#define SYNTH_TRACE_FRAMES_CSV "frames.csv"

typedef enum synth_trace_variant {
    SYNTH_TRACE_VARIANT_BASE = 0,
    SYNTH_TRACE_VARIANT_SIDEFX = 1,
    SYNTH_TRACE_VARIANT_NOCHANGE = 2
} synth_trace_variant;

typedef enum synth_trace_class {
    SYNTH_TRACE_CLASS_NORMAL = 0,    /* A01-A09, S03, S05 */
    SYNTH_TRACE_CLASS_RGBIR = 1,     /* I07 capability only */
    SYNTH_TRACE_CLASS_INIT_GAIN = 2, /* S01 state/execution only */
    SYNTH_TRACE_CLASS_BYPASS = 3,    /* S02 readback/restore */
    SYNTH_TRACE_CLASS_DUMMY = 4      /* S04 capability marker only */
} synth_trace_class;

typedef struct synth_trace_ref_spec {
    bool present_valid; /* true => declared present/valid/independent yes */
    const char *kind;
    const char *source;
    const char *expected;
    bool has_value;
    double value;
    const char *unit;
} synth_trace_ref_spec;

typedef struct synth_trace_family_spec {
    const char *token;
    const char *family_id;
    synth_trace_class cls;
    const char *arm_a_config;
    const char *arm_b_config;
    const char *event_id[SYNTH_TRACE_EVENT_COUNT];
    const char *event_kind[SYNTH_TRACE_EVENT_COUNT];
    const char *scenes[3];
    const char *ref_name; /* NULL for S04 DUMMY (no required reference) */
    synth_trace_ref_spec ref;
    const char *ref_missing_reason;
    size_t value_count;
    const char *value_names[SYNTH_TRACE_VALUE_COLS_MAX];
    const char *value_units[SYNTH_TRACE_VALUE_COLS_MAX];
    double a_values[3][SYNTH_TRACE_VALUE_COLS_MAX];
    double b_values[3][SYNTH_TRACE_VALUE_COLS_MAX];
} synth_trace_family_spec;

typedef struct synth_trace_arm_view {
    const char *requested;
    const char *readback;
    const char *applied;
    const char *effective;
    const char *readback_ok;
} synth_trace_arm_view;

typedef struct synth_trace_case_ref {
    const char *case_id;
    size_t family_index;
    synth_trace_variant variant;
} synth_trace_case_ref;

void synth_trace_set_error(char *err, size_t err_size, const char *fmt, ...);
int synth_trace_join_path(char *dst, size_t cap, const char *base, const char *rel, char *err,
                          size_t err_size);

const synth_trace_family_spec *synth_trace_families(size_t *count);
const synth_trace_case_ref *synth_trace_cases(size_t *count);

const char *synth_trace_variant_label(synth_trace_variant variant);
const char *synth_trace_expected_log_format(const synth_trace_family_spec *family,
                                            synth_trace_variant variant);
const char *synth_trace_expected_controlled_ab(const synth_trace_family_spec *family,
                                               synth_trace_variant variant);
const char *synth_trace_expected_hardware_evidence(const synth_trace_family_spec *family,
                                                   synth_trace_variant variant);
const char *synth_trace_expected_side_effect(const synth_trace_family_spec *family,
                                             synth_trace_variant variant);
const char *synth_trace_expected_reference_state(const synth_trace_family_spec *family,
                                                synth_trace_variant variant);
void synth_trace_case_source(const char *case_id, char *buf, size_t cap);
void synth_trace_case_description(const synth_trace_family_spec *family, synth_trace_variant variant,
                                  char *buf, size_t cap);
void synth_trace_arm_view_for(const synth_trace_family_spec *family, synth_trace_variant variant, char arm,
                              synth_trace_arm_view *view);
const char *synth_trace_stable_post(const synth_trace_family_spec *family, synth_trace_variant variant);
bool synth_trace_reference_is_declared(const synth_trace_family_spec *family, synth_trace_variant variant);
bool synth_trace_reference_is_missing(const synth_trace_family_spec *family, synth_trace_variant variant);

/*
 * Raw per-frame observation value for a family/variant/arm/frame/column.
 * Most families emit whole-arm constant raw observations per variant; the
 * trajectory families (A02/A04/A06/A09 and A07 motor) provide explicit
 * per-frame raw series so evaluators derive their metrics from measurements.
 */
double synth_trace_raw_value(size_t family_index, synth_trace_variant variant, char arm,
                             size_t frame_index, size_t col);

int synth_trace_write_case_files(const char *case_dir, const synth_trace_case_ref *case_ref, char *err,
                                 size_t err_size);

#endif /* ISP_EVAL_SYNTH_TRACE_INTERNAL_H */
