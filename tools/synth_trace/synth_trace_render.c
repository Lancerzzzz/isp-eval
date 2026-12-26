/*
 * Deterministic trace manifest.ini and frames.csv writer for
 * isp_eval_synth_trace.
 *
 * Every fixture is trace_schema 1 with the fixed 22 core CSV columns
 * (ISP_EVAL_TRACE_CSV_HEADER) followed by the family observation columns
 * declared in [values]. Timestamps are scene-relative milliseconds, events
 * are explicit, and frames sit inside the sync tolerance window around their
 * declared event. No analyzer/evaluator is invoked and no clocks/randomness
 * are used, so output is byte-for-byte reproducible.
 */

#include "synth_trace.h"
#include "synth_trace_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char k_core_header[] =
    "trace_schema,frame_index,time_ms,arm,source,device,scene,config_requested,config_readback,"
    "config_applied,effective,readback_ok,stable,event_id,event_kind,event_time_ms,perturbation,"
    "reference_present,reference_valid,reference_independent,reference_missing,missing_fields";

static const double k_event_times[SYNTH_TRACE_EVENT_COUNT] = {1000.0, 1500.0};
static const double k_frame_times[SYNTH_TRACE_FRAME_COUNT] = {920.0, 960.0, 1000.0, 1040.0, 1080.0,
                                                             1420.0, 1460.0, 1500.0, 1540.0, 1580.0};
static const unsigned int k_frame_event[SYNTH_TRACE_FRAME_COUNT] = {0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u};
static const int k_frame_pre[SYNTH_TRACE_FRAME_COUNT] = {1, 1, 0, 0, 0, 0, 0, 0, 0, 0};

static int emitf(FILE *file, const char *fmt, ...)
{
    va_list args;
    int rc;

    va_start(args, fmt);
    rc = vfprintf(file, fmt, args);
    va_end(args);
    return rc < 0 ? -1 : 0;
}

static int buf_append(char *buf, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list args;
    int written;

    if (*used >= cap) {
        return -1;
    }
    va_start(args, fmt);
    written = vsnprintf(buf + *used, cap - *used, fmt, args);
    va_end(args);
    if (written < 0 || (size_t)written >= cap - *used) {
        return -1;
    }
    *used += (size_t)written;
    return 0;
}

/* Deterministic finite decimal without trailing zeros; all fixture values are >= 0. */
static void format_number(double value, char *buf, size_t cap)
{
    int written = snprintf(buf, cap, "%.2f", value);
    size_t len;

    if (written < 0 || (size_t)written >= cap) {
        if (cap > 0) {
            buf[0] = '\0';
        }
        return;
    }
    len = (size_t)written;
    if (strchr(buf, '.') != NULL) {
        while (len > 0 && buf[len - 1] == '0') {
            buf[--len] = '\0';
        }
        if (len > 0 && buf[len - 1] == '.') {
            buf[--len] = '\0';
        }
    }
}

static int write_manifest(const char *manifest_path, const synth_trace_case_ref *case_ref,
                          const synth_trace_family_spec *family, char *err, size_t err_size)
{
    FILE *file = fopen(manifest_path, "wb");
    char source[SYNTH_TRACE_SOURCE_MAX];
    char description[96];
    char missing_source[256];
    synth_trace_arm_view arm_a;
    synth_trace_arm_view arm_b;
    bool ref_missing = synth_trace_reference_is_missing(family, case_ref->variant);
    bool ref_declared = synth_trace_reference_is_declared(family, case_ref->variant);
    size_t i;
    int failed = 0;

    if (file == NULL) {
        synth_trace_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", manifest_path, errno);
        return -1;
    }
    synth_trace_case_source(case_ref->case_id, source, sizeof(source));
    synth_trace_case_description(family, case_ref->variant, description, sizeof(description));
    synth_trace_arm_view_for(family, case_ref->variant, 'A', &arm_a);
    synth_trace_arm_view_for(family, case_ref->variant, 'B', &arm_b);

    if (emitf(file, "%s %s synthetic self-check not hardware evidence\n", ISP_EVAL_SYNTH_TRACE_MARKER,
              ISP_EVAL_SYNTH_TRACE_VERSION) != 0 ||
        emitf(file, "# case_id: %s\n", case_ref->case_id) != 0 ||
        emitf(file, "# module: %s\n", family->token) != 0 ||
        emitf(file, "# family_id: %s\n", family->family_id) != 0 ||
        emitf(file, "# variant: %s\n", synth_trace_variant_label(case_ref->variant)) != 0 ||
        emitf(file, "# expected_log_format: %s\n",
              synth_trace_expected_log_format(family, case_ref->variant)) != 0 ||
        emitf(file, "# expected_controlled_ab: %s\n",
              synth_trace_expected_controlled_ab(family, case_ref->variant)) != 0 ||
        emitf(file, "# expected_hardware_evidence: %s\n",
              synth_trace_expected_hardware_evidence(family, case_ref->variant)) != 0 ||
        emitf(file, "# expected_side_effect: %s\n",
              synth_trace_expected_side_effect(family, case_ref->variant)) != 0 ||
        emitf(file, "# expected_reference: %s\n",
              synth_trace_expected_reference_state(family, case_ref->variant)) != 0 ||
        emitf(file, "# synthetic_selfcheck_only: not a real device record no hardware measured no real ISP quality claim\n") !=
            0 ||
        emitf(file, "\n[trace]\n") != 0 || emitf(file, "trace_schema = 1\n") != 0 ||
        emitf(file, "module = %s\n", family->token) != 0 ||
        emitf(file, "trace_id = %s\n", case_ref->case_id) != 0 || emitf(file, "source = %s\n", source) != 0 ||
        emitf(file, "device = %s\n", SYNTH_TRACE_DEVICE_ID) != 0 ||
        emitf(file, "scene = %s\n", family->scenes[case_ref->variant]) != 0 ||
        emitf(file, "provenance = %s\n", SYNTH_TRACE_PROVENANCE) != 0 ||
        emitf(file, "time_basis = %s\n", SYNTH_TRACE_TIME_BASIS) != 0 ||
        emitf(file, "sync_tolerance_ms = %u\n", (unsigned)SYNTH_TRACE_SYNC_TOLERANCE_MS) != 0 ||
        emitf(file, "frames_csv = %s\n", SYNTH_TRACE_FRAMES_CSV) != 0 ||
        emitf(file, "description = %s\n", description) != 0) {
        failed = 1;
    }
    if (!failed &&
        (emitf(file, "\n[arm_a]\n") != 0 || emitf(file, "config_requested = %s\n", arm_a.requested) != 0 ||
         emitf(file, "config_readback = %s\n", arm_a.readback) != 0 ||
         emitf(file, "config_applied = %s\n", arm_a.applied) != 0 ||
         emitf(file, "effective = %s\n", arm_a.effective) != 0 ||
         emitf(file, "readback_ok = %s\n", arm_a.readback_ok) != 0 || emitf(file, "\n[arm_b]\n") != 0 ||
         emitf(file, "config_requested = %s\n", arm_b.requested) != 0 ||
         emitf(file, "config_readback = %s\n", arm_b.readback) != 0 ||
         emitf(file, "config_applied = %s\n", arm_b.applied) != 0 ||
         emitf(file, "effective = %s\n", arm_b.effective) != 0 ||
         emitf(file, "readback_ok = %s\n", arm_b.readback_ok) != 0)) {
        failed = 1;
    }
    if (!failed) {
        for (i = 0; i < SYNTH_TRACE_EVENT_COUNT; ++i) {
            char time_buf[32];
            format_number(k_event_times[i], time_buf, sizeof(time_buf));
            if (emitf(file, "\n[event.%s]\n", family->event_id[i]) != 0 ||
                emitf(file, "kind = %s\n", family->event_kind[i]) != 0 ||
                emitf(file, "time_ms = %s\n", time_buf) != 0 || emitf(file, "arm = both\n") != 0 ||
                emitf(file, "description = synthetic scene event %u for %s\n", (unsigned)(i + 1u), family->token) !=
                    0) {
                failed = 1;
                break;
            }
        }
    }
    if (!failed && ref_declared) {
        const synth_trace_ref_spec *ref = &family->ref;
        char time_buf[32];
        format_number(1000.0, time_buf, sizeof(time_buf));
        if (ref_missing) {
            (void)snprintf(missing_source, sizeof(missing_source), "synthetic_reference/%s_not_supplied",
                           family->ref_name);
        }
        if (emitf(file, "\n[reference.%s]\n", family->ref_name) != 0 ||
            emitf(file, "kind = %s\n", ref->kind) != 0 ||
            emitf(file, "present = %s\n", ref_missing ? "no" : "yes") != 0 ||
            emitf(file, "valid = %s\n", ref_missing ? "no" : "yes") != 0 ||
            emitf(file, "independent = %s\n", ref_missing ? "no" : "yes") != 0 ||
            emitf(file, "source = %s\n", ref_missing ? missing_source : ref->source) != 0 ||
            emitf(file, "expected = %s\n", ref->expected) != 0) {
            failed = 1;
        }
        if (!failed && !ref_missing && ref->has_value) {
            char value_buf[32];
            format_number(ref->value, value_buf, sizeof(value_buf));
            if (emitf(file, "value = %s\n", value_buf) != 0 || emitf(file, "unit = %s\n", ref->unit) != 0) {
                failed = 1;
            }
        }
        if (!failed && emitf(file, "time_ms = %s\n", time_buf) != 0) {
            failed = 1;
        }
        if (!failed &&
            (ref_missing ? emitf(file, "missing_reason = %s\n", family->ref_missing_reason)
                         : emitf(file, "missing_reason =\n")) != 0) {
            failed = 1;
        }
    }
    if (!failed) {
        if (emitf(file, "\n[values]\n") != 0 || emitf(file, "columns = ") != 0) {
            failed = 1;
        }
        for (i = 0; !failed && i < family->value_count; ++i) {
            if (emitf(file, "%s%s", i == 0u ? "" : ",", family->value_names[i]) != 0) {
                failed = 1;
            }
        }
        if (!failed && emitf(file, "\nunits = ") != 0) {
            failed = 1;
        }
        for (i = 0; !failed && i < family->value_count; ++i) {
            if (emitf(file, "%s%s", i == 0u ? "" : ",", family->value_units[i]) != 0) {
                failed = 1;
            }
        }
        if (!failed && emitf(file, "\n") != 0) {
            failed = 1;
        }
    }
    if (!failed && ferror(file)) {
        failed = 1;
    }
    if (fclose(file) != 0 && !failed) {
        failed = 1;
    }
    if (failed) {
        synth_trace_set_error(err, err_size, "failed to write manifest '%s'", manifest_path);
        return -1;
    }
    return 0;
}

static int write_frames_csv(const char *csv_path, const synth_trace_case_ref *case_ref,
                            const synth_trace_family_spec *family, char *err, size_t err_size)
{
    FILE *file = fopen(csv_path, "wb");
    char source[SYNTH_TRACE_SOURCE_MAX];
    char scene[160];
    char ref_present[16];
    char ref_valid[16];
    char ref_independent[16];
    const char *ref_missing = "";
    bool ref_missing_declared = synth_trace_reference_is_missing(family, case_ref->variant);
    synth_trace_arm_view view_a;
    synth_trace_arm_view view_b;
    size_t i;
    int failed = 0;

    if (file == NULL) {
        synth_trace_set_error(err, err_size, "cannot open '%s' for writing (errno %d)", csv_path, errno);
        return -1;
    }
    synth_trace_case_source(case_ref->case_id, source, sizeof(source));
    (void)snprintf(scene, sizeof(scene), "%s", family->scenes[case_ref->variant]);
    synth_trace_arm_view_for(family, case_ref->variant, 'A', &view_a);
    synth_trace_arm_view_for(family, case_ref->variant, 'B', &view_b);

    if (family->ref_name == NULL) {
        (void)snprintf(ref_present, sizeof(ref_present), "no");
        (void)snprintf(ref_valid, sizeof(ref_valid), "unknown");
        (void)snprintf(ref_independent, sizeof(ref_independent), "unknown");
        ref_missing = "";
    } else if (ref_missing_declared) {
        (void)snprintf(ref_present, sizeof(ref_present), "no");
        (void)snprintf(ref_valid, sizeof(ref_valid), "no");
        (void)snprintf(ref_independent, sizeof(ref_independent), "no");
        ref_missing = family->ref_missing_reason;
    } else {
        (void)snprintf(ref_present, sizeof(ref_present), "yes");
        (void)snprintf(ref_valid, sizeof(ref_valid), "yes");
        (void)snprintf(ref_independent, sizeof(ref_independent), "yes");
        ref_missing = "";
    }

    if (emitf(file, "%s", k_core_header) != 0) {
        failed = 1;
    }
    for (i = 0; !failed && i < family->value_count; ++i) {
        if (emitf(file, ",%s", family->value_names[i]) != 0) {
            failed = 1;
        }
    }
    if (!failed && emitf(file, "\n") != 0) {
        failed = 1;
    }

    for (i = 0; !failed && i < SYNTH_TRACE_FRAME_COUNT; ++i) {
        unsigned int arm_i;
        unsigned int ev = k_frame_event[i];
        if (case_ref->family_index == 9u) {
            /* A09 AF search phases: frames before the far event belong to near_target. */
            ev = k_frame_times[i] < k_event_times[1] ? 0u : 1u;
        }
        const char *perturbation = k_frame_pre[i] ? "no" : "yes";
        const char *stable = k_frame_pre[i] ? "no" : synth_trace_stable_post(family, case_ref->variant);
        char event_time[32];
        char time_buf[32];

        format_number(k_event_times[ev], event_time, sizeof(event_time));
        format_number(k_frame_times[i], time_buf, sizeof(time_buf));
        for (arm_i = 0; arm_i < 2u; ++arm_i) {
            char arm = arm_i == 0u ? 'A' : 'B';
            const synth_trace_arm_view *view = arm_i == 0u ? &view_a : &view_b;
            char line[4096];
            size_t used = 0;
            size_t v;

            if (buf_append(line, sizeof(line), &used,
                           "1,%u,%s,%c,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,",
                            (unsigned)i, time_buf, arm, source, SYNTH_TRACE_DEVICE_ID,
                            family->scenes[case_ref->variant], view->requested, view->readback, view->applied,
                            view->effective, view->readback_ok, stable, family->event_id[ev],
                            family->event_kind[ev], event_time, perturbation, ref_present, ref_valid,
                            ref_independent, ref_missing) != 0) {
                failed = 1;
                break;
            }
            for (v = 0; v < family->value_count; ++v) {
                double value = synth_trace_raw_value(case_ref->family_index, case_ref->variant, arm, i, v);
                char value_buf[32];
                format_number(value, value_buf, sizeof(value_buf));
                if (buf_append(line, sizeof(line), &used, ",%s", value_buf) != 0) {
                    failed = 1;
                    break;
                }
            }
            if (failed) {
                break;
            }
            if (buf_append(line, sizeof(line), &used, "\n") != 0) {
                failed = 1;
                break;
            }
            if (fwrite(line, 1, used, file) != used) {
                failed = 1;
                break;
            }
        }
    }
    if (!failed && ferror(file)) {
        failed = 1;
    }
    if (fclose(file) != 0 && !failed) {
        failed = 1;
    }
    if (failed) {
        synth_trace_set_error(err, err_size, "failed to write frames CSV '%s'", csv_path);
        return -1;
    }
    return 0;
}

int synth_trace_write_case_files(const char *case_dir, const synth_trace_case_ref *case_ref, char *err,
                                 size_t err_size)
{
    const synth_trace_family_spec *family;
    char manifest_path[SYNTH_TRACE_PATH_MAX];
    char csv_path[SYNTH_TRACE_PATH_MAX];

    if (case_ref->family_index >= SYNTH_TRACE_FAMILY_COUNT) {
        synth_trace_set_error(err, err_size, "invalid case family index");
        return -1;
    }
    {
        const synth_trace_family_spec *families = synth_trace_families(NULL);
        family = &families[case_ref->family_index];
    }
    if (synth_trace_join_path(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini", err, err_size) != 0) {
        return -1;
    }
    if (synth_trace_join_path(csv_path, sizeof(csv_path), case_dir, SYNTH_TRACE_FRAMES_CSV, err, err_size) != 0) {
        return -1;
    }
    /* Write manifest first: an interrupted run is still recognised as our own output. */
    if (write_manifest(manifest_path, case_ref, family, err, err_size) != 0) {
        return -1;
    }
    if (write_frames_csv(csv_path, case_ref, family, err, err_size) != 0) {
        return -1;
    }
    return 0;
}
