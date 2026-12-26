/*
 * LSC (static lens shading correction) output-effect evaluator.
 *
 * LSC shares the flat-field ROI convention and scoring logic of the existing
 * ALSC evaluator: center, corner_tl, corner_tr, corner_bl, corner_br, all
 * primary ROIs. Instead of copying that logic, this module explicitly
 * composes isp_eval_eval_alsc() and maps the result identity to LSC:
 * module ISP_EVAL_MODULE_LSC, metric ids lsc_*, and LSC-specific input
 * validation (single-frame NV12 only). Protection checks (center darkening,
 * highlight clipping, over-compensation, cast, noise) inherit ALSC's
 * implementation and reuse those same five regions.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/metric.h"
#include "isp_eval/roi.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum {
    M_WORST_DEV = 0,
    M_WORST_DARK = 1,
    M_WORST_OVERCOMP = 2,
    M_COLOR_CAST = 3,
    M_CORNER_NOISE = 4,
    M_CENTER_LUMA = 5,
    M_HIGHLIGHT_CLIP = 6,
    METRIC_COUNT = 7
};

typedef struct lsc_metric_desc {
    const char *id;
    const char *label;
    isp_eval_metric_role role;
    isp_eval_metric_direction direction;
    const char *unit;
} lsc_metric_desc;

/* Mirrors the frozen LSC contract; ids keep the lsc_ prefix identity. */
static const lsc_metric_desc k_metric_desc[METRIC_COUNT] = {
    { "lsc_worst_corner_dev_pct", "worst corner output luma deviation vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "lsc_worst_dark_corner_pct", "worst corner output darkening vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "lsc_worst_overcomp_pct", "worst corner output over-compensation vs center", ISP_EVAL_METRIC_ROLE_TARGET,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "%" },
    { "lsc_corner_color_cast", "worst corner output color cast vs center", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "chroma code" },
    { "lsc_corner_spatial_noise", "worst corner output spatial luma noise", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "luma code" },
    { "lsc_center_luma", "center ROI mean output luma", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE,
      "luma code" },
    { "lsc_highlight_clip_pct", "output frame highlight-clipped pixels", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
      ISP_EVAL_DIR_LOWER_IS_BETTER, "% pixels" }
};

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
    dst[cap - 1u] = '\0';
}

static void fmt_text(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (buf == NULL || cap == 0u) {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    buf[cap - 1u] = '\0';
}

/*
 * ALSC's single-frame rejection text names alsc in the reason suffix. Keep
 * the inherited reason but preserve the LSC result identity by mapping that
 * single suffix token; all other reasons are already module-neutral.
 */
static void lsc_identity_text(char *dst, size_t cap, const char *src)
{
    const char *needle = "alsc_evaluates_single_scoring_frame";
    const char *replacement = "lsc_evaluates_single_scoring_frame";
    const char *pos;
    size_t prefix;
    size_t needle_len = strlen(needle);

    if (dst == NULL || cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    pos = strstr(src, needle);
    if (pos == NULL) {
        copy_text(dst, cap, src);
        return;
    }
    prefix = (size_t)(pos - src);
    (void)snprintf(dst, cap, "%.*s%s%s", (int)prefix, src, replacement, pos + needle_len);
    dst[cap - 1u] = '\0';
}

static bool lsc_add_default_metrics(isp_eval_module_result *out, isp_eval_metric_result *slots[METRIC_COUNT])
{
    size_t i;

    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = isp_eval_module_result_add_metric(out, k_metric_desc[i].id, k_metric_desc[i].label,
                                                     k_metric_desc[i].role, k_metric_desc[i].direction,
                                                     k_metric_desc[i].unit);
        if (slots[i] == NULL) {
            return false;
        }
    }
    return true;
}

static isp_eval_status lsc_finish_unverified(isp_eval_module_result *out, const char *reason, isp_eval_error *err)
{
    isp_eval_metric_result *slots[METRIC_COUNT];
    const char *text = (reason != NULL && reason[0] != '\0') ? reason : "unverified";
    char note[ISP_EVAL_REASON_MAX];
    size_t i;

    isp_eval_module_result_init(out, ISP_EVAL_MODULE_LSC);
    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        slots[i] = NULL;
    }
    if (!lsc_add_default_metrics(out, slots)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add lsc metrics");
    }
    for (i = 0u; i < (size_t)METRIC_COUNT; ++i) {
        isp_eval_metric_set_invalid(slots[i], text);
    }
    isp_eval_module_result_set_unverified(out, text);
    note[0] = '\0';
    (void)snprintf(note, sizeof(note), "not_measured: %s", text);
    note[sizeof(note) - 1u] = '\0';
    isp_eval_module_result_set_side_effect(out, ISP_EVAL_SIDE_EFFECT_UNMEASURED, note);
    return isp_eval_module_result_finalize(out, err);
}

static bool lsc_map_metric_id(const char *src, char *dst, size_t cap)
{
    int n;

    if (src == NULL || dst == NULL || cap == 0u) {
        return false;
    }
    if (strncmp(src, "alsc_", 5u) == 0) {
        n = snprintf(dst, cap, "lsc_%s", src + 5u);
    } else if (strncmp(src, "lsc_", 4u) == 0) {
        n = snprintf(dst, cap, "%s", src);
    } else {
        n = snprintf(dst, cap, "lsc_%s", src);
    }
    return n >= 0 && (size_t)n < cap;
}

static isp_eval_status lsc_copy_inner_result(const isp_eval_module_result *inner, isp_eval_module_result *out,
                                             isp_eval_error *err)
{
    char id[ISP_EVAL_METRIC_ID_MAX];
    char reason[ISP_EVAL_REASON_MAX];
    char note[ISP_EVAL_REASON_MAX];
    size_t i;

    isp_eval_module_result_init(out, ISP_EVAL_MODULE_LSC);
    for (i = 0u; i < inner->metric_count; ++i) {
        const isp_eval_metric_result *src = &inner->metrics[i];
        isp_eval_metric_result *dst;

        if (!lsc_map_metric_id(src->id, id, sizeof(id))) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to map lsc metric id");
        }
        dst = isp_eval_module_result_add_metric(out, id, src->label, src->role, src->direction, src->unit);
        if (dst == NULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "failed to add lsc metric");
        }
        if (src->valid) {
            isp_eval_metric_set_valid(dst, src->a_value, src->b_value);
        } else {
            lsc_identity_text(reason, sizeof(reason), src->invalid_reason);
            isp_eval_metric_set_invalid(dst, reason);
        }
    }

    out->target_outcome = inner->target_outcome;
    lsc_identity_text(note, sizeof(note), inner->side_effect_note);
    isp_eval_module_result_set_side_effect(out, inner->side_effect_status, note);
    if (inner->target_outcome == ISP_EVAL_OUTCOME_INCONCLUSIVE) {
        lsc_identity_text(reason, sizeof(reason), inner->verdict_reason);
        isp_eval_module_result_set_unverified(out, reason);
    } else {
        lsc_identity_text(reason, sizeof(reason), inner->verdict_reason);
        copy_text(out->verdict_reason, sizeof(out->verdict_reason), reason);
    }
    return isp_eval_module_result_finalize(out, err);
}

isp_eval_status isp_eval_eval_lsc(const isp_eval_eval_input *input, isp_eval_module_result *out, isp_eval_error *err)
{
    isp_eval_source_info info_a;
    isp_eval_source_info info_b;
    isp_eval_error local_err;
    isp_eval_status status;
    isp_eval_module_result inner;
    char reason[ISP_EVAL_REASON_MAX];

    if (out == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out is null");
    }
    isp_eval_module_result_init(out, ISP_EVAL_MODULE_LSC);
    if (input == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "input is null");
    }
    if (input->manifest == NULL) {
        return lsc_finish_unverified(out, "missing_manifest", err);
    }
    if (input->arm_a == NULL || input->arm_b == NULL) {
        return lsc_finish_unverified(out, input->arm_a == NULL ? "missing_source:arm_a" : "missing_source:arm_b",
                                     err);
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        lsc_identity_text(reason, sizeof(reason),
                          local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return lsc_finish_unverified(out, reason, err);
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(input->arm_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        lsc_identity_text(reason, sizeof(reason),
                          local_err.message[0] != '\0' ? local_err.message : isp_eval_status_name(status));
        return lsc_finish_unverified(out, reason, err);
    }
    if (info_a.format != info_b.format) {
        fmt_text(reason, sizeof(reason), "ab_mismatch: format %s != %s",
                 isp_eval_pixel_format_name(info_a.format), isp_eval_pixel_format_name(info_b.format));
        return lsc_finish_unverified(out, reason, err);
    }
    if (info_a.format != ISP_EVAL_PIX_NV12) {
        fmt_text(reason, sizeof(reason), "unsupported_format:expected_nv12:got=%s",
                 isp_eval_pixel_format_name(info_a.format));
        return lsc_finish_unverified(out, reason, err);
    }

    memset(&inner, 0, sizeof(inner));
    isp_eval_error_clear(&local_err);
    status = isp_eval_eval_alsc(input, &inner, &local_err);
    if (status != ISP_EVAL_OK) {
        if (err != NULL && err->message[0] == '\0' && local_err.message[0] != '\0') {
            (void)isp_eval_error_set(err, status, local_err.message);
        }
        return status;
    }
    return lsc_copy_inner_result(&inner, out, err);
}
