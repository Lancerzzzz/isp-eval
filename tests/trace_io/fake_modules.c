/*
 * Isolated test-only fake trace evaluators. Compiled only into the
 * tests/trace_io test library; never linked into isp_eval_trace_io, the CLI,
 * or any product target.
 */
#include "fake_modules.h"

#include <stdio.h>
#include <string.h>

static fake_config g_cfg;

void fake_reset(void)
{
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.controlled_ab = ISP_EVAL_TRACE_EFFECT_UNVERIFIED;
    g_cfg.hardware_evidence = ISP_EVAL_TRACE_HW_UNVERIFIED;
    g_cfg.side_effect_status = ISP_EVAL_SIDE_EFFECT_UNMEASURED;
}

fake_config *fake_get(void)
{
    return &g_cfg;
}

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    (void)snprintf(dst, cap, "%s", src != NULL ? src : "");
    dst[cap - 1] = '\0';
}

static void take_snapshot(const isp_eval_trace_document *document)
{
    size_t i;

    g_cfg.snap_schema = document->trace_schema;
    copy_text(g_cfg.snap_trace_id, sizeof(g_cfg.snap_trace_id), document->trace_id);
    copy_text(g_cfg.snap_source, sizeof(g_cfg.snap_source), document->source);
    copy_text(g_cfg.snap_device, sizeof(g_cfg.snap_device), document->device);
    copy_text(g_cfg.snap_scene, sizeof(g_cfg.snap_scene), document->scene);
    copy_text(g_cfg.snap_provenance, sizeof(g_cfg.snap_provenance), document->provenance);
    copy_text(g_cfg.snap_time_basis, sizeof(g_cfg.snap_time_basis), document->time_basis);
    g_cfg.snap_tolerance = (unsigned long)document->sync_tolerance_ms;
    copy_text(g_cfg.snap_frames_csv, sizeof(g_cfg.snap_frames_csv), document->frames_csv);
    g_cfg.snap_frame_count = document->frame_count;
    g_cfg.snap_event_count = document->event_count;
    g_cfg.snap_reference_count = document->reference_count;
    g_cfg.snap_value_count = document->value_count;
    g_cfg.snap_first_frame_present = document->frame_count > 0u && document->frames != NULL;
    if (g_cfg.snap_first_frame_present) {
        const isp_eval_trace_frame *f = &document->frames[0];
        g_cfg.snap_first_frame_index = f->frame_index;
        g_cfg.snap_first_time_valid = f->time_valid;
        g_cfg.snap_first_time_ms = f->time_ms;
        g_cfg.snap_first_arm = f->arm;
        copy_text(g_cfg.snap_first_source, sizeof(g_cfg.snap_first_source), f->source);
        copy_text(g_cfg.snap_first_device, sizeof(g_cfg.snap_first_device), f->device);
        copy_text(g_cfg.snap_first_scene, sizeof(g_cfg.snap_first_scene), f->scene);
        copy_text(g_cfg.snap_first_missing, sizeof(g_cfg.snap_first_missing), f->missing_fields);
        g_cfg.snap_first_value_valid = f->value_valid[0];
        g_cfg.snap_first_value = f->values[0];
        copy_text(g_cfg.snap_first_event_id, sizeof(g_cfg.snap_first_event_id), f->event_id);
        copy_text(g_cfg.snap_first_event_kind, sizeof(g_cfg.snap_first_event_kind), f->event_kind);
        g_cfg.snap_first_event_time_valid = f->event_time_valid;
        g_cfg.snap_first_event_time_ms = f->event_time_ms;
    }
    if (document->event_count > 0u) {
        copy_text(g_cfg.snap_event_id, sizeof(g_cfg.snap_event_id), document->events[0].id);
        copy_text(g_cfg.snap_event_kind, sizeof(g_cfg.snap_event_kind), document->events[0].kind);
        g_cfg.snap_event_time_ms = document->events[0].time_ms;
        copy_text(g_cfg.snap_event_arm, sizeof(g_cfg.snap_event_arm), document->events[0].arm);
    }
    if (document->reference_count > 0u) {
        const isp_eval_trace_reference *r = &document->references[0];
        copy_text(g_cfg.snap_ref_name, sizeof(g_cfg.snap_ref_name), r->name);
        copy_text(g_cfg.snap_ref_kind, sizeof(g_cfg.snap_ref_kind), r->kind);
        copy_text(g_cfg.snap_ref_source, sizeof(g_cfg.snap_ref_source), r->source);
        g_cfg.snap_ref_present = r->present;
        g_cfg.snap_ref_valid = r->valid;
        g_cfg.snap_ref_independent = r->independent;
        g_cfg.snap_ref_has_value = r->has_value;
        g_cfg.snap_ref_value = r->value;
        g_cfg.snap_ref_has_time = r->has_time_ms;
        g_cfg.snap_ref_time = r->time_ms;
        copy_text(g_cfg.snap_ref_missing, sizeof(g_cfg.snap_ref_missing), r->missing_reason);
    }
    for (i = 0; i < document->value_count && i < (size_t)ISP_EVAL_TRACE_MAX_VALUES; ++i) {
        copy_text(g_cfg.snap_value_names[i], sizeof(g_cfg.snap_value_names[i]), document->values[i].name);
        copy_text(g_cfg.snap_value_units[i], sizeof(g_cfg.snap_value_units[i]), document->values[i].unit);
    }
    (void)i;
}

static isp_eval_status fake_eval_impl(isp_eval_trace_module module, const isp_eval_trace_document *document,
                                      isp_eval_trace_result *out, isp_eval_error *err)
{
    size_t i;

    g_cfg.call_count++;
    g_cfg.called = true;
    g_cfg.last_module = module;
    if (document != NULL) {
        take_snapshot(document);
    }
    if (g_cfg.eval_status != 0) {
        isp_eval_status st = (isp_eval_status)g_cfg.eval_status;
        return isp_eval_error_set(err, st,
                                  g_cfg.eval_error[0] != '\0' ? g_cfg.eval_error : isp_eval_status_name(st));
    }
    if (out == NULL) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    out->controlled_ab = g_cfg.controlled_ab;
    copy_text(out->controlled_ab_reason, sizeof(out->controlled_ab_reason), g_cfg.controlled_reason);
    out->hardware_evidence = g_cfg.hardware_evidence;
    copy_text(out->hardware_evidence_reason, sizeof(out->hardware_evidence_reason), g_cfg.hardware_reason);
    out->side_effect_status = g_cfg.side_effect_status;
    copy_text(out->side_effect_note, sizeof(out->side_effect_note), g_cfg.side_effect_note);
    for (i = 0; i < g_cfg.metric_count && i < 4u; ++i) {
        const fake_metric_def *m = &g_cfg.metrics[i];
        isp_eval_metric_result *slot = isp_eval_trace_result_add_metric(out, m->id, m->label, m->role,
                                                                        m->direction, m->unit);
        if (slot == NULL) {
            break;
        }
        slot->valid = m->valid;
        slot->a_value = m->a_value;
        slot->b_value = m->b_value;
        copy_text(slot->invalid_reason, sizeof(slot->invalid_reason), m->invalid_reason);
    }
    return ISP_EVAL_OK;
}

isp_eval_status isp_eval_trace_eval_rgbir(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_RGBIR, document, out, err);
}

isp_eval_status isp_eval_trace_eval_ae_stats(const isp_eval_trace_document *document,
                                             isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AE_STATS, document, out, err);
}

isp_eval_status isp_eval_trace_eval_ae_control(const isp_eval_trace_document *document,
                                               isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AE_CONTROL, document, out, err);
}

isp_eval_status isp_eval_trace_eval_ae_flicker(const isp_eval_trace_document *document,
                                               isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AE_FLICKER, document, out, err);
}

isp_eval_status isp_eval_trace_eval_ae_policy(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AE_POLICY, document, out, err);
}

isp_eval_status isp_eval_trace_eval_awb_stats(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AWB_STATS, document, out, err);
}

isp_eval_status isp_eval_trace_eval_awb_control(const isp_eval_trace_document *document,
                                                isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AWB_CONTROL, document, out, err);
}

isp_eval_status isp_eval_trace_eval_af_query(const isp_eval_trace_document *document,
                                             isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AF_QUERY, document, out, err);
}

isp_eval_status isp_eval_trace_eval_af_window(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AF_WINDOW, document, out, err);
}

isp_eval_status isp_eval_trace_eval_af_search(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_AF_SEARCH, document, out, err);
}

isp_eval_status isp_eval_trace_eval_init_gain(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_INIT_GAIN, document, out, err);
}

isp_eval_status isp_eval_trace_eval_bypass(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                           isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_BYPASS, document, out, err);
}

isp_eval_status isp_eval_trace_eval_iq_load(const isp_eval_trace_document *document,
                                            isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_IQ_LOAD, document, out, err);
}

isp_eval_status isp_eval_trace_eval_dummy(const isp_eval_trace_document *document, isp_eval_trace_result *out,
                                          isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_DUMMY, document, out, err);
}

isp_eval_status isp_eval_trace_eval_day_night(const isp_eval_trace_document *document,
                                              isp_eval_trace_result *out, isp_eval_error *err)
{
    return fake_eval_impl(ISP_EVAL_TRACE_MODULE_DAY_NIGHT, document, out, err);
}
